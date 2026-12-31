# 81 SAVEPOINT 与局部回滚

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：80 LOAD DATA INFILE](./80_LOAD_DATA_INFILE.md) | [下一篇：82 静态检查点 →](./82_静态检查点.md)

| 项目 | 说明 |
| --- | --- |
| 所属模块 | 模块 7 · 事务与恢复 |
| 功能用途 | 在长事务中设置保存点并支持仅回滚到指定保存点或释放保存点，实现更细粒度的事务错误恢复。 |
| 相关已有功能 | 基线已支持 `BEGIN`、`COMMIT`、`ABORT`/`ROLLBACK` 整事务提交或全量回滚。 |
| 目标语法 | `SAVEPOINT s/ROLLBACK TO SAVEPOINT s/RELEASE SAVEPOINT s` |
| 本地实测 | 已通过 21 条本地 SQL 用例测试。 |

## 实现思路

- **切入点**：事务写集已经支持从尾部逆序撤销。
- **改动概览**：保存写集位置，回滚到保存点时只撤销其后的写入并继续持有事务锁。

## 改动文件与步骤

1. `src/parser/lex.l`。在词法分析中识别新增关键字或操作符记号。
2. `src/parser/yacc.y`。在语法规则中接纳新语句或子句并构造 AST 节点。
3. `src/parser/ast.h`。扩充语法树节点、枚举或语义值字段。
4. `src/optimizer/plan.h`。新增计划节点标签与 Plan 子类。
5. `src/execution/execution_manager.cpp`。分派新增 DDL/工具命令或调整结果输出。
6. `src/rmdb.cpp`。调整表锁范围或请求级执行流程。
7. `src/optimizer/optimizer.h`。配合该功能调整对应逻辑。
8. `src/recovery/log_recovery.cpp`。配合该功能调整对应逻辑。
9. `src/transaction/transaction.h`。配合该功能调整对应逻辑。
10. `src/transaction/transaction_manager.cpp`。配合该功能调整对应逻辑。
11. `src/transaction/transaction_manager.h`。配合该功能调整对应逻辑。

## 代码改动对照

### `src/parser/lex.l`

```diff
@@ -80,7 +80,10 @@
 "BEGIN" { return TXN_BEGIN; /* 开始事务。 */ }
 "COMMIT" { return TXN_COMMIT; /* 提交事务。 */ }
 "ABORT" { return TXN_ABORT; /* 中止事务。 */ }
-"ROLLBACK" { return TXN_ROLLBACK; /* 回滚事务。 */ }
+"ROLLBACK" { return TXN_ROLLBACK; }
+"SAVEPOINT" { return SAVEPOINT; }
+"RELEASE" { return RELEASE; }
+"TO" { return TO; /* 回滚事务。 */ }
 "TABLES" { return TABLES; /* 配合 SHOW 列出表。 */ }
 "CREATE" { return CREATE; /* 创建表或索引。 */ }
 "TABLE" { return TABLE; /* 指定操作对象是表。 */ }
```

### `src/parser/yacc.y`

```diff
@@ -32,6 +32,7 @@
 // 声明关键字记号。Flex 的规则返回这里定义的编号。
 %token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY
 WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY
+%token SAVEPOINT RELEASE TO
 // 声明双字符比较符、输入状态以及其余关键字。
 %token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT
 
@@ -122,6 +123,10 @@
         // 生成中止事务的节点。
         $$ = std::make_shared<TxnAbort>();
     }
+    | SAVEPOINT IDENTIFIER { $$ = std::make_shared<SavepointStmt>(SavepointAction::Create, $2); }
+    | TXN_ROLLBACK TO SAVEPOINT IDENTIFIER { $$ = std::make_shared<SavepointStmt>(SavepointAction::Rollback, $4); }
+    | RELEASE SAVEPOINT IDENTIFIER { $$ = std::make_shared<SavepointStmt>(SavepointAction::Release, $3);
+    }
     | TXN_ROLLBACK
     {
         // 生成回滚事务的节点。
```

### `src/parser/ast.h`

