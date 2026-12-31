# 76 LOAD DATA INFILE

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：75 UPDATE / DELETE 支持 ORDER BY 与 LIMIT](./75_UPDATE_DELETE_支持_ORDER_BY_与_LIMIT.md) | [下一篇：77 SAVEPOINT 与局部回滚 →](./77_SAVEPOINT_与局部回滚.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 6 章 · 表管理、数据写入和诊断 |
| 补丁编号与难度 | `36.patch` （中频 · 难） |
| SQL 写法 | `LOAD DATA INFILE '...' INTO TABLE ...` |
| 验收记录 | 5 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：文件输入可以转换为一组待插入的记录。
- **代码变更**：解析文件字段并复用多行插入的类型和约束检查。
- **实现范围**：在数据库目录内使用带 .csv 后缀的文件。数据不含标题行，字段按列顺序排列。

## 代码文件修改顺序

1. `src/parser/lex.l`。识别 `LOAD`、`DATA` 和 `INFILE`，供导入语句使用。
2. `src/parser/yacc.y`。解析文件路径和目标表，并转化为带文件来源的插入节点。
3. `src/parser/ast.h`。在插入节点中保存文件名，使文件导入可沿用 INSERT 的入口。
4. `src/optimizer/plan.h`。让插入计划携带文件名，以便在执行时区分不同来源。
5. `src/optimizer/planner.cpp`。把源文件字段写入 DML 计划，保留目标表与文件的对应关系。
6. `src/portal.h`。检测文件来源后转交 CSV 装载入口，复用插入执行流程。
7. `src/execution/execution_manager.h`。声明 CSV 装载入口，让调用方可传入表名、文件名和事务上下文。
8. `src/execution/execution_manager.cpp`。校验并读取数据库目录中的 CSV，按目标列类型转换字段后交给批量插入。

## 完整代码 Diff

### `src/parser/lex.l`

```diff
diff --git a/src/parser/lex.l b/src/parser/lex.l
--- a/src/parser/lex.l
+++ b/src/parser/lex.l
@@ -86,7 +86,10 @@
 "TABLE" { return TABLE; /* 指定操作对象是表。 */ }
 "DROP" { return DROP; /* 删除表或索引。 */ }
 "DESC" { return DESC; /* 查看表结构，或在 ORDER BY 中表示降序。 */ }
-"INSERT" { return INSERT; /* 插入记录。 */ }
+"INSERT" { return INSERT; }
+"LOAD" { return LOAD; }
+"DATA" { return DATA; }
+"INFILE" { return INFILE; /* 插入记录。 */ }
 "INTO" { return INTO; /* 引出 INSERT 的目标表。 */ }
 "VALUES" { return VALUES; /* 引出待插入的值列表。 */ }
 "DELETE" { return DELETE; /* 删除记录。 */ }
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
+%token LOAD DATA INFILE
 // 声明双字符比较符、输入状态以及其余关键字。
 %token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT
 
@@ -179,6 +180,11 @@
         // 保留待插入的表名及一行的值列表。
         $$ = std::make_shared<InsertStmt>($3, $6);
     }
+    |   LOAD DATA INFILE VALUE_STRING INTO TABLE tbName
+    {
+        auto s = std::make_shared<InsertStmt>($7, std::vector<std::shared_ptr<Value>>{});
+        s->infile = std::move($4); $$ = std::move(s);
+    }
     |   DELETE FROM tbName optWhereClause
     {
         // 保留目标表名和可选的筛选条件。
```

### `src/parser/ast.h`

```diff
diff --git a/src/parser/ast.h b/src/parser/ast.h
--- a/src/parser/ast.h
+++ b/src/parser/ast.h
@@ -241,6 +241,7 @@
 // INSERT 语句节点。
 struct InsertStmt : public TreeNode {
     std::string tab_name;  // 接收新行的表名。
+    std::string infile;
     std::vector<std::shared_ptr<Value>> vals;  // VALUES 括号内按输入顺序排列的字面量。
 
     // 保存 INSERT 的目标表名及按顺序排列的待插入值。
```

### `src/analyze/analyze.cpp`

```diff
diff --git a/src/analyze/analyze.cpp b/src/analyze/analyze.cpp
--- a/src/analyze/analyze.cpp
+++ b/src/analyze/analyze.cpp
@@ -95,6 +95,7 @@
         get_clause(x->conds, query->conds);
         check_clause({x->tab_name}, query->conds);        
     } else if (auto x = std::dynamic_pointer_cast<ast::InsertStmt>(parse)) {
+        if (!x->infile.empty()) { query->parse = std::move(parse); return query; }
         // 处理insert 的values值
         for (auto &sv_val : x->vals) {
             query->values.push_back(convert_sv_value(sv_val));
```

### `src/optimizer/plan.h`

```diff
diff --git a/src/optimizer/plan.h b/src/optimizer/plan.h
--- a/src/optimizer/plan.h
+++ b/src/optimizer/plan.h
@@ -175,6 +175,8 @@
         std::shared_ptr<Plan> subplan_;
         std::string tab_name_;
         std::vector<Value> values_;
+        std::vector<std::vector<Value>> rows_;
+        std::string infile_;
         std::vector<Condition> conds_;
         std::vector<SetClause> set_clauses_;
 };
```

### `src/optimizer/planner.cpp`

```diff
diff --git a/src/optimizer/planner.cpp b/src/optimizer/planner.cpp
--- a/src/optimizer/planner.cpp
+++ b/src/optimizer/planner.cpp
@@ -375,8 +375,9 @@
     // ==================== 2. DML 语句（数据的增删改查） ====================
     } else if (auto x = std::dynamic_pointer_cast<ast::InsertStmt>(query->parse)) {
         // INSERT：不需要扫描子计划，直接把待插入的 query->values 交给 DMLPlan
-        plannerRoot = std::make_shared<DMLPlan>(T_Insert, std::shared_ptr<Plan>(), x->tab_name,
-                                                query->values, std::vector<Condition>(), std::vector<SetClause>());
+        auto ins = std::make_shared<DMLPlan>(T_Insert, nullptr, x->tab_name,
+                                                query->values, std::vector<Condition>{}, std::vector<SetClause>{});
+        ins->infile_ = x->infile; plannerRoot = std::move(ins);
 
     } else if (auto x = std::dynamic_pointer_cast<ast::DeleteStmt>(query->parse)) {
         // DELETE：先决定底层怎么扫描出要删除的行，再套上删除计划
```

### `src/portal.h`

```diff
diff --git a/src/portal.h b/src/portal.h
--- a/src/portal.h
+++ b/src/portal.h
@@ -108,6 +108,7 @@
 
                 case T_Insert:
                 {
+                    if (!x->infile_.empty()) return std::make_shared<PortalStmt>(PORTAL_DML_WITHOUT_SELECT, std::vector<TabCol>(), nullptr, plan);
                     std::unique_ptr<AbstractExecutor> root =
                             std::make_unique<InsertExecutor>(sm_manager_, x->tab_name_, x->values_, context);
             
@@ -137,7 +138,9 @@
 
             case PORTAL_DML_WITHOUT_SELECT:
             {
-                ql->run_dml(std::move(portal->root));
+                auto dml = std::dynamic_pointer_cast<DMLPlan>(portal->plan);
+                if (dml && dml->tag == T_Insert && !dml->infile_.empty()) ql->load_csv(dml->tab_name_, dml->infile_, context);
+                else                 ql->run_dml(std::move(portal->root));
                 break;
             }
             // DDL 保留原计划，由 QlManager 分派建表、删表等系统管理操作。
```

### `src/execution/execution_manager.cpp`

```diff
diff --git a/src/execution/execution_manager.cpp b/src/execution/execution_manager.cpp
--- a/src/execution/execution_manager.cpp
+++ b/src/execution/execution_manager.cpp
@@ -11,6 +11,13 @@
 #include "execution_manager.h"
 
 #include <cstring>
+#include <cctype>
+#include <cmath>
+#include <cstdlib>
+#include <cerrno>
+#include <cstdint>
+#include <fcntl.h>
+#include <unistd.h>
 
 #include "executor_delete.h"
 #include "executor_index_scan.h"
@@ -213,6 +220,73 @@
 
 // 执行DML语句
 void QlManager::run_dml(std::unique_ptr<AbstractExecutor> exec){
-    // DML 算子的一次 Next 会处理整批目标记录，因此在这里调用一次。
     exec->Next();
 }
+
+void QlManager::insert_rows(const std::string& table, std::vector<std::vector<Value>> rows, Context* context) {
+    auto* txn = context->txn_;
+    const auto before = txn->get_write_set()->size();
+    try {
+        for (auto& row : rows) {
+            InsertExecutor insert(sm_manager_, table, std::move(row), context);
+            insert.Next();
+        }
+    } catch (const RMDBError&) {
+        txn_mgr_->undo_to(txn, context->log_mgr_, before);
+        throw;
+    }
+}
+
+void QlManager::load_csv(const std::string& table, const std::string& filename, Context* context) {
+    if (filename.size() < 5 || filename.substr(filename.size() - 4) != ".csv" || filename.front() == '.' ||
+        filename.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-") != std::string::npos)
+        throw RMDBError("LOAD requires a CSV filename in the database directory");
+    int fd = ::open(filename.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
+    if (fd < 0) throw RMDBError("Cannot open CSV file");
+    auto file = std::unique_ptr<FILE, decltype(&std::fclose)>(::fdopen(fd, "r"), &std::fclose);
+    if (!file) { ::close(fd); throw RMDBError("Cannot open CSV stream"); }
+    const auto& columns = sm_manager_->db_.get_table(table).cols;
+    std::vector<std::vector<Value>> rows;
+    std::vector<std::string> fields;
+    std::string field;
+    bool quoted = false, closed_quote = false, has_input = false;
+    auto add_row = [&] {
+        fields.push_back(std::move(field)); field.clear();
+        if (fields.size() != columns.size()) throw InvalidValueCountError();
+        auto& row = rows.emplace_back();
+        for (size_t i = 0; i < fields.size(); ++i) {
+            auto& v = row.emplace_back(); const auto& txt = fields[i]; auto t = columns[i].type;
+            if (t == TYPE_STRING || t == TYPE_DATETIME) v.set_str(txt);
+            else if (t == TYPE_FLOAT) {
+                char* end = nullptr; errno = 0; double d = std::strtod(txt.c_str(), &end);
+                if (end != txt.c_str() + txt.size() || errno == ERANGE || !std::isfinite(d)) throw RMDBError("Invalid CSV number");
+                v.set_float(static_cast<float>(d));
+            } else {
+                if (txt.empty() || std::isspace(static_cast<unsigned char>(txt.front()))) throw RMDBError("Invalid CSV integer");
+                char* end = nullptr; errno = 0; long long n = std::strtoll(txt.c_str(), &end, 10);
+                if (errno == ERANGE || end != txt.c_str() + txt.size()) throw RMDBError("Invalid CSV integer");
+                if (n >= INT32_MIN && n <= INT32_MAX) v.set_int(static_cast<int>(n)); else v.set_bigint(static_cast<std::int64_t>(n));
+            }
+        }
+        fields.clear(); closed_quote = false; has_input = false;
+    };
+    for (int ch; (ch = std::fgetc(file.get())) != EOF;) {
+        has_input = true;
+        if (quoted) {
+            if (ch != '"') { field.push_back(ch); continue; }
+            int nx = std::fgetc(file.get());
+            if (nx == '"') { field.push_back('"'); continue; }
+            if (nx != EOF) std::ungetc(nx, file.get());
+            quoted = false; closed_quote = true;
+        } else if (ch == '\r' || ch == '\n') {
+            if (ch == '\r') { int nx = std::fgetc(file.get()); if (nx != '\n' && nx != EOF) std::ungetc(nx, file.get()); }
+            add_row();
+        } else if (ch == ',') { fields.push_back(std::move(field)); field.clear(); closed_quote = false; }
+        else if (!closed_quote && ch == '"' && field.empty()) quoted = true;
+        else if (!closed_quote && ch != '"') field.push_back(ch);
+        else throw RMDBError("Invalid CSV quoting");
+    }
+    if (std::ferror(file.get()) || quoted) throw RMDBError("Incomplete CSV input");
+    if (has_input) add_row();
+    insert_rows(table, std::move(rows), context);
+}
```

### `src/execution/execution_manager.h`

```diff
diff --git a/src/execution/execution_manager.h b/src/execution/execution_manager.h
--- a/src/execution/execution_manager.h
+++ b/src/execution/execution_manager.h
@@ -46,4 +46,6 @@
 
     // 调用写入算子执行 INSERT、UPDATE 或 DELETE。
     void run_dml(std::unique_ptr<AbstractExecutor> exec);
+    void insert_rows(const std::string& table, std::vector<std::vector<Value>> rows, Context* context);
+    void load_csv(const std::string& table, const std::string& filename, Context* context);
 };
```

### `src/transaction/transaction_manager.cpp`

```diff
diff --git a/src/transaction/transaction_manager.cpp b/src/transaction/transaction_manager.cpp
--- a/src/transaction/transaction_manager.cpp
+++ b/src/transaction/transaction_manager.cpp
@@ -80,10 +80,17 @@
         return;
     }
 
+    undo_to(txn, log_manager, 0);
+    if (log_manager != nullptr) log_manager->log_abort(txn->get_transaction_id());
+    unlock_transaction(txn, lock_manager_);
+    txn->set_state(TransactionState::ABORTED);
+}
+
+void TransactionManager::undo_to(Transaction* txn, LogManager* log_manager, size_t keep) {
     const txn_id_t txn_id = txn->get_transaction_id();
     auto write_set = txn->get_write_set();
 
-    while (!write_set->empty()) {
+    while (write_set->size() > keep) {
         // 最后一次修改最先撤销，先写 CLR 再修改物理页。
         auto* write = write_set->back();
         const auto& table_name = write->GetTableName();
@@ -130,9 +137,4 @@
         delete write;
     }
 
-    if (log_manager != nullptr) {
-        log_manager->log_abort(txn_id);
-    }
-    unlock_transaction(txn, lock_manager_);
-    txn->set_state(TransactionState::ABORTED);
 }
```

### `src/transaction/transaction_manager.h`

```diff
diff --git a/src/transaction/transaction_manager.h b/src/transaction/transaction_manager.h
--- a/src/transaction/transaction_manager.h
+++ b/src/transaction/transaction_manager.h
@@ -44,6 +44,7 @@
 
     // 逆序撤销事务写入，清理事务资源并更新状态。
     void abort(Transaction* txn, LogManager* log_manager);
+    void undo_to(Transaction* txn, LogManager* log_manager, size_t keep);
 
     // 返回当前采用的并发控制模式。
     ConcurrencyMode get_concurrency_mode() { return concurrency_mode_; }
```

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table imp(id int, s char(8));
load data infile 'input.csv' into table imp;
select id, s from imp order by id;
load data infile 'bad.csv' into table imp;
select count(*) from imp;
```

**结果核对（output.txt 增量）**

```text
--- 第 3 条 ---
| id | s |
| 1 | a,b |
| 2 | x"y |
--- 第 4 条 ---
failure
--- 第 5 条 ---
| COUNT(*) |
| 2 |
```

> **预期失败**：以上 `load data infile 'bad.csv' into table imp;` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：75 UPDATE / DELETE 支持 ORDER BY 与 LIMIT](./75_UPDATE_DELETE_支持_ORDER_BY_与_LIMIT.md) | [下一篇：77 SAVEPOINT 与局部回滚 →](./77_SAVEPOINT_与局部回滚.md)
