# 67 INSERT IGNORE 与 REPLACE INTO

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：66 指定列 INSERT](./66_指定列_INSERT.md) | [下一篇：68 EXPLAIN 查询计划 →](./68_EXPLAIN_查询计划.md)

| 项目 | 说明 |
| --- | --- |
| 所属模块 | 模块 6 · 表管理、数据写入和诊断 |
| 功能用途 | 写入遇到唯一键或主键冲突时，`INSERT IGNORE` 静默跳过冲突行，`REPLACE INTO` 删除旧行后替换为新行。 |
| 相关已有功能 | 基线普通 `INSERT` 无冲突处理策略，唯一索引/主键冲突时会直接报错中止。 |
| 目标语法 | `INSERT IGNORE INTO ... / REPLACE INTO ...` |
| 关联特性 | INSERT VALUES / 唯一索引 |
| 本地实测 | 已通过 28 条本地 SQL 用例测试。 |

## 实现思路

- **切入点**：遇到唯一键冲突时，分别需要跳过新行或删除所有冲突旧行后写入新行。
- **改动概览**：沿用已有唯一索引、插入和删除算子。REPLACE 持表级排他锁，按 RID 合并冲突，写集保留完整的变更顺序。
- **边界说明**：两种语句支持一行或多行完整 VALUES。IGNORE 只跳过唯一键冲突，列数、类型和值长度错误仍报错。REPLACE 在无唯一索引时直接插入。

## 改动文件与步骤

1. `src/parser/lex.l`。识别 IGNORE 和 REPLACE。
2. `src/parser/yacc.y`。识别两类语句及多行 VALUES。
3. `src/parser/ast.h`。在 INSERT 节点记录写入模式与输入行。
4. `src/parser/ast_printer.h`。按模式和行顺序打印语法树。
5. `src/rmdb.cpp`。用目标表排他锁保护 REPLACE 的查重、删除和插入阶段。
6. `src/analyze/analyze.h`。在 Query 保存转换后的多行值。
7. `src/analyze/analyze.cpp`。逐行转换字面量。
8. `src/optimizer/plan.h`。将输入行和写入模式传入 DML 计划。
9. `src/optimizer/planner.cpp`。规划时保留对应的写入模式。
10. `src/portal.h`。把模式与输入行交给原有插入执行入口。
11. `src/execution/executor_insert.h`。预检整批数据，按唯一索引定位冲突并复用删除和插入路径。
12. `src/execution/execution_manager.h`。让 DML 执行入口接收当前上下文。
13. `src/execution/execution_manager.cpp`。失败时只撤销本条冲突处理语句的写入。
14. `src/transaction/transaction_manager.h`。声明保留既有写集的回滚入口。
15. `src/transaction/transaction_manager.cpp`。按写集逆序撤销语句变更并记录补偿日志。

## 代码改动对照

### `src/parser/lex.l`

```diff
@@ -87,6 +87,8 @@
 "DROP" { return DROP; /* 删除表或索引。 */ }
 "DESC" { return DESC; /* 查看表结构，或在 ORDER BY 中表示降序。 */ }
 "INSERT" { return INSERT; /* 插入记录。 */ }
+"IGNORE" { yylval->sv_str = yytext; return IGNORE; }
+"REPLACE" { yylval->sv_str = yytext; return REPLACE; }
 "INTO" { return INTO; /* 引出 INSERT 的目标表。 */ }
 "VALUES" { return VALUES; /* 引出待插入的值列表。 */ }
 "DELETE" { return DELETE; /* 删除记录。 */ }
```

### `src/parser/yacc.y`