```diff
@@ -84,6 +84,12 @@
 struct TxnAbort : public TreeNode {
 };
 
+enum class SavepointAction { Create, Rollback, Release };
+struct SavepointStmt : public TreeNode {
+    SavepointAction action; std::string name;
+    SavepointStmt(SavepointAction a, std::string n) : action(a), name(std::move(n)) {}
+};
+
 // ROLLBACK 事务语句节点。
 struct TxnRollback : public TreeNode {
 };
```

### `src/optimizer/plan.h`

```diff
@@ -39,6 +39,7 @@
     T_Transaction_commit,
     T_Transaction_abort,
     T_Transaction_rollback,
+    T_Savepoint,
     T_SeqScan,
     T_IndexScan,
     T_NestLoop,
@@ -212,6 +213,7 @@
         // 析构管理命令计划并销毁它持有的表名。
         ~OtherPlan(){}
         std::string tab_name_;
+        ast::SavepointAction savepoint_action_ = ast::SavepointAction::Create;
 };
 
 class plannerInfo{
```

### `src/execution/execution_manager.cpp`

```diff
@@ -112,6 +112,18 @@
                 txn_mgr_->commit(context->txn_, context->log_mgr_);
                 break;
             }    
+            case T_Savepoint: {
+                auto* txn = context->txn_;
+                if (!txn->get_txn_mode()) throw RMDBError("SAVEPOINT requires an explicit transaction");
+                auto& pts = txn->savepoints;
+                if (x->savepoint_action_ == ast::SavepointAction::Create) { pts.emplace_back(x->tab_name_, txn->get_write_set()->size()); break; }
+                auto it = std::find_if(pts.rbegin(), pts.rend(), [&](const auto& pt){ return pt.first == x->tab_name_; });
+                if (it == pts.rend()) throw RMDBError("Unknown savepoint: " + x->tab_name_);
+                if (x->savepoint_action_ == ast::SavepointAction::Rollback) {
+                    txn_mgr_->undo_to(txn, context->log_mgr_, it->second); pts.erase(it.base(), pts.end());
+                } else { pts.erase(std::prev(it.base()), pts.end()); }
+                break;
+            }
             case T_Transaction_rollback:
             {
                 context->txn_ = txn_mgr_->get_transaction(*txn_id);
```

### `src/rmdb.cpp`

```diff
@@ -89,7 +89,7 @@
 void lock_statement(const ast::TreeNode& statement, Context* context) {
     constexpr int catalog_fd = -1;
     auto* txn = context->txn_;
-    if (dynamic_cast<const ast::TxnBegin*>(&statement) || dynamic_cast<const ast::TxnCommit*>(&statement) ||
+    if (dynamic_cast<const ast::SavepointStmt*>(&statement) || dynamic_cast<const ast::TxnBegin*>(&statement) || dynamic_cast<const ast::TxnCommit*>(&statement) ||
         dynamic_cast<const ast::TxnAbort*>(&statement) || dynamic_cast<const ast::TxnRollback*>(&statement)) {
         return;
     }
```

### `src/optimizer/optimizer.h`

```diff
@@ -54,6 +54,8 @@
         } else if (auto x = std::dynamic_pointer_cast<ast::TxnCommit>(query->parse)) {
             // commit;
             return std::make_shared<OtherPlan>(T_Transaction_commit, std::string());
+        } else if (auto x = std::dynamic_pointer_cast<ast::SavepointStmt>(query->parse)) {
+            auto p = std::make_shared<OtherPlan>(T_Savepoint, x->name); p->savepoint_action_ = x->action; return p;
         } else if (auto x = std::dynamic_pointer_cast<ast::TxnRollback>(query->parse)) {
             // rollback;
             return std::make_shared<OtherPlan>(T_Transaction_rollback, std::string());
```

### `src/recovery/log_recovery.cpp`

