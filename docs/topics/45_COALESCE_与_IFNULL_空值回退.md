# 45 COALESCE 与 IFNULL 空值回退

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：44 UPPER、LOWER 与 LENGTH 字符串函数](./44_UPPER_LOWER_与_LENGTH_字符串函数.md) | [下一篇：46 取模运算符 % 与 MOD 函数 →](./46_取模运算符_mod_与_MOD_函数.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 4 章 · 标量表达式 |
| 补丁编号与难度 | `61.patch` （中频 · 中） |
| SQL 写法 | `COALESCE(a, b, ...)/IFNULL(a, b)` |
| 同构变体 | NULL / CASE WHEN |
| 验收记录 | 10 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：报表查询常需将 NULL 替换为默认值或首个非空候选列。
- **代码变更**：结合记录级 NULL 位图新增 CoalesceExecutor，支持无 FROM 常量求值与表查询逐行回退。
- **实现范围**：已独立于基线实现并验收（全 NULL 返回 NULL）。

## 代码文件修改顺序

1. `src/parser/lex.l`。在词法分析中识别新增关键字或操作符记号。
2. `src/parser/yacc.y`。在语法规则中接纳新语句或子句并构造 AST 节点。
3. `src/parser/ast.h`。扩充语法树节点、枚举或语义值字段。
4. `src/common/common.h`。扩充 Value / CompOp / Condition 等内部数据结构。
5. `src/system/sm_meta.h`。扩充元数据字段及其 db.meta 序列化逻辑。
6. `src/system/sm_manager.cpp`。实现建表、删表、索引、元数据或 DDL 管理逻辑。
7. `src/analyze/analyze.h`。扩充 Query 中间表示结构。
8. `src/analyze/analyze.cpp`。完成语义校验、列解析、类型检查与 AST 转换。
9. `src/optimizer/plan.h`。新增计划节点标签与 Plan 子类。
10. `src/optimizer/planner.cpp`。将 Query 转化为对应的扫描、过滤、连接、排序或 DDL 计划。
11. `src/portal.h`。把新计划节点实例化为对应执行器算子。
12. `src/execution/executor_abstract.h`。调整公共谓词求值或空值接口。
13. `src/execution/executor_insert.h`。在插入路径执行值编码、空值或约束检查。
14. `src/execution/executor_update.h`。在更新路径执行值写入、空值或约束检查。
15. `src/execution/executor_seq_scan.h`。在顺序扫描中读取空值位图并求值谓词。
16. `src/execution/executor_index_scan.h`。在索引扫描中保持空值位图与残余谓词一致。
17. `src/execution/executor_projection.h`。在投影算子中传递列布局与空值标记。
18. `src/execution/execution_sort.h`。在排序算子中维护排序键、NULL 顺序与 Rid。
19. `src/execution/executor_coalesce.h`。新增独立执行算子头文件。

## 完整代码 Diff

### `src/parser/lex.l`

```diff
diff --git a/src/parser/lex.l b/src/parser/lex.l
--- a/src/parser/lex.l
+++ b/src/parser/lex.l
@@ -100,6 +100,9 @@
 "MAX" { return MAX; /* 最大值聚合函数。 */ }
 "SUM" { return SUM; /* 求和聚合函数。 */ }
 "AS" { return AS; /* 引出聚合结果的别名。 */ }
+"NULL" { return SQL_NULL; }
+"COALESCE" { return COALESCE; }
+"IFNULL" { return IFNULL; }
 "LIMIT" { return LIMIT; /* 引出查询返回行数的上限。 */ }
 "INT" { return INT; /* 整数列类型。 */ }
 "BIGINT" { return BIGINT; /* 64 位整数列类型。 */ }
```

### `src/parser/yacc.y`

```diff
diff --git a/src/parser/yacc.y b/src/parser/yacc.y
--- a/src/parser/yacc.y
+++ b/src/parser/yacc.y
@@ -33,7 +33,7 @@
 %token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY
 WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY
 // 声明双字符比较符、输入状态以及其余关键字。
-%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT
+%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT SQL_NULL COALESCE IFNULL
 
 // 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。
 %token <sv_str> IDENTIFIER VALUE_STRING
@@ -67,6 +67,10 @@
 %type <sv_aggregates> aggregates
 %type <sv_col> aggregateArg
 %type <sv_str> optAlias
+%type <sv_expr> nullFuncExpr funcArg
+%type <sv_exprs> funcArgList
+%type <sv_sel_item> selectItem
+%type <sv_sel_items> selectItemList
 
 %%
 /* 语法入口。每次 yyparse 处理一条语句，结果放到 ast::parse_tree 中。 */
@@ -189,10 +193,28 @@
         // 保留目标表、SET 赋值列表及可选的筛选条件。
         $$ = std::make_shared<UpdateStmt>($2, $4, $5);
     }
-    |   SELECT selector FROM tableList optWhereClause opt_order_clause opt_limit
+    |   SELECT '*' FROM tableList optWhereClause opt_order_clause opt_limit
     {
         // 普通 SELECT 保存输出列、来源表、过滤、排序和行数上限。
-        $$ = std::make_shared<SelectStmt>($2, $4, $5, $6, $7);
+        $$ = std::make_shared<SelectStmt>(std::vector<std::shared_ptr<Col>>{}, $4, $5, $6, $7);
+    }
+    |   SELECT selectItemList FROM tableList optWhereClause opt_order_clause opt_limit
+    {
+        bool has_func = false;
+        std::vector<std::shared_ptr<Col>> cols;
+        for (const auto& item : $2) {
+            if (item.func) has_func = true;
+            else cols.push_back(item.col);
+        }
+        auto stmt = std::make_shared<SelectStmt>(has_func ? std::vector<std::shared_ptr<Col>>{} : cols, $4, $5, $6, $7);
+        if (has_func) stmt->select_items = std::move($2);
+        $$ = std::move(stmt);
+    }
+    |   SELECT selectItemList
+    {
+        auto stmt = std::make_shared<SelectStmt>(std::vector<std::shared_ptr<Col>>{}, std::vector<std::string>{}, std::vector<std::shared_ptr<BinaryExpr>>{}, std::vector<std::shared_ptr<OrderBy>>{}, std::nullopt);
+        stmt->select_items = std::move($2);
+        $$ = std::move(stmt);
     }
     |   SELECT aggregates FROM tableList optWhereClause opt_order_clause opt_limit
     {
@@ -234,6 +256,45 @@
     |   AS IDENTIFIER { $$ = $2; }
     ;
 
+funcArg:
+        value { $$ = std::static_pointer_cast<Expr>($1); }
+    |   col { $$ = std::static_pointer_cast<Expr>($1); }
+    ;
+
+funcArgList:
+        funcArg { $$ = {$1}; }
+    |   funcArgList ',' funcArg { $$.push_back($3); }
+    ;
+
+nullFuncExpr:
+        COALESCE '(' funcArgList ')' optAlias
+    {
+        auto fn = std::make_shared<NullFuncExpr>();
+        fn->func_name = "COALESCE";
+        fn->args = std::move($3);
+        fn->alias = std::move($5);
+        $$ = fn;
+    }
+    |   IFNULL '(' funcArg ',' funcArg ')' optAlias
+    {
+        auto fn = std::make_shared<NullFuncExpr>();
+        fn->func_name = "IFNULL";
+        fn->args = {$3, $5};
+        fn->alias = std::move($7);
+        $$ = fn;
+    }
+    ;
+
+selectItem:
+        col { $$ = {$1, nullptr}; }
+    |   nullFuncExpr { $$ = {nullptr, std::dynamic_pointer_cast<NullFuncExpr>($1)}; }
+    ;
+
+selectItemList:
+        selectItem { $$ = {$1}; }
+    |   selectItemList ',' selectItem { $$.push_back($3); }
+    ;
+
 /* 按声明顺序收集 CREATE TABLE 的字段定义。 */
 fieldList:
         field
@@ -322,6 +383,10 @@
     |   VALUE_STRING
     {
         $$ = std::make_shared<StringLit>($1);
+    }
+    |   SQL_NULL
+    {
+        $$ = std::make_shared<NullLit>();
     }
     ;
```

### `src/parser/ast.h`

```diff
diff --git a/src/parser/ast.h b/src/parser/ast.h
--- a/src/parser/ast.h
+++ b/src/parser/ast.h
@@ -165,6 +165,9 @@
 struct Value : public Expr {
 };
 
+struct NullLit : public Value {
+};
+
 // 整数字面量节点。
 struct IntLit : public Value {
     int val;  // 转换后的 int 值。
@@ -300,9 +303,21 @@
 };
 
 // SELECT 查询节点，供语义分析和查询计划器使用。
+struct NullFuncExpr : public Expr {
+    std::string func_name;
+    std::vector<std::shared_ptr<Expr>> args;
+    std::string alias;
+};
+
+struct SelectItem {
+    std::shared_ptr<Col> col;
+    std::shared_ptr<NullFuncExpr> func;
+};
+
 struct SelectStmt : public TreeNode {
     std::vector<AggregateExpr> aggregates;  // 按输出顺序排列的聚合项。普通查询时为空。
-    std::vector<std::shared_ptr<Col>> cols;  // 普通查询的显式输出列。SELECT * 时为空，由语义分析展开，聚合查询也留空。
+    std::vector<std::shared_ptr<Col>> cols;
+    std::vector<SelectItem> select_items;  // 普通查询的显式输出列。SELECT * 时为空，由语义分析展开，聚合查询也留空。
     std::vector<std::string> tabs;  // FROM 里的表名，包含逗号或 JOIN 引入的表。
     std::vector<std::shared_ptr<BinaryExpr>> conds;  // WHERE 的 AND 条件，无 WHERE 时为空。
     std::vector<std::shared_ptr<JoinExpr>> jointree;  // 可记录结构化连接节点，当前 yacc.y 只将 JOIN 的表名收集到 tabs。
@@ -359,6 +374,9 @@
     AggregateKind sv_aggregate_kind;  // 聚合函数种类。
     AggregateExpr sv_aggregate;  // 一个完整的聚合表达式，包含函数、参数和别名。
     std::vector<AggregateExpr> sv_aggregates;  // SELECT 的聚合表达式列表。
+    std::vector<std::shared_ptr<Expr>> sv_exprs;
+    SelectItem sv_sel_item;
+    std::vector<SelectItem> sv_sel_items;
 };
 
 // yyparse 成功时写入的语句根节点。EXIT 或输入结束时为空。
```

### `src/common/common.h`

```diff
diff --git a/src/common/common.h b/src/common/common.h
--- a/src/common/common.h
+++ b/src/common/common.h
@@ -34,6 +34,7 @@
 // 在字面量的 C++ 值和记录里的定长字节之间传递数据。
 struct Value {
     ColType type;  // type of value
+    bool is_null = false;
     union {
         int int_val;      // int value
         std::int64_t bigint_val;
@@ -84,6 +85,10 @@
     void init_raw(int len) {
         assert(raw == nullptr);
         raw = std::make_shared<RmRecord>(len);
+        if (is_null) {
+            std::memset(raw->data, 0, len);
+            return;
+        }
         if (type == TYPE_INT) {
             assert(len == sizeof(int));
             *(int *)(raw->data) = int_val;
```

### `src/system/sm_meta.h`

```diff
diff --git a/src/system/sm_meta.h b/src/system/sm_meta.h
--- a/src/system/sm_meta.h
+++ b/src/system/sm_meta.h
@@ -178,6 +178,32 @@
     }
 };
 
+/* NULL 位图辅助函数：位图紧跟定长列数据末尾，每列占 1 bit。 */
+inline int null_bitmap_bytes(size_t col_count) {
+    return static_cast<int>((col_count + 7) / 8);
+}
+
+inline int null_bitmap_offset(const TabMeta &tab) {
+    return tab.cols.empty() ? 0 : tab.cols.back().offset + tab.cols.back().len;
+}
+
+inline int null_bitmap_offset(const std::vector<ColMeta> &cols) {
+    return cols.empty() ? 0 : cols.back().offset + cols.back().len;
+}
+
+inline bool record_is_null(const char *data, int bm_off, size_t idx) {
+    return ((static_cast<unsigned char>(data[bm_off + idx / 8]) >> (idx % 8)) & 1u) != 0;
+}
+
+inline void record_set_null(char *data, int bm_off, size_t idx, bool is_null) {
+    auto &byte = reinterpret_cast<unsigned char &>(data[bm_off + idx / 8]);
+    if (is_null) {
+        byte |= static_cast<unsigned char>(1u << (idx % 8));
+    } else {
+        byte &= static_cast<unsigned char>(~(1u << (idx % 8)));
+    }
+}
+
 // 注意重载了操作符 << 和 >>，这需要更底层同样重载TabMeta、ColMeta的操作符 << 和 >>
 /* 数据库元数据 */
 class DbMeta {
```

### `src/system/sm_manager.cpp`

```diff
diff --git a/src/system/sm_manager.cpp b/src/system/sm_manager.cpp
--- a/src/system/sm_manager.cpp
+++ b/src/system/sm_manager.cpp
@@ -287,7 +287,7 @@
         tab.cols.push_back(col);
     }
     // Create & open record file
-    int record_size = curr_offset;  // record_size就是col meta所占的大小（表的元数据也是以记录的形式进行存储的）
+    int record_size = curr_offset + null_bitmap_bytes(tab.cols.size());
     if (context != nullptr && context->log_mgr_ != nullptr) {
         context->log_mgr_->log_reset_table(tab_name);
     }
```

### `src/analyze/analyze.h`

```diff
diff --git a/src/analyze/analyze.h b/src/analyze/analyze.h
--- a/src/analyze/analyze.h
+++ b/src/analyze/analyze.h
@@ -27,6 +27,19 @@
     std::string name;
 };
 
+struct CoalesceItemSpec {
+    bool is_func = false;
+    std::string label;
+    TabCol col;
+    std::string func_name;
+    struct Arg {
+        bool is_col = false;
+        TabCol col;
+        Value val;
+    };
+    std::vector<Arg> args;
+};
+
 class Query{
     public:
     std::shared_ptr<ast::TreeNode> parse;
@@ -36,6 +49,7 @@
     // 投影列
     std::vector<TabCol> cols;
     std::vector<AggregateSpec> aggregates;
+    std::vector<CoalesceItemSpec> coalesce_items;
     // 表名
     std::vector<std::string> tables;
     // update 的set 值
```

### `src/analyze/analyze.cpp`

```diff
diff --git a/src/analyze/analyze.cpp b/src/analyze/analyze.cpp
--- a/src/analyze/analyze.cpp
+++ b/src/analyze/analyze.cpp
@@ -55,6 +55,31 @@
                 }
                 query->aggregates.push_back(std::move(spec));
             }
+        } else if (!x->select_items.empty()) {
+            for (const auto& item : x->select_items) {
+                CoalesceItemSpec spec;
+                if (item.col) {
+                    spec.is_func = false;
+                    spec.col = check_column(all_cols, {item.col->tab_name, item.col->col_name});
+                    spec.label = spec.col.col_name;
+                } else {
+                    spec.is_func = true;
+                    spec.func_name = item.func->func_name;
+                    spec.label = item.func->alias.empty() ? (spec.func_name + "(...)") : item.func->alias;
+                    for (const auto& a : item.func->args) {
+                        CoalesceItemSpec::Arg arg;
+                        if (auto c = std::dynamic_pointer_cast<ast::Col>(a)) {
+                            arg.is_col = true;
+                            arg.col = check_column(all_cols, {c->tab_name, c->col_name});
+                        } else if (auto v = std::dynamic_pointer_cast<ast::Value>(a)) {
+                            arg.is_col = false;
+                            arg.val = convert_sv_value(v);
+                        }
+                        spec.args.push_back(std::move(arg));
+                    }
+                }
+                query->coalesce_items.push_back(std::move(spec));
+            }
         } else if (query->cols.empty()) {
             // select all columns
             for (auto &col : all_cols) {
@@ -80,10 +105,15 @@
             const auto column = table.get_col(assignment->col_name);
             Value value = convert_sv_value(assignment->val);
             // 浮点列接受整数字面量，例如 SET score = 0。
-            if (column->type == TYPE_FLOAT && value.type == TYPE_INT) {
+            if (value.is_null) {
+                value.type = column->type;
+            } else {
+                // 浮点列接受整数字面量，例如 SET score = 0。
+                if (column->type == TYPE_FLOAT && value.type == TYPE_INT) {
                 value.set_float(static_cast<float>(value.int_val));
             }
             value.coerce_for_assignment(column->type);
+            }
             value.init_raw(column->len);
             query->set_clauses.push_back(SetClause{TabCol{x->tab_name, assignment->col_name}, std::move(value)});
         }
@@ -193,6 +223,11 @@
         }
         TabMeta &lhs_tab = sm_manager_->db_.get_table(cond.lhs_col.tab_name);
         auto lhs_col = lhs_tab.get_col(cond.lhs_col.col_name);
+        if (cond.is_rhs_val && cond.rhs_val.is_null) {
+            cond.rhs_val.type = lhs_col->type;
+            cond.rhs_val.init_raw(lhs_col->len);
+            continue;
+        }
         ColType lhs_type = lhs_col->type;
         ColType rhs_type;
         if (cond.is_rhs_val) {
@@ -244,6 +279,9 @@
         val.set_float(float_lit->val);
     } else if (auto str_lit = std::dynamic_pointer_cast<ast::StringLit>(sv_val)) {
         val.set_str(str_lit->val);
+    } else if (std::dynamic_pointer_cast<ast::NullLit>(sv_val)) {
+        val.type = TYPE_INT;
+        val.is_null = true;
     } else {
         throw InternalError("Unexpected sv value type");
     }
```

### `src/optimizer/plan.h`

```diff
diff --git a/src/optimizer/plan.h b/src/optimizer/plan.h
--- a/src/optimizer/plan.h
+++ b/src/optimizer/plan.h
@@ -43,7 +43,8 @@
     T_IndexScan,
     T_NestLoop,
     T_Sort,
-    T_Projection
+    T_Projection,
+    T_Coalesce
 } PlanTag;
 
 // 查询执行计划
@@ -111,6 +112,16 @@
 };
 
 // 保存子计划和最终列顺序，执行时根据子记录布局取字段。
+class CoalescePlan : public Plan {
+public:
+    std::shared_ptr<Plan> subplan_;
+    std::vector<CoalesceItemSpec> items_;
+    CoalescePlan(std::shared_ptr<Plan> subplan, std::vector<CoalesceItemSpec> items)
+        : subplan_(std::move(subplan)), items_(std::move(items)) {
+        tag = T_Coalesce;
+    }
+};
+
 class ProjectionPlan : public Plan
 {
     public:
```

### `src/optimizer/planner.cpp`

```diff
diff --git a/src/optimizer/planner.cpp b/src/optimizer/planner.cpp
--- a/src/optimizer/planner.cpp
+++ b/src/optimizer/planner.cpp
@@ -34,7 +34,7 @@
             bool equal = false;
             bool range = false;
             for (const auto& cond : curr_conds) {
-                if (!cond.is_rhs_val || cond.lhs_col.tab_name != tab_name ||
+                if (!cond.is_rhs_val || cond.rhs_val.is_null || cond.lhs_col.tab_name != tab_name ||
                     cond.lhs_col.col_name != column.name || cond.rhs_val.type != column.type) {
                     continue;
                 }
@@ -190,6 +190,10 @@
             table_scan_executors[i] =
                 std::make_shared<ScanPlan>(T_IndexScan, sm_manager_, tables[i], curr_conds, index_col_names);
         }
+    }
+    // 只有一个表，不需要join。
+    if (tables.empty()) {
+        return nullptr;
     }
     // 只有一个表，不需要join。
     if(tables.size() == 1)
@@ -325,6 +329,9 @@
     //物理优化
     auto sel_cols = query->cols;
     std::shared_ptr<Plan> plannerRoot = physical_optimization(query, context);
+    if (!query->coalesce_items.empty()) {
+        return std::make_shared<CoalescePlan>(std::move(plannerRoot), std::move(query->coalesce_items));
+    }
     if (!query->aggregates.empty()) {
         auto aggregate = std::make_shared<AggregatePlan>(std::move(plannerRoot), std::move(query->aggregates));
         const auto stmt = std::dynamic_pointer_cast<ast::SelectStmt>(query->parse);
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
+#include "execution/executor_coalesce.h"
 #include "execution/executor_nestedloop_join.h"
 #include "execution/executor_projection.h"
 #include "execution/executor_seq_scan.h"
@@ -172,6 +173,8 @@
                 convert_plan_executor(x->subplan_, context),
                 x->sel_cols_);
 
+        } else if (auto x = std::dynamic_pointer_cast<CoalescePlan>(plan)) {
+            return std::make_unique<CoalesceExecutor>(x->subplan_ ? convert_plan_executor(x->subplan_, context) : nullptr, x->items_);
         } else if (auto x = std::dynamic_pointer_cast<AggregatePlan>(plan)) {
             // 2. 聚合计划 -> 聚合算子（COUNT / MIN / MAX / SUM / AVG 最终都落在这里）：
             //    先递归造出子算子，再把聚合任务列表 aggregates_ 原样交给 AggregateExecutor
```

### `src/execution/executor_abstract.h`

```diff
diff --git a/src/execution/executor_abstract.h b/src/execution/executor_abstract.h
--- a/src/execution/executor_abstract.h
+++ b/src/execution/executor_abstract.h
@@ -72,20 +72,27 @@
    protected:
     // 顺序扫描和连接共用条件判断。记录必须满足所有与 AND 对应的条件。
     bool matches_conditions(const RmRecord& record, const std::vector<ColMeta>& columns,
-                            const std::vector<Condition>& conditions) {
+                            const std::vector<Condition>& conditions, int null_bm_off = -1) {
         for (const auto& condition : conditions) {
-            const auto& lhs = *get_col(columns, condition.lhs_col);
+            const auto lhs_it = get_col(columns, condition.lhs_col);
+            const size_t lhs_idx = static_cast<size_t>(lhs_it - columns.begin());
+            if (null_bm_off >= 0 && record_is_null(record.data, null_bm_off, lhs_idx)) return false;
+            const auto& lhs = *lhs_it;
             const char* lhs_data = record.data + lhs.offset;
             const char* rhs_data;
             ColType rhs_type;
             size_t rhs_len;
             // 比较右侧可以是分析阶段编码好的常量，也可以是当前记录中的另一列。
             if (condition.is_rhs_val) {
+                if (condition.rhs_val.is_null) return false;
                 rhs_data = condition.rhs_val.raw->data;
                 rhs_type = condition.rhs_val.type;
                 rhs_len = condition.rhs_val.raw->size;
             } else {
-                const auto& rhs = *get_col(columns, condition.rhs_col);
+                const auto rhs_it = get_col(columns, condition.rhs_col);
+                const size_t rhs_idx = static_cast<size_t>(rhs_it - columns.begin());
+                if (null_bm_off >= 0 && record_is_null(record.data, null_bm_off, rhs_idx)) return false;
+                const auto& rhs = *rhs_it;
                 rhs_data = record.data + rhs.offset;
                 rhs_type = rhs.type;
                 rhs_len = rhs.len;
```

### `src/execution/executor_insert.h`

```diff
diff --git a/src/execution/executor_insert.h b/src/execution/executor_insert.h
--- a/src/execution/executor_insert.h
+++ b/src/execution/executor_insert.h
@@ -41,12 +41,19 @@
     // 检查并编码各列值，将记录写入数据文件并为已有索引插入键值。
     std::unique_ptr<RmRecord> Next() override {
         RmRecord rec(fh_->get_file_hdr().record_size);
+        std::memset(rec.data, 0, rec.size);
+        const int bm_off = null_bitmap_offset(tab_);
         for (size_t i = 0; i < values_.size(); i++) {
             auto &col = tab_.cols[i];
             auto &val = values_[i];
+            if (val.is_null) {
+                record_set_null(rec.data, bm_off, i, true);
+                continue;
+            }
             val.coerce_for_assignment(col.type);
             val.init_raw(col.len);
             memcpy(rec.data + col.offset, val.raw->data, col.len);
+            record_set_null(rec.data, bm_off, i, false);
         }
         Transaction* txn = context_ == nullptr ? nullptr : context_->txn_;
         LockManager* lock_mgr = context_ == nullptr ? nullptr : context_->lock_mgr_;
```

### `src/execution/executor_update.h`

```diff
diff --git a/src/execution/executor_update.h b/src/execution/executor_update.h
--- a/src/execution/executor_update.h
+++ b/src/execution/executor_update.h
@@ -67,8 +67,11 @@
             }
             auto before = fh_->get_record(rid, context_);
             RmRecord after(*before);
+            const int bm_off = null_bitmap_offset(tab_);
             for (const auto& assignment : set_clauses_) {
                 const auto col = tab_.get_col(assignment.lhs.col_name);
+                const size_t col_idx = static_cast<size_t>(col - tab_.cols.begin());
+                record_set_null(after.data, bm_off, col_idx, assignment.rhs.is_null);
                 std::memcpy(after.data + col->offset, assignment.rhs.raw->data, col->len);
             }
             sm_manager_->check_index_keys(tab_, after.data, &rid, txn, lock_mgr);
```

### `src/execution/executor_seq_scan.h`

```diff
diff --git a/src/execution/executor_seq_scan.h b/src/execution/executor_seq_scan.h
--- a/src/execution/executor_seq_scan.h
+++ b/src/execution/executor_seq_scan.h
@@ -37,7 +37,7 @@
         current_record_.reset();
         while (!scan_->is_end()) {
             auto record = fh_->get_record(scan_->rid(), context_);
-            if (matches_conditions(*record, cols_, fed_conds_)) {
+            if (matches_conditions(*record, cols_, fed_conds_, null_bitmap_offset(cols_))) {
                 rid_ = scan_->rid();
                 current_record_ = std::move(record);
                 return;
@@ -87,6 +87,9 @@
 
     // 判断当前是否还有可输出的记录。
     bool is_end() const override { return current_record_ == nullptr; }
+    bool is_null(size_t column) const override {
+        return current_record_ != nullptr && record_is_null(current_record_->data, null_bitmap_offset(cols_), column);
+    }
 
     // 返回表中一条定长记录占用的字节数。
     size_t tupleLen() const override { return len_; }
```

### `src/execution/executor_index_scan.h`

```diff
diff --git a/src/execution/executor_index_scan.h b/src/execution/executor_index_scan.h
--- a/src/execution/executor_index_scan.h
+++ b/src/execution/executor_index_scan.h
@@ -55,7 +55,7 @@
         while (!scan_->is_end()) {
             const Rid candidate = scan_->rid();
             auto record = file_->get_record(candidate, context_);
-            if (matches_conditions(*record, columns_, conditions_)) {
+            if (matches_conditions(*record, columns_, conditions_, null_bitmap_offset(columns_))) {
                 current_rid_ = candidate;
                 current_ = std::move(record);
                 return;
@@ -147,6 +147,9 @@
     }
 
     bool is_end() const override { return current_ == nullptr; }
+    bool is_null(size_t column) const override {
+        return current_ != nullptr && record_is_null(current_->data, null_bitmap_offset(columns_), column);
+    }
     size_t tupleLen() const override { return file_->get_file_hdr().record_size; }
     const std::vector<ColMeta>& cols() const override { return columns_; }
     std::unique_ptr<RmRecord> Next() override {
```

### `src/execution/executor_projection.h`

```diff
diff --git a/src/execution/executor_projection.h b/src/execution/executor_projection.h
--- a/src/execution/executor_projection.h
+++ b/src/execution/executor_projection.h
@@ -70,6 +70,7 @@
 
     // 根据子算子的游标状态判断投影结果是否结束。
     bool is_end() const override { return prev_->is_end(); }
+    bool is_null(size_t column) const override { return prev_->is_null(sel_idxs_[column]); }
 
     // 返回所选字段组成的输出记录长度。
     size_t tupleLen() const override { return len_; }
```

### `src/execution/execution_sort.h`

```diff
diff --git a/src/execution/execution_sort.h b/src/execution/execution_sort.h
--- a/src/execution/execution_sort.h
+++ b/src/execution/execution_sort.h
@@ -18,30 +18,54 @@
 class SortExecutor : public AbstractExecutor {
     using File = std::unique_ptr<std::FILE, decltype(&std::fclose)>;
 
+    struct SortEntry {
+        std::shared_ptr<RmRecord> row;
+        std::vector<bool> nulls;
+    };
+
     struct RunRow {
         size_t run;
-        std::shared_ptr<RmRecord> row;
+        SortEntry entry;
     };
 
     struct MergeOrder {
         const SortExecutor* owner;
         bool operator()(const RunRow& a, const RunRow& b) const {
-            const int order = owner->compare(*a.row, *b.row);
+            const int order = owner->compare(a.entry, b.entry);
             return order == 0 ? a.run > b.run : order > 0;
         }
     };
 
     std::unique_ptr<AbstractExecutor> child_;
-    std::vector<std::pair<ColMeta, bool>> keys_;
+    std::vector<std::pair<std::pair<ColMeta, size_t>, bool>> keys_;
     std::optional<size_t> limit_;
     size_t emitted_ = 0;
-    std::vector<std::unique_ptr<RmRecord>> memory_;
+    std::vector<SortEntry> memory_;
     std::vector<File> runs_;
     std::priority_queue<RunRow, std::vector<RunRow>, MergeOrder> merge_{MergeOrder{this}};
 
-    int compare(const RmRecord& lhs, const RmRecord& rhs) const {
-        for (const auto& [column, descending] : keys_) {
-            const auto result = ix_compare(lhs.data + column.offset, rhs.data + column.offset, column.type, column.len);
+    size_t null_bytes() const { return (child_->cols().size() + 7) / 8; }
+
+    std::vector<bool> capture_nulls() const {
+        std::vector<bool> flags(child_->cols().size(), false);
+        for (size_t i = 0; i < flags.size(); ++i) {
+            flags[i] = child_->is_null(i);
+        }
+        return flags;
+    }
+
+    int compare(const SortEntry& lhs, const SortEntry& rhs) const {
+        for (const auto& [col_pair, descending] : keys_) {
+            const auto& column = col_pair.first;
+            const size_t idx = col_pair.second;
+            const bool ln = idx < lhs.nulls.size() && lhs.nulls[idx];
+            const bool rn = idx < rhs.nulls.size() && rhs.nulls[idx];
+            if (ln != rn) {
+                const int null_order = ln ? -1 : 1;
+                return descending ? -null_order : null_order;
+            }
+            if (ln && rn) continue;
+            const auto result = ix_compare(lhs.row->data + column.offset, rhs.row->data + column.offset, column.type, column.len);
             if (result != 0) {
                 if (!descending) {
                     return result;
@@ -60,16 +84,37 @@
         return file;
     }
 
-    void write_row(std::FILE* file, const RmRecord& row) {
-        if (std::fwrite(row.data, tupleLen(), 1, file) != 1) {
+    void write_row(std::FILE* file, const SortEntry& entry) {
+        if (std::fwrite(entry.row->data, tupleLen(), 1, file) != 1) {
             throw UnixError();
+        }
+        const size_t nb = null_bytes();
+        if (nb > 0) {
+            std::vector<unsigned char> bm(nb, 0);
+            for (size_t i = 0; i < entry.nulls.size(); ++i) {
+                if (entry.nulls[i]) bm[i / 8] |= static_cast<unsigned char>(1u << (i % 8));
+            }
+            if (std::fwrite(bm.data(), nb, 1, file) != 1) {
+                throw UnixError();
+            }
         }
     }
 
     void read_head(size_t i) {
         auto row = std::make_shared<RmRecord>(tupleLen());
         if (std::fread(row->data, tupleLen(), 1, runs_[i].get()) == 1) {
-            merge_.push({i, std::move(row)});
+            const size_t nb = null_bytes();
+            std::vector<bool> flags(child_->cols().size(), false);
+            if (nb > 0) {
+                std::vector<unsigned char> bm(nb, 0);
+                if (std::fread(bm.data(), nb, 1, runs_[i].get()) != 1) {
+                    throw UnixError();
+                }
+                for (size_t c = 0; c < flags.size(); ++c) {
+                    flags[c] = ((bm[c / 8] >> (c % 8)) & 1u) != 0;
+                }
+            }
+            merge_.push({i, {std::move(row), std::move(flags)}});
         } else if (std::ferror(runs_[i].get())) {
             throw UnixError();
         }
@@ -88,7 +133,7 @@
         while (!merge_.empty()) {
             const auto row = merge_.top();
             merge_.pop();
-            write_row(output.get(), *row.row);
+            write_row(output.get(), row.entry);
             read_head(row.run);
         }
         runs_.clear();
@@ -97,7 +142,7 @@
 
     void sort_memory() {
         std::stable_sort(memory_.begin(), memory_.end(), [this](const auto& a, const auto& b) {
-            return compare(*a, *b) < 0;
+            return compare(a, b) < 0;
         });
     }
 
@@ -105,7 +150,7 @@
         sort_memory();
         auto run = temp_run();
         for (const auto& row : memory_) {
-            write_row(run.get(), *row);
+            write_row(run.get(), row);
         }
         memory_.clear();
         runs_.push_back(std::move(run));
@@ -118,7 +163,8 @@
     SortExecutor(std::unique_ptr<AbstractExecutor> child, const std::vector<SortKey>& keys,
                  std::optional<size_t> limit) : child_(std::move(child)), limit_(limit) {
         for (const auto& [column, descending] : keys) {
-            keys_.emplace_back(*get_col(child_->cols(), column), descending);
+            auto pos = get_col(child_->cols(), column);
+            keys_.emplace_back(std::make_pair(*pos, static_cast<size_t>(pos - child_->cols().begin())), descending);
         }
     }
 
@@ -139,7 +185,7 @@
         // 结果超过内存预算时生成磁盘归并段，输出时每段只保留一行。
         const size_t max_rows = std::max<size_t>(1, 8 * 1024 * 1024 / (tupleLen() + sizeof(RmRecord) + sizeof(void*)));
         for (; !child_->is_end(); child_->nextTuple()) {
-            memory_.push_back(child_->Next());
+            memory_.push_back({std::shared_ptr<RmRecord>(child_->Next().release()), capture_nulls()});
             if (memory_.size() == max_rows) {
                 spill();
             }
@@ -187,10 +233,15 @@
         if (keys_.empty()) {
             return child_->Next();
         }
-        return std::make_unique<RmRecord>(runs_.empty() ? *memory_[emitted_] : *merge_.top().row);
-    }
-
-    bool is_null(size_t column) const override { return keys_.empty() && child_->is_null(column); }
+        return std::make_unique<RmRecord>(runs_.empty() ? *memory_[emitted_].row : *merge_.top().entry.row);
+    }
+
+    bool is_null(size_t column) const override {
+        if (is_end()) return false;
+        if (keys_.empty()) return child_->is_null(column);
+        const auto& flags = runs_.empty() ? memory_[emitted_].nulls : merge_.top().entry.nulls;
+        return column < flags.size() && flags[column];
+    }
     size_t tupleLen() const override { return child_->tupleLen(); }
     const std::vector<ColMeta>& cols() const override { return child_->cols(); }
     Rid &rid() override { return _abstract_rid; }
```

### `src/execution/executor_coalesce.h` （新增文件）

```diff
diff --git a/src/execution/executor_coalesce.h b/src/execution/executor_coalesce.h
new file mode 100644
--- /dev/null
+++ b/src/execution/executor_coalesce.h
@@ -0,0 +1,149 @@
+#pragma once
+
+#include <cstring>
+#include <memory>
+#include <string>
+#include <vector>
+
+#include "analyze/analyze.h"
+#include "executor_abstract.h"
+
+class CoalesceExecutor : public AbstractExecutor {
+    std::unique_ptr<AbstractExecutor> child_;
+    std::vector<CoalesceItemSpec> items_;
+    std::vector<ColMeta> cols_;
+    std::vector<bool> cur_nulls_;
+    size_t len_ = 0;
+    bool fromless_done_ = false;
+    std::unique_ptr<RmRecord> cur_rec_;
+
+    ColType resolve_item_type(const CoalesceItemSpec& spec, int& out_len) const {
+        if (!spec.is_func) {
+            for (const auto& c : child_->cols()) {
+                if (c.tab_name == spec.col.tab_name && c.name == spec.col.col_name) {
+                    out_len = c.len;
+                    return c.type;
+                }
+            }
+            throw ColumnNotFoundError(spec.col.col_name);
+        }
+        for (const auto& a : spec.args) {
+            if (a.is_col && child_ != nullptr) {
+                for (const auto& c : child_->cols()) {
+                    if (c.tab_name == a.col.tab_name && c.name == a.col.col_name) {
+                        out_len = c.len;
+                        return c.type;
+                    }
+                }
+            } else if (!a.is_col && !a.val.is_null) {
+                out_len = (a.val.type == TYPE_STRING) ? std::max<int>(64, static_cast<int>(a.val.str_val.size()))
+                        : (a.val.type == TYPE_BIGINT || a.val.type == TYPE_DATETIME ? 8 : 4);
+                return a.val.type;
+            }
+        }
+        out_len = sizeof(int);
+        return TYPE_INT;
+    }
+
+    void eval_current(const RmRecord* in_row) {
+        cur_rec_ = std::make_unique<RmRecord>(len_);
+        std::memset(cur_rec_->data, 0, len_);
+        std::fill(cur_nulls_.begin(), cur_nulls_.end(), true);
+        for (size_t i = 0; i < items_.size(); ++i) {
+            const auto& spec = items_[i];
+            const auto& out_col = cols_[i];
+            if (!spec.is_func) {
+                const auto& in_cols = child_->cols();
+                auto it = get_col(in_cols, spec.col);
+                const size_t idx = static_cast<size_t>(it - in_cols.begin());
+                if (child_->is_null(idx)) {
+                    cur_nulls_[i] = true;
+                } else {
+                    cur_nulls_[i] = false;
+                    std::memcpy(cur_rec_->data + out_col.offset, in_row->data + it->offset, out_col.len);
+                }
+                continue;
+            }
+            for (const auto& a : spec.args) {
+                if (a.is_col) {
+                    const auto& in_cols = child_->cols();
+                    auto it = get_col(in_cols, a.col);
+                    const size_t idx = static_cast<size_t>(it - in_cols.begin());
+                    if (child_->is_null(idx)) continue;
+                    cur_nulls_[i] = false;
+                    const size_t copy_len = std::min<size_t>(out_col.len, it->len);
+                    std::memcpy(cur_rec_->data + out_col.offset, in_row->data + it->offset, copy_len);
+                    break;
+                } else {
+                    if (a.val.is_null) continue;
+                    cur_nulls_[i] = false;
+                    if (out_col.type == TYPE_INT) {
+                        int v = a.val.type == TYPE_INT ? a.val.int_val : static_cast<int>(a.val.bigint_val);
+                        std::memcpy(cur_rec_->data + out_col.offset, &v, sizeof(v));
+                    } else if (out_col.type == TYPE_BIGINT || out_col.type == TYPE_DATETIME) {
+                        std::int64_t v = a.val.type == TYPE_INT ? a.val.int_val : a.val.bigint_val;
+                        std::memcpy(cur_rec_->data + out_col.offset, &v, sizeof(v));
+                    } else if (out_col.type == TYPE_FLOAT) {
+                        float v = a.val.type == TYPE_FLOAT ? a.val.float_val : static_cast<float>(a.val.int_val);
+                        std::memcpy(cur_rec_->data + out_col.offset, &v, sizeof(v));
+                    } else if (out_col.type == TYPE_STRING) {
+                        const size_t n = std::min<size_t>(out_col.len, a.val.str_val.size());
+                        std::memcpy(cur_rec_->data + out_col.offset, a.val.str_val.data(), n);
+                    }
+                    break;
+                }
+            }
+        }
+    }
+
+public:
+    CoalesceExecutor(std::unique_ptr<AbstractExecutor> child, std::vector<CoalesceItemSpec> items)
+        : child_(std::move(child)), items_(std::move(items)), cur_nulls_(items_.size(), true) {
+        int off = 0;
+        for (const auto& spec : items_) {
+            int w = 4;
+            ColType t = resolve_item_type(spec, w);
+            cols_.push_back({"", spec.label, t, w, off, false});
+            off += w;
+        }
+        len_ = static_cast<size_t>(off);
+    }
+
+    void beginTuple() override {
+        cur_rec_.reset();
+        if (child_ == nullptr) {
+            fromless_done_ = false;
+            eval_current(nullptr);
+            return;
+        }
+        child_->beginTuple();
+        if (!child_->is_end()) {
+            auto row = child_->Next();
+            eval_current(row.get());
+        }
+    }
+
+    void nextTuple() override {
+        cur_rec_.reset();
+        if (child_ == nullptr) {
+            fromless_done_ = true;
+            return;
+        }
+        if (!child_->is_end()) {
+            child_->nextTuple();
+            if (!child_->is_end()) {
+                auto row = child_->Next();
+                eval_current(row.get());
+            }
+        }
+    }
+
+    bool is_end() const override { return child_ == nullptr ? fromless_done_ : child_->is_end(); }
+    bool is_null(size_t col) const override { return col < cur_nulls_.size() && cur_nulls_[col]; }
+    size_t tupleLen() const override { return len_; }
+    const std::vector<ColMeta>& cols() const override { return cols_; }
+    std::unique_ptr<RmRecord> Next() override {
+        return cur_rec_ == nullptr ? nullptr : std::make_unique<RmRecord>(*cur_rec_);
+    }
+    Rid& rid() override { return _abstract_rid; }
+};
```

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
select coalesce(NULL, 7, 9);
select ifnull(NULL, 'ok');
select ifnull(5, 9);
create table t(id int, a int, b int);
insert into t values(1, NULL, 20);
insert into t values(2, 10, 30);
insert into t values(3, NULL, NULL);
select id, coalesce(a, b, 99) from t order by id;
select id, ifnull(a, 0) from t order by id;
select id, coalesce(a, b) from t order by id;
```

**结果核对（output.txt 增量）**

```text
--- 第 1 条 ---
| COALESCE(...) |
| 7 |
--- 第 2 条 ---
| IFNULL(...) |
| ok |
--- 第 3 条 ---
| IFNULL(...) |
| 5 |
--- 第 8 条 ---
| id | COALESCE(...) |
| 1 | 20 |
| 2 | 10 |
| 3 | 99 |
--- 第 9 条 ---
| id | IFNULL(...) |
| 1 | 0 |
| 2 | 10 |
| 3 | 0 |
--- 第 10 条 ---
| id | COALESCE(...) |
| 1 | 20 |
| 2 | 10 |
| 3 | NULL |
```

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：44 UPPER、LOWER 与 LENGTH 字符串函数](./44_UPPER_LOWER_与_LENGTH_字符串函数.md) | [下一篇：46 取模运算符 % 与 MOD 函数 →](./46_取模运算符_mod_与_MOD_函数.md)