```diff
@@ -36,7 +36,7 @@
 %token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT
 
 // 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。
-%token <sv_str> IDENTIFIER VALUE_STRING
+%token <sv_str> IDENTIFIER VALUE_STRING IGNORE REPLACE
 %token <sv_int> VALUE_INT
 %token <sv_bigint> VALUE_BIGINT
 %token <sv_float> VALUE_FLOAT
@@ -50,7 +50,8 @@
 %type <sv_expr> expr
 %type <sv_val> value
 %type <sv_vals> valueList
-%type <sv_str> tbName colName
+%type <sv_insert_rows> insertRows
+%type <sv_str> tbName colName identifier
 %type <sv_strs> tableList colNameList
 %type <sv_col> col
 %type <sv_cols> colList selector
@@ -177,7 +178,15 @@
         INSERT INTO tbName VALUES '(' valueList ')'
     {
         // 保留待插入的表名及一行的值列表。
-        $$ = std::make_shared<InsertStmt>($3, $6);
+        $$ = std::make_shared<InsertStmt>(std::move($3), InsertRows{std::move($6)});
+    }
+    |   INSERT IGNORE INTO tbName VALUES insertRows
+    {
+        $$ = std::make_shared<InsertStmt>(std::move($4), std::move($6), InsertMode::Ignore);
+    }
+    |   REPLACE INTO tbName VALUES insertRows
+    {
+        $$ = std::make_shared<InsertStmt>(std::move($3), std::move($5), InsertMode::Replace);
     }
     |   DELETE FROM tbName optWhereClause
     {
@@ -200,6 +209,15 @@
         auto stmt = std::make_shared<SelectStmt>(std::vector<std::shared_ptr<Col>>{}, $4, $5, $6, $7);
         stmt->aggregates = $2;
         $$ = std::move(stmt);
+    }
+    ;
+
+insertRows:
+        '(' valueList ')' { $$ = InsertRows{std::move($2)}; }
+    |   insertRows ',' '(' valueList ')'
+    {
+        $1.push_back(std::move($4));
+        $$ = std::move($1);
     }
     ;
 
@@ -231,7 +249,7 @@
 /* 识别 AS 后指定的输出列名，省略 AS 时返回空字符串。 */
 optAlias:
         %empty { $$ = {}; }
-    |   AS IDENTIFIER { $$ = $2; }
+    |   AS identifier { $$ = $2; }
     ;
 
 /* 按声明顺序收集 CREATE TABLE 的字段定义。 */
@@ -509,8 +527,10 @@
     ;    
 
 /* 把标识符的原始文本用作表名。 */
-tbName: IDENTIFIER;
+tbName: identifier;
 
 /* 把标识符的原始文本用作列名。 */
-colName: IDENTIFIER;
+colName: identifier;
+
+identifier: IDENTIFIER | IGNORE | REPLACE;
 %%
```

### `src/parser/ast.h`

```diff
@@ -238,14 +238,17 @@
        cols(std::move(cols_)), orderby_dir(std::move(orderby_dir_)) {}
 };
 
-// INSERT 语句节点。
+enum class InsertMode { Normal, Ignore, Replace };
+using InsertRows = std::vector<std::vector<std::shared_ptr<Value>>>;
-    std::string tab_name;  // 接收新行的表名。
-    std::vector<std::shared_ptr<Value>> vals;  // VALUES 括号内按输入顺序排列的字面量。
+
+// 保留插入模式和按 SQL 顺序排列的 VALUES。
-
-    // 保存 INSERT 的目标表名及按顺序排列的待插入值。
-    InsertStmt(std::string tab_name_, std::vector<std::shared_ptr<Value>> vals_) :
-            tab_name(std::move(tab_name_)), vals(std::move(vals_)) {}
+    std::string tab_name;
+    InsertRows rows;
+    InsertMode mode;
+
+    InsertStmt(std::string tab_name_, InsertRows rows_, InsertMode mode_ = InsertMode::Normal)
+        : tab_name(std::move(tab_name_)), rows(std::move(rows_)), mode(mode_) {}
 };
 
 // DELETE 语句节点。
@@ -342,7 +345,8 @@
     std::shared_ptr<Expr> sv_expr;  // 比较条件右侧的列引用或字面量表达式。
 
     std::shared_ptr<Value> sv_val;  // 单个字面量节点。
-    std::vector<std::shared_ptr<Value>> sv_vals;  // INSERT 语句的字面量列表。
+    std::vector<std::shared_ptr<Value>> sv_vals;  // 一行的字面量列表。
+    InsertRows sv_insert_rows;  // INSERT IGNORE / REPLACE 的一行或多行。
 
     std::shared_ptr<Col> sv_col;  // 单个列引用，也用于保存聚合参数。
     std::vector<std::shared_ptr<Col>> sv_cols;  // SELECT 的输出列列表。
```

