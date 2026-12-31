# 69 INSERT INTO SELECT

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：68 EXPLAIN 查询计划](./68_EXPLAIN_查询计划.md) | [下一篇：70 CREATE TABLE AS SELECT（CTAS） →](./70_CREATE_TABLE_AS_SELECT_CTAS.md)

| 项目 | 说明 |
| --- | --- |
| 所属模块 | 模块 6 · 表管理、数据写入和诊断 |
| 功能用途 | 将一条 `SELECT` 查询的结果直接批量写入目标表，常用于表间数据迁移与汇总落表。 |
| 相关已有功能 | 基线 `INSERT` 仅支持字面量 `VALUES`，不支持从 `SELECT` 子查询读取数据源。 |
| 目标语法 | `INSERT INTO ... SELECT ... FROM ...` |
| 本地实测 | 已通过 8 条本地 SQL 用例测试。 |

## 实现思路

- **切入点**：读写同一张表时，直接边读边写可能重复读取本语句插入的行。
- **改动概览**：先物化 SELECT 结果、检查列类型，再使用多行插入路径完成写入。
- **边界说明**：示例按目标表列顺序插入，SELECT 结果需要对应相同的数据类型。

## 改动文件与步骤

1. `src/rmdb.cpp`。递归锁定 SELECT 来源，使读侧和目标表写入同属当前事务。
2. `src/parser/yacc.y`。把 INSERT 后的集合查询保存为读取来源，用于替代字面量行列表。
3. `src/parser/ast.h`。给插入语法树增加可选查询来源，以便计划阶段独立规划它。
4. `src/analyze/analyze.cpp`。保留带查询来源的 INSERT，跳过只适用于 VALUES 的行值分析。
5. `src/optimizer/planner.cpp`。分析并规划来源查询，将其执行子计划挂到插入计划。
6. `src/portal.h`。为带来源计划的 INSERT 构造读侧算子，并交给物化写入入口。
7. `src/execution/execution_manager.h`。声明接收来源算子的写入接口，供启动入口分派。
8. `src/execution/execution_manager.cpp`。检查源列与目标列的数量和类型，读完并物化所有结果后再调用多行插入。

## 代码改动对照

### `src/parser/yacc.y`

```diff
@@ -42,7 +42,7 @@
 %token <sv_float> VALUE_FLOAT
 
 // 给各条语法规则的结果指定 ast::SemValue 字段，例如 value 的 $$ 对应 sv_val。
-%type <sv_node> stmt dbStmt ddl dml txnStmt
+%type <sv_node> stmt dbStmt ddl dml txnStmt selectStmt
 %type <sv_field> field
 %type <sv_fields> fieldList
 %type <sv_type_len> type
@@ -179,6 +179,11 @@
         // 保留待插入的表名及一行的值列表。
         $$ = std::make_shared<InsertStmt>($3, $6);
     }
+    |   INSERT INTO tbName selectStmt
+    {
+        auto s = std::make_shared<InsertStmt>($3, std::vector<std::shared_ptr<Value>>{});
+        s->source = std::move($4); $$ = std::move(s);
+    }
     |   DELETE FROM tbName optWhereClause
     {
         // 保留目标表名和可选的筛选条件。
@@ -189,7 +194,10 @@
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
```

### `src/parser/ast.h`

```diff
@@ -242,6 +242,7 @@
 struct InsertStmt : public TreeNode {
     std::string tab_name;  // 接收新行的表名。
     std::vector<std::shared_ptr<Value>> vals;  // VALUES 括号内按输入顺序排列的字面量。
+    std::shared_ptr<TreeNode> source;
 
     // 保存 INSERT 的目标表名及按顺序排列的待插入值。
     InsertStmt(std::string tab_name_, std::vector<std::shared_ptr<Value>> vals_) :
```

### `src/analyze/analyze.cpp`

```diff
@@ -95,6 +95,7 @@
         get_clause(x->conds, query->conds);
         check_clause({x->tab_name}, query->conds);        
     } else if (auto x = std::dynamic_pointer_cast<ast::InsertStmt>(parse)) {
+        if (x->source) { query->parse = std::move(parse); return query; }
         // 处理insert 的values值
         for (auto &sv_val : x->vals) {
             query->values.push_back(convert_sv_value(sv_val));
```

### `src/optimizer/plan.h`

```diff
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
@@ -375,8 +375,13 @@
     // ==================== 2. DML 语句（数据的增删改查） ====================
     } else if (auto x = std::dynamic_pointer_cast<ast::InsertStmt>(query->parse)) {
         // INSERT：不需要扫描子计划，直接把待插入的 query->values 交给 DMLPlan
-        plannerRoot = std::make_shared<DMLPlan>(T_Insert, std::shared_ptr<Plan>(), x->tab_name,
-                                                query->values, std::vector<Condition>(), std::vector<SetClause>());
+        auto ins = std::make_shared<DMLPlan>(T_Insert, nullptr, x->tab_name,
+                                                query->values, std::vector<Condition>{}, std::vector<SetClause>{});
+        if (x->source) {
+            auto sq = Analyze(sm_manager_).do_analyze(x->source);
+            ins->subplan_ = std::dynamic_pointer_cast<DMLPlan>(do_planner(std::move(sq), context))->subplan_;
+        }
+        plannerRoot = std::move(ins);
 
     } else if (auto x = std::dynamic_pointer_cast<ast::DeleteStmt>(query->parse)) {
         // DELETE：先决定底层怎么扫描出要删除的行，再套上删除计划
```

