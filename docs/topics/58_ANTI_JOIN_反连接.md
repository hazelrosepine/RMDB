# 58 ANTI JOIN 反连接

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：57 NATURAL JOIN 自然连接](./57_NATURAL_JOIN_自然连接.md) | [下一篇：59 INTERSECT 集合交集 →](./59_INTERSECT_集合交集.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 5 章 · 连接和集合 |
| 补丁编号与难度 | `53d.patch` （中频 · 难） |
| SQL 写法 | `t1 ANTI JOIN t2 ON ...` |
| 同构变体 | SEMI JOIN |
| 验收记录 | 10 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：反连接只保留左表中在右表没有任何匹配行的记录。
- **代码变更**：新增 AntiJoinExecutor，对每条左行检查右表是否存在满足 ON 的行，不存在则输出左行。
- **实现范围**：已独立于基线实现并验收（由原 53 拆分）。

## 代码文件修改顺序

1. `src/parser/lex.l`。在词法分析中识别新增关键字或操作符记号。
2. `src/parser/yacc.y`。在语法规则中接纳新语句或子句并构造 AST 节点。
3. `src/parser/ast.h`。扩充语法树节点、枚举或语义值字段。
4. `src/analyze/analyze.h`。扩充 Query 中间表示结构。
5. `src/analyze/analyze.cpp`。完成语义校验、列解析、类型检查与 AST 转换。
6. `src/optimizer/plan.h`。新增计划节点标签与 Plan 子类。
7. `src/optimizer/planner.cpp`。将 Query 转化为对应的扫描、过滤、连接、排序或 DDL 计划。
8. `src/portal.h`。把新计划节点实例化为对应执行器算子。
9. `src/execution/executor_semi.h`。新增独立执行算子头文件。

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
+"ANTI" { return ANTI; }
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
+%token ANTI ON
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
+    |   tableList ANTI JOIN tbName ON whereClause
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
+            if (query->tables.size() != 2) throw RMDBError("ANTI JOIN supports two inputs");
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
+        jp->semi_ = true; jp->anti_ = true;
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
select id, a from l anti join r on l.id = r.id order by id;
select count(*) from l anti join r on l.id = r.id and r.b < 0;
```

**结果核对（output.txt 增量）**

```text
--- 第 9 条 ---
| id | a |
| 1 | 10 |
| 3 | 30 |
--- 第 10 条 ---
| COUNT(*) |
| 3 |
```

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：57 NATURAL JOIN 自然连接](./57_NATURAL_JOIN_自然连接.md) | [下一篇：59 INTERSECT 集合交集 →](./59_INTERSECT_集合交集.md)
