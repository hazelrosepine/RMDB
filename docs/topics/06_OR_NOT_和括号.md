# 06 OR、NOT 和括号

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：05 IN 与 NOT IN 字面量列表](./05_IN_与_NOT_IN_字面量列表.md) | [下一篇：07 NULL 值、IS NULL 与 IS NOT NULL →](./07_NULL_值_IS_NULL_与_IS_NOT_NULL.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 1 章 · 比较运算与 WHERE |
| 补丁编号与难度 | `16.patch` （高频 · 中） |
| SQL 写法 | `WHERE (... OR ...) AND NOT (...)` |
| 验收记录 | 8 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：原来的条件数组只能表示合取。
- **代码变更**：将 AND、OR、NOT 按优先级规约，复杂谓词在连接完成后统一求值。

## 代码文件修改顺序

1. `src/parser/lex.l`。识别 `OR`，供语法层构造析取条件。
2. `src/parser/yacc.y`。按 NOT、AND、OR 的优先级及括号归约谓词，把复杂条件组装成可嵌套的分支。
3. `src/parser/ast.h`。扩展比较节点，保存各组分支和取反标记，供语义分析递归遍历。
4. `src/parser/ast_printer.h`。递归打印 OR 分组与 NOT 标记，便于确认括号和优先级形成的条件结构。
5. `src/common/common.h`。扩展绑定后的 `Condition`，使执行层也能表示嵌套分组和取反。
6. `src/analyze/analyze.cpp`。递归转换、绑定和检查每个分支中的列和值，使单个比较继续走已有的校验逻辑。
7. `src/optimizer/plan.h`。增加携带子计划和谓词列表的 `FilterPlan`，为连接完成后的过滤提供计划节点。
8. `src/optimizer/planner.cpp`。将复杂谓词收集到连接结果上方的过滤节点，避免跨表分支在单表扫描时被提前判定。
9. `src/portal.h`。将过滤计划转换为过滤算子，并把子算子与绑定后的谓词交给它。
10. `src/execution/executor_abstract.h`。递归判断是否有任一分支满足组内全部条件，再依据取反标记得到结果。
11. `src/execution/executor_filter.h`。向前寻找满足谓词的记录，使上层算子只读到过滤后的行。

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
+"OR" { return OR; }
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
@@ -32,6 +32,7 @@
 // 声明关键字记号。Flex 的规则返回这里定义的编号。
 %token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY
 WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY
+%token OR NOT
 // 声明双字符比较符、输入状态以及其余关键字。
 %token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT
 
@@ -57,7 +58,7 @@
 %type <sv_set_clause> setClause
 %type <sv_set_clauses> setClauses
 %type <sv_cond> condition
-%type <sv_conds> whereClause optWhereClause
+%type <sv_conds> conjunction boolExpr whereClause optWhereClause
 %type <sv_orderby> order_clause
 %type <sv_orderby_list> order_list opt_order_clause
 %type <sv_limit> opt_limit
@@ -344,13 +345,35 @@
 
 /* 把 AND 连接的比较按输入顺序收集到一个列表，供后续筛选。 */
 whereClause:
-        condition 
-    {
-        $$ = std::vector<std::shared_ptr<BinaryExpr>>{$1};
-    }
-    |   whereClause AND condition
-    {
-        $$.push_back($3);
+        conjunction 
+    {
+        $$ = std::move($1); }
+    |   whereClause OR conjunction
+    {
+        $$ = {std::make_shared<BinaryExpr>(
+            std::vector< std::vector<std::shared_ptr<BinaryExpr>>>{std::move($1), std::move($3)}, false)};
+    }
+    ;
+
+conjunction:
+        boolExpr { $$ = std::move($1); }
+    |   conjunction AND boolExpr
+    {
+        $$ = std::move($1);
+        $$.insert($$.end(), $3.begin(), $3.end());
+    }
+    ;
+
+boolExpr:
+        condition { $$ = {$1};
+    }
+    |   '('   whereClause ')'
+    {
+        $$= std::move($2); }
+    |   NOT boolExpr
+    {
+        $$ = {std::make_shared<BinaryExpr>(
+            std::vector<std::vector<std::shared_ptr<BinaryExpr>>>{std::move($2)}, true)};
     }
     ;
```

### `src/parser/ast.h`

```diff
diff --git a/src/parser/ast.h b/src/parser/ast.h
--- a/src/parser/ast.h
+++ b/src/parser/ast.h
@@ -222,6 +222,12 @@
     std::shared_ptr<Col> lhs;  // 比较左侧的列引用。
     SvCompOp op;  // 两侧使用的比较运算符。
     std::shared_ptr<Expr> rhs;  // 比较右侧的表达式，可以是列或字面量。
+    std::vector<std::vector<std::shared_ptr<BinaryExpr>>> alternatives;
+    bool negate = false;
+    bool unknown = false;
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

### `src/analyze/analyze.cpp`

```diff
diff --git a/src/analyze/analyze.cpp b/src/analyze/analyze.cpp
--- a/src/analyze/analyze.cpp
+++ b/src/analyze/analyze.cpp
@@ -155,7 +155,21 @@
 
     // 2. 遍历 WHERE 子句里的每一个二元比较表达式（如 id > 10、a.id = b.id）
     for (auto &expr : sv_conds) {
-        Condition cond;
+        Condition cond{};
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
@@ -186,6 +200,11 @@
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
```

### `src/optimizer/plan.h`

```diff
diff --git a/src/optimizer/plan.h b/src/optimizer/plan.h
--- a/src/optimizer/plan.h
+++ b/src/optimizer/plan.h
@@ -128,6 +128,15 @@
         
 };
 
+class FilterPlan : public Plan {
+public:
+    std::shared_ptr<Plan> child_;
+    std::vector<Condition> predicates_;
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
@@ -156,7 +156,19 @@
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
+    if (!filters.empty()) {
+        plan = std::make_shared<FilterPlan>(std::move(plan), std::move(filters));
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
+#include "execution/executor_filter.h"
 #include "execution/executor_nestedloop_join.h"
 #include "execution/executor_projection.h"
 #include "execution/executor_seq_scan.h"
@@ -172,6 +173,8 @@
                 convert_plan_executor(x->subplan_, context),
                 x->sel_cols_);
 
+        } else if (auto x = std::dynamic_pointer_cast<FilterPlan>(plan)) {
+            return std::make_unique<FilterExecutor>(convert_plan_executor(x->child_, context), x->predicates_);
         } else if (auto x = std::dynamic_pointer_cast<AggregatePlan>(plan)) {
             // 2. 聚合计划 -> 聚合算子（COUNT / MIN / MAX / SUM / AVG 最终都落在这里）：
             //    先递归造出子算子，再把聚合任务列表 aggregates_ 原样交给 AggregateExecutor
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
select id from t where id = 1 or id = 5 order by id;
select id from t where not (id = 3) order by id;
select id from t where (id = 1 or id = 3) and not (s = 'abc') order by id;
select id from t where id = 1 or id = 3 and x = 9.0 order by id;
```

**结果核对（output.txt 增量）**

```text
--- 第 5 条 ---
| id |
| 1 |
| 5 |
--- 第 6 条 ---
| id |
| 1 |
| 5 |
--- 第 7 条 ---
| id |
| 3 |
--- 第 8 条 ---
| id |
| 1 |
```

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：05 IN 与 NOT IN 字面量列表](./05_IN_与_NOT_IN_字面量列表.md) | [下一篇：07 NULL 值、IS NULL 与 IS NOT NULL →](./07_NULL_值_IS_NULL_与_IS_NOT_NULL.md)