```diff
@@ -12,6 +12,8 @@
 
 #include <algorithm>
 #include <limits>
+#include <map>
+#include <tuple>
 #include <unordered_map>
 #include <unordered_set>
 
@@ -79,12 +81,18 @@
 
     // UNDO 阶段：逆序撤销崩溃时仍未提交事务的原始操作，并追加 CLR。
     std::unordered_set<txn_id_t> rolled_back;
+    using UndoKey = std::tuple<txn_id_t, std::string, page_id_t, int, Kind>;
+    std::map<UndoKey, size_t> compensated;
     for (size_t i = entries.size(); i > 0; --i) {
         const auto& entry = entries[i - 1];
-        if (!entry.is_data() || entry.is_clr() || finished.count(entry.txn) != 0 ||
-            !current_generation(entry.table, i - 1)) {
-            continue;
-        }
+        if (!entry.is_data() || finished.count(entry.txn) != 0 || !current_generation(entry.table, i - 1)) continue;
+        const auto orig = entry.kind == Kind::ClrInsert ? Kind::Delete :
+            entry.kind == Kind::ClrDelete ? Kind::Insert :
+            entry.kind == Kind::ClrUpdate ? Kind::Update : entry.kind;
+        const UndoKey key{entry.txn, entry.table, entry.rid.page_no, entry.rid.slot_no, orig};
+        if (entry.is_clr()) { ++compensated[key]; rolled_back.insert(entry.txn); continue; }
+        auto cit = compensated.find(key);
+        if (cit != compensated.end() && cit->second > 0) { --cit->second; continue; }
         auto fh_it = sm_manager_->fhs_.find(entry.table);
         if (fh_it == sm_manager_->fhs_.end()) {
             continue;
```

### `src/transaction/transaction.h`

```diff
@@ -16,6 +16,7 @@
 #include <string>
 #include <thread>
 #include <unordered_set>
+#include <vector>
 
 #include "txn_defs.h"
 
@@ -65,6 +66,7 @@
     inline void set_prev_lsn(lsn_t prev_lsn) { prev_lsn_ = prev_lsn; }
 
     // 返回事务写集，供提交时清理或回滚时撤销写入。
+    std::vector<std::pair<std::string, size_t>> savepoints;
     inline std::shared_ptr<std::deque<WriteRecord *>> get_write_set() { return write_set_; }  
     // 写入按执行顺序进入队尾，abort 从队尾开始撤销。
     inline void append_write_record(WriteRecord* write_record) { write_set_->push_back(write_record); }
```

### `src/transaction/transaction_manager.cpp`

```diff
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
@@ -44,6 +44,7 @@
 
     // 逆序撤销事务写入，清理事务资源并更新状态。
     void abort(Transaction* txn, LogManager* log_manager);
+    void undo_to(Transaction* txn, LogManager* log_manager, size_t keep);
 
     // 返回当前采用的并发控制模式。
     ConcurrencyMode get_concurrency_mode() { return concurrency_mode_; }
```

## 本地测试 SQL 与输出

### 阶段 1：SAVEPOINT 局部回滚并触发崩溃

```sql
create table t(id int, b bigint, x float, s char(8));
insert into t values(1, 3000000000, 1.0, 'abc');
insert into t values(3, -3000000001, 3.0, 'a_c');
insert into t values(5, 0, 3.0, 'zz');
savepoint absent;
create index t(id);
begin;
savepoint mark;
update t set s = 'changed' where id = 3;
delete from t where id = 1;
rollback to savepoint mark;
select id, s from t order by id;
release savepoint mark;
rollback to savepoint mark;
commit;
begin;
savepoint s;
update t set s = 'temp' where id = 3;
rollback to savepoint s;
insert into t values(99, 0, 0.0, 'lost');
```

**实测输出（output.txt）**

```text
--- 第 5 条 ---
failure
--- 第 12 条 ---
| id | s |
| 1 | abc |
| 3 | a_c |
| 5 | zz |
--- 第 14 条 ---
failure
```

> **环境说明**：在执行上一阶段 SQL 的同一客户端连接中发送 `crash`，等待 RMDB 立即退出。使用同一数据库目录重启 RMDB，再执行下一阶段以验证崩溃恢复。

### 阶段 2：崩溃重启后校验恢复一致性

```sql
select id, s from t order by id;
```

**实测输出（output.txt）**

```text
--- 第 1 条 ---
| id | s |
| 1 | abc |
| 3 | a_c |
| 5 | zz |
```

> **预期报错**：以上 `savepoint absent;`、`rollback to savepoint mark;` 均按预期返回 `failure` 或 `abort`。

---

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：80 LOAD DATA INFILE](./80_LOAD_DATA_INFILE.md) | [下一篇：82 静态检查点 →](./82_静态检查点.md)
