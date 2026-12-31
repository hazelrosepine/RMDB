# 71 WITH 公共表表达式 CTE

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：70 CREATE / DROP VIEW](./70_CREATE_DROP_VIEW.md) | [下一篇：72 CREATE / DROP INDEX IF [NOT] EXISTS →](./72_CREATE_DROP_INDEX_IF_NOT_EXISTS.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 6 章 · 表管理、数据写入和诊断 |
| 补丁编号与难度 | `65.patch` （中频 · 难） |
| SQL 写法 | `WITH name AS (SELECT ...) SELECT ...` |
| 同构变体 | 派生表 / 子查询 |
| 验收记录 | 11 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：复杂查询常使用 WITH 定义可复用的临时结果集或链式 CTE。
- **代码变更**：在 rmdb.cpp 通过 RAII 守卫按序物化 CTE 到内存表并支持 CteScanExecutor，可供主查询过滤、聚合与 JOIN。
- **实现范围**：已独立于基线实现并验收（含多 CTE 链式引用与基表连接）。

## 代码文件修改顺序

1. `src/parser/lex.l`。在词法分析中识别新增关键字或操作符记号。
2. `src/parser/yacc.y`。在语法规则中接纳新语句或子句并构造 AST 节点。
3. `src/parser/ast.h`。扩充语法树节点、枚举或语义值字段。
4. `src/system/sm_manager.h`。声明新增的系统管理接口或内存状态。
5. `src/analyze/analyze.cpp`。完成语义校验、列解析、类型检查与 AST 转换。
6. `src/optimizer/plan.h`。新增计划节点标签与 Plan 子类。
7. `src/optimizer/planner.cpp`。将 Query 转化为对应的扫描、过滤、连接、排序或 DDL 计划。
8. `src/portal.h`。把新计划节点实例化为对应执行器算子。
9. `src/execution/executor_cte_scan.h`。新增独立执行算子头文件。
10. `src/rmdb.cpp`。调整表锁范围或请求级执行流程。

## 完整代码 Diff

### `src/parser/lex.l`

```diff
diff --git a/src/parser/lex.l b/src/parser/lex.l
--- a/src/parser/lex.l
+++ b/src/parser/lex.l
@@ -95,6 +95,7 @@
 "UPDATE" { return UPDATE; /* 更新记录。 */ }
 "SET" { return SET; /* 引出 UPDATE 的赋值项。 */ }
 "SELECT" { return SELECT; /* 查询数据。 */ }
+"WITH" { return WITH; }
 "COUNT" { return COUNT; /* 计数聚合函数。 */ }
 "MIN" { return MIN; /* 最小值聚合函数。 */ }
 "MAX" { return MAX; /* 最大值聚合函数。 */ }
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
+%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT WITH
 
 // 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。
 %token <sv_str> IDENTIFIER VALUE_STRING
@@ -42,7 +42,9 @@
 %token <sv_float> VALUE_FLOAT
 
 // 给各条语法规则的结果指定 ast::SemValue 字段，例如 value 的 $$ 对应 sv_val。
-%type <sv_node> stmt dbStmt ddl dml txnStmt
+%type <sv_node> stmt dbStmt ddl dml txnStmt selectStmt
+%type <sv_cte> cteDef
+%type <sv_ctes> cteList
 %type <sv_field> field
 %type <sv_fields> fieldList
 %type <sv_type_len> type
@@ -189,7 +191,31 @@
         // 保留目标表、SET 赋值列表及可选的筛选条件。
         $$ = std::make_shared<UpdateStmt>($2, $4, $5);
     }
-    |   SELECT selector FROM tableList optWhereClause opt_order_clause opt_limit
+    |   selectStmt
+    {
+        $$ = $1;
+    }
+    |   WITH cteList selectStmt
+    {
+        auto stmt = std::dynamic_pointer_cast<SelectStmt>($3);
+        stmt->ctes = std::move($2);
+        $$ = std::move(stmt);
+    }
+    ;
+
+cteList:
+        cteDef { $$ = {$1}; }
+    |   cteList ',' cteDef { $$.push_back($3); }
+    ;
+
+cteDef:
+        tbName AS '(' selectStmt ')'
+    {
+        $$ = {$1, std::dynamic_pointer_cast<SelectStmt>($4)};
+    }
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
@@ -300,7 +300,15 @@
 };
 
 // SELECT 查询节点，供语义分析和查询计划器使用。
+struct SelectStmt;
+
+struct CteDef {
+    std::string name;
+    std::shared_ptr<SelectStmt> query;
+};
+
 struct SelectStmt : public TreeNode {
+    std::vector<CteDef> ctes;
     std::vector<AggregateExpr> aggregates;  // 按输出顺序排列的聚合项。普通查询时为空。
     std::vector<std::shared_ptr<Col>> cols;  // 普通查询的显式输出列。SELECT * 时为空，由语义分析展开，聚合查询也留空。
     std::vector<std::string> tabs;  // FROM 里的表名，包含逗号或 JOIN 引入的表。
@@ -359,6 +367,8 @@
     AggregateKind sv_aggregate_kind;  // 聚合函数种类。
     AggregateExpr sv_aggregate;  // 一个完整的聚合表达式，包含函数、参数和别名。
     std::vector<AggregateExpr> sv_aggregates;  // SELECT 的聚合表达式列表。
+    CteDef sv_cte;
+    std::vector<CteDef> sv_ctes;
 };
 
 // yyparse 成功时写入的语句根节点。EXIT 或输入结束时为空。
```

### `src/system/sm_manager.h`

```diff
diff --git a/src/system/sm_manager.h b/src/system/sm_manager.h
--- a/src/system/sm_manager.h
+++ b/src/system/sm_manager.h
@@ -32,6 +32,24 @@
     // SmManager 持有已打开的文件句柄。表文件以表名为键，索引以索引文件名为键。
     std::unordered_map<std::string, std::unique_ptr<RmFileHandle>> fhs_;    // file name -> record file handle, 当前数据库中每张表的数据文件
     std::unordered_map<std::string, std::unique_ptr<IxIndexHandle>> ihs_;   // file name -> index file handle, 当前数据库中每个索引的文件
+    struct CteTable {
+        std::vector<ColMeta> cols;
+        std::vector<RmRecord> rows;
+    };
+    std::unordered_map<std::string, CteTable> cte_tables_;
+    bool has_cte(const std::string& name) const { return cte_tables_.count(name) != 0; }
+    const std::vector<ColMeta>& get_table_cols(const std::string& name) {
+        auto it = cte_tables_.find(name);
+        return it != cte_tables_.end() ? it->second.cols : db_.get_table(name).cols;
+    }
+    bool is_table_col(const std::string& name, const std::string& col) {
+        auto it = cte_tables_.find(name);
+        if (it != cte_tables_.end()) {
+            return std::any_of(it->second.cols.begin(), it->second.cols.end(),
+                               [&](const ColMeta& c) { return c.name == col; });
+        }
+        return db_.get_table(name).is_col(col);
+    }
    private:
     DiskManager* disk_manager_;                 // 管理磁盘文件和日志文件
     BufferPoolManager* buffer_pool_manager_;    // 管理表页和索引页的缓存与写回
```

### `src/analyze/analyze.cpp`

```diff
diff --git a/src/analyze/analyze.cpp b/src/analyze/analyze.cpp
--- a/src/analyze/analyze.cpp
+++ b/src/analyze/analyze.cpp
@@ -142,7 +142,7 @@
 void Analyze::get_all_cols(const std::vector<std::string> &tab_names, std::vector<ColMeta> &all_cols) {
     for (auto &sel_tab_name : tab_names) {
         // 这里db_不能写成get_db(), 注意要传指针
-        const auto &sel_tab_cols = sm_manager_->db_.get_table(sel_tab_name).cols;
+        const auto &sel_tab_cols = sm_manager_->get_table_cols(sel_tab_name);
         all_cols.insert(all_cols.end(), sel_tab_cols.begin(), sel_tab_cols.end());
     }
 }
@@ -191,8 +191,9 @@
         if (!cond.is_rhs_val) {
             cond.rhs_col = check_column(all_cols, cond.rhs_col);
         }
-        TabMeta &lhs_tab = sm_manager_->db_.get_table(cond.lhs_col.tab_name);
-        auto lhs_col = lhs_tab.get_col(cond.lhs_col.col_name);
+        const auto &lhs_cols = sm_manager_->get_table_cols(cond.lhs_col.tab_name);
+        auto lhs_col = std::find_if(lhs_cols.begin(), lhs_cols.end(), [&](const ColMeta& c) { return c.name == cond.lhs_col.col_name; });
+        if (lhs_col == lhs_cols.end()) throw ColumnNotFoundError(cond.lhs_col.col_name);
         ColType lhs_type = lhs_col->type;
         ColType rhs_type;
         if (cond.is_rhs_val) {
@@ -203,8 +204,9 @@
             }
             rhs_type = cond.rhs_val.type;
         } else {
-            TabMeta &rhs_tab = sm_manager_->db_.get_table(cond.rhs_col.tab_name);
-            auto rhs_col = rhs_tab.get_col(cond.rhs_col.col_name);
+            const auto &rhs_cols = sm_manager_->get_table_cols(cond.rhs_col.tab_name);
+            auto rhs_col = std::find_if(rhs_cols.begin(), rhs_cols.end(), [&](const ColMeta& c) { return c.name == cond.rhs_col.col_name; });
+            if (rhs_col == rhs_cols.end()) throw ColumnNotFoundError(cond.rhs_col.col_name);
             rhs_type = rhs_col->type;
         }
         // 允许 INT 与 BIGINT 比较。右侧常量保留自己的类型和字节宽度。
```

### `src/optimizer/plan.h`

```diff
diff --git a/src/optimizer/plan.h b/src/optimizer/plan.h
--- a/src/optimizer/plan.h
+++ b/src/optimizer/plan.h
@@ -41,6 +41,7 @@
     T_Transaction_rollback,
     T_SeqScan,
     T_IndexScan,
+    T_CteScan,
     T_NestLoop,
     T_Sort,
     T_Projection
@@ -65,9 +66,8 @@
             Plan::tag = tag;
             tab_name_ = std::move(tab_name);
             conds_ = std::move(conds);
-            TabMeta &tab = sm_manager->db_.get_table(tab_name_);
-            cols_ = tab.cols;
-            len_ = cols_.back().offset + cols_.back().len;
+            cols_ = sm_manager->get_table_cols(tab_name_);
+            len_ = cols_.empty() ? 0 : cols_.back().offset + cols_.back().len;
             fed_conds_ = conds_;
             index_col_names_ = index_col_names;
```

### `src/optimizer/planner.cpp`

```diff
diff --git a/src/optimizer/planner.cpp b/src/optimizer/planner.cpp
--- a/src/optimizer/planner.cpp
+++ b/src/optimizer/planner.cpp
@@ -26,6 +26,7 @@
 bool Planner::get_index_cols(std::string tab_name, std::vector<Condition> curr_conds,
                              std::vector<std::string>& index_col_names) {
     index_col_names.clear();
+    if (sm_manager_->has_cte(tab_name)) return false;
     const auto& table = sm_manager_->db_.get_table(tab_name);
     int best = 0;
     for (const auto& index : table.indexes) {
@@ -182,7 +183,10 @@
         // int index_no = get_indexNo(tables[i], curr_conds);
         std::vector<std::string> index_col_names;
         bool index_exist = get_index_cols(tables[i], curr_conds, index_col_names);
-        if (index_exist == false) {  // 该表没有索引
+        if (sm_manager_->has_cte(tables[i])) {
+            table_scan_executors[i] =
+                std::make_shared<ScanPlan>(T_CteScan, sm_manager_, tables[i], curr_conds, index_col_names);
+        } else         if (index_exist == false) {  // 该表没有索引
             index_col_names.clear();
             table_scan_executors[i] = 
                 std::make_shared<ScanPlan>(T_SeqScan, sm_manager_, tables[i], curr_conds, index_col_names);
@@ -294,7 +298,7 @@
             if (!order->cols->tab_name.empty() && table != order->cols->tab_name) {
                 continue;
             }
-            if (!sm_manager_->db_.get_table(table).is_col(order->cols->col_name)) {
+            if (!sm_manager_->is_table_col(table,order->cols->col_name)) {
                 continue;
             }
             if (match) {
```

### `src/portal.h`

```diff
diff --git a/src/portal.h b/src/portal.h
--- a/src/portal.h
+++ b/src/portal.h
@@ -19,6 +19,7 @@
 #include "execution/executor_nestedloop_join.h"
 #include "execution/executor_projection.h"
 #include "execution/executor_seq_scan.h"
+#include "execution/executor_cte_scan.h"
 #include "execution/executor_index_scan.h"
 #include "execution/executor_update.h"
 #include "execution/executor_insert.h"
@@ -181,7 +182,9 @@
 
         } else if (auto x = std::dynamic_pointer_cast<ScanPlan>(plan)) {
             // 3. 扫描计划 -> 扫描算子（递归终点 / 叶子节点，直接负责从表或索引读数据）
-            if (x->tag == T_SeqScan) {
+            if (x->tag == T_CteScan) {
+                return std::make_unique<CteScanExecutor>(sm_manager_, x->tab_name_, x->conds_, context);
+            } else if(x->tag == T_SeqScan) {
                 // 全表顺序扫描
                 return std::make_unique<SeqScanExecutor>(
                     sm_manager_, x->tab_name_, x->conds_, context);
```

### `src/execution/executor_cte_scan.h` （新增文件）

```diff
diff --git a/src/execution/executor_cte_scan.h b/src/execution/executor_cte_scan.h
new file mode 100644
--- /dev/null
+++ b/src/execution/executor_cte_scan.h
@@ -0,0 +1,58 @@
+#pragma once
+
+#include <memory>
+#include <string>
+#include <vector>
+
+#include "executor_abstract.h"
+
+class CteScanExecutor : public AbstractExecutor {
+    std::string name_;
+    std::vector<ColMeta> cols_;
+    std::vector<RmRecord> rows_;
+    std::vector<Condition> conds_;
+    size_t pos_ = 0;
+    size_t len_ = 0;
+    std::unique_ptr<RmRecord> cur_;
+
+    void find_next() {
+        cur_.reset();
+        while (pos_ < rows_.size()) {
+            if (matches_conditions(rows_[pos_], cols_, conds_)) {
+                cur_ = std::make_unique<RmRecord>(rows_[pos_]);
+                return;
+            }
+            ++pos_;
+        }
+    }
+
+public:
+    CteScanExecutor(SmManager* sm, std::string name, std::vector<Condition> conds, Context* context)
+        : name_(std::move(name)), conds_(std::move(conds)) {
+        const auto& cte = sm->cte_tables_.at(name_);
+        cols_ = cte.cols;
+        rows_ = cte.rows;
+        len_ = cols_.empty() ? 0 : cols_.back().offset + cols_.back().len;
+        context_ = context;
+    }
+
+    void beginTuple() override {
+        pos_ = 0;
+        find_next();
+    }
+
+    void nextTuple() override {
+        if (!is_end()) {
+            ++pos_;
+            find_next();
+        }
+    }
+
+    bool is_end() const override { return cur_ == nullptr; }
+    size_t tupleLen() const override { return len_; }
+    const std::vector<ColMeta>& cols() const override { return cols_; }
+    std::unique_ptr<RmRecord> Next() override {
+        return is_end() ? nullptr : std::make_unique<RmRecord>(*cur_);
+    }
+    Rid& rid() override { return _abstract_rid; }
+};
```

### `src/rmdb.cpp`

```diff
diff --git a/src/rmdb.cpp b/src/rmdb.cpp
--- a/src/rmdb.cpp
+++ b/src/rmdb.cpp
@@ -105,8 +105,19 @@
         return sm_manager->fhs_.at(name)->fd();
     };
     if (const auto* query = dynamic_cast<const ast::SelectStmt*>(&statement)) {
+        std::unordered_set<std::string> cte_names;
+        for (const auto& cte : query->ctes) {
+            for (const auto& t : cte.query->tabs) {
+                if (!cte_names.count(t)) {
+                    lock_manager->lock_shared_on_table(txn, table_fd(t));
+                }
+            }
+            cte_names.insert(cte.name);
+        }
         for (const auto& table : query->tabs) {
-            lock_manager->lock_shared_on_table(txn, table_fd(table));
+            if (!cte_names.count(table)) {
+                lock_manager->lock_shared_on_table(txn, table_fd(table));
+            }
         }
     } else if (const auto* insert = dynamic_cast<const ast::InsertStmt*>(&statement)) {
         lock_manager->lock_IX_on_table(txn, table_fd(insert->tab_name));
@@ -211,6 +222,30 @@
             if (ast::parse_tree != nullptr) {
                 try {
                     lock_statement(*ast::parse_tree, context);
+                    struct CteGuard {
+                        SmManager* sm;
+                        ~CteGuard() { sm->cte_tables_.clear(); }
+                    } cte_guard{sm_manager.get()};
+                    if (auto* sel = dynamic_cast<ast::SelectStmt*>(ast::parse_tree.get())) {
+                        for (const auto& cte : sel->ctes) {
+                            auto cq = analyze->do_analyze(cte.query);
+                            auto cp = optimizer->plan_query(cq, context);
+                            auto cdml = std::dynamic_pointer_cast<DMLPlan>(cp);
+                            auto cexec = portal->convert_plan_executor(cdml->subplan_, context);
+                            SmManager::CteTable mat;
+                            int off = 0;
+                            for (auto c : cexec->cols()) {
+                                c.tab_name = cte.name;
+                                c.offset = off;
+                                off += c.len;
+                                mat.cols.push_back(std::move(c));
+                            }
+                            for (cexec->beginTuple(); !cexec->is_end(); cexec->nextTuple()) {
+                                mat.rows.push_back(*cexec->Next());
+                            }
+                            sm_manager->cte_tables_[cte.name] = std::move(mat);
+                        }
+                    }
                     // analyze and rewrite
                     std::shared_ptr<Query> query = analyze->do_analyze(ast::parse_tree);
                     yy_delete_buffer(buf);
```

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table emp(id int, dept int, salary int);
create table dept(id int, name char(8));
insert into emp values(1, 10, 100);
insert into emp values(2, 10, 50);
insert into emp values(3, 20, 120);
insert into dept values(10, 'eng');
insert into dept values(20, 'sales');
with high as (select id, dept, salary from emp where salary >= 100) select id, salary from high order by id;
with high as (select id, dept, salary from emp where salary >= 100) select count(*) from high;
with a as (select id, dept, salary from emp where salary >= 100), b as (select id, dept from a where dept = 20) select id from b;
with high as (select id, dept, salary from emp where salary >= 100) select high.id, dept.name from high join dept where high.dept = dept.id order by high.id;
```

**结果核对（output.txt 增量）**

```text
--- 第 8 条 ---
| id | salary |
| 1 | 100 |
| 3 | 120 |
--- 第 9 条 ---
| COUNT(*) |
| 2 |
--- 第 10 条 ---
| id |
| 3 |
--- 第 11 条 ---
| id | name |
| 1 | eng |
| 3 | sales |
```

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：70 CREATE / DROP VIEW](./70_CREATE_DROP_VIEW.md) | [下一篇：72 CREATE / DROP INDEX IF [NOT] EXISTS →](./72_CREATE_DROP_INDEX_IF_NOT_EXISTS.md)
