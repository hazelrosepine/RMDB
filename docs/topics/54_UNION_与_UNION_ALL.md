# 54 UNION 与 UNION ALL

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：53 SEMI JOIN 半连接](./53_SEMI_JOIN_半连接.md) | [下一篇：55 LEFT JOIN 与 RIGHT JOIN 外连接 →](./55_LEFT_JOIN_与_RIGHT_JOIN_外连接.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 5 章 · 连接和集合 |
| 补丁编号与难度 | `30.patch` （高频 · 难） |
| SQL 写法 | `SELECT ... UNION SELECT .../UNION ALL` |
| 同构变体 | INTERSECT / EXCEPT |
| 验收记录 | 13 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：两侧查询可以独立执行，结果列按位置配对。
- **代码变更**：顺序读取两侧输出；普通 UNION 按行去重，UNION ALL 保留重复。
- **实现范围**：按输出位置配对，要求列数及对应类型一致。

## 代码文件修改顺序

1. `src/rmdb.cpp`。递归锁定两侧查询涉及的表，使两个输入共享当前事务的锁保护。
2. `src/parser/lex.l`。识别 `UNION` 和 `ALL`，以便语法层区分去重与保留重复行。
3. `src/parser/yacc.y`。从 SELECT 构造集合语句，按语句顺序记录两侧查询及 ALL 选项。
4. `src/parser/ast.h`。定义保存两个查询和 ALL 标记的语法树节点，供后续独立规划两侧。
5. `src/optimizer/plan.h`。定义集合计划，携带两侧子计划和是否保留重复行的标记。
6. `src/optimizer/planner.cpp`。分别分析和规划两侧查询，再把它们合成集合计划。
7. `src/portal.h`。构造两侧执行器并接入 UNION 算子，使其能够顺序消费两个输入。
8. `src/execution/executor_union.h`。按输出位置校验两侧字段，顺序读取记录并按 ALL 的取值决定是否去重。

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
+"UNION" { return UNION; }
+"ALL" { return ALL; }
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
+%token UNION ALL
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
@@ -189,7 +190,12 @@
         // 保留目标表、SET 赋值列表及可选的筛选条件。
         $$ = std::make_shared<UpdateStmt>($2, $4, $5);
     }
-    |   SELECT selector FROM tableList optWhereClause opt_order_clause opt_limit
+    |   selectStmt
+    |   selectStmt UNION selectStmt { $$ = std::make_shared<SetOpStmt>($1, $3, 0); }
+    |   selectStmt UNION ALL selectStmt { $$ = std::make_shared<SetOpStmt>($1, $4, 1); }
+    ;
+
+selectStmt:   SELECT selector FROM tableList optWhereClause opt_order_clause opt_limit
     {
         // 普通 SELECT 保存输出列、来源表、过滤、排序和行数上限。
         $$ = std::make_shared<SelectStmt>($2, $4, $5, $6, $7);
```

### `src/parser/ast.h`

```diff
diff --git a/src/parser/ast.h b/src/parser/ast.h
--- a/src/parser/ast.h
+++ b/src/parser/ast.h
@@ -300,6 +300,12 @@
 };
 
 // SELECT 查询节点，供语义分析和查询计划器使用。
+struct SetOpStmt : public TreeNode {
+    std::shared_ptr<TreeNode> left, right; int op;
+    SetOpStmt(std::shared_ptr<TreeNode> l, std::shared_ptr<TreeNode> r, int o)
+        : left(std::move(l)), right(std::move(r)), op(o) {}
+};
+
 struct SelectStmt : public TreeNode {
     std::vector<AggregateExpr> aggregates;  // 按输出顺序排列的聚合项。普通查询时为空。
     std::vector<std::shared_ptr<Col>> cols;  // 普通查询的显式输出列。SELECT * 时为空，由语义分析展开，聚合查询也留空。
```

### `src/optimizer/plan.h`

```diff
diff --git a/src/optimizer/plan.h b/src/optimizer/plan.h
--- a/src/optimizer/plan.h
+++ b/src/optimizer/plan.h
@@ -128,6 +128,12 @@
         
 };
 
