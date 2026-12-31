# 19 SELECT DISTINCT 去重

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：18 LIMIT OFFSET 与 LIMIT 逗号写法](./18_LIMIT_OFFSET_与_LIMIT_逗号写法.md) | [下一篇：20 COUNT、SUM、AVG 内部去重 →](./20_COUNT_SUM_AVG_内部去重.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 2 章 · 聚合、排序和去重 |
| 补丁编号与难度 | `11.patch` （高频 · 中） |
| SQL 写法 | `SELECT DISTINCT ... FROM ...` |
| 验收记录 | 7 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：去重键只包含用户选出的列。
- **代码变更**：用投影记录作整行去重键，分页在去重后执行，浮点正负零归到同一键。

## 代码文件修改顺序

1. `src/parser/lex.l`。在词法分析中识别新增关键字或操作符记号。
2. `src/parser/yacc.y`。在语法规则中接纳新语句或子句并构造 AST 节点。
3. `src/parser/ast.h`。扩充语法树节点、枚举或语义值字段。
4. `src/optimizer/plan.h`。新增计划节点标签与 Plan 子类。
5. `src/optimizer/planner.cpp`。将 Query 转化为对应的扫描、过滤、连接、排序或 DDL 计划。
6. `src/portal.h`。把新计划节点实例化为对应执行器算子。
7. `src/execution/executor_projection.h`。在投影算子中传递列布局与空值标记。

## 完整代码 Diff

### `src/parser/lex.l`

```diff
diff --git a/src/parser/lex.l b/src/parser/lex.l
--- a/src/parser/lex.l
+++ b/src/parser/lex.l
@@ -95,6 +95,7 @@
 "UPDATE" { return UPDATE; /* 更新记录。 */ }
 "SET" { return SET; /* 引出 UPDATE 的赋值项。 */ }
 "SELECT" { return SELECT; /* 查询数据。 */ }
+"DISTINCT" { return DISTINCT; }
 "COUNT" { return COUNT; /* 计数聚合函数。 */ }
 "MIN" { return MIN; /* 最小值聚合函数。 */ }
 "MAX" { return MAX; /* 最大值聚合函数。 */ }
```

### `src/parser/yacc.y`

```diff
diff --git a/src/parser/yacc.y b/src/parser/yacc.y
--- a/src/parser/yacc.y
+++ b/src/parser/yacc.y
@@ -32,6 +32,7 @@
 // 声明关键字记号。Flex 的规则返回这里定义的编号。
 %token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY
 WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY
+%token DISTINCT
 // 声明双字符比较符、输入状态以及其余关键字。
 %token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT
 
@@ -61,6 +62,7 @@
 %type <sv_orderby> order_clause
 %type <sv_orderby_list> order_list opt_order_clause
 %type <sv_limit> opt_limit
+%type <sv_distinct> opt_distinct
 %type <sv_orderby_dir> opt_asc_desc
 %type <sv_aggregate_kind> aggregateFunction
 %type <sv_aggregate> aggregateExpr
@@ -189,16 +191,18 @@
         // 保留目标表、SET 赋值列表及可选的筛选条件。
         $$ = std::make_shared<UpdateStmt>($2, $4, $5);
     }
-    |   SELECT selector FROM tableList optWhereClause opt_order_clause opt_limit
+    |   SELECT opt_distinct selector FROM tableList optWhereClause opt_order_clause opt_limit
     {
         // 普通 SELECT 保存输出列、来源表、过滤、排序和行数上限。
-        $$ = std::make_shared<SelectStmt>($2, $4, $5, $6, $7);
-    }
-    |   SELECT aggregates FROM tableList optWhereClause opt_order_clause opt_limit
+        auto stmt = std::make_shared<SelectStmt>($3, $5, $6, $7, $8);
+        stmt->distinct = $2;
+        $$ = std::move(stmt);
+    }
+    |   SELECT opt_distinct aggregates FROM tableList optWhereClause opt_order_clause opt_limit
     {
         // 聚合 SELECT 将结果项存入 aggregates，普通输出列列表留空。
-        auto stmt = std::make_shared<SelectStmt>(std::vector<std::shared_ptr<Col>>{}, $4, $5, $6, $7);
-        stmt->aggregates = $2;
+        auto stmt = std::make_shared<SelectStmt>(std::vector<std::shared_ptr<Col>>{}, $5, $6, $7, $8);
+        stmt->aggregates = $3;
         $$ = std::move(stmt);
     }
     ;
@@ -437,6 +441,10 @@
     {
         $$ = std::make_shared<SetClause>($1, $3);
     }
+    ;
+opt_distinct:
+        %empty { $$ = false; }
+    |   DISTINCT { $$ = true; }
     ;
 
 /* 普通 SELECT 可以选择星号或列列表。空列列表代表星号，Analyze 会展开它。 */
```

### `src/parser/ast.h`

```diff
diff --git a/src/parser/ast.h b/src/parser/ast.h
--- a/src/parser/ast.h
+++ b/src/parser/ast.h
@@ -310,6 +310,7 @@
     
     std::vector<std::shared_ptr<OrderBy>> order;  // 按优先级排列的排序键，无 ORDER BY 时为空。
     std::optional<size_t> limit;  // 最多返回的行数。无值表示省略 LIMIT，0 表示最多返回零行。
+    bool distinct = false;
 
 
     // 初始化输出列、来源表、筛选条件、排序和行数上限。聚合项由对应语法规则填入。
@@ -323,7 +324,8 @@
 
 // Flex 与 Bison 共用的语义值类型。每个记号或语法规则使用与其声明对应的字段。
 struct SemValue {
-    int sv_int;  // VALUE_INT 记号的整数值。
+    int sv_int;
+    bool sv_distinct = false;  // VALUE_INT 记号的整数值。
     std::optional<std::int64_t> sv_bigint;  // VALUE_BIGINT 记号的 64 位整数，无值表示越界。
     float sv_float;  // VALUE_FLOAT 记号的浮点值。
     std::string sv_str;  // 标识符和字符串字面量的文本，也用于表名、列名或别名。
```

### `src/optimizer/plan.h`

```diff
diff --git a/src/optimizer/plan.h b/src/optimizer/plan.h
--- a/src/optimizer/plan.h
+++ b/src/optimizer/plan.h
@@ -125,6 +125,7 @@
         ~ProjectionPlan(){}
         std::shared_ptr<Plan> subplan_;
         std::vector<TabCol> sel_cols_;
+        bool distinct_ = false;
         
 };
```

### `src/optimizer/planner.cpp`

```diff
diff --git a/src/optimizer/planner.cpp b/src/optimizer/planner.cpp
--- a/src/optimizer/planner.cpp
+++ b/src/optimizer/planner.cpp
@@ -333,10 +333,11 @@
         }
         return aggregate;
     }
-    plannerRoot = std::make_shared<ProjectionPlan>(T_Projection, std::move(plannerRoot), 
+    auto proj = std::make_shared<ProjectionPlan>(T_Projection, std::move(plannerRoot), 
                                                         std::move(sel_cols));
-
-    return plannerRoot;
+    proj->distinct_ = std::dynamic_pointer_cast<ast::SelectStmt>(query->parse)->distinct;
+
+    return proj;
 }
 
 // 查询规划总入口：根据 AST 语句类型，将语义分析生成的 Query 转换成对应的执行计划（Plan）
```

### `src/portal.h`

```diff
diff --git a/src/portal.h b/src/portal.h
--- a/src/portal.h
+++ b/src/portal.h
@@ -170,7 +170,7 @@
             // 1. 投影计划 -> 投影算子：先递归造出子算子，再套一层投影（只保留 sel_cols_ 指定的列）
             return std::make_unique<ProjectionExecutor>(
                 convert_plan_executor(x->subplan_, context),
-                x->sel_cols_);
+                x->sel_cols_, x->distinct_);
 
         } else if (auto x = std::dynamic_pointer_cast<AggregatePlan>(plan)) {
             // 2. 聚合计划 -> 聚合算子（COUNT / MIN / MAX / SUM / AVG 最终都落在这里）：
```

### `src/execution/executor_projection.h`

```diff
diff --git a/src/execution/executor_projection.h b/src/execution/executor_projection.h
--- a/src/execution/executor_projection.h
+++ b/src/execution/executor_projection.h
@@ -11,6 +11,7 @@
 #pragma once
 
 #include <cstring>
+#include <unordered_set>
 
 #include "execution_defs.h"
 #include "execution_manager.h"
@@ -23,11 +24,30 @@
     std::unique_ptr<AbstractExecutor> prev_;        // 投影节点的儿子节点
     std::vector<ColMeta> cols_;                     // 需要投影的字段
     size_t len_;                                    // 字段总长度
-    std::vector<size_t> sel_idxs_;                  
+    std::vector<size_t> sel_idxs_;
+    bool distinct_;
+    std::unordered_set<std::string> seen_;
+    std::unique_ptr<RmRecord> current_;
+
+    void advance_distinct() {
+        current_.reset();
+        while (!prev_->is_end()) {
+            auto row = project_current();
+            std::string key(row->data, len_);
+            for (const auto& col : cols_) {
+                if (col.type != TYPE_FLOAT) continue;
+                float value; std::memcpy(&value, row->data + col.offset, sizeof(value));
+                if (value == 0.f) { float z = 0.f; std::memcpy(&key[col.offset], &z, sizeof(z)); }
+            }
+            if (seen_.insert(std::move(key)).second) { current_ = std::move(row); return; }
+            prev_->nextTuple();
+        }
+    }
 
    public:
     // 接收子算子，解析所选列的输入下标并计算投影结果的偏移及长度。
-    ProjectionExecutor(std::unique_ptr<AbstractExecutor> prev, const std::vector<TabCol> &sel_cols) {
+    ProjectionExecutor(std::unique_ptr<AbstractExecutor> prev, const std::vector<TabCol> &sel_cols,
+                       bool distinct = false) : distinct_(distinct) {
         prev_ = std::move(prev);
 
         // 按 SELECT 列表保存子记录的列下标，并为输出记录重新计算字段偏移。
@@ -45,13 +65,24 @@
     }
 
     // 投影跟随子算子的游标，当前行是否有效也由子算子决定。
-    void beginTuple() override { prev_->beginTuple(); }
+    void beginTuple() override {
+        prev_->beginTuple();
+        if (distinct_) { seen_.clear(); advance_distinct(); }
+    }
 
-    // 让子算子游标前进到下一条输入，以更新当前投影行。
-    void nextTuple() override { prev_->nextTuple(); }
+    void nextTuple() override {
+        if (is_end()) return;
+        prev_->nextTuple();
+        if (distinct_) advance_distinct();
+    }
 
-    // 从当前输入记录中按 SELECT 的列顺序复制字段，生成投影记录。
     std::unique_ptr<RmRecord> Next() override {
+        if (!distinct_) return project_current();
+        return current_ ? std::make_unique<RmRecord>(*current_) : nullptr;
+    }
+
+   private:
+    std::unique_ptr<RmRecord> project_current() {
         auto input = prev_->Next();
         if (input == nullptr) {
             return nullptr;
@@ -69,7 +100,8 @@
     }
 
     // 根据子算子的游标状态判断投影结果是否结束。
-    bool is_end() const override { return prev_->is_end(); }
+   public:
+    bool is_end() const override { return distinct_ ? !current_ : prev_->is_end(); }
 
     // 返回所选字段组成的输出记录长度。
     size_t tupleLen() const override { return len_; }
```

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table t(id int, b bigint, x float, s char(8));
insert into t values(1, 3000000000, 1.0, 'abc');
insert into t values(3, -3000000001, 3.0, 'a_c');
insert into t values(5, 0, 3.0, 'zz');
select distinct x from t order by x;
select distinct s from t where id >= 3 order by s;
select distinct count(*) from t;
```

**结果核对（output.txt 增量）**

```text
--- 第 5 条 ---
| x |
| 1.000000 |
| 3.000000 |
--- 第 6 条 ---
| s |
| a_c |
| zz |
--- 第 7 条 ---
| COUNT(*) |
| 3 |
```

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：18 LIMIT OFFSET 与 LIMIT 逗号写法](./18_LIMIT_OFFSET_与_LIMIT_逗号写法.md) | [下一篇：20 COUNT、SUM、AVG 内部去重 →](./20_COUNT_SUM_AVG_内部去重.md)
