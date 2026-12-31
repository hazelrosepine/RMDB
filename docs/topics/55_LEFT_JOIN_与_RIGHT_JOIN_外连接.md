# 55 LEFT JOIN 与 RIGHT JOIN 外连接

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：54 UNION 与 UNION ALL](./54_UNION_与_UNION_ALL.md) | [下一篇：56 JOIN USING 同名列连接 →](./56_JOIN_USING_同名列连接.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 5 章 · 连接和集合 |
| 补丁编号与难度 | `62.patch` （高频 · 难） |
| SQL 写法 | `LEFT [OUTER] JOIN ... ON .../RIGHT [OUTER] JOIN ... ON ...` |
| 同构变体 | INNER JOIN / SEMI / ANTI |
| 验收记录 | 10 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：基线 NestedLoopJoinExecutor 只输出匹配行，未匹配侧需要补 NULL 保留。
- **代码变更**：新增 OuterJoinExecutor 与 FilterExecutor，将 ON 与 WHERE 分离，在 ProjectionExecutor/SortExecutor 中传递 NULL 标记。
- **实现范围**：已独立于基线实现并验收（含 OUTER 关键字与排序）。

## 代码文件修改顺序

1. `src/parser/lex.l`。在词法分析中识别新增关键字或操作符记号。
2. `src/parser/yacc.y`。在语法规则中接纳新语句或子句并构造 AST 节点。
3. `src/parser/ast.h`。扩充语法树节点、枚举或语义值字段。
4. `src/analyze/analyze.h`。扩充 Query 中间表示结构。
5. `src/analyze/analyze.cpp`。完成语义校验、列解析、类型检查与 AST 转换。
6. `src/optimizer/plan.h`。新增计划节点标签与 Plan 子类。
7. `src/optimizer/planner.cpp`。将 Query 转化为对应的扫描、过滤、连接、排序或 DDL 计划。
8. `src/portal.h`。把新计划节点实例化为对应执行器算子。
9. `src/execution/executor_projection.h`。在投影算子中传递列布局与空值标记。
10. `src/execution/execution_sort.h`。在排序算子中维护排序键、NULL 顺序与 Rid。
11. `src/execution/executor_outer_join.h`。新增独立执行算子头文件。

## 完整代码 Diff

### `src/parser/lex.l`

```diff
diff --git a/src/parser/lex.l b/src/parser/lex.l
--- a/src/parser/lex.l
+++ b/src/parser/lex.l
@@ -109,6 +109,10 @@
 "INDEX" { return INDEX; /* 指定操作对象是索引。 */ }
 "AND" { return AND; /* 连接多个比较条件。 */ }
 "JOIN" {return JOIN; /* 引入另一张参与查询的表。 */}
+"LEFT" { return LEFT; }
+"RIGHT" { return RIGHT; }
+"OUTER" { return OUTER; }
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
@@ -33,7 +33,7 @@
 %token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY
 WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY
 // 声明双字符比较符、输入状态以及其余关键字。
-%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT
+%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT LEFT RIGHT OUTER ON
 
 // 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。
 %token <sv_str> IDENTIFIER VALUE_STRING
@@ -67,6 +67,7 @@
 %type <sv_aggregates> aggregates
 %type <sv_col> aggregateArg
 %type <sv_str> optAlias
+%type <sv_join> outerJoinClause
 
 %%
 /* 语法入口。每次 yyparse 处理一条语句，结果放到 ast::parse_tree 中。 */
@@ -193,6 +194,12 @@
     {
         // 普通 SELECT 保存输出列、来源表、过滤、排序和行数上限。
         $$ = std::make_shared<SelectStmt>($2, $4, $5, $6, $7);
+    }
+    |   SELECT selector FROM outerJoinClause optWhereClause opt_order_clause opt_limit
+    {
+        auto stmt = std::make_shared<SelectStmt>($2, std::vector<std::string>{$4->left, $4->right}, $5, $6, $7);
+        stmt->jointree.push_back($4);
+        $$ = std::move(stmt);
     }
     |   SELECT aggregates FROM tableList optWhereClause opt_order_clause opt_limit
     {
@@ -500,6 +507,18 @@
         $$ = std::make_shared<OrderBy>($1, $2);
     }
     ;   
+optOuter: %empty | OUTER ;
+
+outerJoinClause:
+        tbName LEFT optOuter JOIN tbName ON whereClause
+    {
+        $$ = std::make_shared<JoinExpr>($1, $5, $7, LEFT_JOIN);
+    }
+    |   tbName RIGHT optOuter JOIN tbName ON whereClause
+    {
+        $$ = std::make_shared<JoinExpr>($1, $5, $7, RIGHT_JOIN);
+    }
+    ;
 
 /* 识别升序、降序或省略方向，计划器把省略方向当作升序。 */
 opt_asc_desc:
```

### `src/parser/ast.h`

```diff
diff --git a/src/parser/ast.h b/src/parser/ast.h
--- a/src/parser/ast.h
+++ b/src/parser/ast.h
@@ -359,6 +359,8 @@
     AggregateKind sv_aggregate_kind;  // 聚合函数种类。
     AggregateExpr sv_aggregate;  // 一个完整的聚合表达式，包含函数、参数和别名。
     std::vector<AggregateExpr> sv_aggregates;  // SELECT 的聚合表达式列表。
+    bool sv_bool;
+    std::shared_ptr<JoinExpr> sv_join;
 };
 
 // yyparse 成功时写入的语句根节点。EXIT 或输入结束时为空。
```

### `src/analyze/analyze.h`

```diff
diff --git a/src/analyze/analyze.h b/src/analyze/analyze.h
--- a/src/analyze/analyze.h
+++ b/src/analyze/analyze.h
@@ -33,6 +33,8 @@
     // TODO jointree
     // where条件
     std::vector<Condition> conds;
+    std::optional<JoinType> outer_join_type;
+    std::vector<Condition> join_on_conds;
     // 投影列
     std::vector<TabCol> cols;
     std::vector<AggregateSpec> aggregates;
```

### `src/analyze/analyze.cpp`

```diff
diff --git a/src/analyze/analyze.cpp b/src/analyze/analyze.cpp
--- a/src/analyze/analyze.cpp
+++ b/src/analyze/analyze.cpp
@@ -67,6 +67,11 @@
                 sel_col = check_column(all_cols, sel_col);  // 列元数据校验
             }
         }
+        if (!x->jointree.empty()) {
+            query->outer_join_type = x->jointree.front()->type;
+            get_clause(x->jointree.front()->conds, query->join_on_conds);
+            check_clause(query->tables, query->join_on_conds);
+        }
         //处理where条件
         get_clause(x->conds, query->conds);
         check_clause(query->tables, query->conds);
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
+    T_Filter
 } PlanTag;
 
 // 查询执行计划
@@ -111,6 +112,16 @@
 };
 
 // 保存子计划和最终列顺序，执行时根据子记录布局取字段。
+class FilterPlan : public Plan {
+public:
+    std::shared_ptr<Plan> subplan_;
+    std::vector<Condition> conds_;
+    FilterPlan(std::shared_ptr<Plan> subplan, std::vector<Condition> conds)
+        : subplan_(std::move(subplan)), conds_(std::move(conds)) {
+        tag = T_Filter;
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
@@ -175,6 +175,17 @@
 {
     auto x = std::dynamic_pointer_cast<ast::SelectStmt>(query->parse);
     std::vector<std::string> tables = query->tables;
+    if (query->outer_join_type && tables.size() == 2) {
+        auto left = std::make_shared<ScanPlan>(T_SeqScan, sm_manager_, tables[0], std::vector<Condition>{}, std::vector<std::string>{});
+        auto right = std::make_shared<ScanPlan>(T_SeqScan, sm_manager_, tables[1], std::vector<Condition>{}, std::vector<std::string>{});
+        auto join = std::make_shared<JoinPlan>(T_NestLoop, std::move(left), std::move(right), query->join_on_conds);
+        join->type = *query->outer_join_type;
+        std::shared_ptr<Plan> root = join;
+        if (!query->conds.empty()) {
+            root = std::make_shared<FilterPlan>(std::move(root), query->conds);
+        }
+        return root;
+    }
     // // Scan table , 生成表算子列表tab_nodes
     std::vector<std::shared_ptr<Plan>> table_scan_executors(tables.size());
     for (size_t i = 0; i < tables.size(); i++) {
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
+#include "execution/executor_outer_join.h"
 #include "execution/executor_projection.h"
 #include "execution/executor_seq_scan.h"
 #include "execution/executor_index_scan.h"
@@ -191,10 +192,15 @@
                     sm_manager_, x->tab_name_, x->conds_, x->index_col_names_, context);
             }
 
-        } else if (auto x = std::dynamic_pointer_cast<JoinPlan>(plan)) {
+        } else if (auto x = std::dynamic_pointer_cast<FilterPlan>(plan)) {
+            return std::make_unique<FilterExecutor>(convert_plan_executor(x->subplan_, context), x->conds_);
+        } else if(auto x = std::dynamic_pointer_cast<JoinPlan>(plan)) {
             // 4. 连接计划 -> 嵌套循环连接算子：分别递归造出左右两个子算子，再组装成 Join 算子
             std::unique_ptr<AbstractExecutor> left = convert_plan_executor(x->left_, context);
             std::unique_ptr<AbstractExecutor> right = convert_plan_executor(x->right_, context);
+            if (x->type == LEFT_JOIN || x->type == RIGHT_JOIN) {
+                return std::make_unique<OuterJoinExecutor>(std::move(left), std::move(right), x->conds_, x->type);
+            }
             std::unique_ptr<AbstractExecutor> join = std::make_unique<NestedLoopJoinExecutor>(
                 std::move(left),
                 std::move(right),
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
@@ -36,6 +36,7 @@
     std::optional<size_t> limit_;
     size_t emitted_ = 0;
     std::vector<std::unique_ptr<RmRecord>> memory_;
+    std::vector<std::vector<bool>> memory_nulls_;
     std::vector<File> runs_;
     std::priority_queue<RunRow, std::vector<RunRow>, MergeOrder> merge_{MergeOrder{this}};
 
@@ -96,9 +97,21 @@
     }
 
     void sort_memory() {
-        std::stable_sort(memory_.begin(), memory_.end(), [this](const auto& a, const auto& b) {
-            return compare(*a, *b) < 0;
+        std::vector<size_t> order(memory_.size());
+        for (size_t i = 0; i < order.size(); ++i) order[i] = i;
+        std::stable_sort(order.begin(), order.end(), [this](size_t a, size_t b) {
+            return compare(*memory_[a], *memory_[b]) < 0;
         });
+        std::vector<std::unique_ptr<RmRecord>> sorted_m;
+        std::vector<std::vector<bool>> sorted_n;
+        sorted_m.reserve(order.size());
+        sorted_n.reserve(order.size());
+        for (size_t idx : order) {
+            sorted_m.push_back(std::move(memory_[idx]));
+            sorted_n.push_back(std::move(memory_nulls_[idx]));
+        }
+        memory_.swap(sorted_m);
+        memory_nulls_.swap(sorted_n);
     }
 
     void spill() {
@@ -108,6 +121,7 @@
             write_row(run.get(), *row);
         }
         memory_.clear();
+        memory_nulls_.clear();
         runs_.push_back(std::move(run));
         if (runs_.size() == 64) {
             merge_runs();
@@ -125,6 +139,7 @@
     void beginTuple() override {
         emitted_ = 0;
         memory_.clear();
+        memory_nulls_.clear();
         while (!merge_.empty()) {
             merge_.pop();
         }
@@ -140,6 +155,9 @@
         const size_t max_rows = std::max<size_t>(1, 8 * 1024 * 1024 / (tupleLen() + sizeof(RmRecord) + sizeof(void*)));
         for (; !child_->is_end(); child_->nextTuple()) {
             memory_.push_back(child_->Next());
+            std::vector<bool> nf(child_->cols().size(), false);
+            for (size_t i = 0; i < nf.size(); ++i) nf[i] = child_->is_null(i);
+            memory_nulls_.push_back(std::move(nf));
             if (memory_.size() == max_rows) {
                 spill();
             }
@@ -190,7 +208,14 @@
         return std::make_unique<RmRecord>(runs_.empty() ? *memory_[emitted_] : *merge_.top().row);
     }
 
-    bool is_null(size_t column) const override { return keys_.empty() && child_->is_null(column); }
+    bool is_null(size_t column) const override {
+        if (is_end()) return false;
+        if (keys_.empty()) return child_->is_null(column);
+        if (runs_.empty() && emitted_ < memory_nulls_.size() && column < memory_nulls_[emitted_].size()) {
+            return memory_nulls_[emitted_][column];
+        }
+        return false;
+    }
     size_t tupleLen() const override { return child_->tupleLen(); }
     const std::vector<ColMeta>& cols() const override { return child_->cols(); }
     Rid &rid() override { return _abstract_rid; }
```

### `src/execution/executor_outer_join.h` （新增文件）

```diff
diff --git a/src/execution/executor_outer_join.h b/src/execution/executor_outer_join.h
new file mode 100644
--- /dev/null
+++ b/src/execution/executor_outer_join.h
@@ -0,0 +1,149 @@
+#pragma once
+
+#include <cstring>
+#include <memory>
+#include <vector>
+
+#include "executor_abstract.h"
+
+class OuterJoinExecutor : public AbstractExecutor {
+    std::unique_ptr<AbstractExecutor> left_;
+    std::unique_ptr<AbstractExecutor> right_;
+    std::vector<Condition> on_conds_;
+    JoinType type_;
+    std::vector<ColMeta> cols_;
+    std::vector<std::unique_ptr<RmRecord>> out_rows_;
+    std::vector<std::vector<bool>> out_nulls_;
+    size_t pos_ = 0;
+
+public:
+    OuterJoinExecutor(std::unique_ptr<AbstractExecutor> left,
+                      std::unique_ptr<AbstractExecutor> right,
+                      std::vector<Condition> on_conds, JoinType type)
+        : left_(std::move(left)), right_(std::move(right)),
+          on_conds_(std::move(on_conds)), type_(type) {
+        cols_ = left_->cols();
+        for (auto c : right_->cols()) {
+            c.offset += static_cast<int>(left_->tupleLen());
+            cols_.push_back(std::move(c));
+        }
+    }
+
+    void beginTuple() override {
+        out_rows_.clear();
+        out_nulls_.clear();
+        pos_ = 0;
+        const size_t llen = left_->tupleLen();
+        const size_t rlen = right_->tupleLen();
+        const size_t lc = left_->cols().size();
+        const size_t rc = right_->cols().size();
+
+        std::vector<std::unique_ptr<RmRecord>> lrows, rrows;
+        for (left_->beginTuple(); !left_->is_end(); left_->nextTuple()) lrows.push_back(left_->Next());
+        for (right_->beginTuple(); !right_->is_end(); right_->nextTuple()) rrows.push_back(right_->Next());
+
+        auto make_pair_row = [&](const RmRecord* l, const RmRecord* r) {
+            auto rec = std::make_unique<RmRecord>(llen + rlen);
+            std::memset(rec->data, 0, llen + rlen);
+            if (l) std::memcpy(rec->data, l->data, llen);
+            if (r) std::memcpy(rec->data + llen, r->data, rlen);
+            std::vector<bool> nf(lc + rc, false);
+            if (!l) for (size_t i = 0; i < lc; ++i) nf[i] = true;
+            if (!r) for (size_t i = 0; i < rc; ++i) nf[lc + i] = true;
+            out_rows_.push_back(std::move(rec));
+            out_nulls_.push_back(std::move(nf));
+        };
+
+        if (type_ == LEFT_JOIN) {
+            for (const auto& l : lrows) {
+                bool matched = false;
+                for (const auto& r : rrows) {
+                    RmRecord cand(llen + rlen);
+                    std::memcpy(cand.data, l->data, llen);
+                    std::memcpy(cand.data + llen, r->data, rlen);
+                    if (matches_conditions(cand, cols_, on_conds_)) {
+                        make_pair_row(l.get(), r.get());
+                        matched = true;
+                    }
+                }
+                if (!matched) make_pair_row(l.get(), nullptr);
+            }
+        } else {
+            for (const auto& r : rrows) {
+                bool matched = false;
+                for (const auto& l : lrows) {
+                    RmRecord cand(llen + rlen);
+                    std::memcpy(cand.data, l->data, llen);
+                    std::memcpy(cand.data + llen, r->data, rlen);
+                    if (matches_conditions(cand, cols_, on_conds_)) {
+                        make_pair_row(l.get(), r.get());
+                        matched = true;
+                    }
+                }
+                if (!matched) make_pair_row(nullptr, r.get());
+            }
+        }
+    }
+
+    void nextTuple() override {
+        if (pos_ < out_rows_.size()) ++pos_;
+    }
+
+    bool is_end() const override { return pos_ >= out_rows_.size(); }
+    bool is_null(size_t column) const override {
+        return !is_end() && column < out_nulls_[pos_].size() && out_nulls_[pos_][column];
+    }
+    size_t tupleLen() const override { return left_->tupleLen() + right_->tupleLen(); }
+    const std::vector<ColMeta>& cols() const override { return cols_; }
+    std::unique_ptr<RmRecord> Next() override {
+        return is_end() ? nullptr : std::make_unique<RmRecord>(*out_rows_[pos_]);
+    }
+    Rid& rid() override { return _abstract_rid; }
+};
+
+class FilterExecutor : public AbstractExecutor {
+    std::unique_ptr<AbstractExecutor> child_;
+    std::vector<Condition> conds_;
+    std::unique_ptr<RmRecord> cur_;
+
+    void find_next() {
+        cur_.reset();
+        while (!child_->is_end()) {
+            auto r = child_->Next();
+            bool ok = true;
+            for (const auto& c : conds_) {
+                auto lit = get_col(child_->cols(), c.lhs_col);
+                if (child_->is_null(static_cast<size_t>(lit - child_->cols().begin()))) {
+                    ok = false;
+                    break;
+                }
+                if (!c.is_rhs_val) {
+                    auto rit = get_col(child_->cols(), c.rhs_col);
+                    if (child_->is_null(static_cast<size_t>(rit - child_->cols().begin()))) {
+                        ok = false;
+                        break;
+                    }
+                }
+            }
+            if (ok && matches_conditions(*r, child_->cols(), conds_)) {
+                cur_ = std::move(r);
+                return;
+            }
+            child_->nextTuple();
+        }
+    }
+
+public:
+    FilterExecutor(std::unique_ptr<AbstractExecutor> child, std::vector<Condition> conds)
+        : child_(std::move(child)), conds_(std::move(conds)) {}
+    void beginTuple() override { child_->beginTuple(); find_next(); }
+    void nextTuple() override { if (!is_end()) { child_->nextTuple(); find_next(); } }
+    bool is_end() const override { return cur_ == nullptr; }
+    bool is_null(size_t column) const override { return child_->is_null(column); }
+    size_t tupleLen() const override { return child_->tupleLen(); }
+    const std::vector<ColMeta>& cols() const override { return child_->cols(); }
+    std::unique_ptr<RmRecord> Next() override {
+        return is_end() ? nullptr : std::make_unique<RmRecord>(*cur_);
+    }
+    Rid& rid() override { return child_->rid(); }
+};
```

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table l(id int, lv int);
create table r(id int, rv int);
insert into l values(1, 10);
insert into l values(2, 20);
insert into r values(2, 200);
insert into r values(3, 300);
select l.id, rv from l left join r on l.id = r.id order by l.id;
select l.id, rv from l left outer join r on l.id = r.id order by l.id;
select l.id, rv from l right join r on l.id = r.id order by r.id;
select l.id, rv from l right outer join r on l.id = r.id order by r.id;
```

**结果核对（output.txt 增量）**

```text
--- 第 7 条 ---
| id | rv |
| 1 | NULL |
| 2 | 200 |
--- 第 8 条 ---
| id | rv |
| 1 | NULL |
| 2 | 200 |
--- 第 9 条 ---
| id | rv |
| 2 | 200 |
| NULL | 300 |
--- 第 10 条 ---
| id | rv |
| 2 | 200 |
| NULL | 300 |
```

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：54 UNION 与 UNION ALL](./54_UNION_与_UNION_ALL.md) | [下一篇：56 JOIN USING 同名列连接 →](./56_JOIN_USING_同名列连接.md)