### `src/portal.h`

```diff
@@ -108,6 +108,7 @@
 
                 case T_Insert:
                 {
+                    if (x->subplan_) return std::make_shared<PortalStmt>(PORTAL_DML_WITHOUT_SELECT, std::vector<TabCol>(), nullptr, plan);
                     std::unique_ptr<AbstractExecutor> root =
                             std::make_unique<InsertExecutor>(sm_manager_, x->tab_name_, x->values_, context);
             
@@ -137,7 +138,10 @@
 
             case PORTAL_DML_WITHOUT_SELECT:
             {
-                ql->run_dml(std::move(portal->root));
+                auto dml = std::dynamic_pointer_cast<DMLPlan>(portal->plan);
+                if (dml && dml->tag == T_Insert && dml->subplan_)
+                    ql->materialize_rows(dml->tab_name_, convert_plan_executor(dml->subplan_, context), context);
+                else                 ql->run_dml(std::move(portal->root));
                 break;
             }
             // DDL 保留原计划，由 QlManager 分派建表、删表等系统管理操作。
```

### `src/execution/executor_insert.h`

```diff
@@ -44,8 +44,7 @@
         for (size_t i = 0; i < values_.size(); i++) {
             auto &col = tab_.cols[i];
             auto &val = values_[i];
-            val.coerce_for_assignment(col.type);
-            val.init_raw(col.len);
+            if (!val.raw) { val.coerce_for_assignment(col.type); val.init_raw(col.len); }
             memcpy(rec.data + col.offset, val.raw->data, col.len);
         }
         Transaction* txn = context_ == nullptr ? nullptr : context_->txn_;
```

### `src/execution/execution_manager.cpp`

```diff
@@ -213,6 +213,38 @@
 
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
+void QlManager::materialize_rows(const std::string& table, std::unique_ptr<AbstractExecutor> src, Context* context) {
+    const auto& target = sm_manager_->db_.get_table(table).cols;
+    if (target.size() != src->cols().size()) throw InvalidValueCountError();
+    std::vector<std::vector<Value>> rows;
+    for (src->beginTuple(); !src->is_end(); src->nextTuple()) {
+        auto in = src->Next(); auto& row = rows.emplace_back();
+        for (size_t i = 0; i < target.size(); ++i) {
+            const auto& f = src->cols()[i]; const auto& t = target[i];
+            if (src->is_null(i)) throw RMDBError("INSERT SELECT cannot store NULL");
+            if (f.type != t.type) throw IncompatibleTypeError(coltype2str(t.type), coltype2str(f.type));
+            auto& v = row.emplace_back(); v.type = t.type;
+            const char* p = in->data + f.offset;
+            if (f.type == TYPE_STRING) { std::string_view sv(p, f.len); v.set_str(std::string(sv.substr(0, sv.find('\0')))); v.init_raw(t.len); }
+            else { v.raw = std::make_shared<RmRecord>(t.len); std::memcpy(v.raw->data, p, t.len); }
+        }
+    }
+    insert_rows(table, std::move(rows), context);
+}
```

### `src/execution/execution_manager.h`

```diff
@@ -46,4 +46,6 @@
 
     // 调用写入算子执行 INSERT、UPDATE 或 DELETE。
     void run_dml(std::unique_ptr<AbstractExecutor> exec);
+    void insert_rows(const std::string& table, std::vector<std::vector<Value>> rows, Context* context);
+    void materialize_rows(const std::string& table, std::unique_ptr<AbstractExecutor> src, Context* context);
 };
```

### `src/rmdb.cpp`

```diff
@@ -109,6 +109,7 @@
             lock_manager->lock_shared_on_table(txn, table_fd(table));
         }
     } else if (const auto* insert = dynamic_cast<const ast::InsertStmt*>(&statement)) {
+        if (insert->source) lock_statement(*insert->source, context);
         lock_manager->lock_IX_on_table(txn, table_fd(insert->tab_name));
     } else if (const auto* update = dynamic_cast<const ast::UpdateStmt*>(&statement)) {
         lock_manager->lock_IX_on_table(txn, table_fd(update->tab_name));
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

### 测试用例

```sql
create table t(id int, b bigint, x float, s char(8));
insert into t values(1, 3000000000, 1.0, 'abc');
insert into t values(3, -3000000001, 3.0, 'a_c');
insert into t values(5, 0, 3.0, 'zz');
create table dst(id int, s char(8));
insert into dst select id, s from t where id >= 3;
select id, s from dst order by id;
insert into dst select id from t;
```

**实测输出（output.txt）**

```text
--- 第 7 条 ---
| id | s |
| 3 | a_c |
| 5 | zz |
--- 第 8 条 ---
failure
```

> **预期报错**：以上 `insert into dst select id from t;` 均按预期返回 `failure` 或 `abort`。

---

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：68 EXPLAIN 查询计划](./68_EXPLAIN_查询计划.md) | [下一篇：70 CREATE TABLE AS SELECT（CTAS） →](./70_CREATE_TABLE_AS_SELECT_CTAS.md)
