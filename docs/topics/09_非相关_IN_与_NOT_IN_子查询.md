# 09 非相关 IN 与 NOT IN 子查询

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：08 非相关标量子查询](./08_非相关标量子查询.md) | [下一篇：10 非相关 EXISTS 与 NOT EXISTS →](./10_非相关_EXISTS_与_NOT_EXISTS.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 1 章 · 比较运算与 WHERE |
| 补丁编号与难度 | `41b.patch` （高频 · 难） |
| SQL 写法 | `... IN (SELECT ...)/... NOT IN (SELECT ...)` |
| 同构变体 | 标量子查询 / EXISTS |
| 验收记录 | 9 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：成员判断需要把外层列与子查询返回的一列集合比较。
- **代码变更**：单独执行非相关子查询并收集值集合，按 IN / NOT IN 过滤外层记录。
- **实现范围**：已独立于基线实现并验收（与 41a 拆分）。

## 代码文件修改顺序

1. `src/parser/lex.l`。在词法分析中识别新增关键字或操作符记号。
2. `src/parser/yacc.y`。在语法规则中接纳新语句或子句并构造 AST 节点。
3. `src/parser/ast.h`。扩充语法树节点、枚举或语义值字段。
4. `src/common/common.h`。扩充 Value / CompOp / Condition 等内部数据结构。
5. `src/analyze/analyze.h`。扩充 Query 中间表示结构。
6. `src/analyze/analyze.cpp`。完成语义校验、列解析、类型检查与 AST 转换。
7. `src/optimizer/plan.h`。新增计划节点标签与 Plan 子类。
8. `src/optimizer/planner.cpp`。将 Query 转化为对应的扫描、过滤、连接、排序或 DDL 计划。
9. `src/portal.h`。把新计划节点实例化为对应执行器算子。
10. `src/execution/executor_abstract.h`。调整公共谓词求值或空值接口。
11. `src/execution/executor_filter.h`。新增独立执行算子头文件。
12. `src/rmdb.cpp`。调整表锁范围或请求级执行流程。
13. `src/parser/ast_printer.h`。配合本专题调整对应逻辑。

## 完整代码 Diff

### `src/parser/lex.l`

```diff
diff --git a/src/parser/lex.l b/src/parser/lex.l
--- a/src/parser/lex.l
+++ b/src/parser/lex.l
@@ -108,6 +108,8 @@
 "FLOAT" { return FLOAT; /* 浮点列类型。 */ }
 "INDEX" { return INDEX; /* 指定操作对象是索引。 */ }
 "AND" { return AND; /* 连接多个比较条件。 */ }
+"IN" { return IN; }
+"NOT" { return NOT; }
 "JOIN" {return JOIN; /* 引入另一张参与查询的表。 */}
 "EXIT" { return EXIT; /* 退出命令。 */ }
 "HELP" { return HELP; /* 帮助命令。 */ }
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
+%token NOT IN
 %token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT
 
 // 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。
@@ -42,7 +43,7 @@
 %token <sv_float> VALUE_FLOAT
 
 // 给各条语法规则的结果指定 ast::SemValue 字段，例如 value 的 $$ 对应 sv_val。
-%type <sv_node> stmt dbStmt ddl dml txnStmt
+%type <sv_node> stmt dbStmt ddl dml txnStmt selectStmt
 %type <sv_field> field
 %type <sv_fields> fieldList
 %type <sv_type_len> type
@@ -189,7 +190,10 @@
         // 保留目标表、SET 赋值列表及可选的筛选条件。
         $$ = std::make_shared<UpdateStmt>($2, $4, $5);
     }
-    |   SELECT selector FROM tableList optWhereClause opt_order_clause opt_limit
+    |   selectStmt
+    ;
+
+selectStmt:   SELECT selector FROM tableList optWhereClause opt_order_clause opt_limit
     {
         // 普通 SELECT 保存输出列、来源表、过滤、排序和行数上限。
         $$ = std::make_shared<SelectStmt>($2, $4, $5, $6, $7);
@@ -330,6 +334,21 @@
         col op expr
     {
         $$ = std::make_shared<BinaryExpr>($1, $2, $3);
+    }
+    |   col IN '(' selectStmt ')'
+    {
+        auto test = std::make_shared<BinaryExpr>($1, SV_OP_EQ, nullptr);
+        test->membership = true;
+        test->subquery = std::move($4);
+        $$ = std::move(test);
+    }
+    |   col NOT IN '(' selectStmt ')'
+    {
+        auto test = std::make_shared<BinaryExpr>($1, SV_OP_EQ, nullptr);
+        test->membership = true;
+        test->negate = true;
+        test->subquery = std::move($5);
+        $$ = std::move(test);
     }
     ;
```

### `src/parser/ast.h`

```diff
diff --git a/src/parser/ast.h b/src/parser/ast.h
--- a/src/parser/ast.h
+++ b/src/parser/ast.h
@@ -222,6 +222,15 @@
     std::shared_ptr<Col> lhs;  // 比较左侧的列引用。
     SvCompOp op;  // 两侧使用的比较运算符。
     std::shared_ptr<Expr> rhs;  // 比较右侧的表达式，可以是列或字面量。
+    std::vector<std::vector<std::shared_ptr<BinaryExpr>>> alternatives;
+    bool negate = false;
+    bool unknown = false;
+    bool membership = false;
+    int quantifier = 0; // 0:scalar 1:exists 2:any 3:all
+    std::shared_ptr<TreeNode> subquery;
+
+    BinaryExpr(std::vector<std::vector<std::shared_ptr<BinaryExpr>>> groups, bool negate_)
+        : op(SV_OP_EQ), alternatives(std::move(groups)), negate(negate_) {}
 
     // 保存比较条件的左列、比较操作符和右侧表达式。
     BinaryExpr(std::shared_ptr<Col> lhs_, SvCompOp op_, std::shared_ptr<Expr> rhs_) :
```

### `src/common/common.h`

```diff
diff --git a/src/common/common.h b/src/common/common.h
--- a/src/common/common.h
+++ b/src/common/common.h
@@ -115,6 +115,9 @@
     bool is_rhs_val;  // true if right-hand side is a value (not a column)
     TabCol rhs_col;   // right-hand side column
     Value rhs_val;    // right-hand side value
+    std::vector<std::vector<Condition>> alternatives;
+    bool negate = false;
+    bool unknown = false;
 };
 
 // 执行层通过绑定后的目标列和编码值来更新记录的指定字段。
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
+    std::vector<std::shared_ptr<ast::BinaryExpr>> late_filters;
     // 投影列
     std::vector<TabCol> cols;
     std::vector<AggregateSpec> aggregates;
@@ -74,5 +75,8 @@
     Value convert_sv_value(const std::shared_ptr<ast::Value> &sv_val);
     // 将语法树中的关系运算符转换为内部 CompOp。
     CompOp convert_sv_comp_op(ast::SvCompOp op);
+public:
+    std::vector<Condition> bind_conditions(const std::vector<ColMeta>& all_cols,
+                                           const std::vector<std::shared_ptr<ast::BinaryExpr>>& sv_conds);
 };
```

### `src/analyze/analyze.cpp`

```diff
diff --git a/src/analyze/analyze.cpp b/src/analyze/analyze.cpp
--- a/src/analyze/analyze.cpp
+++ b/src/analyze/analyze.cpp
@@ -68,7 +68,19 @@
             }
         }
         //处理where条件
-        get_clause(x->conds, query->conds);
+        const auto has_sub = [&](const auto& self, const std::shared_ptr<ast::BinaryExpr>& c) -> bool {
+            if (c->subquery) return true;
+            for (const auto& alt : c->alternatives)
+                for (const auto& t : alt)
+                    if (self(self, t)) return true;
+            return false;
+        };
+        std::vector<std::shared_ptr<ast::BinaryExpr>> eager;
+        for (const auto& c : x->conds) {
+            if (has_sub(has_sub, c)) query->late_filters.push_back(c);
+            else eager.push_back(c);
+        }
+        get_clause(eager, query->conds);
         check_clause(query->tables, query->conds);
     } else if (auto x = std::dynamic_pointer_cast<ast::UpdateStmt>(parse)) {
         /** TODO: */
@@ -155,7 +167,22 @@
 
     // 2. 遍历 WHERE 子句里的每一个二元比较表达式（如 id > 10、a.id = b.id）
     for (auto &expr : sv_conds) {
-        Condition cond;
+        Condition cond{};
+        if (expr->subquery) throw RMDBError("Subqueries require a SELECT filter");
+        if (expr->unknown) {
+            cond.unknown = true;
+            conds.push_back(std::move(cond));
+            continue;
+        }
+        if (!expr->alternatives.empty()) {
+            cond.negate = expr->negate;
+            for (const auto& alt : expr->alternatives) {
+                auto& group = cond.alternatives.emplace_back();
+                get_clause(alt, group);
+            }
+            conds.push_back(std::move(cond));
+            continue;
+        }
 
         // 3. 提取左侧列（表名此时可能为空，留给后面的 check_clause 补全）
         cond.lhs_col = {.tab_name = expr->lhs->tab_name, .col_name = expr->lhs->col_name};
@@ -186,6 +213,11 @@
     get_all_cols(tab_names, all_cols);
     // Get raw values in where clause
     for (auto &cond : conds) {
+        if (cond.unknown) continue;
+        if (!cond.alternatives.empty()) {
+            for (auto& group : cond.alternatives) check_clause(tab_names, group);
+            continue;
+        }
         // Infer table name from column name
         cond.lhs_col = check_column(all_cols, cond.lhs_col);
         if (!cond.is_rhs_val) {
@@ -249,6 +281,18 @@
     }
     return val;
 }
+std::vector<Condition> Analyze::bind_conditions(
+    const std::vector<ColMeta>& all_cols,
+    const std::vector<std::shared_ptr<ast::BinaryExpr>>& sv_conds) {
+    std::vector<Condition> out;
+    get_clause(sv_conds, out);
+    std::vector<std::string> tabs;
+    for (const auto& c : all_cols) {
+        if (std::find(tabs.begin(), tabs.end(), c.tab_name) == tabs.end()) tabs.push_back(c.tab_name);
+    }
+    check_clause(tabs, out);
+    return out;
+}
 
 // 将 AST 的比较操作符枚举映射到内部 CompOp。
 CompOp Analyze::convert_sv_comp_op(ast::SvCompOp op) {
```

### `src/optimizer/plan.h`

```diff
diff --git a/src/optimizer/plan.h b/src/optimizer/plan.h
--- a/src/optimizer/plan.h
+++ b/src/optimizer/plan.h
@@ -128,6 +128,16 @@
         
 };
 
+class FilterPlan : public Plan {
+public:
+    std::shared_ptr<Plan> child_;
+    std::vector<Condition> predicates_;
+    std::vector<std::shared_ptr<ast::BinaryExpr>> late_filters_;
+
+    FilterPlan(std::shared_ptr<Plan> child, std::vector<Condition> predicates)
+        : child_(std::move(child)), predicates_(std::move(predicates)) { tag = T_Invalid; }
+};
+
 class AggregatePlan : public Plan {
 public:
     std::shared_ptr<Plan> subplan_;
```

### `src/optimizer/planner.cpp`

```diff
diff --git a/src/optimizer/planner.cpp b/src/optimizer/planner.cpp
--- a/src/optimizer/planner.cpp
+++ b/src/optimizer/planner.cpp
@@ -156,7 +156,21 @@
 // 先生成扫描和连接计划，再按 ORDER BY 处理排序。
 std::shared_ptr<Plan> Planner::physical_optimization(std::shared_ptr<Query> query, Context *context)
 {
+    std::vector<Condition> filters;
+    for (auto it = query->conds.begin(); it != query->conds.end();) {
+        if (it->alternatives.empty() && !it->unknown) {
+            ++it;
+        } else {
+            filters.push_back(std::move(*it));
+            it = query->conds.erase(it);
+        }
+    }
     std::shared_ptr<Plan> plan = make_one_rel(query);
+    if (!filters.empty() || !query->late_filters.empty()) {
+        auto fp = std::make_shared<FilterPlan>(std::move(plan), std::move(filters));
+        fp->late_filters_ = std::move(query->late_filters);
+        plan = std::move(fp);
+    }
     
     // 其他物理优化
```

### `src/portal.h`

```diff
diff --git a/src/portal.h b/src/portal.h
--- a/src/portal.h
+++ b/src/portal.h
@@ -14,8 +14,10 @@
 #include <cstring>
 #include <string>
 #include "optimizer/plan.h"
+#include "optimizer/planner.h"
 #include "execution/executor_abstract.h"
 #include "execution/executor_aggregate.h"
+#include "execution/executor_filter.h"
 #include "execution/executor_nestedloop_join.h"
 #include "execution/executor_projection.h"
 #include "execution/executor_seq_scan.h"
@@ -160,6 +162,67 @@
 
     // 清空资源
     void drop(){}
+    static std::shared_ptr<ast::Value> literal_from_record(const RmRecord& row, const ColMeta& col) {
+        const char* data = row.data + col.offset;
+        if (col.type == TYPE_INT) {
+            int value; std::memcpy(&value, data, sizeof(value));
+            return std::make_shared<ast::IntLit>(value);
+        }
+        if (col.type == TYPE_BIGINT || col.type == TYPE_DATETIME) {
+            std::int64_t value; std::memcpy(&value, data, sizeof(value));
+            if (col.type == TYPE_BIGINT) return std::make_shared<ast::BigIntLit>(value);
+            return std::make_shared<ast::StringLit>(format_datetime(value));
+        }
+        if (col.type == TYPE_STRING) {
+            const std::string_view text(data, col.len);
+            return std::make_shared<ast::StringLit>(std::string(text.substr(0, text.find('\0'))));
+        }
+        float value; std::memcpy(&value, data, sizeof(value));
+        return std::make_shared<ast::FloatLit>(value);
+    }
+
+    std::shared_ptr<ast::BinaryExpr> bind_subquery(const std::shared_ptr<ast::BinaryExpr>& expr, Context* context) {
+        using Groups = std::vector<std::vector<std::shared_ptr<ast::BinaryExpr>>>;
+        if (!expr->alternatives.empty()) {
+            auto copied = expr->alternatives;
+            for (auto& g : copied) for (auto& t : g) t = bind_subquery(t, context);
+            return std::make_shared<ast::BinaryExpr>(std::move(copied), expr->negate);
+        }
+        if (!expr->subquery) return expr;
+        auto query = Analyze(sm_manager_).do_analyze(expr->subquery);
+        auto plan = std::dynamic_pointer_cast<DMLPlan>(Planner(sm_manager_).do_planner(std::move(query), context));
+        auto inner = convert_plan_executor(plan->subplan_, context);
+        if (expr->quantifier == 1) {
+            inner->beginTuple();
+            return std::make_shared<ast::BinaryExpr>(Groups{{}}, inner->is_end());
+        }
+        if (inner->cols().size() != 1) throw RMDBError("Subquery must return one column");
+        const bool scalar = (expr->quantifier == 0 && !expr->membership);
+        const auto make_unknown = [] {
+            auto n = std::make_shared<ast::BinaryExpr>(nullptr, ast::SV_OP_EQ, nullptr);
+            n->unknown = true;
+            return n;
+        };
+        std::vector<std::shared_ptr<ast::BinaryExpr>> comps;
+        for (inner->beginTuple(); !inner->is_end(); inner->nextTuple()) {
+            if (scalar && !comps.empty()) throw RMDBError("Scalar subquery returned multiple rows");
+            if (inner->is_null(0)) {
+                comps.push_back(make_unknown());
+            } else {
+                auto row = inner->Next();
+                auto lit = literal_from_record(*row, inner->cols()[0]);
+                comps.push_back(std::make_shared<ast::BinaryExpr>(expr->lhs, expr->op, std::move(lit)));
+            }
+        }
+        if (scalar) return comps.empty() ? make_unknown() : comps.front();
+        if (expr->quantifier == 3) {
+            return std::make_shared<ast::BinaryExpr>(Groups{std::move(comps)}, false);
+        }
+        Groups alts;
+        for (auto& c : comps) alts.push_back({std::move(c)});
+        if (alts.empty()) return std::make_shared<ast::BinaryExpr>(Groups{{}}, !expr->negate);
+        return std::make_shared<ast::BinaryExpr>(std::move(alts), expr->negate);
+    }
 
 
     // 从计划树（Plan）递归构造算子树（Executor）。
@@ -171,6 +234,16 @@
             return std::make_unique<ProjectionExecutor>(
                 convert_plan_executor(x->subplan_, context),
                 x->sel_cols_);
+        } else if (auto x = std::dynamic_pointer_cast<FilterPlan>(plan)) {
+            auto child = convert_plan_executor(x->child_, context);
+            auto preds = x->predicates_;
+            if (!x->late_filters_.empty()) {
+                std::vector<std::shared_ptr<ast::BinaryExpr>> bound;
+                for (const auto& f : x->late_filters_) bound.push_back(bind_subquery(f, context));
+                auto extra = Analyze(sm_manager_).bind_conditions(child->cols(), bound);
+                preds.insert(preds.end(), extra.begin(), extra.end());
+            }
+            return std::make_unique<FilterExecutor>(std::move(child), std::move(preds));
 
         } else if (auto x = std::dynamic_pointer_cast<AggregatePlan>(plan)) {
             // 2. 聚合计划 -> 聚合算子（COUNT / MIN / MAX / SUM / AVG 最终都落在这里）：
```

### `src/execution/executor_abstract.h`

```diff
diff --git a/src/execution/executor_abstract.h b/src/execution/executor_abstract.h
--- a/src/execution/executor_abstract.h
+++ b/src/execution/executor_abstract.h
@@ -73,7 +73,29 @@
     // 顺序扫描和连接共用条件判断。记录必须满足所有与 AND 对应的条件。
     bool matches_conditions(const RmRecord& record, const std::vector<ColMeta>& columns,
                             const std::vector<Condition>& conditions) {
+        return predicate_result(record, columns, conditions).value_or(false);
+    }
+
+   private:
+    std::optional<bool> predicate_result(const RmRecord& record, const std::vector<ColMeta>& columns,
+                                         const std::vector<Condition>& conditions) {
+        bool unknown = false;
         for (const auto& condition : conditions) {
+            if (condition.unknown) {
+                unknown = true;
+                continue;
+            }
+            if (!condition.alternatives.empty()) {
+                std::optional<bool> match = false;
+                for (const auto& group : condition.alternatives) {
+                    const auto res = predicate_result(record, columns, group);
+                    if (res.value_or(false)) { match = true; break; }
+                    if (!res) match.reset();
+                }
+                if (!match) unknown = true;
+                else if (*match == condition.negate) return false;
+                continue;
+            }
             const auto& lhs = *get_col(columns, condition.lhs_col);
             const char* lhs_data = record.data + lhs.offset;
             const char* rhs_data;
@@ -105,10 +127,10 @@
                 return false;
             }
         }
+        if (unknown) return std::nullopt;
         return true;
     }
 
-   private:
     // 按 CompOp 对两个值执行相等、大小等比较，未知操作符会抛出异常。
     template <typename T>
     static bool compare(const T& lhs, const T& rhs, CompOp op) {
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

### `src/rmdb.cpp`

```diff
diff --git a/src/rmdb.cpp b/src/rmdb.cpp
--- a/src/rmdb.cpp
+++ b/src/rmdb.cpp
@@ -105,6 +105,12 @@
         return sm_manager->fhs_.at(name)->fd();
     };
     if (const auto* query = dynamic_cast<const ast::SelectStmt*>(&statement)) {
+        const auto lock_sub = [&](const auto& self, const std::shared_ptr<ast::BinaryExpr>& p) -> void {
+            if (p->subquery) lock_statement(*p->subquery, context);
+            for (const auto& g : p->alternatives)
+                for (const auto& t : g) self(self, t);
+        };
+        for (const auto& p : query->conds) lock_sub(lock_sub, p);
         for (const auto& table : query->tabs) {
             lock_manager->lock_shared_on_table(txn, table_fd(table));
         }
```

### `src/parser/ast_printer.h`

```diff
diff --git a/src/parser/ast_printer.h b/src/parser/ast_printer.h
--- a/src/parser/ast_printer.h
+++ b/src/parser/ast_printer.h
@@ -135,6 +135,11 @@
             print_val(x->col_name, offset);
             print_node(x->val, offset);
         } else if (auto x = std::dynamic_pointer_cast<BinaryExpr>(node)) {
+            if (!x->alternatives.empty()) {
+                print_val(x->negate ? "NOT" : "OR", offset);
+                for (const auto& alt : x->alternatives) print_node_list(alt, offset + 2);
+                return;
+            }
             std::cout << "BINARY_EXPR\n";
             print_node(x->lhs, offset);
             print_val(op2str(x->op), offset);
```

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table t(id int, b bigint, x float, s char(8));
insert into t values(1, 3000000000, 1.0, 'abc');
insert into t values(3, -3000000001, 3.0, 'a_c');
insert into t values(5, 0, 3.0, 'zz');
select id from t where id in (select id from t where x = 3.0) order by id;
select id from t where id not in (select id from t where x = 3.0) order by id;
select id from t where id in (select id from t where id < 0);
select id from t where id not in (select id from t where id < 0) order by id;
select id from t where id in (select id, x from t);
```

**结果核对（output.txt 增量）**

```text
--- 第 5 条 ---
| id |
| 3 |
| 5 |
--- 第 6 条 ---
| id |
| 1 |
--- 第 7 条 ---
| id |
--- 第 8 条 ---
| id |
| 1 |
| 3 |
| 5 |
--- 第 9 条 ---
failure
```

> **预期失败**：以上 `select id from t where id in (select id, x from t);` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：08 非相关标量子查询](./08_非相关标量子查询.md) | [下一篇：10 非相关 EXISTS 与 NOT EXISTS →](./10_非相关_EXISTS_与_NOT_EXISTS.md)
