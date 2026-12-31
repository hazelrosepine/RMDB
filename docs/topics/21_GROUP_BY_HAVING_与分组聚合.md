# 21 GROUP BY、HAVING 与分组聚合

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：20 COUNT、SUM、AVG 内部去重](./20_COUNT_SUM_AVG_内部去重.md) | [下一篇：22 SELECT TOP 与 FETCH FIRST →](./22_SELECT_TOP_与_FETCH_FIRST.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 2 章 · 聚合、排序和去重 |
| 补丁编号与难度 | `29.patch` （高频 · 难） |
| SQL 写法 | `SELECT ... FROM ... GROUP BY ... HAVING ...` |
| 验收记录 | 7 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：分组列决定哪些记录需要共享聚合状态。
- **代码变更**：以分组字段组成哈希键，为每组创建一份状态。HAVING 可引用输出别名。
- **实现范围**：HAVING 使用已选分组列或聚合别名。分组后的 ORDER BY 使用输出列名。

## 代码文件修改顺序

1. `src/parser/lex.l`。识别 `GROUP` 和 `HAVING`，供分组与分组过滤语法使用。
2. `src/parser/yacc.y`。解析可混排的普通列和聚合目标以及 GROUP BY、HAVING 子句，保留选择项次序。
3. `src/parser/ast.h`。定义统一的选择项，保存分组列与 HAVING 谓词，并用分组键枚举表示分组列输出。
4. `src/analyze/analyze.h`。在分析结果保存已绑定的分组列，并提供按输出列元数据绑定 HAVING 的接口。
5. `src/analyze/analyze.cpp`。解析分组列及其别名，校验非聚合输出属于分组键，并按 SELECT 顺序生成输出规格。
6. `src/optimizer/plan.h`。为聚合计划附带分组键和 HAVING 表达式，以便按聚合输出绑定过滤条件。
7. `src/optimizer/planner.cpp`。把分组和 HAVING 交给聚合计划，并在聚合结果上安排后续排序和分页。
8. `src/portal.h`。先构造分组聚合算子，再按它的输出列绑定 HAVING，并接上过滤算子。
9. `src/execution/executor_aggregate.h`。按分组字段建立哈希键，为每组维护各聚合项状态并逐组返回结果。

## 完整代码 Diff

### `src/parser/lex.l`

```diff
diff --git a/src/parser/lex.l b/src/parser/lex.l
--- a/src/parser/lex.l
+++ b/src/parser/lex.l
@@ -95,6 +95,8 @@
 "UPDATE" { return UPDATE; /* 更新记录。 */ }
 "SET" { return SET; /* 引出 UPDATE 的赋值项。 */ }
 "SELECT" { return SELECT; /* 查询数据。 */ }
+"GROUP" { return GROUP; }
+"HAVING" { return HAVING; }
 "COUNT" { return COUNT; /* 计数聚合函数。 */ }
 "MIN" { return MIN; /* 最小值聚合函数。 */ }
 "MAX" { return MAX; /* 最大值聚合函数。 */ }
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
+%token GROUP HAVING
 %token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT
 
 // 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。
@@ -53,7 +54,7 @@
 %type <sv_str> tbName colName
 %type <sv_strs> tableList colNameList
 %type <sv_col> col
-%type <sv_cols> colList selector
+%type <sv_cols> opt_group groupCols
 %type <sv_set_clause> setClause
 %type <sv_set_clauses> setClauses
 %type <sv_cond> condition
@@ -64,7 +65,9 @@
 %type <sv_orderby_dir> opt_asc_desc
 %type <sv_aggregate_kind> aggregateFunction
 %type <sv_aggregate> aggregateExpr
-%type <sv_aggregates> aggregates
+%type <sv_select_item> target
+%type <sv_select_items> targets
+%type <sv_conds> opt_having
 %type <sv_col> aggregateArg
 %type <sv_str> optAlias
 
@@ -189,24 +192,52 @@
         // 保留目标表、SET 赋值列表及可选的筛选条件。
         $$ = std::make_shared<UpdateStmt>($2, $4, $5);
     }
-    |   SELECT selector FROM tableList optWhereClause opt_order_clause opt_limit
+    |   SELECT '*' FROM tableList optWhereClause opt_order_clause opt_limit
     {
         // 普通 SELECT 保存输出列、来源表、过滤、排序和行数上限。
-        $$ = std::make_shared<SelectStmt>($2, $4, $5, $6, $7);
-    }
-    |   SELECT aggregates FROM tableList optWhereClause opt_order_clause opt_limit
-    {
-        // 聚合 SELECT 将结果项存入 aggregates，普通输出列列表留空。
-        auto stmt = std::make_shared<SelectStmt>(std::vector<std::shared_ptr<Col>>{}, $4, $5, $6, $7);
-        stmt->aggregates = $2;
+        $$  = std::make_shared<SelectStmt>(std::vector<std::shared_ptr<Col>>{}, $4, $5, $6, $7);
+    }
+    |   SELECT targets FROM tableList optWhereClause opt_group opt_having opt_order_clause opt_limit
+    {
+        std::vector<std::shared_ptr<Col>> cols;
+        std::vector<AggregateExpr> aggs;
+        for (const auto& item : $2) {
+            if (item.aggregate) aggs.push_back(*item.aggregate);
+            else cols.push_back(item.column);
+        }
+        auto stmt = std::make_shared<SelectStmt>(std::move(cols), $4, $5, $8, $9);
+        stmt->items = std::move($2);
+        stmt->aggregates = std::move(aggs);
+        stmt->group = std::move( $6);
+        stmt->having = std::move($7);
         $$ = std::move(stmt);
     }
     ;
 
 /* 按 SQL 次序收集一个或多个逗号分隔的聚合表达式。 */
-aggregates:
-        aggregateExpr { $$ = {$1}; }
-    |   aggregates ',' aggregateExpr { $$.push_back($3); }
+targets:
+        target { $$ = {$1}; }
+    |   targets ',' target { $$ = std::move($1); $$.push_back(std::move($3)); }
+    ;
+
+target:
+        col optAlias { $1->alias = std::move($2); $$ = {$1, std::nullopt}; }
+    |   aggregateExpr { $$ = {nullptr, std::move($1)}; }
+    ;
+
+opt_group:
+        %empty { $$ = {}; }
+    |   GROUP BY groupCols { $$ = std::move($3); }
+    ;
+
+groupCols:
+        col { $$ = {$1}; }
+    |   groupCols ',' col { $$ = std::move($1); $$.push_back(std::move($3)); }
+    ;
+
+opt_having:
+        %empty { $$ = {}; }
+    |   HAVING whereClause { $$ = std::move($2); }
     ;
 
 /* 组合聚合函数、括号中的参数及可选别名。 */
@@ -368,16 +399,6 @@
     ;
 
 /* 收集普通 SELECT 中逗号分隔的显式输出列。 */
-colList:
-        col
-    {
-        $$ = std::vector<std::shared_ptr<Col>>{$1};
-    }
-    |   colList ',' col
-    {
-        $$.push_back($3);
-    }
-    ;
 
 /* 把比较符号映射为 AST 中统一使用的 SvCompOp 枚举。 */
 op:
@@ -437,15 +458,6 @@
     {
         $$ = std::make_shared<SetClause>($1, $3);
     }
-    ;
-
-/* 普通 SELECT 可以选择星号或列列表。空列列表代表星号，Analyze 会展开它。 */
-selector:
-        '*'
-    {
-        $$ = {};
-    }
-    |   colList
     ;
 
 /* 收集 FROM 的来源表。逗号和 JOIN 两种写法都向同一个列表追加表名。 */
```

### `src/parser/ast.h`

```diff
diff --git a/src/parser/ast.h b/src/parser/ast.h
--- a/src/parser/ast.h
+++ b/src/parser/ast.h
@@ -199,6 +199,7 @@
 
 // 列引用，如 id 或 users.id，由语义分析补全省略的表名。
 struct Col : public Expr {
+    std::string alias;
     std::string tab_name;  // 限定列所属的表名。SQL 省略表名前缀时为空字符串。
     std::string col_name;  // 被引用的列名。
 
@@ -285,7 +286,7 @@
 };
 
 // 聚合表达式所调用的函数种类。
-enum class AggregateKind {
+enum class AggregateKind { GroupKey, 
     Count,  // COUNT，统计行数或列值的个数。
     Min,  // MIN，取最小值。
     Max,  // MAX，取最大值。
@@ -300,7 +301,15 @@
 };
 
 // SELECT 查询节点，供语义分析和查询计划器使用。
+struct SelectItem {
+    std::shared_ptr<Col> column;
+    std::optional<AggregateExpr> aggregate;
+};
+
 struct SelectStmt : public TreeNode {
+    std::vector<SelectItem> items;
+    std::vector<std::shared_ptr<Col>> group;
+    std::vector<std::shared_ptr<BinaryExpr>> having;
     std::vector<AggregateExpr> aggregates;  // 按输出顺序排列的聚合项。普通查询时为空。
     std::vector<std::shared_ptr<Col>> cols;  // 普通查询的显式输出列。SELECT * 时为空，由语义分析展开，聚合查询也留空。
     std::vector<std::string> tabs;  // FROM 里的表名，包含逗号或 JOIN 引入的表。
@@ -358,6 +367,8 @@
     std::optional<size_t> sv_limit;  // LIMIT 的行数上限，无值表示省略。
     AggregateKind sv_aggregate_kind;  // 聚合函数种类。
     AggregateExpr sv_aggregate;  // 一个完整的聚合表达式，包含函数、参数和别名。
+    SelectItem sv_select_item;
+    std::vector<SelectItem> sv_select_items;
     std::vector<AggregateExpr> sv_aggregates;  // SELECT 的聚合表达式列表。
 };
```

### `src/analyze/analyze.h`

```diff
diff --git a/src/analyze/analyze.h b/src/analyze/analyze.h
--- a/src/analyze/analyze.h
+++ b/src/analyze/analyze.h
@@ -36,6 +36,7 @@
     // 投影列
     std::vector<TabCol> cols;
     std::vector<AggregateSpec> aggregates;
+    std::vector<TabCol> group;
     // 表名
     std::vector<std::string> tables;
     // update 的set 值
@@ -60,6 +61,13 @@
 
     // 将语法树转换成可规划的 Query，并根据当前表结构验证语句。
     std::shared_ptr<Query> do_analyze(std::shared_ptr<ast::TreeNode> root);
+    std::vector<Condition> bind_conditions(const std::vector<ColMeta>& cols,
+                                           const std::vector<std::shared_ptr<ast::BinaryExpr>>& exprs) {
+        std::vector<Condition> result;
+        get_clause(exprs, result);
+        check_clause(cols, result);
+        return result;
+    }
 
 private:
     // 解析列引用，确认列存在且引用无歧义，并补齐省略的表名。
@@ -70,6 +78,7 @@
     void get_clause(const std::vector<std::shared_ptr<ast::BinaryExpr>> &sv_conds, std::vector<Condition> &conds);
     // 解析条件中的列引用并检查比较两侧的数据类型。
     void check_clause(const std::vector<std::string> &tab_names, std::vector<Condition> &conds);
+    void check_clause(const std::vector<ColMeta> &all_cols, std::vector<Condition> &conds);
     // 将语法树中的 SQL 字面量转换为内部 Value。
     Value convert_sv_value(const std::shared_ptr<ast::Value> &sv_val);
     // 将语法树中的关系运算符转换为内部 CompOp。
```

### `src/analyze/analyze.cpp`

```diff
diff --git a/src/analyze/analyze.cpp b/src/analyze/analyze.cpp
--- a/src/analyze/analyze.cpp
+++ b/src/analyze/analyze.cpp
@@ -34,8 +34,23 @@
         
         std::vector<ColMeta> all_cols;
         get_all_cols(query->tables, all_cols);
-        if (!x->aggregates.empty()) {
-            for (const auto& expr : x->aggregates) {
+        for (const auto& col : x->group) {
+            query->group.push_back(check_column(all_cols, {col->tab_name, col->col_name}));
+        }
+        if (!x->having.empty() && query->group.empty()) throw RMDBError("HAVING requires GROUP BY");
+        if (!x->aggregates.empty() || !query->group.empty()) {
+            for (const auto& item : x->items) {
+                if (!item.aggregate) {
+                    const auto& col = item.column;
+                    const auto key = check_column(all_cols, {col->tab_name, col->col_name});
+                    if (std::find_if(query->group.begin(), query->group.end(), [&](const TabCol& g) {
+                        return key.tab_name == g.tab_name && key.col_name == g.col_name;
+                    }) == query->group.end()) throw RMDBError("Selected column is not grouped");
+                    query->aggregates.push_back({ast::AggregateKind::GroupKey, key,
+                                                col->alias.empty() ? col->col_name : col->alias});
+                    continue;
+                }
+                const auto& expr = *item.aggregate;
                 AggregateSpec spec{expr.kind, std::nullopt, expr.alias};
                 if (expr.column != nullptr) {
                     // 括号里是具体列,调用 check_column，检查这个列在不在 all_cols 里、有没有歧义，并把省略的表名补全
@@ -47,7 +62,7 @@
 
                 // 如果用户没写 AS 别名
                 if (spec.name.empty()) {
-                    const char* names[] = {"COUNT", "MIN", "MAX", "SUM"};
+                    const char* names[] = {"", "COUNT", "MIN", "MAX", "SUM"};
                     const std::string argument = expr.column == nullptr ? "*" :
                         (expr.column->tab_name.empty() ? expr.column->col_name :
                          expr.column->tab_name + "." + expr.column->col_name);
@@ -111,19 +126,17 @@
 TabCol Analyze::check_column(const std::vector<ColMeta> &all_cols, TabCol target) {
     if (target.tab_name.empty()) {
         // Table name not specified, infer table name from column name
-        std::string tab_name;
+        std::optional<std::string> tab_name;
         for (auto &col : all_cols) {
             if (col.name == target.col_name) {
-                if (!tab_name.empty()) {
+                if (tab_name.has_value()) 
                     throw AmbiguousColumnError(target.col_name);
-                }
                 tab_name = col.tab_name;
             }
         }
-        if (tab_name.empty()) {
+        if (!tab_name.has_value()) 
             throw ColumnNotFoundError(target.col_name);
-        }
-        target.tab_name = tab_name;
+        target.tab_name = * tab_name;
     } else {
         /** TODO: Make sure target column exists */
         
@@ -184,15 +197,19 @@
     // auto all_cols = get_all_cols(tab_names);
     std::vector<ColMeta> all_cols;
     get_all_cols(tab_names, all_cols);
+    check_clause(all_cols, conds);
+}
+
+void Analyze::check_clause(const std::vector<ColMeta> &all_cols, std::vector<Condition> &conds) {
     // Get raw values in where clause
     for (auto &cond : conds) {
         // Infer table name from column name
         cond.lhs_col = check_column(all_cols, cond.lhs_col);
-        if (!cond.is_rhs_val) {
+        if (!cond.is_rhs_val) 
             cond.rhs_col = check_column(all_cols, cond.rhs_col);
-        }
-        TabMeta &lhs_tab = sm_manager_->db_.get_table(cond.lhs_col.tab_name);
-        auto lhs_col = lhs_tab.get_col(cond.lhs_col.col_name);
+        const auto lhs_col = std::find_if(all_cols.begin(), all_cols.end(), [ &](const ColMeta& c) {
+            return c.tab_name ==cond.lhs_col.tab_name&& c.name ==cond.lhs_col.col_name;
+        });
         ColType lhs_type = lhs_col->type;
         ColType rhs_type;
         if (cond.is_rhs_val) {
@@ -203,8 +220,9 @@
             }
             rhs_type = cond.rhs_val.type;
         } else {
-            TabMeta &rhs_tab = sm_manager_->db_.get_table(cond.rhs_col.tab_name);
-            auto rhs_col = rhs_tab.get_col(cond.rhs_col.col_name);
+            const auto rhs_col = std::find_if(all_cols.begin(), all_cols.end(), [ &](const ColMeta& c) {
+                return c.tab_name ==cond.rhs_col.tab_name&& c.name ==cond.rhs_col.col_name;
+            });
             rhs_type = rhs_col->type;
         }
         // 允许 INT 与 BIGINT 比较。右侧常量保留自己的类型和字节宽度。
```

### `src/optimizer/plan.h`

```diff
diff --git a/src/optimizer/plan.h b/src/optimizer/plan.h
--- a/src/optimizer/plan.h
+++ b/src/optimizer/plan.h
@@ -132,6 +132,8 @@
 public:
     std::shared_ptr<Plan> subplan_;
     std::vector<AggregateSpec> aggregates_;
+    std::vector<TabCol> group_;
+    std::vector<std::shared_ptr<ast::BinaryExpr>> having_;
 
     AggregatePlan(std::shared_ptr<Plan> subplan, std::vector<AggregateSpec> aggregates)
         : subplan_(std::move(subplan)), aggregates_(std::move(aggregates)) {
```

### `src/optimizer/planner.cpp`

```diff
diff --git a/src/optimizer/planner.cpp b/src/optimizer/planner.cpp
--- a/src/optimizer/planner.cpp
+++ b/src/optimizer/planner.cpp
@@ -327,11 +327,23 @@
     std::shared_ptr<Plan> plannerRoot = physical_optimization(query, context);
     if (!query->aggregates.empty()) {
         auto aggregate = std::make_shared<AggregatePlan>(std::move(plannerRoot), std::move(query->aggregates));
+        aggregate->group_ = std::move(query->group);
         const auto stmt = std::dynamic_pointer_cast<ast::SelectStmt>(query->parse);
+        aggregate->having_ = stmt->having;
+        std::shared_ptr<Plan> res = aggregate;
+        std::vector<SortKey> keys;
+        for (const auto& o : stmt->order) {
+            const auto match = std::count_if(aggregate->aggregates_.begin(), aggregate->aggregates_.end(),
+                [&](const auto& s) { return s.name == o->cols->col_name; });
+            if (match > 1) throw AmbiguousColumnError(o->cols->col_name);
+            if (match == 1) keys.emplace_back(TabCol{"", o->cols->col_name}, o->orderby_dir == ast::OrderBy_DESC);
+            else if (!aggregate->group_.empty()) throw ColumnNotFoundError(o->cols->col_name);
+        }
+        if (!keys.empty()) res = std::make_shared<SortPlan>(std::move(res), std::move(keys), std::nullopt);
         if (stmt->limit && *stmt->limit == 0) {
-            return std::make_shared<SortPlan>(std::move(aggregate), std::vector<SortKey>{}, stmt->limit);
-        }
-        return aggregate;
+            res = std::make_shared<SortPlan>(std::move(res), std::vector<SortKey>{}, stmt->limit);
+        }
+        return res;
     }
     plannerRoot = std::make_shared<ProjectionPlan>(T_Projection, std::move(plannerRoot), 
                                                         std::move(sel_cols));
```

### `src/portal.h`

```diff
diff --git a/src/portal.h b/src/portal.h
--- a/src/portal.h
+++ b/src/portal.h
@@ -16,6 +16,7 @@
 #include "optimizer/plan.h"
 #include "execution/executor_abstract.h"
 #include "execution/executor_aggregate.h"
+#include "execution/executor_filter.h"
 #include "execution/executor_nestedloop_join.h"
 #include "execution/executor_projection.h"
 #include "execution/executor_seq_scan.h"
@@ -175,9 +176,14 @@
         } else if (auto x = std::dynamic_pointer_cast<AggregatePlan>(plan)) {
             // 2. 聚合计划 -> 聚合算子（COUNT / MIN / MAX / SUM / AVG 最终都落在这里）：
             //    先递归造出子算子，再把聚合任务列表 aggregates_ 原样交给 AggregateExecutor
-            return std::make_unique<AggregateExecutor>(
+            auto root = std::make_unique<AggregateExecutor>(
                 convert_plan_executor(x->subplan_, context),
-                x->aggregates_);
+                x->aggregates_, x->group_);
+            if (!x->having_.empty()) {
+                auto preds = Analyze(sm_manager_).bind_conditions(root->cols(), x->having_);
+                return std::make_unique<FilterExecutor>(std::move(root), std::move(preds));
+            }
+            return root;
 
         } else if (auto x = std::dynamic_pointer_cast<ScanPlan>(plan)) {
             // 3. 扫描计划 -> 扫描算子（递归终点 / 叶子节点，直接负责从表或索引读数据）
```

### `src/execution/executor_aggregate.h`

```diff
diff --git a/src/execution/executor_aggregate.h b/src/execution/executor_aggregate.h
--- a/src/execution/executor_aggregate.h
+++ b/src/execution/executor_aggregate.h
@@ -11,6 +11,7 @@
 #pragma once
 
 #include <limits>
+#include <unordered_map>
 #include "analyze/analyze.h"
 #include "executor_abstract.h"
 
@@ -25,22 +26,32 @@
     std::vector<AggregateSpec> specs_;
     std::vector<std::optional<ColMeta>> inputs_;
     std::vector<ColMeta> outputs_;
-    std::vector<bool> nulls_;
+    struct Group {
+    std::vector<State> states;
+    std::unique_ptr<RmRecord> row;
+        std::vector<    bool > nulls;
+        Group(size_t n, size_t len) : states(n), row(std::make_unique<RmRecord>(len)), nulls(n, false) {
+            std::memset(row->data, 0, len);
+        }
+    };
+    std::vector<ColMeta> keys_;
+    std::vector<Group> groups_;
     size_t length_ = 0;
-    std::unique_ptr<RmRecord> result_;
-    bool done_ = true;
+    size_t cursor_ = 0;
 
 public:
     // 聚合算子构造函数：
     // 参数 child：底层子算子（如 SeqScanExecutor），负责提供原始数据行
     // 参数 specs：语义分析阶段传下来的聚合任务列表（如 COUNT(*)、SUM(id)）
-    AggregateExecutor(std::unique_ptr<AbstractExecutor> child, std::vector<AggregateSpec> specs)
+    AggregateExecutor(std::unique_ptr<AbstractExecutor> child, std::vector<AggregateSpec> specs,
+                      const std::vector<TabCol>& keys = {})
         // 初始化列表：
         // 1. 接管子算子所有权
         // 2. 接管聚合任务列表
         // 3. 初始化空值标记数组 nulls_，长度等于聚合项个数，初始全为 false（表示非 NULL）
-        : child_(std::move(child)), specs_(std::move(specs)), nulls_(specs_.size(), false) {
+        : child_(std::move(child)), specs_(std::move(specs)) {
         using ast::AggregateKind;
+        for (const auto& k : keys) keys_.push_back(*get_col(child_->cols(), k));
 
         // 逐个遍历每个聚合项，提前做好三件事：找输入列、校验类型、算输出布局
         for (const auto& spec : specs_) {
@@ -86,26 +97,39 @@
 
 void beginTuple() override {
         using ast::AggregateKind;
+        cursor_ = 0;
+        groups_.clear();
 
         // ==================== 阶段 1：初始化状态与输出缓冲区 ====================
         // 1. 为每个聚合表达式分配一个临时累加状态 State（保存整数和、浮点/双精度和、是否见过数据 seen）
-        std::vector<State> states(specs_.size());
-        // 2. 按构造函数算好的总字节长度 length_，开辟最终唯一那一行结果记录的内存空间
-        result_ = std::make_unique<RmRecord>(length_);
-        // 3. 将结果缓冲区全部清零，避免残留垃圾字节
-        std::memset(result_->data, 0, length_);
-        // 4. 重置每个聚合项的 NULL 标记为 false
-        std::fill(nulls_.begin(), nulls_.end(), false);
+        std::unordered_map<std::string, size_t> ids;
+        if (keys_.empty()) groups_.emplace_back(specs_.size(), length_);
 
         // ==================== 阶段 2：流式扫描子算子，逐行累加/比大小 ====================
         // 驱动底层子算子（如 SeqScanExecutor），把满足 WHERE 条件的每一行逐条拉出来
         for (child_->beginTuple(); !child_->is_end(); child_->nextTuple()) {
             auto row = child_->Next();
+            size_t gid = 0;
+            if (!keys_.empty()) {
+                std::string key;
+                for (const auto& col : keys_) {
+                    const char* field = row->data + col.offset;
+                    if (col.type == TYPE_FLOAT) {
+                        float fv; std::memcpy(&fv, field, sizeof(fv));
+                        if (fv == 0.f) { key.append(col.len, '\0'); continue; }
+                    }
+                    key.append(field, col.len);
+                }
+                auto [it, ins] = ids.try_emplace(std::move(key), groups_.size());
+                gid = it->second;
+                if (ins) groups_.emplace_back(specs_.size(), length_);
+            }
+            auto& group = groups_[gid];
 
             // 对当前读出的这一行，同步更新所有聚合表达式的状态
             for (size_t i = 0; i < specs_.size(); ++i) {
                 const auto kind = specs_[i].kind;
-                auto& state = states[i];
+                auto& state = group. states[i];
 
                 // 2a. COUNT：只管行数加 1，不需要读具体列的数据，直接处理下一个聚合项
                 if (kind == AggregateKind::Count) {
@@ -116,9 +140,11 @@
                 // 定位当前聚合项的输入列元数据、在当前输入行中的字节地址 data，以及输出缓冲区里的写入地址 dest
                 const auto& input = inputs_[i].value();
                 const char* data = row->data + input.offset;
-                char* dest = result_->data + outputs_[i].offset;
-
-                if (kind == AggregateKind::Sum && input.type == TYPE_INT) {
+                char* dest = group.row->data + outputs_[i].offset;
+
+                if (kind == AggregateKind::GroupKey) {
+                    if (!state.seen) std::memcpy(dest, data, input.len);
+                } else                 if (kind == AggregateKind::Sum && input.type == TYPE_INT) {
                     // 2b. SUM(INT)：从原始字节安全拷贝出 4 字节 int，累加到 64 位整数 state.integer 中
                     int value;
                     std::memcpy(&value, data, sizeof(value));
@@ -152,10 +178,11 @@
         }
 
         // ==================== 阶段 3：扫表结束，把最终结果写进 result_ ====================
-        for (size_t i = 0; i < specs_.size(); ++i) {
-            char* dest = result_->data + outputs_[i].offset;
+        for (auto& group : groups_) {
+            for (size_t i = 0; i < specs_.size(); ++i) {
+            char* dest = group.row->data + outputs_[i].offset;
             const auto kind = specs_[i].kind;
-            const auto& state = states[i];
+            const auto& state = group. states[i];
 
             // 3a. COUNT 和 SUM(INT)：将 8 字节的 state.integer 拷贝到输出缓冲区对应偏移位置
             if (kind == AggregateKind::Count || (kind == AggregateKind::Sum && outputs_[i].type == TYPE_BIGINT)) {
@@ -168,21 +195,21 @@
             // （注：MIN / MAX 在阶段 2 已经直接原地更新到 dest 里了，这里不需要再拷贝）
 
             // 3c. 空表 NULL 判定：除了 COUNT（空表结果是 0）以外，只要一行都没扫到（!state.seen），结果就标为 NULL
-            nulls_[i] = kind != AggregateKind::Count && !state.seen;
+            group.nulls[i] = kind != AggregateKind::Count && !state.seen;
         }
 
         // ==================== 阶段 4：打开输出开关 ====================
         // 标记为未输出完，让外层循环调用 is_end() 返回 false，从而通过 Next() 取走这唯一的一行 result_
-        done_ = false;
+        }
     }
 
-    void nextTuple() override { done_ = true; }
-    bool is_end() const override { return done_; }
-    bool is_null(size_t column) const override { return nulls_.at(column); }
+    void nextTuple() override { if (!is_end()) ++cursor_; }
+    bool is_end() const override { return cursor_ >= groups_.size(); }
+    bool is_null(size_t column) const override { return groups_.at(cursor_).nulls.at(column); }
     size_t tupleLen() const override { return length_; }
     const std::vector<ColMeta>& cols() const override { return outputs_; }
     std::unique_ptr<RmRecord> Next() override {
-        return done_ ? nullptr : std::make_unique<RmRecord>(*result_);
+        return is_end() ? nullptr : std::make_unique<RmRecord>(*groups_[cursor_].row);
     }
     Rid &rid() override { return _abstract_rid; }
 };
```

### `src/execution/executor_filter.h` （新增文件）

```diff
diff --git a/src/execution/executor_filter.h b/src/execution/executor_filter.h
new file mode 100644
--- /dev/null
+++ b/src/execution/executor_filter.h
@@ -0,0 +1,35 @@
+#pragma once
+
+#include "executor_abstract.h"
+
+class FilterExecutor : public AbstractExecutor {
+    std::unique_ptr<AbstractExecutor> child_;
+    std::vector<Condition> predicates_;
+    std::unique_ptr<RmRecord> current_;
+
+    void seek() {
+        current_.reset();
+        while (!child_->is_end()) {
+            auto row = child_->Next();
+            if (matches_conditions(*row, child_->cols(), predicates_)) {
+                current_ = std::move(row);
+                return;
+            }
+            child_->nextTuple();
+        }
+    }
+
+public:
+    FilterExecutor(std::unique_ptr<AbstractExecutor> child, std::vector<Condition> predicates)
+        : child_(std::move(child)), predicates_(std::move(predicates)) {}
+    void beginTuple() override { child_->beginTuple(); seek(); }
+    void nextTuple() override { if (!is_end()) { child_->nextTuple(); seek(); } }
+    bool is_end() const override { return !current_; }
+    bool is_null(size_t index) const override { return child_->is_null(index); }
+    size_t tupleLen() const override { return child_->tupleLen(); }
+    const std::vector<ColMeta>& cols() const override { return child_->cols(); }
+    std::unique_ptr<RmRecord> Next() override {
+        return current_ ? std::make_unique<RmRecord>(*current_) : nullptr;
+    }
+    Rid& rid() override { return child_->rid(); }
+};
```

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table t(g int, v int);
insert into t values(1, 10);
insert into t values(1, 20);
insert into t values(2, 5);
select g, count(*) as cnt, sum(v) as total from t group by g order by g;
select g, sum(v) as total from t group by g having total > 10 order by g;
select g, v from t group by g;
```

**结果核对（output.txt 增量）**

```text
--- 第 5 条 ---
| g | cnt | total |
| 1 | 2 | 30 |
| 2 | 1 | 5 |
--- 第 6 条 ---
| g | total |
| 1 | 30 |
--- 第 7 条 ---
failure
```

> **预期失败**：以上 `select g, v from t group by g;` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：20 COUNT、SUM、AVG 内部去重](./20_COUNT_SUM_AVG_内部去重.md) | [下一篇：22 SELECT TOP 与 FETCH FIRST →](./22_SELECT_TOP_与_FETCH_FIRST.md)
