# 11 相关子查询 Correlated Subquery

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：10 非相关 EXISTS 与 NOT EXISTS](./10_非相关_EXISTS_与_NOT_EXISTS.md) | [下一篇：12 非相关 ANY 与 ALL 量化比较 →](./12_非相关_ANY_与_ALL_量化比较.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 1 章 · 比较运算与 WHERE |
| 补丁编号与难度 | `57.patch` （中频 · 难） |
| SQL 写法 | `EXISTS (... outer.k = inner.k)` |
| 同构变体 | 非相关子查询 |
| 验收记录 | 14 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：相关子查询引用外层表列，无法只求值一次，必须逐外层行绑定执行。
- **代码变更**：新增 CorrelatedFilterExecutor，对外层每行将外列引用替换为字面量后重跑内层查询，支持 [NOT] EXISTS 与标量比较。
- **实现范围**：已独立于基线实现并验收（支持内层聚合如 MIN）。

## 代码文件修改顺序

1. `src/parser/lex.l`。在词法分析中识别新增关键字或操作符记号。
2. `src/parser/yacc.y`。在语法规则中接纳新语句或子句并构造 AST 节点。
3. `src/parser/ast.h`。扩充语法树节点、枚举或语义值字段。
4. `src/analyze/analyze.h`。扩充 Query 中间表示结构。
5. `src/analyze/analyze.cpp`。完成语义校验、列解析、类型检查与 AST 转换。
6. `src/optimizer/plan.h`。新增计划节点标签与 Plan 子类。
7. `src/optimizer/planner.cpp`。将 Query 转化为对应的扫描、过滤、连接、排序或 DDL 计划。
8. `src/portal.h`。把新计划节点实例化为对应执行器算子。
9. `src/execution/executor_correlated_filter.h`。新增独立执行算子头文件。

## 完整代码 Diff

### `src/parser/lex.l`

```diff
diff --git a/src/parser/lex.l b/src/parser/lex.l
--- a/src/parser/lex.l
+++ b/src/parser/lex.l
@@ -100,6 +100,8 @@
 "MAX" { return MAX; /* 最大值聚合函数。 */ }
 "SUM" { return SUM; /* 求和聚合函数。 */ }
 "AS" { return AS; /* 引出聚合结果的别名。 */ }
+"EXISTS" { return EXISTS; }
+"NOT" { return NOT; }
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
+%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT EXISTS NOT
 
 // 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。
 %token <sv_str> IDENTIFIER VALUE_STRING
@@ -42,7 +42,7 @@
 %token <sv_float> VALUE_FLOAT
 
 // 给各条语法规则的结果指定 ast::SemValue 字段，例如 value 的 $$ 对应 sv_val。
-%type <sv_node> stmt dbStmt ddl dml txnStmt
+%type <sv_node> stmt dbStmt ddl dml txnStmt selectStmt
 %type <sv_field> field
 %type <sv_fields> fieldList
 %type <sv_type_len> type
@@ -189,7 +189,13 @@
         // 保留目标表、SET 赋值列表及可选的筛选条件。
         $$ = std::make_shared<UpdateStmt>($2, $4, $5);
     }
-    |   SELECT selector FROM tableList optWhereClause opt_order_clause opt_limit
+    |   selectStmt
+    {
+        $$ = $1;
+    }
+    ;
+
+selectStmt:   SELECT selector FROM tableList optWhereClause opt_order_clause opt_limit
     {
         // 普通 SELECT 保存输出列、来源表、过滤、排序和行数上限。
         $$ = std::make_shared<SelectStmt>($2, $4, $5, $6, $7);
@@ -330,6 +336,18 @@
         col op expr
     {
         $$ = std::make_shared<BinaryExpr>($1, $2, $3);
+    }
+    |   col op '(' selectStmt ')'
+    {
+        $$ = std::make_shared<BinaryExpr>($1, $2, std::make_shared<SubqueryExpr>(std::dynamic_pointer_cast<SelectStmt>($4)));
+    }
+    |   EXISTS '(' selectStmt ')'
+    {
+        $$ = std::make_shared<BinaryExpr>(nullptr, SV_OP_EXISTS, std::make_shared<SubqueryExpr>(std::dynamic_pointer_cast<SelectStmt>($3)));
+    }
+    |   NOT EXISTS '(' selectStmt ')'
+    {
+        $$ = std::make_shared<BinaryExpr>(nullptr, SV_OP_NOT_EXISTS, std::make_shared<SubqueryExpr>(std::dynamic_pointer_cast<SelectStmt>($4)));
     }
     ;
```

### `src/parser/ast.h`

```diff
diff --git a/src/parser/ast.h b/src/parser/ast.h
--- a/src/parser/ast.h
+++ b/src/parser/ast.h
@@ -40,7 +40,7 @@
     SV_OP_LT,  // 小于（<）。
     SV_OP_GT,  // 大于（>）。
     SV_OP_LE,  // 小于等于（<=）。
-    SV_OP_GE  // 大于等于（>=）。
+    SV_OP_GE, SV_OP_EXISTS, SV_OP_NOT_EXISTS  // 大于等于（>=）。
 };
 
 // ORDER BY 中一项排序键的方向。
@@ -300,6 +300,13 @@
 };
 
 // SELECT 查询节点，供语义分析和查询计划器使用。
+struct SelectStmt;
+
+struct SubqueryExpr : public Expr {
+    std::shared_ptr<SelectStmt> subq;
+    explicit SubqueryExpr(std::shared_ptr<SelectStmt> s) : subq(std::move(s)) {}
+};
+
 struct SelectStmt : public TreeNode {
     std::vector<AggregateExpr> aggregates;  // 按输出顺序排列的聚合项。普通查询时为空。
     std::vector<std::shared_ptr<Col>> cols;  // 普通查询的显式输出列。SELECT * 时为空，由语义分析展开，聚合查询也留空。
```

### `src/analyze/analyze.h`

```diff
diff --git a/src/analyze/analyze.h b/src/analyze/analyze.h
--- a/src/analyze/analyze.h
+++ b/src/analyze/analyze.h
@@ -27,12 +27,21 @@
     std::string name;
 };
 
+struct CorrelatedCond {
+    CompOp op = OP_EQ;
+    bool is_exists = false;
+    bool negated = false;
+    TabCol lhs_col;
+    std::shared_ptr<ast::SelectStmt> subq;
+};
+
 class Query{
     public:
     std::shared_ptr<ast::TreeNode> parse;
     // TODO jointree
     // where条件
     std::vector<Condition> conds;
+    std::vector<CorrelatedCond> correlated_conds;
     // 投影列
     std::vector<TabCol> cols;
     std::vector<AggregateSpec> aggregates;
```

### `src/analyze/analyze.cpp`

```diff
diff --git a/src/analyze/analyze.cpp b/src/analyze/analyze.cpp
--- a/src/analyze/analyze.cpp
+++ b/src/analyze/analyze.cpp
@@ -68,7 +68,24 @@
             }
         }
         //处理where条件
-        get_clause(x->conds, query->conds);
+        std::vector<std::shared_ptr<ast::BinaryExpr>> plain_conds;
+        for(const auto& expr : x->conds) {
+            if (auto sq = std::dynamic_pointer_cast<ast::SubqueryExpr>(expr->rhs)) {
+                CorrelatedCond cc;
+                if (expr->op == ast::SV_OP_EXISTS || expr->op == ast::SV_OP_NOT_EXISTS) {
+                    cc.is_exists = true;
+                    cc.negated = (expr->op == ast::SV_OP_NOT_EXISTS);
+                } else {
+                    cc.op = convert_sv_comp_op(expr->op);
+                    cc.lhs_col = check_column(all_cols, {expr->lhs->tab_name, expr->lhs->col_name});
+                }
+                cc.subq = sq->subq;
+                query->correlated_conds.push_back(std::move(cc));
+            } else {
+                plain_conds.push_back(expr);
+            }
+        }
+        get_clause(plain_conds, query->conds);
         check_clause(query->tables, query->conds);
     } else if (auto x = std::dynamic_pointer_cast<ast::UpdateStmt>(parse)) {
         /** TODO: */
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
+    T_CorrelatedFilter
 } PlanTag;
 
 // 查询执行计划
@@ -111,6 +112,16 @@
 };
 
 // 保存子计划和最终列顺序，执行时根据子记录布局取字段。
+class CorrelatedFilterPlan : public Plan {
+public:
+    std::shared_ptr<Plan> subplan_;
+    std::vector<CorrelatedCond> conds_;
+    CorrelatedFilterPlan(std::shared_ptr<Plan> subplan, std::vector<CorrelatedCond> conds)
+        : subplan_(std::move(subplan)), conds_(std::move(conds)) {
+        tag = T_CorrelatedFilter;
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
@@ -157,6 +157,9 @@
 std::shared_ptr<Plan> Planner::physical_optimization(std::shared_ptr<Query> query, Context *context)
 {
     std::shared_ptr<Plan> plan = make_one_rel(query);
+    if (!query->correlated_conds.empty()) {
+        plan = std::make_shared<CorrelatedFilterPlan>(std::move(plan), query->correlated_conds);
+    }
     
     // 其他物理优化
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
+#include "execution/executor_correlated_filter.h"
 #include "execution/executor_nestedloop_join.h"
 #include "execution/executor_projection.h"
 #include "execution/executor_seq_scan.h"
@@ -47,6 +48,8 @@
             tag(tag_), sel_cols(std::move(sel_cols_)), root(std::move(root_)), plan(std::move(plan_)) {}
 };
 
+class Portal;
+
 class Portal
 {
    private:
@@ -201,7 +204,9 @@
                 std::move(x->conds_));
             return join;
 
-        } else if (auto x = std::dynamic_pointer_cast<SortPlan>(plan)) {
+        } else if (auto x = std::dynamic_pointer_cast<CorrelatedFilterPlan>(plan)) {
+            return std::make_unique<CorrelatedFilterExecutor>(convert_plan_executor(x->subplan_, context), x->conds_, sm_manager_, context);
+        } else if(auto x = std::dynamic_pointer_cast<SortPlan>(plan)) {
             // 5. 排序计划 -> 排序算子：先递归造出子算子，再按排序键 keys_ 和 limit_ 排序截断
             return std::make_unique<SortExecutor>(
                 convert_plan_executor(x->subplan_, context),
@@ -212,3 +217,37 @@
         return nullptr;
     }
 };
+inline bool CorrelatedFilterExecutor::eval_all(const RmRecord& outer_row) {
+    Analyze inner_analyze(sm_manager_);
+    Planner inner_planner(sm_manager_);
+    Portal inner_portal(sm_manager_);
+    for (const auto& cc : conds_) {
+        auto bound_subq = bind_outer_row(cc.subq, outer_row);
+        auto inner_query = inner_analyze.do_analyze(bound_subq);
+        auto inner_plan = inner_planner.do_planner(inner_query, context_);
+        auto inner_dml = std::dynamic_pointer_cast<DMLPlan>(inner_plan);
+        auto inner_exec = inner_portal.convert_plan_executor(inner_dml->subplan_, context_);
+        if (cc.is_exists) {
+            inner_exec->beginTuple();
+            const bool has_any = !inner_exec->is_end();
+            if (cc.negated ? has_any : !has_any) return false;
+        } else {
+            std::unique_ptr<RmRecord> first;
+            bool first_null = false;
+            size_t count = 0;
+            for (inner_exec->beginTuple(); !inner_exec->is_end(); inner_exec->nextTuple()) {
+                if (count == 0) {
+                    first = inner_exec->Next();
+                    first_null = inner_exec->is_null(0);
+                }
+                ++count;
+                if (count > 1) throw InternalError("Scalar subquery returned more than one row");
+            }
+            if (count == 0 || first_null) return false;
+            const auto& lhs_col = *get_col(child_->cols(), cc.lhs_col);
+            const auto& rhs_col = inner_exec->cols().at(0);
+            if (!cmp_values(outer_row, lhs_col, *first, rhs_col, cc.op)) return false;
+        }
+    }
+    return true;
+}
```

### `src/execution/executor_correlated_filter.h` （新增文件）

```diff
diff --git a/src/execution/executor_correlated_filter.h b/src/execution/executor_correlated_filter.h
new file mode 100644
--- /dev/null
+++ b/src/execution/executor_correlated_filter.h
@@ -0,0 +1,212 @@
+#pragma once
+
+#include <cstring>
+#include <memory>
+#include <string>
+#include <vector>
+
+#include "analyze/analyze.h"
+#include "executor_abstract.h"
+#include "optimizer/planner.h"
+
+class Portal;
+
+class CorrelatedFilterExecutor : public AbstractExecutor {
+    std::unique_ptr<AbstractExecutor> child_;
+    std::vector<CorrelatedCond> conds_;
+    SmManager* sm_manager_;
+    std::unique_ptr<RmRecord> current_;
+
+    static std::shared_ptr<ast::Value> row_val_to_ast(const RmRecord& row, const ColMeta& col) {
+        const char* data = row.data + col.offset;
+        if (col.type == TYPE_INT) {
+            int v;
+            std::memcpy(&v, data, sizeof(v));
+            return std::make_shared<ast::IntLit>(v);
+        }
+        if (col.type == TYPE_BIGINT) {
+            std::int64_t v;
+            std::memcpy(&v, data, sizeof(v));
+            return std::make_shared<ast::BigIntLit>(v);
+        }
+        if (col.type == TYPE_DATETIME) {
+            std::int64_t v;
+            std::memcpy(&v, data, sizeof(v));
+            return std::make_shared<ast::StringLit>(format_datetime(v));
+        }
+        if (col.type == TYPE_FLOAT) {
+            float v;
+            std::memcpy(&v, data, sizeof(v));
+            return std::make_shared<ast::FloatLit>(v);
+        }
+        std::string s(data, strnlen(data, col.len));
+        return std::make_shared<ast::StringLit>(std::move(s));
+    }
+
+    static ast::SvCompOp flip_op(ast::SvCompOp op) {
+        switch (op) {
+            case ast::SV_OP_LT: return ast::SV_OP_GT;
+            case ast::SV_OP_GT: return ast::SV_OP_LT;
+            case ast::SV_OP_LE: return ast::SV_OP_GE;
+            case ast::SV_OP_GE: return ast::SV_OP_LE;
+            default: return op;
+        }
+    }
+
+    bool is_inner_col(const std::shared_ptr<ast::SelectStmt>& subq, const ast::Col& col) const {
+        if (!col.tab_name.empty()) {
+            for (const auto& t : subq->tabs) {
+                if (t == col.tab_name) return true;
+            }
+            return false;
+        }
+        for (const auto& t : subq->tabs) {
+            if (sm_manager_->db_.get_table(t).is_col(col.col_name)) return true;
+        }
+        return false;
+    }
+
+    bool find_outer_col(const ast::Col& col, ColMeta& out) const {
+        for (const auto& c : child_->cols()) {
+            if ((!col.tab_name.empty() && c.tab_name == col.tab_name && c.name == col.col_name) ||
+                (col.tab_name.empty() && c.name == col.col_name)) {
+                out = c;
+                return true;
+            }
+        }
+        return false;
+    }
+
+    std::shared_ptr<ast::SelectStmt> bind_outer_row(const std::shared_ptr<ast::SelectStmt>& tmpl,
+                                                    const RmRecord& outer_row) const {
+        auto cloned = std::make_shared<ast::SelectStmt>(tmpl->cols, tmpl->tabs,
+                                                        std::vector<std::shared_ptr<ast::BinaryExpr>>{},
+                                                        tmpl->order, tmpl->limit);
+        cloned->aggregates = tmpl->aggregates;
+        for (const auto& cond : tmpl->conds) {
+            if (!cond->lhs) {
+                cloned->conds.push_back(cond);
+                continue;
+            }
+            auto lhs = cond->lhs;
+            auto rhs = cond->rhs;
+            auto op = cond->op;
+            ColMeta outer_meta;
+            const bool lhs_outer = !is_inner_col(tmpl, *lhs) && find_outer_col(*lhs, outer_meta);
+            if (lhs_outer) {
+                auto rhs_col = std::dynamic_pointer_cast<ast::Col>(rhs);
+                if (!rhs_col) {
+                    cloned->conds.push_back(cond);
+                    continue;
+                }
+                auto lit = row_val_to_ast(outer_row, outer_meta);
+                cloned->conds.push_back(std::make_shared<ast::BinaryExpr>(rhs_col, flip_op(op), lit));
+                continue;
+            }
+            if (auto rhs_col = std::dynamic_pointer_cast<ast::Col>(rhs)) {
+                if (!is_inner_col(tmpl, *rhs_col) && find_outer_col(*rhs_col, outer_meta)) {
+                    auto lit = row_val_to_ast(outer_row, outer_meta);
+                    cloned->conds.push_back(std::make_shared<ast::BinaryExpr>(lhs, op, lit));
+                    continue;
+                }
+            }
+            cloned->conds.push_back(cond);
+        }
+        return cloned;
+    }
+
+    static bool cmp_values(const RmRecord& lhs_row, const ColMeta& lhs_col,
+                           const RmRecord& rhs_row, const ColMeta& rhs_col, CompOp op) {
+        const char* ld = lhs_row.data + lhs_col.offset;
+        const char* rd = rhs_row.data + rhs_col.offset;
+        if (lhs_col.type == TYPE_STRING && rhs_col.type == TYPE_STRING) {
+            std::string_view lv(ld, strnlen(ld, lhs_col.len));
+            std::string_view rv(rd, strnlen(rd, rhs_col.len));
+            switch (op) {
+                case OP_EQ: return lv == rv;
+                case OP_NE: return lv != rv;
+                case OP_LT: return lv < rv;
+                case OP_GT: return lv > rv;
+                case OP_LE: return lv <= rv;
+                case OP_GE: return lv >= rv;
+            }
+            return false;
+        }
+        auto as_double = [](const char* p, ColType t) -> double {
+            if (t == TYPE_INT) { int v; std::memcpy(&v, p, sizeof(v)); return v; }
+            if (t == TYPE_BIGINT || t == TYPE_DATETIME) { std::int64_t v; std::memcpy(&v, p, sizeof(v)); return static_cast<double>(v); }
+            float v; std::memcpy(&v, p, sizeof(v)); return v;
+        };
+        if (is_integer_type(lhs_col.type) && is_integer_type(rhs_col.type)) {
+            auto as_i64 = [](const char* p, ColType t) -> std::int64_t {
+                if (t == TYPE_INT) { int v; std::memcpy(&v, p, sizeof(v)); return v; }
+                std::int64_t v; std::memcpy(&v, p, sizeof(v)); return v;
+            };
+            const auto lv = as_i64(ld, lhs_col.type);
+            const auto rv = as_i64(rd, rhs_col.type);
+            switch (op) {
+                case OP_EQ: return lv == rv;
+                case OP_NE: return lv != rv;
+                case OP_LT: return lv < rv;
+                case OP_GT: return lv > rv;
+                case OP_LE: return lv <= rv;
+                case OP_GE: return lv >= rv;
+            }
+            return false;
+        }
+        const double lv = as_double(ld, lhs_col.type);
+        const double rv = as_double(rd, rhs_col.type);
+        switch (op) {
+            case OP_EQ: return lv == rv;
+            case OP_NE: return lv != rv;
+            case OP_LT: return lv < rv;
+            case OP_GT: return lv > rv;
+            case OP_LE: return lv <= rv;
+            case OP_GE: return lv >= rv;
+        }
+        return false;
+    }
+
+    bool eval_all(const RmRecord& outer_row);
+
+    void find_next_match() {
+        current_.reset();
+        while (!child_->is_end()) {
+            auto row = child_->Next();
+            if (eval_all(*row)) {
+                current_ = std::move(row);
+                return;
+            }
+            child_->nextTuple();
+        }
+    }
+
+public:
+    CorrelatedFilterExecutor(std::unique_ptr<AbstractExecutor> child,
+                             std::vector<CorrelatedCond> conds,
+                             SmManager* sm_manager, Context* context)
+        : child_(std::move(child)), conds_(std::move(conds)), sm_manager_(sm_manager) {
+        context_ = context;
+    }
+
+    void beginTuple() override {
+        child_->beginTuple();
+        find_next_match();
+    }
+
+    void nextTuple() override {
+        if (!is_end()) {
+            child_->nextTuple();
+            find_next_match();
+        }
+    }
+
+    bool is_end() const override { return current_ == nullptr; }
+    bool is_null(size_t column) const override { return child_->is_null(column); }
+    size_t tupleLen() const override { return child_->tupleLen(); }
+    const std::vector<ColMeta>& cols() const override { return child_->cols(); }
+    std::unique_ptr<RmRecord> Next() override {
+        return is_end() ? nullptr : std::make_unique<RmRecord>(*current_);
+    }
+    Rid& rid() override { return child_->rid(); }
+};
```

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table dept(id int, name char(8));
create table emp(id int, dept_id int, salary int);
create table budget(dept_id int, min_sal int);
insert into dept values(1, 'eng');
insert into dept values(2, 'hr');
insert into dept values(3, 'empty');
insert into emp values(10, 1, 100);
insert into emp values(11, 1, 60);
insert into emp values(12, 2, 80);
insert into budget values(1, 80);
insert into budget values(2, 70);
select id from dept where exists (select id from emp where emp.dept_id = dept.id) order by id;
select id from dept where not exists (select id from emp where emp.dept_id = dept.id) order by id;
select id from emp where salary > (select min(min_sal) from budget where budget.dept_id = emp.dept_id) order by id;
```

**结果核对（output.txt 增量）**

```text
--- 第 12 条 ---
| id |
| 1 |
| 2 |
--- 第 13 条 ---
| id |
| 3 |
--- 第 14 条 ---
| id |
| 10 |
| 12 |
```

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：10 非相关 EXISTS 与 NOT EXISTS](./10_非相关_EXISTS_与_NOT_EXISTS.md) | [下一篇：12 非相关 ANY 与 ALL 量化比较 →](./12_非相关_ANY_与_ALL_量化比较.md)