### `src/parser/ast_printer.h`

```diff
@@ -140,9 +140,17 @@
             print_val(op2str(x->op), offset);
             print_node(x->rhs, offset);
         } else if (auto x = std::dynamic_pointer_cast<InsertStmt>(node)) {
-            std::cout << "INSERT\n";
+            if (x->mode == InsertMode::Replace) {
+                std::cout << "REPLACE\n";
-            print_node_list(x->vals, offset);
+            } else if (x->mode == InsertMode::Ignore) {
+                std::cout << "INSERT_IGNORE\n";
+            } else {
+                std::cout << "INSERT\n";
+            }
             print_val(x->tab_name, offset);
+            for (const auto& row : x->rows) {
+                print_node_list(row, offset);
+            }
         } else if (auto x = std::dynamic_pointer_cast<DeleteStmt>(node)) {
             std::cout << "DELETE\n";
             print_val(x->tab_name, offset);
```

### `src/rmdb.cpp`

```diff
@@ -109,7 +109,13 @@
             lock_manager->lock_shared_on_table(txn, table_fd(table));
         }
     } else if (const auto* insert = dynamic_cast<const ast::InsertStmt*>(&statement)) {
-        lock_manager->lock_IX_on_table(txn, table_fd(insert->tab_name));
+        const auto fd = table_fd(insert->tab_name);
+        if (insert->mode == ast::InsertMode::Replace) {
+            // 从查找冲突行到删旧插新都持有表级 X 锁，防止其他写入改变冲突集合。
+            lock_manager->lock_exclusive_on_table(txn, fd);
+        } else {
+            lock_manager->lock_IX_on_table(txn, fd);
+        }
     } else if (const auto* update = dynamic_cast<const ast::UpdateStmt*>(&statement)) {
         lock_manager->lock_IX_on_table(txn, table_fd(update->tab_name));
     } else if (const auto* remove = dynamic_cast<const ast::DeleteStmt*>(&statement)) {
```

### `src/analyze/analyze.h`

```diff
@@ -40,8 +40,7 @@
     std::vector<std::string> tables;
     // update 的set 值
     std::vector<SetClause> set_clauses;
-    //insert 的values值
+    std::vector<std::vector<Value>> insert_rows;
-    std::vector<Value> values;
     // 构造一个空的查询分析结果，供 Analyze 填充。
     Query(){}
     Query(){}
```

### `src/analyze/analyze.cpp`

```diff
@@ -95,9 +95,11 @@
         get_clause(x->conds, query->conds);
         check_clause({x->tab_name}, query->conds);        
     } else if (auto x = std::dynamic_pointer_cast<ast::InsertStmt>(parse)) {
-        // 处理insert 的values值
-        for (auto &sv_val : x->vals) {
-            query->values.push_back(convert_sv_value(sv_val));
+        for (const auto& input : x->rows) {
+            auto& row = query->insert_rows.emplace_back();
+            for (const auto& value : input) {
+                row.push_back(convert_sv_value(value));
+            }
         }
     } else {
         // do nothing
```

### `src/optimizer/plan.h`

