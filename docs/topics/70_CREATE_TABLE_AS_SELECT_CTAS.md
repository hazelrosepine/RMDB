# 70 CREATE TABLE AS SELECT（CTAS）

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：69 INSERT INTO SELECT](./69_INSERT_INTO_SELECT.md) | [下一篇：71 CREATE UNIQUE INDEX 唯一索引 →](./71_CREATE_UNIQUE_INDEX_唯一索引.md)

| 项目 | 说明 |
| --- | --- |
| 所属模块 | 模块 6 · 表管理、数据写入和诊断 |
| 功能用途 | 依据查询结果的列结构直接创建新表并同步写入查询数据，一步完成建表与拷贝。 |
| 相关已有功能 | 基线需分别执行 `CREATE TABLE` 与 `INSERT`，尚不支持从查询结果自动推导建表。 |
| 目标语法 | `CREATE TABLE dst AS SELECT ...` |
| 关联特性 | CREATE TABLE LIKE / INSERT INTO SELECT |
| 本地实测 | 已通过 23 条本地 SQL 用例测试。 |

## 实现思路

- **切入点**：建表时可直接使用 SELECT 的结果列和数据，目标表的字段布局由输出元数据决定。
- **改动概览**：复用 SELECT 的分析与计划。结果物化并校验后才建表，使用原有记录写入、日志与撤销路径。
- **边界说明**：按输出列顺序复制类型和宽度。无别名的聚合用 column_N 命名（从 1 开始）。基线定长记录不存储 NULL，结果含 NULL 时拒绝建表。显式事务回滚撤销填充行，表结构沿用基线 DDL 的持久化规则。

## 改动文件与步骤

1. `src/parser/yacc.y`。让普通 SELECT 和 CTAS 共用查询产生式。
2. `src/parser/ast.h`。增加保存目标表及源查询的语法树节点。
3. `src/parser/ast_printer.h`。解析器输出按层级展示目标表和源查询。
4. `src/rmdb.cpp`。在目录排他锁内绑定查询、建表和填充，避免并发重名或源表变更。
5. `src/analyze/analyze.h`。让外层语句携带已绑定的源查询。
6. `src/analyze/analyze.cpp`。检查目标表、递归绑定源 SELECT。
7. `src/optimizer/plan.h`。保存目标表名和源查询的物理计划。
8. `src/optimizer/planner.cpp`。调用正常 SELECT 规划路径。
9. `src/portal.h`。构造源查询执行树并派发给 CTAS。
10. `src/execution/execution_manager.h`。声明建表查询的执行入口。
11. `src/execution/execution_manager.cpp`。用输出列定义表结构，检查列名、宽度及空值后写入数据。
12. `src/transaction/transaction_manager.h`。提供保留写集前缀的语句回滚入口。
13. `src/transaction/transaction_manager.cpp`。复用基线的逆序撤销逻辑，异常时撤销本次写入。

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
@@ -150,6 +150,10 @@
         // $3 是新表名，$5 是括号内的字段列表。
         $$ = std::make_shared<CreateTable>($3, $5);
     }
+    |   CREATE TABLE tbName AS selectStmt
+    {
+        $$ = std::make_shared<CreateTableAs>(std::move($3), std::move($5));
+    }
     |   DROP TABLE tbName
     {
         // 记录待删除的表。
@@ -189,7 +193,11 @@
         // 保留目标表、SET 赋值列表及可选的筛选条件。
         $$ = std::make_shared<UpdateStmt>($2, $4, $5);
     }
-    |   SELECT selector FROM tableList optWhereClause opt_order_clause opt_limit
+    |   selectStmt
+    ;
+
+selectStmt:
+        SELECT selector FROM tableList optWhereClause opt_order_clause opt_limit
     {
         // 普通 SELECT 保存输出列、来源表、过滤、排序和行数上限。
         $$ = std::make_shared<SelectStmt>($2, $4, $5, $6, $7);
```

### `src/parser/ast.h`

```diff
@@ -321,6 +321,15 @@
             order(std::move(order_)), limit(limit_) {}
 };
 