+class SetOpPlan : public Plan {
+public:
+    std::shared_ptr<Plan> left_, right_; int op_;
+    SetOpPlan(std::shared_ptr<Plan> l, std::shared_ptr<Plan> r, int o) : left_(std::move(l)), right_(std::move(r)), op_(o) { tag = T_Invalid; }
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
@@ -345,7 +345,14 @@
     std::shared_ptr<Plan> plannerRoot;
 
     // ==================== 1. DDL 语句（表与索引结构操作） ====================
-    if (auto x = std::dynamic_pointer_cast<ast::CreateTable>(query->parse)) {
+    if (auto x = std::dynamic_pointer_cast<ast::SetOpStmt>(query->parse)) {
+        Analyze binder(sm_manager_);
+        auto l = std::dynamic_pointer_cast<DMLPlan>(do_planner(binder.do_analyze(x->left), context));
+        auto r = std::dynamic_pointer_cast<DMLPlan>(do_planner(binder.do_analyze(x->right), context));
+        auto root = std::make_shared<SetOpPlan>(l->subplan_, r->subplan_, x->op);
+        plannerRoot = std::make_shared<DMLPlan>(T_select, std::move(root), "", std::vector<Value>{},
+                                                std::vector<Condition>{}, std::vector<SetClause>{});
+    } else if (auto x = std::dynamic_pointer_cast<ast::CreateTable>(query->parse)) {
         // CREATE TABLE：把语法树里的列定义逐个翻译成内部 ColDef（列名、类型、长度）
         std::vector<ColDef> col_defs;
         for (auto &field : x->fields) {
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
+#include "execution/executor_setop.h"
 #include "execution/executor_nestedloop_join.h"
 #include "execution/executor_projection.h"
 #include "execution/executor_seq_scan.h"
@@ -172,6 +173,9 @@
                 convert_plan_executor(x->subplan_, context),
                 x->sel_cols_);
 
+        } else if (auto x = std::dynamic_pointer_cast<SetOpPlan>(plan)) {
+            return std::make_unique<SetOpExecutor>(convert_plan_executor(x->left_, context),
+                                                   convert_plan_executor(x->right_, context), x->op_);
         } else if (auto x = std::dynamic_pointer_cast<AggregatePlan>(plan)) {
             // 2. 聚合计划 -> 聚合算子（COUNT / MIN / MAX / SUM / AVG 最终都落在这里）：
             //    先递归造出子算子，再把聚合任务列表 aggregates_ 原样交给 AggregateExecutor
```

### `src/execution/executor_setop.h` （新增文件）

```diff
diff --git a/src/execution/executor_setop.h b/src/execution/executor_setop.h
new file mode 100644
--- /dev/null
+++ b/src/execution/executor_setop.h
@@ -0,0 +1,94 @@
+#pragma once
+#include <unordered_set>
+#include "executor_abstract.h"
+
+class SetOpExecutor : public AbstractExecutor {
+    std::unique_ptr<AbstractExecutor> left_, right_;
+    AbstractExecutor* child_ = nullptr;
+    std::vector<ColMeta> cols_;
+    std::unordered_set<std::string> seen_;
+    std::unordered_set<std::string> right_keys_;
+    std::unique_ptr<RmRecord> row_;
+    std::vector<bool> nulls_;
+    size_t len_ = 0;
+    int op_; // 0: UNION, 1: UNION ALL, 2: INTERSECT, 3: EXCEPT
+
+    bool uses_membership() const { return op_ == 2 || op_ == 3; }
+
+    std::unique_ptr<RmRecord> read_row(AbstractExecutor& child, std::string& key) {
+        auto source = child.Next();
+        auto output = std::make_unique<RmRecord>(len_);
+        std::memset(output->data, 0, len_);
+        for (size_t i = 0; i < cols_.size(); ++i) {
+            const auto& input = child.cols()[i];
+            const auto& out = cols_[i];
+            auto* dest = output->data + out.offset;
+            nulls_[i] = child.is_null(i);
+            if (!nulls_[i]) std::memcpy(dest, source->data + input.offset, input.len);
+            if (op_ == 1) continue;
+            key.push_back(nulls_[i]);
+            bool zero = false;
+            if (!nulls_[i] && out.type == TYPE_FLOAT) {
+                float v; std::memcpy(&v, dest, sizeof(v)); zero = (v == 0.0f);
+            }
+            if (zero) key.append(out.len, '\0');
+            else key.append(dest, out.len);
+        }
+        return output;
+    }
+
+    void seek() {
+        row_.reset();
+        while (child_) {
+            if (child_->is_end()) {
+                if (uses_membership() || child_ == right_.get()) child_ = nullptr;
+                else { child_ = right_.get(); child_->beginTuple(); }
+                continue;
+            }
+            std::string key;
+            auto output = read_row(*child_, key);
+            const bool in_r = uses_membership() && right_keys_.count(key) != 0;
+            const bool ok = (op_ == 2) ? in_r : (op_ == 3) ? !in_r : true;
+            if (ok && (op_ == 1 || seen_.insert(std::move(key)).second)) {
+                row_ = std::move(output);
+                return;
+            }
+            child_->nextTuple();
+        }
+    }
+
+public:
+    SetOpExecutor(std::unique_ptr<AbstractExecutor> left, std::unique_ptr<AbstractExecutor> right, int op)
+        : left_(std::move(left)), right_(std::move(right)), cols_(left_->cols()), nulls_(cols_.size()), op_(op) {
+        if (cols_.size() != right_->cols().size()) throw InvalidValueCountError();
+        for (size_t i = 0; i < cols_.size(); ++i) {
+            auto& col = cols_[i];
+            const auto& other = right_->cols()[i];
+            if (col.type != other.type) throw IncompatibleTypeError(coltype2str(col.type), coltype2str(other.type));
+            col.len = std::max(col.len, other.len);
+            col.offset = len_;
+            len_ += col.len;
+        }
+    }
+    void beginTuple() override {
+        seen_.clear();
+        right_keys_.clear();
+        if (uses_membership()) {
+            for (right_->beginTuple(); !right_->is_end(); right_->nextTuple()) {
+                std::string key;
+                read_row(*right_, key);
+                right_keys_.insert(std::move(key));
+            }
+        }
+        child_ = left_.get();
+        child_->beginTuple();
+        seek();
+    }
+    void nextTuple() override { if (row_) { child_->nextTuple(); seek(); } }
+    bool is_end() const override { return !row_; }
+    bool is_null(size_t c) const override { return nulls_.at(c); }
+    size_t tupleLen() const override { return len_; }
+    const std::vector<ColMeta>& cols() const override { return cols_; }
+    std::unique_ptr<RmRecord> Next() override { return row_ ? std::make_unique<RmRecord>(*row_) : nullptr; }
+    Rid& rid() override { return _abstract_rid; }
+};
```

### `src/rmdb.cpp`

```diff
diff --git a/src/rmdb.cpp b/src/rmdb.cpp
--- a/src/rmdb.cpp
+++ b/src/rmdb.cpp
@@ -104,6 +104,9 @@
         sm_manager->db_.get_table(name);
         return sm_manager->fhs_.at(name)->fd();
     };
+    if (const auto* setop = dynamic_cast<const ast::SetOpStmt*>(&statement)) {
+        lock_statement(*setop->left, context); lock_statement(*setop->right, context); return;
+    }
     if (const auto* query = dynamic_cast<const ast::SelectStmt*>(&statement)) {
         for (const auto& table : query->tabs) {
             lock_manager->lock_shared_on_table(txn, table_fd(table));
```

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table a(n int);
create table b(n int);
insert into a values(1);
insert into a values(2);
insert into a values(2);
insert into a values(3);
insert into b values(2);
insert into b values(3);
insert into b values(3);
insert into b values(4);
select n from a union select n from b;
select n from a union all select n from b;
select n from a union select n, n from b;
```

**结果核对（output.txt 增量）**

```text
--- 第 11 条 ---
| n |
| 1 |
| 2 |
| 3 |
| 4 |
--- 第 12 条 ---
| n |
| 1 |
| 2 |
| 2 |
| 3 |
| 2 |
| 3 |
| 3 |
| 4 |
--- 第 13 条 ---
failure
```

> **预期失败**：以上 `select n from a union select n, n from b;` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：53 SEMI JOIN 半连接](./53_SEMI_JOIN_半连接.md) | [下一篇：55 LEFT JOIN 与 RIGHT JOIN 外连接 →](./55_LEFT_JOIN_与_RIGHT_JOIN_外连接.md)