```diff
@@ -160,13 +160,14 @@
     public:
         // 保存操作类型、输入计划、目标表以及插入、筛选或赋值所需的参数。
         DMLPlan(PlanTag tag, std::shared_ptr<Plan> subplan,std::string tab_name,
-                std::vector<Value> values, std::vector<Condition> conds,
-                std::vector<SetClause> set_clauses)
+                std::vector<std::vector<Value>> insert_rows, std::vector<Condition> conds,
+                std::vector<SetClause> set_clauses, ast::InsertMode insert_mode = ast::InsertMode::Normal)
         {
             Plan::tag = tag;
             subplan_ = std::move(subplan);
             tab_name_ = std::move(tab_name);
-            values_ = std::move(values);
+            insert_rows_ = std::move(insert_rows);
+            insert_mode_ = insert_mode;
             conds_ = std::move(conds);
             set_clauses_ = std::move(set_clauses);
         }
@@ -174,7 +175,8 @@
         ~DMLPlan(){}
         std::shared_ptr<Plan> subplan_;
         std::string tab_name_;
-        std::vector<Value> values_;
+        std::vector<std::vector<Value>> insert_rows_;
+        ast::InsertMode insert_mode_;
         std::vector<Condition> conds_;
         std::vector<SetClause> set_clauses_;
 };
```

### `src/optimizer/planner.cpp`

```diff
@@ -374,9 +374,9 @@
 
     // ==================== 2. DML 语句（数据的增删改查） ====================
     } else if (auto x = std::dynamic_pointer_cast<ast::InsertStmt>(query->parse)) {
-        // INSERT：不需要扫描子计划，直接把待插入的 query->values 交给 DMLPlan
+                                                std::move(query->insert_rows), std::vector<Condition>(),
-                                                query->values, std::vector<Condition>(), std::vector<SetClause>());
+                                                std::vector<SetClause>(), x->mode);
 
     } else if (auto x = std::dynamic_pointer_cast<ast::DeleteStmt>(query->parse)) {
         // DELETE：先决定底层怎么扫描出要删除的行，再套上删除计划
@@ -396,7 +396,7 @@
 
         // 把扫描计划作为子节点，包进外层的 Delete 计划中
         plannerRoot = std::make_shared<DMLPlan>(T_Delete, table_scan_executors, x->tab_name,
-                                                std::vector<Value>(), query->conds, std::vector<SetClause>());
+                                                std::vector<std::vector<Value>>(), query->conds, std::vector<SetClause>());
 
     } else if (auto x = std::dynamic_pointer_cast<ast::UpdateStmt>(query->parse)) {
         // UPDATE：和 DELETE 一样，先根据 WHERE 条件决定走全表扫描还是索引扫描
@@ -415,7 +415,7 @@
 
         // 把扫描计划和 SET 赋值列表（query->set_clauses）一起包进 Update 计划
         plannerRoot = std::make_shared<DMLPlan>(T_Update, table_scan_executors, x->tab_name,
-                                                std::vector<Value>(), query->conds,
+                                                std::vector<std::vector<Value>>(), query->conds,
                                                 query->set_clauses);
 
     } else if (auto x = std::dynamic_pointer_cast<ast::SelectStmt>(query->parse)) {
@@ -424,7 +424,7 @@
         // 1. 交给 generate_select_plan 拼装具体的查询计划树（扫描 -> 连接 -> 聚合/投影 -> 排序）
         std::shared_ptr<Plan> projection = generate_select_plan(std::move(query), context);
         // 2. 在最外层统一套一个 T_select 的 DMLPlan 外壳，交给后续 portal 转换为执行算子
-        plannerRoot = std::make_shared<DMLPlan>(T_select, projection, std::string(), std::vector<Value>(),
+        plannerRoot = std::make_shared<DMLPlan>(T_select, projection, std::string(), std::vector<std::vector<Value>>(),
                                                 std::vector<Condition>(), std::vector<SetClause>());
 
     } else {
```