+// CREATE TABLE AS SELECT 保存目标表和完整的 SELECT。
+struct CreateTableAs : public TreeNode {
+    std::string tab_name;
+    std::shared_ptr<TreeNode> source;
+
+    CreateTableAs(std::string tab_name_, std::shared_ptr<TreeNode> source_)
+        : tab_name(std::move(tab_name_)), source(std::move(source_)) {}
+};
+
 // Flex 与 Bison 共用的语义值类型。每个记号或语法规则使用与其声明对应的字段。
 struct SemValue {
     int sv_int;  // VALUE_INT 记号的整数值。
```

### `src/parser/ast_printer.h`

```diff
@@ -88,6 +88,10 @@
             std::cout << "CREATE_TABLE\n";
             print_val(x->tab_name, offset);
             print_node_list(x->fields, offset);
+        } else if (auto x = std::dynamic_pointer_cast<CreateTableAs>(node)) {
+            std::cout << "CREATE_TABLE_AS\n";
+            print_val(x->tab_name, offset);
+            print_node(x->source, offset);
         } else if (auto x = std::dynamic_pointer_cast<DropTable>(node)) {
             std::cout << "DROP_TABLE\n";
             print_val(x->tab_name, offset);
```

### `src/rmdb.cpp`

```diff
@@ -94,7 +94,8 @@
         return;
     }
 
