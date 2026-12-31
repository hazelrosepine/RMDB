# 18 LIMIT OFFSET 与 LIMIT 逗号写法

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：17 ORDER BY 引用输出列序号](./17_ORDER_BY_引用输出列序号.md) | [下一篇：19 SELECT DISTINCT 去重 →](./19_SELECT_DISTINCT_去重.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 2 章 · 聚合、排序和去重 |
| 补丁编号与难度 | `10.patch` （高频 · 中） |
| SQL 写法 | `LIMIT n OFFSET m/LIMIT m, n` |
| 验收记录 | 8 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：跳过的行属于排序及投影后的结果。
- **代码变更**：把分页放到投影之后，用相同的流式跳过逻辑支持两种语法。

## 代码文件修改顺序

1. `src/parser/lex.l`。识别 `OFFSET`，供 LIMIT 的带偏移量形式使用。
2. `src/parser/yacc.y`。解析关键字和逗号两种分页写法，将它们统一为行数与偏移量。
3. `src/parser/ast.h`。扩展 SELECT 节点与语义值，使语法阶段同时保留 LIMIT 和 OFFSET。
4. `src/optimizer/plan.h`。在排序计划中保存偏移量，供其分页用法传给执行器。
5. `src/optimizer/planner.cpp`。分开布置排序与分页，在投影或聚合输出后再应用 LIMIT 和 OFFSET。
6. `src/portal.h`。将排序计划中的偏移量传入排序算子，使它能够执行分页。
7. `src/execution/execution_sort.h`。从子算子跳过前面的记录，再应用返回行数限制，支持流式分页。

## 完整代码 Diff

### `src/parser/lex.l`

```diff
diff --git a/src/parser/lex.l b/src/parser/lex.l
--- a/src/parser/lex.l
+++ b/src/parser/lex.l
@@ -101,6 +101,7 @@
 "SUM" { return SUM; /* 求和聚合函数。 */ }
 "AS" { return AS; /* 引出聚合结果的别名。 */ }
 "LIMIT" { return LIMIT; /* 引出查询返回行数的上限。 */ }
+"OFFSET" { return OFFSET; }
 "INT" { return INT; /* 整数列类型。 */ }
 "BIGINT" { return BIGINT; /* 64 位整数列类型。 */ }
 "DATETIME" { return DATETIME; /* 日期时间列类型。 */ }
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
+%token OFFSET
 // 声明双字符比较符、输入状态以及其余关键字。
 %token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT
 
@@ -61,6 +62,7 @@
 %type <sv_orderby> order_clause
 %type <sv_orderby_list> order_list opt_order_clause
 %type <sv_limit> opt_limit
+%type <sv_bigint> non_negative
 %type <sv_orderby_dir> opt_asc_desc
 %type <sv_aggregate_kind> aggregateFunction
 %type <sv_aggregate> aggregateExpr
@@ -192,12 +194,15 @@
     |   SELECT selector FROM tableList optWhereClause opt_order_clause opt_limit
     {
         // 普通 SELECT 保存输出列、来源表、过滤、排序和行数上限。
-        $$ = std::make_shared<SelectStmt>($2, $4, $5, $6, $7);
+        auto stmt = std::make_shared<SelectStmt>($2, $4, $5, $6, $7.first);
+        stmt->offset = $7.second;
+        $$ = std::move(stmt);
     }
     |   SELECT aggregates FROM tableList optWhereClause opt_order_clause opt_limit
     {
         // 聚合 SELECT 将结果项存入 aggregates，普通输出列列表留空。
-        auto stmt = std::make_shared<SelectStmt>(std::vector<std::shared_ptr<Col>>{}, $4, $5, $6, $7);
+        auto stmt = std::make_shared<SelectStmt>(std::vector<std::shared_ptr<Col>>{}, $4, $5, $6, $7.first);
+        stmt->offset = $7.second;
         stmt->aggregates = $2;
         $$ = std::move(stmt);
     }
@@ -478,18 +483,23 @@
 
 /* 解析可选的行数上限，接受能表示为 INT 或 BIGINT 的非负整数。 */
 opt_limit:
-        %empty { $$ = std::nullopt; /* 无值表示未指定上限。 */ }
-    |   LIMIT VALUE_INT
+        %empty { $$ = { std::nullopt, 0}; /* 无值表示未指定上限。 */ }
+    |   LIMIT non_negative { $$ = {static_cast<size_t>(*$2), 0}; }
+    |   LIMIT non_negative OFFSET non_negative { $$ = {static_cast<size_t>(*$2), static_cast<size_t>(*$4)}; }
+    |   LIMIT non_negative ',' non_negative { $$ = {static_cast<size_t>(*$4), static_cast<size_t>(*$2)}; }
+    ;
+
+non_negative: VALUE_INT
         {
             // 负数走语法错误路径，避免把它转换成无符号行数。
-            if ($2 < 0) { YYERROR; }
-            $$ = static_cast<size_t>($2);
+            if ($1 < 0) { YYERROR; }
+            $$ = $1;
         }
-    |   LIMIT VALUE_BIGINT
+    |    VALUE_BIGINT
         {
             // 拒绝越界的 BIGINT 或负值，然后再读取并转换行数。
-            if (!$2 || *$2 < 0) { YYERROR; }
-            $$ = static_cast<size_t>(*$2);
+            if (!$1 || *$1 < 0) { YYERROR; }
+            $$ = $1;
         }
     ;
```

### `src/parser/ast.h`

```diff
diff --git a/src/parser/ast.h b/src/parser/ast.h
--- a/src/parser/ast.h
+++ b/src/parser/ast.h
@@ -310,6 +310,7 @@
     
     std::vector<std::shared_ptr<OrderBy>> order;  // 按优先级排列的排序键，无 ORDER BY 时为空。
     std::optional<size_t> limit;  // 最多返回的行数。无值表示省略 LIMIT，0 表示最多返回零行。
+    size_t offset = 0;
 
 
     // 初始化输出列、来源表、筛选条件、排序和行数上限。聚合项由对应语法规则填入。
@@ -355,7 +356,7 @@
 
     std::shared_ptr<OrderBy> sv_orderby;  // 单个 ORDER BY 排序键。
     std::vector<std::shared_ptr<OrderBy>> sv_orderby_list;  // ORDER BY 的排序键列表。
-    std::optional<size_t> sv_limit;  // LIMIT 的行数上限，无值表示省略。
+    std::pair<std::optional<size_t>, size_t> sv_limit;  // LIMIT 的行数上限，无值表示省略。
     AggregateKind sv_aggregate_kind;  // 聚合函数种类。
     AggregateExpr sv_aggregate;  // 一个完整的聚合表达式，包含函数、参数和别名。
     std::vector<AggregateExpr> sv_aggregates;  // SELECT 的聚合表达式列表。
```

### `src/optimizer/plan.h`

```diff
diff --git a/src/optimizer/plan.h b/src/optimizer/plan.h
--- a/src/optimizer/plan.h
+++ b/src/optimizer/plan.h
@@ -146,9 +146,10 @@
     std::shared_ptr<Plan> subplan_;
     std::vector<SortKey> keys_;
     std::optional<size_t> limit_;
-
-    SortPlan(std::shared_ptr<Plan> subplan, std::vector<SortKey> keys, std::optional<size_t> limit)
-        : subplan_(std::move(subplan)), keys_(std::move(keys)), limit_(limit) {
+    size_t offset_;
+
+    SortPlan(std::shared_ptr<Plan> subplan, std::vector<SortKey> keys, std::optional<size_t> limit, size_t offset = 0)
+        : subplan_(std::move(subplan)), keys_(std::move(keys)), limit_(limit), offset_(offset) {
         tag = T_Sort;
     }
 };
```

### `src/optimizer/planner.cpp`

```diff
diff --git a/src/optimizer/planner.cpp b/src/optimizer/planner.cpp
--- a/src/optimizer/planner.cpp
+++ b/src/optimizer/planner.cpp
@@ -284,7 +284,7 @@
 // 查询带 ORDER BY 时解析排序列和方向，并创建排序计划节点。
 std::shared_ptr<Plan> Planner::generate_sort_plan(std::shared_ptr<Query> query, std::shared_ptr<Plan> plan) {
     const auto stmt = std::dynamic_pointer_cast<ast::SelectStmt>(query->parse);
-    if (stmt->order.empty() && !stmt->limit) {
+    if (stmt->order.empty() ) {
         return plan;
     }
     std::vector<SortKey> keys;
@@ -307,7 +307,7 @@
         }
         keys.emplace_back(std::move(*match), order->orderby_dir == ast::OrderBy_DESC);
     }
-    return std::make_shared<SortPlan>(std::move(plan), std::move(keys), stmt->limit);
+    return std::make_shared<SortPlan>(std::move(plan), std::move(keys), std::nullopt);
 }
 
 
@@ -328,13 +328,17 @@
     if (!query->aggregates.empty()) {
         auto aggregate = std::make_shared<AggregatePlan>(std::move(plannerRoot), std::move(query->aggregates));
         const auto stmt = std::dynamic_pointer_cast<ast::SelectStmt>(query->parse);
-        if (stmt->limit && *stmt->limit == 0) {
-            return std::make_shared<SortPlan>(std::move(aggregate), std::vector<SortKey>{}, stmt->limit);
+        if (stmt->limit ) {
+            return std::make_shared<SortPlan>(std::move(aggregate), std::vector<SortKey>{}, stmt->limit, stmt->offset);
         }
         return aggregate;
     }
     plannerRoot = std::make_shared<ProjectionPlan>(T_Projection, std::move(plannerRoot), 
                                                         std::move(sel_cols));
+    const auto stmt = std::dynamic_pointer_cast<ast::SelectStmt>(query->parse);
+    if (stmt->limit) {
+        return std::make_shared<SortPlan>(std::move(plannerRoot), std::vector<SortKey>{}, stmt->limit, stmt->offset);
+    }
 
     return plannerRoot;
 }
```

### `src/portal.h`

```diff
diff --git a/src/portal.h b/src/portal.h
--- a/src/portal.h
+++ b/src/portal.h
@@ -205,7 +205,7 @@
             // 5. 排序计划 -> 排序算子：先递归造出子算子，再按排序键 keys_ 和 limit_ 排序截断
             return std::make_unique<SortExecutor>(
                 convert_plan_executor(x->subplan_, context),
-                x->keys_, x->limit_);
+                x->keys_, x->limit_, x->offset_);
         }
 
         // 未匹配到任何已知计划类型时返回空指针
```

### `src/execution/execution_sort.h`

```diff
diff --git a/src/execution/execution_sort.h b/src/execution/execution_sort.h
--- a/src/execution/execution_sort.h
+++ b/src/execution/execution_sort.h
@@ -35,6 +35,7 @@
     std::vector<std::pair<ColMeta, bool>> keys_;
     std::optional<size_t> limit_;
     size_t emitted_ = 0;
+    size_t offset_;
     std::vector<std::unique_ptr<RmRecord>> memory_;
     std::vector<File> runs_;
     std::priority_queue<RunRow, std::vector<RunRow>, MergeOrder> merge_{MergeOrder{this}};
@@ -116,7 +117,8 @@
 
 public:
     SortExecutor(std::unique_ptr<AbstractExecutor> child, const std::vector<SortKey>& keys,
-                 std::optional<size_t> limit) : child_(std::move(child)), limit_(limit) {
+                 std::optional<size_t> limit, size_t offset = 0)
+        : child_(std::move(child)), limit_(limit), offset_(offset) {
         for (const auto& [column, descending] : keys) {
             keys_.emplace_back(*get_col(child_->cols(), column), descending);
         }
@@ -134,6 +136,7 @@
         }
         child_->beginTuple();
         if (keys_.empty()) {
+            for (size_t i = 0; i < offset_ && !child_->is_end(); ++i) child_->nextTuple();
             return;
         }
         // 结果超过内存预算时生成磁盘归并段，输出时每段只保留一行。
@@ -152,6 +155,10 @@
             }
             initialize_merge();
         }
+        for (size_t i = 0; i < offset_ && !is_end(); ++i) {
+            nextTuple();
+            emitted_ = 0;
+        }
     }
 
     bool is_end() const override {
```

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table t(id int, b bigint, x float, s char(8));
insert into t values(1, 3000000000, 1.0, 'abc');
insert into t values(3, -3000000001, 3.0, 'a_c');
insert into t values(5, 0, 3.0, 'zz');
select id from t order by id limit 2 offset 1;
select id from t order by id limit 1, 2;
select id from t order by id limit 2 offset 5;
select count(*) from t limit 1 offset 1;
```

**结果核对（output.txt 增量）**

```text
--- 第 5 条 ---
| id |
| 3 |
| 5 |
--- 第 6 条 ---
| id |
| 3 |
| 5 |
--- 第 7 条 ---
| id |
--- 第 8 条 ---
| COUNT(*) |
```

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：17 ORDER BY 引用输出列序号](./17_ORDER_BY_引用输出列序号.md) | [下一篇：19 SELECT DISTINCT 去重 →](./19_SELECT_DISTINCT_去重.md)