### `src/portal.h`

```diff
@@ -109,7 +109,8 @@
                 case T_Insert:
                 {
                     std::unique_ptr<AbstractExecutor> root =
-                            std::make_unique<InsertExecutor>(sm_manager_, x->tab_name_, x->values_, context);
+                            std::make_unique<InsertExecutor>(sm_manager_, x->tab_name_,
+                                                             std::move(x->insert_rows_), x->insert_mode_, context);
             
                     return std::make_shared<PortalStmt>(PORTAL_DML_WITHOUT_SELECT, std::vector<TabCol>(), std::move(root), plan);
                 }
@@ -137,7 +138,7 @@
 
             case PORTAL_DML_WITHOUT_SELECT:
             {
-                ql->run_dml(std::move(portal->root));
+                ql->run_dml(std::move(portal->root), context);
                 break;
             }
             // DDL 保留原计划，由 QlManager 分派建表、删表等系统管理操作。
```

### `src/execution/executor_insert.h`

```diff
@@ -12,42 +12,38 @@
 #include "execution_defs.h"
 #include "execution_manager.h"
 #include "executor_abstract.h"
+#include "executor_delete.h"
 #include "index/ix.h"
 #include "system/sm.h"
 
 class InsertExecutor : public AbstractExecutor {
    private:
-    std::vector<Value> values_;     // 需要插入的数据
+    std::vector<std::vector<Value>> rows_;
+    ast::InsertMode mode_;
     RmFileHandle *fh_;              // 表的数据文件句柄
     std::string tab_name_;          // 表名称
     Rid rid_;                       // 插入的位置，由于系统默认插入时不指定位置，因此当前rid_在插入后才赋值
-   public:
-    // 加载目标表和记录文件句柄，检查 VALUES 的个数是否与列数一致。
-    InsertExecutor(SmManager *sm_manager, const std::string &tab_name, std::vector<Value> values, Context *context) {
-        sm_manager_ = sm_manager;
-        tab_ = sm_manager_->db_.get_table(tab_name);
-        values_ = values;
-        tab_name_ = tab_name;
-        if (values.size() != tab_.cols.size()) {
-            throw InvalidValueCountError();
+    // 同一旧行可能命中多个唯一索引，每个 RID 只交给 DeleteExecutor 一次。
+    void erase_conflicts(const RmRecord& record) {
+        std::vector<Rid> conflicts;
+        for (const auto& index : tab_.indexes) {
+            std::vector<Rid> matches;
+            const auto key = SmManager::index_key(index, record.data);
+            if (sm_manager_->index_handle(index).get_value(key.data(), &matches, context_->txn_) &&
+                std::find(conflicts.begin(), conflicts.end(), matches.front()) == conflicts.end()) {
-        fh_ = sm_manager_->fhs_.at(tab_name).get();
-        context_ = context;
+                conflicts.push_back(matches.front());
+            }
-    };
+        if (!conflicts.empty()) {
-    // 检查并编码各列值，将记录写入数据文件并为已有索引插入键值。
-    std::unique_ptr<RmRecord> Next() override {
-        RmRecord rec(fh_->get_file_hdr().record_size);
-        for (size_t i = 0; i < values_.size(); i++) {
+            DeleteExecutor remove(sm_manager_, tab_name_, {}, std::move(conflicts), context_);
+            remove.Next();
+        }
+    }
-            auto &col = tab_.cols[i];
-            auto &val = values_[i];
+    void insert_row(const RmRecord& rec) {
-            val.coerce_for_assignment(col.type);
-            val.init_raw(col.len);
-            memcpy(rec.data + col.offset, val.raw->data, col.len);
-        }
         Transaction* txn = context_ == nullptr ? nullptr : context_->txn_;
         LockManager* lock_mgr = context_ == nullptr ? nullptr : context_->lock_mgr_;
         LogManager* log_mgr = context_ == nullptr ? nullptr : context_->log_mgr_;
@@ -81,8 +77,50 @@
             }
             throw;
         }
+    }
+
+public:
+    InsertExecutor(SmManager* sm_manager, const std::string& tab_name,
+                   std::vector<std::vector<Value>> rows, ast::InsertMode mode, Context* context)
+        : tab_(sm_manager->db_.get_table(tab_name)), rows_(std::move(rows)), mode_(mode),
+          fh_(sm_manager->fhs_.at(tab_name).get()), tab_name_(tab_name), sm_manager_(sm_manager) {
+        context_ = context;
+    }
+
+    bool handles_conflicts() const { return mode_ != ast::InsertMode::Normal; }
+
+    std::unique_ptr<RmRecord> Next() override {
+        // 先检查并编码整批输入，避免后续值错误时已经覆盖旧行。
+        std::vector<RmRecord> records;
+        for (auto& values : rows_) {
+            if (values.size() != tab_.cols.size()) {
+                throw InvalidValueCountError();
+            }
+            auto& record = records.emplace_back(fh_->get_file_hdr().record_size);
+            for (size_t i = 0; i < values.size(); ++i) {
+                const auto& column = tab_.cols[i];
+                auto& value = values[i];
+                value.coerce_for_assignment(column.type);
+                value.init_raw(column.len);
+                std::memcpy(record.data + column.offset, value.raw->data, column.len);
+            }
+        }
+
+        for (const auto& record : records) {
+            if (mode_ == ast::InsertMode::Replace) {
+                erase_conflicts(record);
+            }
+            try {
+                insert_row(record);
+            } catch (const DuplicateIndexKeyError&) {
+                if (mode_ != ast::InsertMode::Ignore) {
+                    throw;
+                }
+            }
+        }
         return nullptr;
     }
+
     // 返回最近一次插入取得的 RID。
     Rid &rid() override { return rid_; }
 };
```