-    if (dynamic_cast<const ast::CreateTable*>(&statement) || dynamic_cast<const ast::DropTable*>(&statement) ||
+    if (dynamic_cast<const ast::CreateTableAs*>(&statement) ||
+        dynamic_cast<const ast::CreateTable*>(&statement) || dynamic_cast<const ast::DropTable*>(&statement) ||
         dynamic_cast<const ast::CreateIndex*>(&statement) || dynamic_cast<const ast::DropIndex*>(&statement)) {
         lock_manager->lock_exclusive_on_table(txn, catalog_fd);
         return;
```

### `src/analyze/analyze.h`

```diff
@@ -30,6 +30,7 @@
 class Query{
     public:
     std::shared_ptr<ast::TreeNode> parse;
+    std::shared_ptr<Query> source_query;  // CREATE TABLE AS SELECT 已绑定的源查询。
     // TODO jointree
     // where条件
     std::vector<Condition> conds;
```

### `src/analyze/analyze.cpp`

```diff
@@ -70,6 +70,11 @@
         //处理where条件
         get_clause(x->conds, query->conds);
         check_clause(query->tables, query->conds);
+    } else if (auto x = std::dynamic_pointer_cast<ast::CreateTableAs>(parse)) {
+        if (sm_manager_->db_.is_table(x->tab_name)) {
+            throw TableExistsError(x->tab_name);
+        }
+        query->source_query = do_analyze(x->source);
     } else if (auto x = std::dynamic_pointer_cast<ast::UpdateStmt>(parse)) {
         /** TODO: */
```

### `src/optimizer/plan.h`

```diff
@@ -28,6 +28,7 @@
     T_Aggregate,
     T_DescTable,
     T_CreateTable,
+    T_CreateTableAs,
     T_DropTable,
     T_CreateIndex,
     T_DropIndex,
@@ -179,6 +180,17 @@
         std::vector<SetClause> set_clauses_;
 };
 
+class CreateTableAsPlan : public Plan {
+public:
+    std::string tab_name_;
+    std::shared_ptr<Plan> source_;
+
+    CreateTableAsPlan(std::string tab_name, std::shared_ptr<Plan> source)
+        : tab_name_(std::move(tab_name)), source_(std::move(source)) {
+        tag = T_CreateTableAs;
+    }
+};
+
 // ddl语句, 包括create/drop table; create/drop index;
 // 为系统管理器保存表名、列定义或索引列名。
 class DDLPlan : public Plan
```

### `src/optimizer/planner.cpp`

```diff
@@ -360,6 +360,10 @@
         }
         plannerRoot = std::make_shared<DDLPlan>(T_CreateTable, x->tab_name, std::vector<std::string>(), col_defs);
 
+    } else if (auto x = std::dynamic_pointer_cast<ast::CreateTableAs>(query->parse)) {
+        plannerRoot = std::make_shared<CreateTableAsPlan>(
+            x->tab_name, generate_select_plan(query->source_query, context));
+
     } else if (auto x = std::dynamic_pointer_cast<ast::DropTable>(query->parse)) {
         // DROP TABLE：直接打包成删表计划
         plannerRoot = std::make_shared<DDLPlan>(T_DropTable, x->tab_name, std::vector<std::string>(), std::vector<ColDef>());
```

### `src/portal.h`

```diff
@@ -65,6 +65,10 @@
         // 这里可以将select进行拆分，例如：一个select，带有return的select等
         if (auto x = std::dynamic_pointer_cast<OtherPlan>(plan)) {
             return std::make_shared<PortalStmt>(PORTAL_CMD_UTILITY, std::vector<TabCol>(), std::unique_ptr<AbstractExecutor>(),plan);
+        } else if (auto x = std::dynamic_pointer_cast<CreateTableAsPlan>(plan)) {
+            auto root = convert_plan_executor(x->source_, context);
+            return std::make_shared<PortalStmt>(PORTAL_MULTI_QUERY, std::vector<TabCol>(),
+                                                std::move(root), plan);
         } else if (auto x = std::dynamic_pointer_cast<DDLPlan>(plan)) {
             return std::make_shared<PortalStmt>(PORTAL_MULTI_QUERY, std::vector<TabCol>(), std::unique_ptr<AbstractExecutor>(),plan);
         } else if (auto x = std::dynamic_pointer_cast<DMLPlan>(plan)) {
@@ -143,7 +147,11 @@
             // DDL 保留原计划，由 QlManager 分派建表、删表等系统管理操作。
             case PORTAL_MULTI_QUERY:
             {
-                ql->run_mutli_query(portal->plan, context);
+                if (auto create = std::dynamic_pointer_cast<CreateTableAsPlan>(portal->plan)) {
+                    ql->create_table_from_select(create->tab_name_, std::move(portal->root), context);
+                } else {
+                    ql->run_mutli_query(portal->plan, context);
+                }
                 break;
             }
             case PORTAL_CMD_UTILITY:
```

### `src/execution/execution_manager.h`

```diff
@@ -38,6 +38,8 @@
 
     // 根据计划类型将结构变更交给系统管理器。
     void run_mutli_query(std::shared_ptr<Plan> plan, Context *context);
+    void create_table_from_select(const std::string& name, std::unique_ptr<AbstractExecutor> source,
+                                  Context* context);
     // 执行管理和事务命令，并在需要时更新连接当前的事务 ID。
     void run_cmd_utility(std::shared_ptr<Plan> plan, txn_id_t *txn_id, Context *context);
     // 遍历查询算子树，把同一份记录分别写入客户端响应和评测输出。
```

### `src/execution/execution_manager.cpp`

```diff
@@ -11,6 +11,7 @@
 #include "execution_manager.h"
 
 #include <cstring>
+#include <unordered_set>
 
 #include "executor_delete.h"
 #include "executor_index_scan.h"
@@ -78,6 +79,62 @@
 }
 
 // 执行help; show tables; desc table; begin; commit; abort;语句
+void QlManager::create_table_from_select(const std::string& name,
+                                         std::unique_ptr<AbstractExecutor> source, Context* context) {
+    const auto& columns = source->cols();
+    std::vector<ColDef> definitions;
+    std::unordered_set<std::string> names;
+    int width = 0;
+    for (const auto& column : columns) {
+        // 无 AS 的聚合标题含括号，改用可在 RMDB 中直接引用的列名。
+        auto column_name = column.name.find('(') == std::string::npos
+                         ? column.name : "column_" + std::to_string(definitions.size() + 1);
+        if (!names.insert(column_name).second) {
+            throw RMDBError("Duplicate CTAS column: " + column_name);
+        }
+        definitions.push_back({std::move(column_name), column.type, column.len});
+        if (column.len > RM_MAX_RECORD_SIZE - width) {
+            throw InvalidRecordSizeError(width + column.len);
+        }
+        width += column.len;
+    }
+
+    // 在建表前完成查询并检查结果，避免查询失败时留下半张表。
+    std::vector<RmRecord> rows;
+    for (source->beginTuple(); !source->is_end(); source->nextTuple()) {
+        auto input = source->Next();
+        auto& output = rows.emplace_back(width);
+        int offset = 0;
+        for (size_t i = 0; i < columns.size(); ++i) {
+            if (source->is_null(i)) {
+                throw RMDBError("CTAS cannot store NULL in the baseline record format");
+            }
+            const auto& column = columns[i];
+            std::memcpy(output.data + offset, input->data + column.offset, column.len);
+            offset += column.len;
+        }
+    }
+    source.reset();
+
+    auto* txn = context->txn_;
+    const auto keep = txn->get_write_set()->size();
+    sm_manager_->create_table(name, definitions, context);
+    try {
+        // 目标表没有索引，直接按推导出的定长布局写入，并记录正常的 INSERT WAL。
+        auto& file = *sm_manager_->fhs_.at(name);
+        for (const auto& row : rows) {
+            const auto rid = file.insert_record(row.data, context);
+            auto write = std::make_unique<WriteRecord>(WType::INSERT_TUPLE, name, rid);
+            txn->append_write_record(write.get());
+            write.release();
+        }
+    } catch (...) {
+        txn_mgr_->rollback_writes(txn, context->log_mgr_, keep);
+        sm_manager_->drop_table(name, context);
+        throw;
+    }
+}
+
 void QlManager::run_cmd_utility(std::shared_ptr<Plan> plan, txn_id_t *txn_id, Context *context) {
     if (auto x = std::dynamic_pointer_cast<OtherPlan>(plan)) {
         switch(x->tag) {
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
create table src(id int, label char(8), b bigint, f float, dt datetime);
insert into src values(1, 'one', 3000000000, 1.5, '2024-01-02 03:04:05');
insert into src values(2, 'two', 3000000001, 2.5, '2024-02-03 04:05:06');
create index src(id);
create table dst as select label, id, b, f, dt from src where id > 0 order by id desc limit 1;
select * from dst;
show index from dst;
insert into dst values('three', 3, 3000000002, 3.5, '2024-03-04 05:06:07');
create table empty_copy as select * from src where id = 99;
select count(*) as n from empty_copy;
create table summary as select count(*) as n, max(id) from src;
select n, column_2 from summary;
create table dst as select * from src;
create table invalid_col as select unknown from src;
create table repeated as select id, id from src;
create table null_result as select min(id) from src where id = 99;
select * from invalid_col;
select * from repeated;
select * from null_result;
```

**实测输出（output.txt）**

```text
--- 第 6 条 ---
| label | id | b | f | dt |
| two | 2 | 3000000001 | 2.500000 | 2024-02-03 04:05:06 |
--- 第 10 条 ---
| n |
| 0 |
--- 第 12 条 ---
| n | column_2 |
| 2 | 2 |
--- 第 13 条 ---
failure
--- 第 14 条 ---
failure
--- 第 15 条 ---
failure
--- 第 16 条 ---
failure
--- 第 17 条 ---
failure
--- 第 18 条 ---
failure
--- 第 19 条 ---
failure
```

> **环境说明**：以 SIGINT 正常停止服务，再用同一数据库启动，继续执行以下语句。

### 阶段 2：重启后继续逐行执行

```sql
select id, label from dst order by id;
select n, column_2 from summary;
select count(*) as n from empty_copy;
select count(*) as n from src;
```

**实测输出（output.txt）**

```text
--- 第 1 条 ---
| id | label |
| 2 | two |
| 3 | three |
--- 第 2 条 ---
| n | column_2 |
| 2 | 2 |
--- 第 3 条 ---
| n |
| 0 |
--- 第 4 条 ---
| n |
| 2 |
```

> **预期报错**：目标已存在、源列不存在、输出列重名、结果含 NULL 时拒绝执行。

---

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：69 INSERT INTO SELECT](./69_INSERT_INTO_SELECT.md) | [下一篇：71 CREATE UNIQUE INDEX 唯一索引 →](./71_CREATE_UNIQUE_INDEX_唯一索引.md)
