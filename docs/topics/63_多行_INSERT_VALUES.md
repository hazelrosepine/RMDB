# 63 多行 INSERT VALUES

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：62 TRUNCATE TABLE](./62_TRUNCATE_TABLE.md) | [下一篇：64 指定列 INSERT →](./64_指定列_INSERT.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 6 章 · 表管理、数据写入和诊断 |
| 补丁编号与难度 | `26.patch` （高频 · 易） |
| SQL 写法 | `INSERT INTO ... VALUES (...), (...)` |
| 验收记录 | 6 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：多行写入应保持一条语句的原子性。
- **代码变更**：依次复用插入算子，失败时撤销本条语句已追加到写集的修改。

## 代码文件修改顺序

1. `src/parser/yacc.y`。把逗号分隔的多组 VALUES 解析为行列表，保存一条语句的全部输入。
2. `src/parser/ast.h`。在插入节点与解析语义值中提供多行容器，并预留目标列列表。
3. `src/analyze/analyze.h`。在查询结果中保存多行已转换的值，供 DML 计划传递。
4. `src/analyze/analyze.cpp`。按目标表逐行校验字段数并转换字面量，提前发现不合规格的输入。
5. `src/optimizer/plan.h`。扩展插入计划以保存多行数据，使各行属于同一条执行请求。
6. `src/optimizer/planner.cpp`。将分析后的行列表移交给同一个插入计划。
7. `src/portal.h`。把插入请求交给批量插入入口，使一条多行语句可以整批处理。
8. `src/execution/execution_manager.h`。声明批量插入接口，供执行入口调用。
9. `src/execution/execution_manager.cpp`。逐行复用插入算子，并在某行失败时按本语句起始写集位置撤销已写入的行。

## 完整代码 Diff

### `src/parser/yacc.y`

```diff
diff --git a/src/parser/yacc.y b/src/parser/yacc.y
--- a/src/parser/yacc.y
+++ b/src/parser/yacc.y
@@ -50,6 +50,7 @@
 %type <sv_expr> expr
 %type <sv_val> value
 %type <sv_vals> valueList
+%type <sv_rows> insertRows
 %type <sv_str> tbName colName
 %type <sv_strs> tableList colNameList
 %type <sv_col> col
@@ -174,10 +175,10 @@
 
 /* 解析增删改查，收集各语句的表名、值、赋值、筛选及查询子句。 */
 dml:
-        INSERT INTO tbName VALUES '(' valueList ')'
+        INSERT INTO tbName VALUES insertRows
     {
         // 保留待插入的表名及一行的值列表。
-        $$ = std::make_shared<InsertStmt>($3, $6);
+        auto s = std::make_shared<InsertStmt>($3, $5.front()); s->rows = std::move($5); $$ = std::move(s);
     }
     |   DELETE FROM tbName optWhereClause
     {
@@ -289,6 +290,12 @@
     |   FLOAT
     {
         $$ = std::make_shared<TypeLen>(SV_TYPE_FLOAT, sizeof(float));
+    }
+    ;
+
+insertRows:
+        '(' valueList ')' { $$ = {$2}; }
+    |   insertRows ',' '(' valueList ')' { $$ = std::move($1); $$.push_back(std::move($4));
     }
     ;
```

### `src/parser/ast.h`

```diff
diff --git a/src/parser/ast.h b/src/parser/ast.h
--- a/src/parser/ast.h
+++ b/src/parser/ast.h
@@ -242,6 +242,7 @@
 struct InsertStmt : public TreeNode {
     std::string tab_name;  // 接收新行的表名。
     std::vector<std::shared_ptr<Value>> vals;  // VALUES 括号内按输入顺序排列的字面量。
+    std::vector<std::vector<std::shared_ptr<Value>>> rows;
 
     // 保存 INSERT 的目标表名及按顺序排列的待插入值。
     InsertStmt(std::string tab_name_, std::vector<std::shared_ptr<Value>> vals_) :
@@ -344,6 +345,8 @@
     std::shared_ptr<Value> sv_val;  // 单个字面量节点。
     std::vector<std::shared_ptr<Value>> sv_vals;  // INSERT 语句的字面量列表。
 
+    std::vector<std::vector<std::shared_ptr<Value>>> sv_rows;
+
     std::shared_ptr<Col> sv_col;  // 单个列引用，也用于保存聚合参数。
     std::vector<std::shared_ptr<Col>> sv_cols;  // SELECT 的输出列列表。
```

### `src/analyze/analyze.h`

```diff
diff --git a/src/analyze/analyze.h b/src/analyze/analyze.h
--- a/src/analyze/analyze.h
+++ b/src/analyze/analyze.h
@@ -42,6 +42,7 @@
     std::vector<SetClause> set_clauses;
     //insert 的values值
     std::vector<Value> values;
+    std::vector<std::vector<Value>> rows;
 
     // 构造一个空的查询分析结果，供 Analyze 填充。
     Query(){}
```

### `src/analyze/analyze.cpp`

```diff
diff --git a/src/analyze/analyze.cpp b/src/analyze/analyze.cpp
--- a/src/analyze/analyze.cpp
+++ b/src/analyze/analyze.cpp
@@ -95,9 +95,12 @@
         get_clause(x->conds, query->conds);
         check_clause({x->tab_name}, query->conds);        
     } else if (auto x = std::dynamic_pointer_cast<ast::InsertStmt>(parse)) {
+        const auto& tab = sm_manager_->db_.get_table(x->tab_name);
         // 处理insert 的values值
-        for (auto &sv_val : x->vals) {
-            query->values.push_back(convert_sv_value(sv_val));
+        for (const auto &r : x->rows) {
+            if (r.size() != tab.cols.size()) throw InvalidValueCountError();
+            auto& out =             query->rows.emplace_back();
+            for (const auto& v : r) out.push_back(convert_sv_value(v));
         }
     } else {
         // do nothing
```

### `src/optimizer/plan.h`

```diff
diff --git a/src/optimizer/plan.h b/src/optimizer/plan.h
--- a/src/optimizer/plan.h
+++ b/src/optimizer/plan.h
@@ -175,6 +175,7 @@
         std::shared_ptr<Plan> subplan_;
         std::string tab_name_;
         std::vector<Value> values_;
+        std::vector<std::vector<Value>> rows_;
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
+                                                std::vector<Value>{}, std::vector<Condition>{}, std::vector<SetClause>{});
+        ins->rows_ = std::move(query->rows); plannerRoot = std::move(ins);
 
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
+                    if (!x->rows_.empty()) return std::make_shared<PortalStmt>(PORTAL_DML_WITHOUT_SELECT, std::vector<TabCol>(), nullptr, plan);
                     std::unique_ptr<AbstractExecutor> root =
                             std::make_unique<InsertExecutor>(sm_manager_, x->tab_name_, x->values_, context);
             
@@ -137,7 +138,9 @@
 
             case PORTAL_DML_WITHOUT_SELECT:
             {
-                ql->run_dml(std::move(portal->root));
+                auto dml = std::dynamic_pointer_cast<DMLPlan>(portal->plan);
+                if (dml && dml->tag == T_Insert) ql->insert_rows(dml->tab_name_, std::move(dml->rows_), context);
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
@@ -213,6 +213,19 @@
 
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
```

### `src/execution/execution_manager.h`

```diff
diff --git a/src/execution/execution_manager.h b/src/execution/execution_manager.h
--- a/src/execution/execution_manager.h
+++ b/src/execution/execution_manager.h
@@ -46,4 +46,5 @@
 
     // 调用写入算子执行 INSERT、UPDATE 或 DELETE。
     void run_dml(std::unique_ptr<AbstractExecutor> exec);
+    void insert_rows(const std::string& table, std::vector<std::vector<Value>> rows, Context* context);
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
create table m(id int, s char(8));
insert into m values(1, 'a'),(2, 'b'),(3, 'c');
select id, s from m order by id;
create index m(id);
insert into m values(4, 'd'),(1, 'dup');
select count(*) from m;
```

**结果核对（output.txt 增量）**

```text
--- 第 3 条 ---
| id | s |
| 1 | a |
| 2 | b |
| 3 | c |
--- 第 5 条 ---
failure
--- 第 6 条 ---
| COUNT(*) |
| 3 |
```

> **预期失败**：以上 `insert into m values(4, 'd'),(1, 'dup');` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：62 TRUNCATE TABLE](./62_TRUNCATE_TABLE.md) | [下一篇：64 指定列 INSERT →](./64_指定列_INSERT.md)