### `src/execution/execution_manager.h`

```diff
@@ -45,5 +45,5 @@
                         Context *context);
 
     // 调用写入算子执行 INSERT、UPDATE 或 DELETE。
-    void run_dml(std::unique_ptr<AbstractExecutor> exec);
+    void run_dml(std::unique_ptr<AbstractExecutor> exec, Context* context);
 };
```

### `src/execution/execution_manager.cpp`

```diff
@@ -212,7 +212,19 @@
 }
 
 // 执行DML语句
-void QlManager::run_dml(std::unique_ptr<AbstractExecutor> exec){
-    // DML 算子的一次 Next 会处理整批目标记录，因此在这里调用一次。
-    exec->Next();
+void QlManager::run_dml(std::unique_ptr<AbstractExecutor> exec, Context* context) {
+    auto* insert = dynamic_cast<InsertExecutor*>(exec.get());
+    if (insert == nullptr || !insert->handles_conflicts()) {
+        exec->Next();
+        return;
+    }
+
+    auto* txn = context->txn_;
+    const auto keep = txn->get_write_set()->size();
+    try {
+        exec->Next();
+    } catch (...) {
+        txn_mgr_->rollback_writes(txn, context->log_mgr_, keep);
+        throw;
+    }
 }
```

### `src/transaction/transaction_manager.h`

```diff
@@ -44,6 +44,9 @@
 
     // 逆序撤销事务写入，清理事务资源并更新状态。
     void abort(Transaction* txn, LogManager* log_manager);
+
+    // 只撤销本条语句的写入，保留事务及其锁。
+    void rollback_writes(Transaction* txn, LogManager* log_manager, size_t keep);
 
     // 返回当前采用的并发控制模式。
     ConcurrencyMode get_concurrency_mode() { return concurrency_mode_; }
```

### `src/transaction/transaction_manager.cpp`

