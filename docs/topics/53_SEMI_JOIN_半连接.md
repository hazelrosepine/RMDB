# 53 SEMI JOIN 半连接

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：52 表别名与自连接](./52_表别名与自连接.md) | [下一篇：54 UNION 与 UNION ALL →](./54_UNION_与_UNION_ALL.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 5 章 · 连接和集合 |
| 补丁编号与难度 | `32.patch` （高频 · 中） |
| SQL 写法 | `... SEMI JOIN ... ON ...` |
| 同构变体 | ANTI JOIN |
| 验收记录 | 10 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：右表只决定左行是否出现。
- **代码变更**：一旦当前左行找到匹配即输出左行，右表的重复值不会产生重复输出。
- **实现范围**：练习语法覆盖两个输入，匹配条件写在 ON 中。

## 代码文件修改顺序

1. `src/parser/lex.l`。识别 `SEMI`，供半连接产生式使用。
2. `src/parser/yacc.y`。解析带 ON 的半连接，保留半连接标记，并检查练习语法的条件范围。
3. `src/parser/ast.h`。为表来源与 SELECT 增加半连接标记，以便分析和规划区分输出规则。
4. `src/analyze/analyze.cpp`。让 ON 在两侧列上绑定，并把 SELECT 的可见输出列限制为左表。
5. `src/optimizer/plan.h`。为连接计划增加半连接标记，使计划转换能选择相应算子。
6. `src/optimizer/planner.cpp`。构造左右扫描及半连接计划，并按左侧输出范围处理后续排序。
7. `src/portal.h`。将半连接计划转成专用算子，并在 EXPLAIN 中显示半连接节点。
8. `src/execution/executor_semi.h`。为每条左行查找首个匹配的右行，命中后返回左记录一次。

## 完整代码 Diff

### `src/parser/lex.l`

```diff
diff --git a/src/parser/lex.l b/src/parser/lex.l
--- a/src/parser/lex.l
+++ b/src/parser/lex.l
@@ -109,6 +109,8 @@
 "INDEX" { return INDEX; /* 指定操作对象是索引。 */ }
 "AND" { return AND; /* 连接多个比较条件。 */ }
 "JOIN" {return JOIN; /* 引入另一张参与查询的表。 */}
+"SEMI" { return SEMI; }
+"ON" { return ON; }
 "EXIT" { return EXIT; /* 退出命令。 */ }
 "HELP" { return HELP; /* 帮助命令。 */ }
 "ORDER" { return ORDER; /* 开始 ORDER BY 子句。 */ }
```

### `src/parser/yacc.y`

```diff
diff --git a/src/parser/yacc.y b/src/parser/yacc.y
--- a/src/parser/yacc.y
+++ b/src/parser/yacc.y
@@ -33,6 +33,7 @@
 %token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY
 WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY
 // 声明双字符比较符、输入状态以及其余关键字。
+%token SEMI ON
 %token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT
 
 // 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。
@@ -51,7 +52,8 @@
 %type <sv_val> value
 %type <sv_vals> valueList
 %type <sv_str> tbName colName
-%type <sv_strs> tableList colNameList
+%type <sv_strs> colNameList
+%type <sv_sources> tableList 
 %type <sv_col> col
 %type <sv_cols> colList selector
 %type <sv_set_clause> setClause
@@ -192,12 +194,15 @@
     |   SELECT selector FROM tableList optWhereClause opt_order_clause opt_limit
     {
         // 普通 SELECT 保存输出列、来源表、过滤、排序和行数上限。
-        $$ = std::make_shared<SelectStmt>($2, $4, $5, $6, $7);
+        auto stmt = std::make_shared<SelectStmt>($2, $4.tables, $5, $6, $7);
+        stmt->is_semi = $4.is_semi; stmt->semi_on = std::move($4.on);
+        $$ = std::move(stmt);
     }
     |   SELECT aggregates FROM tableList optWhereClause opt_order_clause opt_limit
     {
         // 聚合 SELECT 将结果项存入 aggregates，普通输出列列表留空。
-        auto stmt = std::make_shared<SelectStmt>(std::vector<std::shared_ptr<Col>>{}, $4, $5, $6, $7);
+        auto stmt = std::make_shared<SelectStmt>(std::vector<std::shared_ptr<Col>>{}, $4.tables, $5, $6, $7);
+        stmt->is_semi = $4.is_semi; stmt->semi_on = std::move($4.on);
         stmt->aggregates = $2;
         $$ = std::move(stmt);
     }
@@ -452,15 +457,17 @@
 tableList:
         tbName
     {
-        $$ = std::vector<std::string>{$1};
+        $$ = {}; $$.tables.push_back( std::move($1));
     }
     |   tableList ',' tbName
     {
-        $$.push_back($3);
+        $$ = std::move($1); $$.tables.push_back(std::move($3));
     }
     |   tableList JOIN tbName
     {
-        $$.push_back($3);
+        $$ = std::move($1); $$.tables.push_back(std::move($3)); }
+    |   tableList SEMI JOIN tbName ON whereClause
+        { $$ = std::move($1); $$.is_semi = true; $$.tables.push_back(std::move($4)); $$.on.insert($$.on.end(), $6.begin(), $6.end());
     }
     ;
```

### `src/parser/ast.h`

```diff
diff --git a/src/parser/ast.h b/src/parser/ast.h
--- a/src/parser/ast.h
+++ b/src/parser/ast.h
@@ -300,7 +300,11 @@
 };
 
 // SELECT 查询节点，供语义分析和查询计划器使用。
+struct TableSource { bool is_semi = false; std::vector<std::string> tables; std::vector<std::shared_ptr<BinaryExpr>> on; };
+
 struct SelectStmt : public TreeNode {
+    bool is_semi = false;
+    std::vector<std::shared_ptr<BinaryExpr>> semi_on;
     std::vector<AggregateExpr> aggregates;  // 按输出顺序排列的聚合项。普通查询时为空。
     std::vector<std::shared_ptr<Col>> cols;  // 普通查询的显式输出列。SELECT * 时为空，由语义分析展开，聚合查询也留空。
     std::vector<std::string> tabs;  // FROM 里的表名，包含逗号或 JOIN 引入的表。
@@ -329,6 +333,7 @@
     std::string sv_str;  // 标识符和字符串字面量的文本，也用于表名、列名或别名。
     OrderByDir sv_orderby_dir;  // 可选的排序方向。
     std::vector<std::string> sv_strs;  // 表名列表或索引列名列表。
+    TableSource sv_sources;
 
     std::shared_ptr<TreeNode> sv_node;  // 已解析的语句节点，如 SELECT 或 CREATE TABLE。
```

### `src/analyze/analyze.h`

```diff
diff --git a/src/analyze/analyze.h b/src/analyze/analyze.h
--- a/src/analyze/analyze.h
+++ b/src/analyze/analyze.h
@@ -33,6 +33,7 @@
     // TODO jointree
     // where条件
     std::vector<Condition> conds;
+    std::vector<Condition> semi_on;
     // 投影列
     std::vector<TabCol> cols;
     std::vector<AggregateSpec> aggregates;
```

### `src/analyze/analyze.cpp`

```diff
diff --git a/src/analyze/analyze.cpp b/src/analyze/analyze.cpp
--- a/src/analyze/analyze.cpp
+++ b/src/analyze/analyze.cpp
@@ -34,6 +34,14 @@
         
         std::vector<ColMeta> all_cols;
         get_all_cols(query->tables, all_cols);
+        if (x->is_semi) {
+            if (query->tables.size() != 2) throw RMDBError("SEMI JOIN supports two inputs");
+            get_clause(x->semi_on, query->semi_on);
+            check_clause(query->tables, query->semi_on);
+            all_cols.erase(std::remove_if(all_cols.begin(), all_cols.end(), [&](const ColMeta& c){
+                return c.tab_name != query->tables.front();
+            }), all_cols.end());
+        }
         if (!x->aggregates.empty()) {
             for (const auto& expr : x->aggregates) {
                 AggregateSpec spec{expr.kind, std::nullopt, expr.alias};
@@ -69,7 +77,8 @@
         }
         //处理where条件
         get_clause(x->conds, query->conds);
-        check_clause(query->tables, query->conds);
+        if (x->is_semi) check_clause({query->tables.front()}, query->conds);
+        else         check_clause(query->tables, query->conds);
     } else if (auto x = std::dynamic_pointer_cast<ast::UpdateStmt>(parse)) {
         /** TODO: */
```

### `src/optimizer/plan.h`

```diff
diff --git a/src/optimizer/plan.h b/src/optimizer/plan.h
--- a/src/optimizer/plan.h
+++ b/src/optimizer/plan.h
@@ -107,6 +107,8 @@
         std::vector<Condition> conds_;
         // future TODO: 后续可以支持的连接类型
         JoinType type;
+        bool semi_ = false;
+        bool anti_ = false;
         
 };
```

### `src/optimizer/planner.cpp`

```diff
diff --git a/src/optimizer/planner.cpp b/src/optimizer/planner.cpp
--- a/src/optimizer/planner.cpp
+++ b/src/optimizer/planner.cpp
@@ -156,7 +156,17 @@
 // 先生成扫描和连接计划，再按 ORDER BY 处理排序。
 std::shared_ptr<Plan> Planner::physical_optimization(std::shared_ptr<Query> query, Context *context)
 {
-    std::shared_ptr<Plan> plan = make_one_rel(query);
+    const auto stmt = std::dynamic_pointer_cast<ast::SelectStmt>(query->parse);
+    std::shared_ptr<Plan> plan;
+    if (stmt->is_semi) {
+        auto l = std::make_shared<ScanPlan>(T_SeqScan, sm_manager_, query->tables[0], query->conds, std::vector<std::string>{});
+        auto r = std::make_shared<ScanPlan>(T_SeqScan, sm_manager_, query->tables[1], std::vector<Condition>{}, std::vector<std::string>{});
+        auto jp = std::make_shared<JoinPlan>(T_NestLoop, std::move(l), std::move(r), std::move(query->semi_on));
+        jp->semi_ = true; jp->anti_ = false;
+        plan = std::move(jp);
+    } else {
+        plan = make_one_rel(query);
+    }
     
     // 其他物理优化
 
@@ -291,6 +301,7 @@
     for (const auto& order : stmt->order) {
         std::optional<TabCol> match;
         for (const auto& table : query->tables) {
+            if (stmt->is_semi && table != query->tables.front()) continue;
             if (!order->cols->tab_name.empty() && table != order->cols->tab_name) {
                 continue;
             }
```

### `src/portal.h`

```diff
diff --git a/src/portal.h b/src/portal.h
--- a/src/portal.h
+++ b/src/portal.h
@@ -17,6 +17,7 @@
 #include "execution/executor_abstract.h"
 #include "execution/executor_aggregate.h"
 #include "execution/executor_nestedloop_join.h"
+#include "execution/executor_semi.h"
 #include "execution/executor_projection.h"
 #include "execution/executor_seq_scan.h"
 #include "execution/executor_index_scan.h"
@@ -195,6 +196,7 @@
             // 4. 连接计划 -> 嵌套循环连接算子：分别递归造出左右两个子算子，再组装成 Join 算子
             std::unique_ptr<AbstractExecutor> left = convert_plan_executor(x->left_, context);
             std::unique_ptr<AbstractExecutor> right = convert_plan_executor(x->right_, context);
+            if (x->semi_) return std::make_unique<SemiJoinExecutor>(std::move(left), std::move(right), std::move(x->conds_), x->anti_);
             std::unique_ptr<AbstractExecutor> join = std::make_unique<NestedLoopJoinExecutor>(
                 std::move(left),
                 std::move(right),
```

### `src/execution/executor_semi.h` （新增文件）

```diff
diff --git a/src/execution/executor_semi.h b/src/execution/executor_semi.h
new file mode 100644
--- /dev/null
+++ b/src/execution/executor_semi.h
@@ -0,0 +1,41 @@
+#pragma once
+#include "executor_abstract.h"
+
+class SemiJoinExecutor : public AbstractExecutor {
+    std::unique_ptr<AbstractExecutor> left_, right_;
+    std::vector<Condition> predicates_;
+    std::vector<ColMeta> scope_;
+    bool anti_;
+
+    void seek() {
+        for (; !left_->is_end(); left_->nextTuple()) {
+            auto left = left_->Next();
+            RmRecord combined(left_->tupleLen() + right_->tupleLen());
+            std::memcpy(combined.data, left->data, left_->tupleLen());
+            bool matched = false;
+            for (right_->beginTuple(); !right_->is_end(); right_->nextTuple()) {
+                auto right = right_->Next();
+                std::memcpy(combined.data + left_->tupleLen(), right->data, right_->tupleLen());
+                if (matches_conditions(combined, scope_, predicates_)) { matched = true; break; }
+            }
+            if (matched != anti_) return;
+        }
+    }
+public:
+    SemiJoinExecutor(std::unique_ptr<AbstractExecutor> left, std::unique_ptr<AbstractExecutor> right,
+                     std::vector<Condition> predicates, bool anti = false)
+        : left_(std::move(left)), right_(std::move(right)), predicates_(std::move(predicates)),
+          scope_(left_->cols()), anti_(anti) {
+        for (auto col : right_->cols()) {
+            col.offset += left_->tupleLen();
+            scope_.push_back(std::move(col));
+        }
+    }
+    void beginTuple() override { left_->beginTuple(); seek(); }
+    void nextTuple() override { if (!is_end()) { left_->nextTuple(); seek(); } }
+    bool is_end() const override { return left_->is_end(); }
+    size_t tupleLen() const override { return left_->tupleLen(); }
+    const std::vector<ColMeta>& cols() const override { return left_->cols(); }
+    std::unique_ptr<RmRecord> Next() override { return left_->Next(); }
+    Rid& rid() override { return left_->rid(); }
+};
```

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table l(id int, a int);
create table r(id int, b int);
insert into l values(1, 10);
insert into l values(2, 20);
insert into l values(3, 30);
insert into r values(2, 200);
insert into r values(2, 201);
insert into r values(4, 400);
select id, a from l semi join r on l.id = r.id order by id;
select count(*) from l semi join r on l.id = r.id and r.b < 0;
```

**结果核对（output.txt 增量）**

```text
--- 第 9 条 ---
| id | a |
| 2 | 20 |
--- 第 10 条 ---
| COUNT(*) |
| 0 |
```

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：52 表别名与自连接](./52_表别名与自连接.md) | [下一篇：54 UNION 与 UNION ALL →](./54_UNION_与_UNION_ALL.md)
