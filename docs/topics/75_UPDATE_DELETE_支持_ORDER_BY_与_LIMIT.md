# 75 UPDATE / DELETE 支持 ORDER BY 与 LIMIT

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：74 SHOW COLUMNS 与 SHOW STATS](./74_SHOW_COLUMNS_与_SHOW_STATS.md) | [下一篇：76 LOAD DATA INFILE →](./76_LOAD_DATA_INFILE.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 6 章 · 表管理、数据写入和诊断 |
| 补丁编号与难度 | `66.patch` （中频 · 中） |
| SQL 写法 | `UPDATE/DELETE ... ORDER BY ... LIMIT n` |
| 同构变体 | SELECT ORDER BY / LIMIT |
| 验收记录 | 11 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：批量修改或清理最旧/前 N 条数据时需结合排序与限量。
- **代码变更**：让 SortExecutor 随记录（含磁盘归并段）保留 Rid，并在 Update/Delete 规划中挂接 SortPlan 收集目标 Rid。
- **实现范围**：已独立于基线实现并验收（支持有无 WHERE 组合）。

## 代码文件修改顺序

1. `src/parser/yacc.y`。在语法规则中接纳新语句或子句并构造 AST 节点。
2. `src/parser/ast.h`。扩充语法树节点、枚举或语义值字段。
3. `src/optimizer/planner.cpp`。将 Query 转化为对应的扫描、过滤、连接、排序或 DDL 计划。
4. `src/execution/execution_sort.h`。在排序算子中维护排序键、NULL 顺序与 Rid。

## 完整代码 Diff

### `src/parser/yacc.y`

```diff
diff --git a/src/parser/yacc.y b/src/parser/yacc.y
--- a/src/parser/yacc.y
+++ b/src/parser/yacc.y
@@ -179,15 +179,15 @@
         // 保留待插入的表名及一行的值列表。
         $$ = std::make_shared<InsertStmt>($3, $6);
     }
-    |   DELETE FROM tbName optWhereClause
+    |   DELETE FROM tbName optWhereClause opt_order_clause opt_limit
     {
         // 保留目标表名和可选的筛选条件。
-        $$ = std::make_shared<DeleteStmt>($3, $4);
-    }
-    |   UPDATE tbName SET setClauses optWhereClause
+        $$ = std::make_shared<DeleteStmt>($3, $4, $5, $6);
+    }
+    |   UPDATE tbName SET setClauses optWhereClause opt_order_clause opt_limit
     {
         // 保留目标表、SET 赋值列表及可选的筛选条件。
-        $$ = std::make_shared<UpdateStmt>($2, $4, $5);
+        $$ = std::make_shared<UpdateStmt>($2, $4, $5, $6, $7);
     }
     |   SELECT selector FROM tableList optWhereClause opt_order_clause opt_limit
     {
```

### `src/parser/ast.h`

```diff
diff --git a/src/parser/ast.h b/src/parser/ast.h
--- a/src/parser/ast.h
+++ b/src/parser/ast.h
@@ -252,10 +252,14 @@
 struct DeleteStmt : public TreeNode {
     std::string tab_name;  // 要删除记录的表名。
     std::vector<std::shared_ptr<BinaryExpr>> conds;  // WHERE 的 AND 条件，无 WHERE 时为空。
+    std::vector<std::shared_ptr<OrderBy>> order;
+    std::optional<size_t> limit;
 
     // 保存 DELETE 的目标表名和筛选条件。
-    DeleteStmt(std::string tab_name_, std::vector<std::shared_ptr<BinaryExpr>> conds_) :
-            tab_name(std::move(tab_name_)), conds(std::move(conds_)) {}
+    DeleteStmt(std::string tab_name_, std::vector<std::shared_ptr<BinaryExpr>> conds_,
+               std::vector<std::shared_ptr<OrderBy>> order_ = {}, std::optional<size_t> limit_ = std::nullopt) :
+            tab_name(std::move(tab_name_)), conds(std::move(conds_)),
+            order(std::move(order_)), limit(limit_) {}
 };
 
 // UPDATE 语句节点，同时记录如何修改和要筛选哪些行。
@@ -263,12 +267,16 @@
     std::string tab_name;  // 要更新记录的表名。
     std::vector<std::shared_ptr<SetClause>> set_clauses;  // 按 SQL 顺序保存的 SET 赋值项。
     std::vector<std::shared_ptr<BinaryExpr>> conds;  // WHERE 的 AND 条件，无 WHERE 时为空。
+    std::vector<std::shared_ptr<OrderBy>> order;
+    std::optional<size_t> limit;
 
     // 保存 UPDATE 的目标表名、SET 赋值列表和筛选条件。
     UpdateStmt(std::string tab_name_,
                std::vector<std::shared_ptr<SetClause>> set_clauses_,
-               std::vector<std::shared_ptr<BinaryExpr>> conds_) :
-            tab_name(std::move(tab_name_)), set_clauses(std::move(set_clauses_)), conds(std::move(conds_)) {}
+               std::vector<std::shared_ptr<BinaryExpr>> conds_,
+               std::vector<std::shared_ptr<OrderBy>> order_ = {}, std::optional<size_t> limit_ = std::nullopt) :
+            tab_name(std::move(tab_name_)), set_clauses(std::move(set_clauses_)), conds(std::move(conds_)),
+            order(std::move(order_)), limit(limit_) {}
 };
 
 // 描述两个表之间连接关系的节点。
```

### `src/optimizer/planner.cpp`

```diff
diff --git a/src/optimizer/planner.cpp b/src/optimizer/planner.cpp
--- a/src/optimizer/planner.cpp
+++ b/src/optimizer/planner.cpp
@@ -393,6 +393,14 @@
             table_scan_executors =
                 std::make_shared<ScanPlan>(T_IndexScan, sm_manager_, x->tab_name, query->conds, index_col_names);
         }
+        if (!x->order.empty() || x->limit) {
+            std::vector<SortKey> keys;
+            for (const auto& ord : x->order) {
+                auto col = sm_manager_->db_.get_table(x->tab_name).get_col(ord->cols->col_name);
+                keys.emplace_back(TabCol{x->tab_name, col->name}, ord->orderby_dir == ast::OrderBy_DESC);
+            }
+            table_scan_executors = std::make_shared<SortPlan>(std::move(table_scan_executors), std::move(keys), x->limit);
+        }
 
         // 把扫描计划作为子节点，包进外层的 Delete 计划中
         plannerRoot = std::make_shared<DMLPlan>(T_Delete, table_scan_executors, x->tab_name,
@@ -411,6 +419,14 @@
         } else {                     // 命中索引 -> 索引扫描
             table_scan_executors =
                 std::make_shared<ScanPlan>(T_IndexScan, sm_manager_, x->tab_name, query->conds, index_col_names);
+        }
+        if (!x->order.empty() || x->limit) {
+            std::vector<SortKey> keys;
+            for (const auto& ord : x->order) {
+                auto col = sm_manager_->db_.get_table(x->tab_name).get_col(ord->cols->col_name);
+                keys.emplace_back(TabCol{x->tab_name, col->name}, ord->orderby_dir == ast::OrderBy_DESC);
+            }
+            table_scan_executors = std::make_shared<SortPlan>(std::move(table_scan_executors), std::move(keys), x->limit);
         }
 
         // 把扫描计划和 SET 赋值列表（query->set_clauses）一起包进 Update 计划
```

### `src/execution/execution_sort.h`

```diff
diff --git a/src/execution/execution_sort.h b/src/execution/execution_sort.h
--- a/src/execution/execution_sort.h
+++ b/src/execution/execution_sort.h
@@ -18,9 +18,15 @@
 class SortExecutor : public AbstractExecutor {
     using File = std::unique_ptr<std::FILE, decltype(&std::fclose)>;
 
+    struct MemRow {
+        std::shared_ptr<RmRecord> row;
+        Rid rid{};
+    };
+
     struct RunRow {
         size_t run;
         std::shared_ptr<RmRecord> row;
+        Rid rid{};
     };
 
     struct MergeOrder {
@@ -35,7 +41,7 @@
     std::vector<std::pair<ColMeta, bool>> keys_;
     std::optional<size_t> limit_;
     size_t emitted_ = 0;
-    std::vector<std::unique_ptr<RmRecord>> memory_;
+    std::vector<MemRow> memory_;
     std::vector<File> runs_;
     std::priority_queue<RunRow, std::vector<RunRow>, MergeOrder> merge_{MergeOrder{this}};
 
@@ -60,16 +66,20 @@
         return file;
     }
 
-    void write_row(std::FILE* file, const RmRecord& row) {
-        if (std::fwrite(row.data, tupleLen(), 1, file) != 1) {
+    void write_row(std::FILE* file, const RmRecord& row, const Rid& rid) {
+        if (std::fwrite(row.data, tupleLen(), 1, file) != 1 || std::fwrite(&rid, sizeof(Rid), 1, file) != 1) {
             throw UnixError();
         }
     }
 
     void read_head(size_t i) {
         auto row = std::make_shared<RmRecord>(tupleLen());
+        Rid rid{};
         if (std::fread(row->data, tupleLen(), 1, runs_[i].get()) == 1) {
-            merge_.push({i, std::move(row)});
+            if (std::fread(&rid, sizeof(Rid), 1, runs_[i].get()) != 1) {
+                throw UnixError();
+            }
+            merge_.push({i, std::move(row), rid});
         } else if (std::ferror(runs_[i].get())) {
             throw UnixError();
         }
@@ -88,7 +98,7 @@
         while (!merge_.empty()) {
             const auto row = merge_.top();
             merge_.pop();
-            write_row(output.get(), *row.row);
+            write_row(output.get(), *row.row, row.rid);
             read_head(row.run);
         }
         runs_.clear();
@@ -97,7 +107,7 @@
 
     void sort_memory() {
         std::stable_sort(memory_.begin(), memory_.end(), [this](const auto& a, const auto& b) {
-            return compare(*a, *b) < 0;
+            return compare(*a.row, *b.row) < 0;
         });
     }
 
@@ -105,7 +115,7 @@
         sort_memory();
         auto run = temp_run();
         for (const auto& row : memory_) {
-            write_row(run.get(), *row);
+            write_row(run.get(), *row.row, row.rid);
         }
         memory_.clear();
         runs_.push_back(std::move(run));
@@ -139,7 +149,7 @@
         // 结果超过内存预算时生成磁盘归并段，输出时每段只保留一行。
         const size_t max_rows = std::max<size_t>(1, 8 * 1024 * 1024 / (tupleLen() + sizeof(RmRecord) + sizeof(void*)));
         for (; !child_->is_end(); child_->nextTuple()) {
-            memory_.push_back(child_->Next());
+            memory_.push_back({std::shared_ptr<RmRecord>(child_->Next().release()), child_->rid()});
             if (memory_.size() == max_rows) {
                 spill();
             }
@@ -187,11 +197,16 @@
         if (keys_.empty()) {
             return child_->Next();
         }
-        return std::make_unique<RmRecord>(runs_.empty() ? *memory_[emitted_] : *merge_.top().row);
+        return std::make_unique<RmRecord>(runs_.empty() ? *memory_[emitted_].row : *merge_.top().row);
     }
 
     bool is_null(size_t column) const override { return keys_.empty() && child_->is_null(column); }
     size_t tupleLen() const override { return child_->tupleLen(); }
     const std::vector<ColMeta>& cols() const override { return child_->cols(); }
-    Rid &rid() override { return _abstract_rid; }
+    Rid &rid() override {
+        if (keys_.empty()) return child_->rid();
+        if (is_end()) return _abstract_rid;
+        _abstract_rid = runs_.empty() ? memory_[emitted_].rid : merge_.top().rid;
+        return _abstract_rid;
+    }
 };
```

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table t(id int, v int);
insert into t values(1, 30);
insert into t values(2, 10);
insert into t values(3, 20);
insert into t values(4, 40);
update t set v = 0 order by v asc limit 2;
select id, v from t order by id;
delete from t order by id desc limit 2;
select id, v from t order by id;
delete from t where v >= 0 limit 1;
select count(*) from t;
```

**结果核对（output.txt 增量）**

```text
--- 第 7 条 ---
| id | v |
| 1 | 30 |
| 2 | 0 |
| 3 | 0 |
| 4 | 40 |
--- 第 9 条 ---
| id | v |
| 1 | 30 |
| 2 | 0 |
--- 第 11 条 ---
| COUNT(*) |
| 1 |
```

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：74 SHOW COLUMNS 与 SHOW STATS](./74_SHOW_COLUMNS_与_SHOW_STATS.md) | [下一篇：76 LOAD DATA INFILE →](./76_LOAD_DATA_INFILE.md)