```diff
@@ -80,10 +80,19 @@
         return;
     }
 
+    rollback_writes(txn, log_manager, 0);
+    if (log_manager != nullptr) {
+        log_manager->log_abort(txn->get_transaction_id());
-    while (!write_set->empty()) {
+    }
+    unlock_transaction(txn, lock_manager_);
+    txn->set_state(TransactionState::ABORTED);
+}
+
+void TransactionManager::rollback_writes(Transaction* txn, LogManager* log_manager, size_t keep) {
     const txn_id_t txn_id = txn->get_transaction_id();
     auto write_set = txn->get_write_set();
 
+    while (write_set->size() > keep) {
         // 最后一次修改最先撤销，先写 CLR 再修改物理页。
         auto* write = write_set->back();
         const auto& table_name = write->GetTableName();
@@ -129,10 +138,4 @@
         write_set->pop_back();
         delete write;
     }
-
-    if (log_manager != nullptr) {
-        log_manager->log_abort(txn_id);
-    }
-    unlock_transaction(txn, lock_manager_);
-    txn->set_state(TransactionState::ABORTED);
 }
```

## 本地测试 SQL 与输出

### 阶段 1：测试用例

```sql
create table t(id int, code int, note char(8));
create index t(id);
create index t(code);
insert into t values(1, 10, 'one');
insert into t values(2, 20, 'two');
insert into t values(1, 30, 'dup');
insert ignore into t values(1, 30, 'dup'),(3, 20, 'dup'),(4, 40, 'four'),(4, 41, 'dup');
select * from t order by id;
replace into t values(1, 20, 'merged'),(5, 50, 'five');
select * from t order by id;
replace into t values(4, 40, 'same');
insert ignore into t values(6, 60, 'six'),(7, 70, 'longerthan8');
replace into t values(4, 40, 'bad'),(8, 80);
select * from t where id = 4;
select * from t where id = 6;
begin;
replace into t values(1, 50, 'temp');
insert ignore into t values(6, 60, 'temp');
select * from t order by id;
rollback;
select * from t order by id;
begin;
insert into t values(7, 70, 'prior');
replace into t values(4, 40, 'bad'),(8, 80, 'longerthan8');
commit;
```

**实测输出（output.txt）**

```text
--- 第 6 条 ---
failure
--- 第 8 条 ---
| id | code | note |
| 1 | 10 | one |
| 2 | 20 | two |
| 4 | 40 | four |
--- 第 10 条 ---
| id | code | note |
| 1 | 20 | merged |
| 4 | 40 | four |
| 5 | 50 | five |
--- 第 12 条 ---
failure
--- 第 13 条 ---
failure
--- 第 14 条 ---
| id | code | note |
| 4 | 40 | same |
--- 第 15 条 ---
| id | code | note |
--- 第 19 条 ---
| id | code | note |
| 1 | 50 | temp |
| 4 | 40 | same |
| 6 | 60 | temp |
--- 第 21 条 ---
| id | code | note |
| 1 | 20 | merged |
| 4 | 40 | same |
| 5 | 50 | five |
--- 第 24 条 ---
failure
```

> **环境说明**：以 SIGINT 正常停止服务，再用同一数据库启动，继续执行以下语句。

### 阶段 2：重启后继续逐行执行

```sql
select * from t order by id;
select id from t where code = 50;
select id from t where code = 10;
```

**实测输出（output.txt）**

```text
--- 第 1 条 ---
| id | code | note |
| 1 | 20 | merged |
| 4 | 40 | same |
| 5 | 50 | five |
| 7 | 70 | prior |
--- 第 2 条 ---
| id |
| 5 |
--- 第 3 条 ---
| id |
```

> **预期报错**：普通 INSERT 遇到重复键时报错，IGNORE 和 REPLACE 也会报告非法列数和值长度。

---

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：66 指定列 INSERT](./66_指定列_INSERT.md) | [下一篇：68 EXPLAIN 查询计划 →](./68_EXPLAIN_查询计划.md)
