# 46 取模运算符 % 与 MOD 函数

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：45 COALESCE 与 IFNULL 空值回退](./45_COALESCE_与_IFNULL_空值回退.md) | [下一篇：47 CEIL 与 FLOOR 取整函数 →](./47_CEIL_与_FLOOR_取整函数.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 4 章 · 标量表达式 |
| 补丁编号与难度 | `48a.patch` （中频 · 易） |
| SQL 写法 | `a % b/MOD(a, b)` |
| 同构变体 | 算术表达式 |
| 验收记录 | 7 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：算术运算中常需对整数求余并拦截除零错误。
- **代码变更**：支持中缀 % 和函数 MOD(a,b)，除数为 0 时抛出异常。
- **实现范围**：已独立于基线实现并验收（由原 48 拆分）。

## 代码文件修改顺序

1. `src/parser/lex.l`。在词法分析中识别新增关键字或操作符记号。
2. `src/parser/yacc.y`。在语法规则中接纳新语句或子句并构造 AST 节点。
3. `src/parser/ast.h`。扩充语法树节点、枚举或语义值字段。
4. `src/defs.h`。扩充类型枚举与基础显示/转换工具。
5. `src/common/common.h`。扩充 Value / CompOp / Condition 等内部数据结构。
6. `src/analyze/analyze.h`。扩充 Query 中间表示结构。
7. `src/analyze/analyze.cpp`。完成语义校验、列解析、类型检查与 AST 转换。
8. `src/optimizer/plan.h`。新增计划节点标签与 Plan 子类。
9. `src/optimizer/planner.cpp`。将 Query 转化为对应的扫描、过滤、连接、排序或 DDL 计划。
10. `src/portal.h`。把新计划节点实例化为对应执行器算子。
11. `src/execution/executor_abstract.h`。调整公共谓词求值或空值接口。
12. `src/execution/executor_update.h`。在更新路径执行值写入、空值或约束检查。
13. `src/execution/executor_projection.h`。在投影算子中传递列布局与空值标记。
14. `src/execution/execution_manager.cpp`。分派新增 DDL/工具命令或调整结果输出。
15. `src/execution/executor_calculate.h`。新增独立执行算子头文件。
16. `src/execution/executor_filter.h`。新增独立执行算子头文件。
17. `src/index/ix_index_handle.h`。配合本专题调整对应逻辑。

## 完整代码 Diff

### `src/parser/lex.l`

```diff
diff --git a/src/parser/lex.l b/src/parser/lex.l
--- a/src/parser/lex.l
+++ b/src/parser/lex.l
@@ -58,7 +58,7 @@
     /* 匹配一对单引号及中间内容，按首个结束单引号截断。 */
 value_string '[^']*'
     /* 以字符本身作为记号编号的分隔符、通配符和运算符。 */
-single_op ";"|"("|")"|","|"*"|"="|">"|"<"|"."
+single_op "%"|"+"|"-"|"/"|";"|"("|")"|","|"*"|"="|">"|"<"|"."
 
     /* 块注释的独占状态，进入后只运行标有 STATE_COMMENT 的规则。 */
 %x STATE_COMMENT
@@ -94,7 +94,8 @@
 "WHERE" { return WHERE; /* 引出行筛选条件。 */ }
 "UPDATE" { return UPDATE; /* 更新记录。 */ }
 "SET" { return SET; /* 引出 UPDATE 的赋值项。 */ }
-"SELECT" { return SELECT; /* 查询数据。 */ }
+"SELECT" { return SELECT; }
+"MOD" { return MOD; /* 查询数据。 */ }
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
+%token MOD
 %token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT
 
 // 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。
@@ -52,8 +53,8 @@
 %type <sv_vals> valueList
 %type <sv_str> tbName colName
 %type <sv_strs> tableList colNameList
-%type <sv_col> col
-%type <sv_cols> colList selector
+%type <sv_col> col selectItem calculated
+%type <sv_cols>  selector selectItems
 %type <sv_set_clause> setClause
 %type <sv_set_clauses> setClauses
 %type <sv_cond> condition
@@ -194,6 +195,11 @@
         // 普通 SELECT 保存输出列、来源表、过滤、排序和行数上限。
         $$ = std::make_shared<SelectStmt>($2, $4, $5, $6, $7);
     }
+    |   SELECT selectItems
+    {
+        $$ = std::make_shared<SelectStmt>($2, std::vector<std::string>{},
+            std::vector<std::shared_ptr<BinaryExpr>>{}, std::vector<std::shared_ptr<OrderBy>>{}, std::nullopt);
+    }
     |   SELECT aggregates FROM tableList optWhereClause opt_order_clause opt_limit
     {
         // 聚合 SELECT 将结果项存入 aggregates，普通输出列列表留空。
@@ -331,6 +337,10 @@
     {
         $$ = std::make_shared<BinaryExpr>($1, $2, $3);
     }
+    |   calculated op expr
+    {
+        $$ = std::make_shared<BinaryExpr>($1, $2, $3);
+    }
     ;
 
 /* 允许省略 WHERE，也可返回 WHERE 后的条件列表。 */
@@ -367,18 +377,6 @@
     }
     ;
 
-/* 收集普通 SELECT 中逗号分隔的显式输出列。 */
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
-
 /* 把比较符号映射为 AST 中统一使用的 SvCompOp 枚举。 */
 op:
         '='
@@ -445,7 +443,23 @@
     {
         $$ = {};
     }
-    |   colList
+    |   selectItems
+    ;
+
+selectItems:
+        selectItem { $$ = {$1}; }
+    |   selectItems ',' selectItem { $$ = std::move($1); $$.push_back($3); }
+    ;
+
+calculated:
+        expr '%' expr { $$ = std::make_shared<CalculatedCol>(std::make_shared<Arithmetic>($1, '%', $3)); }
+    |   expr MOD expr { $$ = std::make_shared<CalculatedCol>(std::make_shared<Arithmetic>($1, '%', $3)); }
+    |   MOD '(' expr ',' expr ')' { $$ = std::make_shared<CalculatedCol>(std::make_shared<Arithmetic>($3, '%', $5)); }
+    ;
+
+selectItem:
+        col optAlias { $$ = std::move($1); $$->alias = std::move($2); }
+    |   calculated optAlias { $$ = std::move($1); $$->alias = std::move($2); }
     ;
 
 /* 收集 FROM 的来源表。逗号和 JOIN 两种写法都向同一个列表追加表名。 */
```

### `src/parser/ast.h`

```diff
diff --git a/src/parser/ast.h b/src/parser/ast.h
--- a/src/parser/ast.h
+++ b/src/parser/ast.h
@@ -199,12 +199,24 @@
 
 // 列引用，如 id 或 users.id，由语义分析补全省略的表名。
 struct Col : public Expr {
+    std::string alias;
     std::string tab_name;  // 限定列所属的表名。SQL 省略表名前缀时为空字符串。
     std::string col_name;  // 被引用的列名。
 
     // 保存列引用的列名和可选的表名限定。
     Col(std::string tab_name_, std::string col_name_) :
             tab_name(std::move(tab_name_)), col_name(std::move(col_name_)) {}
+};
+
+// 语法树里的单项赋值保存原始列名和字面量，类型匹配在 Analyze 阶段完成。
+struct Arithmetic : public Expr {
+    std::shared_ptr<Expr> lhs, rhs; char op;
+    Arithmetic(std::shared_ptr<Expr> l, char o, std::shared_ptr<Expr> r) : lhs(std::move(l)), rhs(std::move(r)), op(o) {}
+};
+
+struct CalculatedCol : public Col {
+    std::shared_ptr<Expr> formula;
+    explicit CalculatedCol(std::shared_ptr<Expr> f) : Col("", ""), formula(std::move(f)) {}
 };
 
 // UPDATE 中的一项赋值，列和值的类型匹配在 Analyze 阶段处理。
```

### `src/defs.h`

```diff
diff --git a/src/defs.h b/src/defs.h
--- a/src/defs.h
+++ b/src/defs.h
@@ -46,7 +46,7 @@
 
 enum ColType {
     // 元数据保存枚举整数值，新增类型追加在末尾。
-    TYPE_INT, TYPE_FLOAT, TYPE_STRING, TYPE_BIGINT, TYPE_DATETIME
+    TYPE_INT, TYPE_FLOAT, TYPE_STRING, TYPE_BIGINT, TYPE_DATETIME, TYPE_DOUBLE
 };
 
 inline bool is_integer_type(ColType type) {
@@ -58,6 +58,7 @@
     std::map<ColType, std::string> m = {
             {TYPE_INT,    "INT"},
             {TYPE_FLOAT,  "FLOAT"},
+            {TYPE_DOUBLE, "DOUBLE"},
             {TYPE_STRING, "STRING"},
             {TYPE_BIGINT, "BIGINT"},
             {TYPE_DATETIME, "DATETIME"}
```

### `src/common/common.h`

```diff
diff --git a/src/common/common.h b/src/common/common.h
--- a/src/common/common.h
+++ b/src/common/common.h
@@ -56,9 +56,11 @@
     }
 
     // 将 Value 标记为 FLOAT，并保存浮点值。
-    void set_float(float float_val_) {
+    double precise_real = 0;
+    void set_float(double float_val_) {
         type = TYPE_FLOAT;
-        float_val = float_val_;
+        precise_real = float_val_;
+        float_val = static_cast<float>(float_val_);
     }
 
     // 将 Value 标记为字符串，并接收字符串内容。
@@ -69,7 +71,11 @@
 
     // INSERT 和 UPDATE 共用写入检查。普通整数字面量可无损扩宽到 BIGINT。
     void coerce_for_assignment(ColType column_type) {
-        if (column_type == TYPE_BIGINT && type == TYPE_INT) {
+        if (column_type == TYPE_DOUBLE && (type == TYPE_FLOAT || is_integer_type(type))) {
+            if (type == TYPE_INT) precise_real = int_val;
+            if (type == TYPE_BIGINT) precise_real = static_cast<double>(bigint_val);
+            type = TYPE_DOUBLE;
+        } else if (column_type == TYPE_BIGINT && type == TYPE_INT) {
             set_bigint(int_val);
         } else if (column_type == TYPE_DATETIME && type == TYPE_STRING) {
             datetime_val = parse_datetime(str_val);
@@ -93,6 +99,9 @@
         } else if (type == TYPE_DATETIME) {
             assert(len == sizeof(datetime_val));
             std::memcpy(raw->data, &datetime_val, sizeof(datetime_val));
+        } else if (type == TYPE_DOUBLE) {
+            assert(len == sizeof(precise_real));
+            std::memcpy(raw->data, &precise_real, sizeof(precise_real));
         } else if (type == TYPE_FLOAT) {
             assert(len == sizeof(float));
             *(float *)(raw->data) = float_val;
```

### `src/analyze/analyze.h`

```diff
diff --git a/src/analyze/analyze.h b/src/analyze/analyze.h
--- a/src/analyze/analyze.h
+++ b/src/analyze/analyze.h
@@ -35,6 +35,8 @@
     std::vector<Condition> conds;
     // 投影列
     std::vector<TabCol> cols;
+    std::vector<std::shared_ptr<ast::CalculatedCol>> calculated;
+    std::vector<std::shared_ptr<ast::BinaryExpr>> late_filters;
     std::vector<AggregateSpec> aggregates;
     // 表名
     std::vector<std::string> tables;
@@ -60,6 +62,12 @@
 
     // 将语法树转换成可规划的 Query，并根据当前表结构验证语句。
     std::shared_ptr<Query> do_analyze(std::shared_ptr<ast::TreeNode> root);
+    Value literal(const std::shared_ptr<ast::Value>& e) { return convert_sv_value(e); }
+    std::vector<Condition> bind_conditions(const std::vector<ColMeta>& cols,
+                                           const std::vector<std::shared_ptr<ast::BinaryExpr>>& exprs) {
+        std::vector<Condition> res; get_clause(exprs, res);
+        check_clause_cols(cols, res); return res;
+    }
 
 private:
     // 解析列引用，确认列存在且引用无歧义，并补齐省略的表名。
@@ -70,6 +78,7 @@
     void get_clause(const std::vector<std::shared_ptr<ast::BinaryExpr>> &sv_conds, std::vector<Condition> &conds);
     // 解析条件中的列引用并检查比较两侧的数据类型。
     void check_clause(const std::vector<std::string> &tab_names, std::vector<Condition> &conds);
+    void check_clause_cols(const std::vector<ColMeta> &all_cols, std::vector<Condition> &conds);
     // 将语法树中的 SQL 字面量转换为内部 Value。
     Value convert_sv_value(const std::shared_ptr<ast::Value> &sv_val);
     // 将语法树中的关系运算符转换为内部 CompOp。
```

### `src/analyze/analyze.cpp`

```diff
diff --git a/src/analyze/analyze.cpp b/src/analyze/analyze.cpp
--- a/src/analyze/analyze.cpp
+++ b/src/analyze/analyze.cpp
@@ -26,6 +26,17 @@
         query->tables = std::move(x->tabs);
         /** TODO: 检查表是否存在 */
 
+        const auto reg = [&](const std::shared_ptr<ast::Col>& c) {
+            auto calc = std::dynamic_pointer_cast<ast::CalculatedCol>(c);
+            if (!calc) return false;
+            calc->tab_name = "#calc";
+            calc->col_name = "expr" + std::to_string(query->calculated.size() + 1);
+            query->calculated.push_back(std::move(calc));
+            return true;
+        };
+        for (const auto& c : x->cols) reg(c);
+        /** TODO: 检查表是否存在 */
+
         // 处理target list，再target list中添加上表名，例如 a.id
         for (auto &sv_sel_col : x->cols) {
             TabCol sel_col = {.tab_name = sv_sel_col->tab_name, .col_name = sv_sel_col->col_name};
@@ -64,11 +75,16 @@
         } else {
             // infer table name from column name
             for (auto &sel_col : query->cols) {
-                sel_col = check_column(all_cols, sel_col);  // 列元数据校验
+                if (sel_col.tab_name != "#calc")                 sel_col = check_column(all_cols, sel_col);  // 列元数据校验
             }
         }
         //处理where条件
-        get_clause(x->conds, query->conds);
+        std::vector<std::shared_ptr<ast::BinaryExpr>> eager;
+        for(const auto& c : x->conds) {
+            if (c->lhs && reg(c->lhs)) query->late_filters.push_back(c);
+            else eager.push_back(c);
+        }
+        get_clause(eager, query->conds);
         check_clause(query->tables, query->conds);
     } else if (auto x = std::dynamic_pointer_cast<ast::UpdateStmt>(parse)) {
         /** TODO: */
@@ -184,15 +200,19 @@
     // auto all_cols = get_all_cols(tab_names);
     std::vector<ColMeta> all_cols;
     get_all_cols(tab_names, all_cols);
+    check_clause_cols(all_cols, conds);
+}
+
+void Analyze::check_clause_cols(const std::vector<ColMeta> &all_cols, std::vector<Condition> &conds) {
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
+        auto lhs_col = std::find_if(all_cols.begin(), all_cols.end(), [ &](const ColMeta& c) {
+            return c.tab_name ==cond.lhs_col.tab_name&& c.name ==cond.lhs_col.col_name;
+        });
         ColType lhs_type = lhs_col->type;
         ColType rhs_type;
         if (cond.is_rhs_val) {
@@ -203,12 +223,16 @@
             }
             rhs_type = cond.rhs_val.type;
         } else {
-            TabMeta &rhs_tab = sm_manager_->db_.get_table(cond.rhs_col.tab_name);
-            auto rhs_col = rhs_tab.get_col(cond.rhs_col.col_name);
+            auto rhs_col = std::find_if(all_cols.begin(), all_cols.end(), [ &](const ColMeta& c) {
+                return c.tab_name ==cond.rhs_col.tab_name&& c.name ==cond.rhs_col.col_name;
+            });
             rhs_type = rhs_col->type;
         }
         // 允许 INT 与 BIGINT 比较。右侧常量保留自己的类型和字节宽度。
+        const auto is_dbl_in = [](ColType t) { return t == TYPE_FLOAT || is_integer_type(t); };
         const bool mixed_numeric =
+            (lhs_type == TYPE_DOUBLE && is_dbl_in(rhs_type)) ||
+            (rhs_type == TYPE_DOUBLE && is_dbl_in(lhs_type)) ||
             (is_integer_type(lhs_type) && is_integer_type(rhs_type)) ||
             (lhs_type == TYPE_INT && rhs_type == TYPE_FLOAT) ||
             (lhs_type == TYPE_FLOAT && rhs_type == TYPE_INT);
@@ -221,6 +245,8 @@
                 raw_len = sizeof(int);
             } else if (rhs_type == TYPE_BIGINT) {
                 raw_len = sizeof(std::int64_t);
+            } else if (rhs_type == TYPE_DOUBLE) {
+                raw_len = sizeof(double);
             } else if (rhs_type == TYPE_FLOAT) {
                 raw_len = sizeof(float);
             }
```

### `src/optimizer/plan.h`

```diff
diff --git a/src/optimizer/plan.h b/src/optimizer/plan.h
--- a/src/optimizer/plan.h
+++ b/src/optimizer/plan.h
@@ -125,7 +125,28 @@
         ~ProjectionPlan(){}
         std::shared_ptr<Plan> subplan_;
         std::vector<TabCol> sel_cols_;
+        std::vector<std::string> aliases_;
         
+};
+
+class SingleRowPlan : public Plan {
+public:
+    SingleRowPlan() { tag = T_Invalid; }
+};
+
+class CalculatePlan : public Plan {
+public:
+    std::shared_ptr<Plan> child_;
+    std::vector<std::shared_ptr<ast::CalculatedCol>> expressions_;
+    std::vector<std::shared_ptr<ast::BinaryExpr>> filters_;
+    explicit CalculatePlan(std::shared_ptr<Plan> c) : child_(std::move(c)) { tag = T_Invalid; }
+};
+
+class FilterPlan : public Plan {
+public:
+    std::shared_ptr<Plan> child_;
+    std::vector<Condition> predicates_;
+    FilterPlan(std::shared_ptr<Plan> c, std::vector<Condition> p) : child_(std::move(c)), predicates_(std::move(p)) { tag = T_Invalid; }
 };
 
 class AggregatePlan : public Plan {
```

### `src/optimizer/planner.cpp`

```diff
diff --git a/src/optimizer/planner.cpp b/src/optimizer/planner.cpp
--- a/src/optimizer/planner.cpp
+++ b/src/optimizer/planner.cpp
@@ -156,7 +156,15 @@
 // 先生成扫描和连接计划，再按 ORDER BY 处理排序。
 std::shared_ptr<Plan> Planner::physical_optimization(std::shared_ptr<Query> query, Context *context)
 {
-    std::shared_ptr<Plan> plan = make_one_rel(query);
+    std::shared_ptr<Plan> plan = query->tables.empty()
+        ? std::static_pointer_cast<Plan>(std::make_shared<SingleRowPlan>())
+        : make_one_rel(query);
+    if (!query->calculated.empty() || !query->late_filters.empty()) {
+        auto calc = std::make_shared<CalculatePlan>(std::move(plan));
+        calc->expressions_ = query->calculated;
+        calc->filters_ = query->late_filters;
+        plan = std::move(calc);
+    }
     
     // 其他物理优化
 
@@ -333,10 +341,12 @@
         }
         return aggregate;
     }
-    plannerRoot = std::make_shared<ProjectionPlan>(T_Projection, std::move(plannerRoot), 
+    auto proj = std::make_shared<ProjectionPlan>(T_Projection, std::move(plannerRoot), 
                                                         std::move(sel_cols));
-
-    return plannerRoot;
+    const auto stmt = std::dynamic_pointer_cast<ast::SelectStmt>(query->parse);
+    for (const auto& col : stmt->cols) proj->aliases_.push_back(col->alias);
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
@@ -16,6 +16,8 @@
 #include "optimizer/plan.h"
 #include "execution/executor_abstract.h"
 #include "execution/executor_aggregate.h"
+#include "execution/executor_filter.h"
+#include "execution/executor_calculate.h"
 #include "execution/executor_nestedloop_join.h"
 #include "execution/executor_projection.h"
 #include "execution/executor_seq_scan.h"
@@ -170,7 +172,16 @@
             // 1. 投影计划 -> 投影算子：先递归造出子算子，再套一层投影（只保留 sel_cols_ 指定的列）
             return std::make_unique<ProjectionExecutor>(
                 convert_plan_executor(x->subplan_, context),
-                x->sel_cols_);
+                x->sel_cols_, x->aliases_);
+        } else if (std::dynamic_pointer_cast<SingleRowPlan>(plan)) {
+            return std::make_unique<SingleRowExecutor>();
+        } else if (auto x = std::dynamic_pointer_cast<CalculatePlan>(plan)) {
+            auto root = std::make_unique<CalculateExecutor>(sm_manager_, convert_plan_executor(x->child_, context), x->expressions_);
+            if (!x->filters_.empty()) {
+                auto preds = Analyze(sm_manager_).bind_conditions(root->cols(), x->filters_);
+                return std::make_unique<FilterExecutor>(std::move(root), std::move(preds));
+            }
+            return root;
 
         } else if (auto x = std::dynamic_pointer_cast<AggregatePlan>(plan)) {
             // 2. 聚合计划 -> 聚合算子（COUNT / MIN / MAX / SUM / AVG 最终都落在这里）：
```

### `src/execution/executor_abstract.h`

```diff
diff --git a/src/execution/executor_abstract.h b/src/execution/executor_abstract.h
--- a/src/execution/executor_abstract.h
+++ b/src/execution/executor_abstract.h
@@ -137,9 +137,8 @@
 
     // 保留原有 INT 与 FLOAT 的比较规则。
     static double number_at(const char* data, ColType type) {
-        if (type == TYPE_INT) {
-            return static_cast<double>(integer_at(data, type));
-        }
+        if (is_integer_type(type)) return static_cast<double>(integer_at(data, type));
+        if (type == TYPE_DOUBLE) { double v; std::memcpy(&v, data, sizeof(v)); return v; }
         float value;
         std::memcpy(&value, data, sizeof(value));
         return value;
```

### `src/execution/executor_update.h`

```diff
diff --git a/src/execution/executor_update.h b/src/execution/executor_update.h
--- a/src/execution/executor_update.h
+++ b/src/execution/executor_update.h
@@ -12,6 +12,8 @@
 
 #include <cstring>
 #include <unordered_set>
+#include <cmath>
+#include <limits>
 
 #include "execution_defs.h"
 #include "execution_manager.h"
@@ -30,6 +32,39 @@
     SmManager *sm_manager_;
 
    public:
+    static Value arithmetic(Value left, char op, const Value& right, ColType target) {
+        const auto integer = [](const Value& v) -> std::int64_t {
+            if (v.type == TYPE_BIGINT) return v.bigint_val;
+            if (v.type == TYPE_INT) return v.int_val;
+            throw RMDBError("Integer arithmetic requires integer inputs");
+        };
+        if (is_integer_type(target)) {
+            const __int128 a = integer(left), b = integer(right);
+            if ((op == '/' || op == '%') && b == 0) throw RMDBError("Division by zero");
+            const __int128 r = op == '%' ? a % b : op == '+' ? a + b : op == '-' ? a - b : op == '*' ? a * b : a / b;
+            if (target == TYPE_INT) {
+                if (r < INT32_MIN || r > INT32_MAX) throw BigIntOverflowError();
+                left.set_int(static_cast<int>(r));
+            } else {
+                if (r < INT64_MIN || r > INT64_MAX) throw BigIntOverflowError();
+                left.set_bigint(static_cast<std::int64_t>(r));
+            }
+            return left;
+        }
+        if (target != TYPE_FLOAT && target != TYPE_DOUBLE) throw RMDBError("Arithmetic target must be numeric");
+        const auto real = [&](const Value& v) -> long double {
+            if (v.type == TYPE_FLOAT || v.type == TYPE_DOUBLE) return v.precise_real;
+            return integer(v);
+        };
+        const auto a = real(left), b = real(right);
+        if ((op == '/' || op == '%') && b == 0) throw RMDBError("Division by zero");
+        const auto r = op == '%' ? std::fmod(a, b) : op == '+' ? a + b : op == '-' ? a - b : op == '*' ? a * b : a / b;
+        if (!std::isfinite(r) || std::abs(r) > (target == TYPE_FLOAT ? std::numeric_limits<float>::max() : std::numeric_limits<double>::max()))
+            throw RMDBError("Arithmetic result out of range");
+        left.set_float(static_cast<double>(r));
+        return left;
+    }
+
     // 保存目标表、记录文件句柄、SET 赋值和待更新的 RID 列表。
     UpdateExecutor(SmManager *sm_manager, const std::string &tab_name, std::vector<SetClause> set_clauses,
                    std::vector<Condition> conds, std::vector<Rid> rids, Context *context) {
```

### `src/execution/executor_projection.h`

```diff
diff --git a/src/execution/executor_projection.h b/src/execution/executor_projection.h
--- a/src/execution/executor_projection.h
+++ b/src/execution/executor_projection.h
@@ -27,7 +27,8 @@
 
    public:
     // 接收子算子，解析所选列的输入下标并计算投影结果的偏移及长度。
-    ProjectionExecutor(std::unique_ptr<AbstractExecutor> prev, const std::vector<TabCol> &sel_cols) {
+    ProjectionExecutor(std::unique_ptr<AbstractExecutor> prev, const std::vector<TabCol> &sel_cols,
+                       const std::vector<std::string>& aliases = {}) {
         prev_ = std::move(prev);
 
         // 按 SELECT 列表保存子记录的列下标，并为输出记录重新计算字段偏移。
@@ -39,6 +40,7 @@
             auto col = *pos;
             col.offset = curr_offset;
             curr_offset += col.len;
+            if (!aliases.empty() && !aliases[cols_.size()].empty()) col.name = aliases[cols_.size()];
             cols_.push_back(col);
         }
         len_ = curr_offset;
```

### `src/execution/execution_manager.cpp`

```diff
diff --git a/src/execution/execution_manager.cpp b/src/execution/execution_manager.cpp
--- a/src/execution/execution_manager.cpp
+++ b/src/execution/execution_manager.cpp
@@ -184,6 +184,9 @@
                 std::int64_t value;
                 std::memcpy(&value, rec_buf, sizeof(value));
                 col_str = format_datetime(value);
+            } else if (col.type == TYPE_DOUBLE) {
+                double value; std::memcpy(&value, rec_buf, sizeof(value));
+                col_str = std::to_string(value);
             } else if (col.type == TYPE_FLOAT) {
                 float value;
                 std::memcpy(&value, rec_buf, sizeof(value));
```

### `src/execution/executor_calculate.h` （新增文件）

```diff
diff --git a/src/execution/executor_calculate.h b/src/execution/executor_calculate.h
new file mode 100644
--- /dev/null
+++ b/src/execution/executor_calculate.h
@@ -0,0 +1,120 @@
+#pragma once
+
+#include <cctype>
+#include <cmath>
+#include <ctime>
+#include <functional>
+#include <limits>
+#include "analyze/analyze.h"
+#include "executor_update.h"
+
+class SingleRowExecutor : public AbstractExecutor {
+    std::vector<ColMeta> cols_;
+    bool done_ = false;
+public:
+    void beginTuple() override { done_ = false; }
+    void nextTuple() override { done_ = true; }
+    bool is_end() const override { return done_; }
+    const std::vector<ColMeta>& cols() const override { return cols_; }
+    Rid& rid() override { return _abstract_rid; }
+    std::unique_ptr<RmRecord> Next() override { return std::make_unique<RmRecord>(0); }
+};
+
+class CalculateExecutor : public AbstractExecutor {
+    struct Program {
+        ColType type;
+        int len;
+        std::function<Value(const RmRecord&)> evaluate;
+    };
+    SmManager* sm_;
+    std::unique_ptr<AbstractExecutor> child_;
+    std::vector<ColMeta> cols_;
+    std::vector<Program> programs_;
+    size_t len_;
+
+    static Value extract(const RmRecord& row, const ColMeta& col) {
+        auto* field = row.data + col.offset;
+        Value value{}; value.type = col.type;
+        switch (col.type) {
+            case TYPE_INT: std::memcpy(&value.int_val, field, sizeof(value.int_val)); break;
+            case TYPE_BIGINT: std::memcpy(&value.bigint_val, field, sizeof(value.bigint_val)); break;
+            case TYPE_FLOAT:
+                std::memcpy(&value.float_val, field, sizeof(value.float_val));
+                value.precise_real = value.float_val; break;
+            case TYPE_DOUBLE: std::memcpy(&value.precise_real, field, sizeof(value.precise_real)); break;
+            case TYPE_STRING: {
+                std::string_view text(field, col.len);
+                value.str_val = text.substr(0, text.find('\0')); break;
+            }
+            default: std::memcpy(&value.datetime_val, field, sizeof(value.datetime_val)); break;
+        }
+        return value;
+    }
+
+    static int width(ColType type, size_t text_width = 0) {
+        if (type == TYPE_INT) return sizeof(int);
+        if (type == TYPE_FLOAT) return sizeof(float);
+        if (type == TYPE_DOUBLE) return sizeof(double);
+        if (type == TYPE_STRING) return std::max<size_t>(1, text_width);
+        return sizeof(std::int64_t);
+    }
+
+    Program bind(const std::shared_ptr<ast::Expr>& expression) {
+        if (auto col = std::dynamic_pointer_cast<ast::Col>(expression)) {
+            std::optional<ColMeta> found;
+            for (const auto& meta : child_->cols()) {
+                if (meta.name != col->col_name || (!col->tab_name.empty() && meta.tab_name != col->tab_name)) continue;
+                if (found) throw AmbiguousColumnError(col->col_name);
+                found = meta;
+            }
+            if (!found) throw ColumnNotFoundError(col->col_name);
+            return {found->type, found->len, [meta = *found](const auto& row) { return extract(row, meta); }};
+        }
+        if (auto literal = std::dynamic_pointer_cast<ast::Value>(expression)) {
+            const auto value = Analyze(sm_).literal(literal);
+            return {value.type, width(value.type, value.str_val.size()), [value](const auto&) { return value; }};
+        }
+        if (auto math = std::dynamic_pointer_cast<ast::Arithmetic>(expression)) {
+            auto lhs = bind(math->lhs);
+            auto rhs = bind(math->rhs);
+            const auto type = is_integer_type(lhs.type) && is_integer_type(rhs.type) ? TYPE_BIGINT : TYPE_DOUBLE;
+            return {type, width(type), [lhs, rhs, type](const auto& row) {
+                auto value = UpdateExecutor::arithmetic(lhs.evaluate(row), '%', rhs.evaluate(row), type);
+                value.coerce_for_assignment(type); return value;
+            }};
+        }
+        throw RMDBError("Unsupported calculated expression");
+    }
+
+public:
+    CalculateExecutor(SmManager* sm, std::unique_ptr<AbstractExecutor> child,
+                      const std::vector<std::shared_ptr<ast::CalculatedCol>>& expressions)
+        : sm_(sm), child_(std::move(child)), cols_(child_->cols()), len_(child_->tupleLen()) {
+        for (const auto& expr : expressions) {
+            auto program = bind(expr->formula);
+            cols_.push_back({expr->tab_name, expr->col_name, program.type, program.len, static_cast<int>(len_), false});
+            len_ += program.len;
+            programs_.push_back(std::move(program));
+        }
+    }
+    void beginTuple() override { child_->beginTuple(); }
+    void nextTuple() override { child_->nextTuple(); }
+    bool is_end() const override { return child_->is_end(); }
+    size_t tupleLen() const override { return len_; }
+    const std::vector<ColMeta>& cols() const override { return cols_; }
+    std::unique_ptr<RmRecord> Next() override {
+        auto input = child_->Next();
+        if (!input) return nullptr;
+        auto result = std::make_unique<RmRecord>(len_);
+        if (input->size > 0) std::memcpy(result->data, input->data, input->size);
+        auto offset = input->size;
+        for (const auto& program : programs_) {
+            auto value = program.evaluate(*input);
+            value.init_raw(program.len);
+            std::memcpy(result->data + offset, value.raw->data, program.len);
+            offset += program.len;
+        }
+        return result;
+    }
+    Rid& rid() override { return child_->rid(); }
+};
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

### `src/index/ix_index_handle.h`

```diff
diff --git a/src/index/ix_index_handle.h b/src/index/ix_index_handle.h
--- a/src/index/ix_index_handle.h
+++ b/src/index/ix_index_handle.h
@@ -34,6 +34,10 @@
             std::int64_t rhs;
             std::memcpy(&lhs, a, sizeof(lhs));
             std::memcpy(&rhs, b, sizeof(rhs));
+            return (lhs > rhs) - (lhs < rhs);
+        }
+        case TYPE_DOUBLE: {
+            double lhs, rhs; std::memcpy(&lhs, a, sizeof(lhs)); std::memcpy(&rhs, b, sizeof(rhs));
             return (lhs > rhs) - (lhs < rhs);
         }
         case TYPE_FLOAT: {
```

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table t(id int, b bigint, x float, s char(8));
insert into t values(1, 3000000000, 1.0, 'abc');
insert into t values(3, -3000000001, 3.0, 'a_c');
insert into t values(5, 0, 3.0, 'zz');
select id, id % 2 as r, mod(id, 3) as m from t order by id;
select 17 mod 5 as r;
select mod(3, 0) as r;
```

**结果核对（output.txt 增量）**

```text
--- 第 5 条 ---
| id | r | m |
| 1 | 1 | 1 |
| 3 | 1 | 0 |
| 5 | 1 | 2 |
--- 第 6 条 ---
| r |
| 2 |
--- 第 7 条 ---
| r |
failure
```

> **预期失败**：以上 `select mod(3, 0) as r;` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：45 COALESCE 与 IFNULL 空值回退](./45_COALESCE_与_IFNULL_空值回退.md) | [下一篇：47 CEIL 与 FLOOR 取整函数 →](./47_CEIL_与_FLOOR_取整函数.md)
