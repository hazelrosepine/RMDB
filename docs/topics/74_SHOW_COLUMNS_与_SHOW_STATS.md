# 74 SHOW COLUMNS 与 SHOW STATS

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：73 CREATE TABLE LIKE 复制表结构](./73_CREATE_TABLE_LIKE_复制表结构.md) | [下一篇：75 UPDATE / DELETE 支持 ORDER BY 与 LIMIT →](./75_UPDATE_DELETE_支持_ORDER_BY_与_LIMIT.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 6 章 · 表管理、数据写入和诊断 |
| 补丁编号与难度 | `52c.patch` （中频 · 中） |
| SQL 写法 | `SHOW COLUMNS / STATS FROM t` |
| 同构变体 | DESC / SHOW INDEX |
| 验收记录 | 7 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：诊断语句常用于查看列元数据与当前表的记录数统计。
- **代码变更**：新增 SHOW COLUMNS 和 SHOW STATS 命令，将结果格式化写入 output.txt 与响应缓冲。
- **实现范围**：已独立于基线实现并验收（由原 52 拆分）。

## 代码文件修改顺序

1. `src/parser/lex.l`。在词法分析中识别新增关键字或操作符记号。
2. `src/parser/yacc.y`。在语法规则中接纳新语句或子句并构造 AST 节点。
3. `src/parser/ast.h`。扩充语法树节点、枚举或语义值字段。
4. `src/system/sm_manager.h`。声明新增的系统管理接口或内存状态。
5. `src/system/sm_manager.cpp`。实现建表、删表、索引、元数据或 DDL 管理逻辑。
6. `src/optimizer/plan.h`。新增计划节点标签与 Plan 子类。
7. `src/execution/execution_manager.cpp`。分派新增 DDL/工具命令或调整结果输出。
8. `src/rmdb.cpp`。调整表锁范围或请求级执行流程。
9. `src/optimizer/optimizer.h`。配合本专题调整对应逻辑。

## 完整代码 Diff

### `src/parser/lex.l`

```diff
diff --git a/src/parser/lex.l b/src/parser/lex.l
--- a/src/parser/lex.l
+++ b/src/parser/lex.l
@@ -76,7 +76,9 @@
 {new_line} { /* 跳过换行。 */ }
     /* 关键字只返回类型。Flex 优先使用最长匹配，长度相同才按规则顺序选择，
        因此 SELECT 是关键字，SELECTOR 仍会匹配标识符。 */
-"SHOW" { return SHOW; /* 查看数据库中的对象。 */ }
+"SHOW" { return SHOW; }
+"COLUMNS" { return COLUMNS; }
+"STATS" { return STATS; /* 查看数据库中的对象。 */ }
 "BEGIN" { return TXN_BEGIN; /* 开始事务。 */ }
 "COMMIT" { return TXN_COMMIT; /* 提交事务。 */ }
 "ABORT" { return TXN_ABORT; /* 中止事务。 */ }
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
+%token COLUMNS STATS
 // 声明双字符比较符、输入状态以及其余关键字。
 %token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT
 
@@ -141,6 +142,9 @@
         // $4 是 FROM 后面的表名。
         $$ = std::make_shared<ShowIndex>($4);
     }
+    |   SHOW COLUMNS FROM tbName { $$ = std::make_shared<ShowColumns>($4); }
+    |   SHOW STATS FROM tbName { $$ = std::make_shared<ShowStats>($4);
+    }
     ;
 
 /* 解析创建、删除或查看表结构的语句，以及创建或删除索引的语句。 */
```

### `src/parser/ast.h`

```diff
diff --git a/src/parser/ast.h b/src/parser/ast.h
--- a/src/parser/ast.h
+++ b/src/parser/ast.h
@@ -64,6 +64,9 @@
 struct ShowTables : public TreeNode {
 };
 
+struct ShowColumns : public TreeNode { std::string table; explicit ShowColumns(std::string t) : table(std::move(t)) {} };
+struct ShowStats : public TreeNode { std::string table; explicit ShowStats(std::string t) : table(std::move(t)) {} };
+
 // SHOW INDEX FROM 语句，用于查看指定表的索引。
 struct ShowIndex : public TreeNode {
     std::string tab_name;  // 要查看索引的表名。
```

### `src/system/sm_manager.h`

```diff
diff --git a/src/system/sm_manager.h b/src/system/sm_manager.h
--- a/src/system/sm_manager.h
+++ b/src/system/sm_manager.h
@@ -92,7 +92,8 @@
     void rebuild_indexes(const std::string& tab_name);
 
     // 通过 context 输出指定表的字段名、类型和索引标记。
-    void desc_table(const std::string& tab_name, Context* context);
+    void desc_table(const std::string& tab_name, Context* context, bool record_output = false);
+    void show_stats(const std::string& table, Context* context);
 
     // 根据列定义计算每列的偏移量，创建并打开记录文件，然后保存表元数据。
     void create_table(const std::string& tab_name, const std::vector<ColDef>& col_defs, Context* context);
```

### `src/system/sm_manager.cpp`

```diff
diff --git a/src/system/sm_manager.cpp b/src/system/sm_manager.cpp
--- a/src/system/sm_manager.cpp
+++ b/src/system/sm_manager.cpp
@@ -243,19 +243,19 @@
  * @param {string&} tab_name 表名称
  * @param {Context*} context 
  */
-void SmManager::desc_table(const std::string& tab_name, Context* context) {
+void SmManager::desc_table(const std::string& tab_name, Context* context, bool record_output) {
     TabMeta &tab = db_.get_table(tab_name);
-
+    std::ofstream output;
+    if (record_output) { output.open("output.txt", std::ios::app); output << "| Field | Type | Index |\n"; }
     std::vector<std::string> captions = {"Field", "Type", "Index"};
     RecordPrinter printer(captions.size());
-    // Print header
     printer.print_separator(context);
     printer.print_record(captions, context);
     printer.print_separator(context);
-    // Print fields
     for (auto &col : tab.cols) {
         std::vector<std::string> field_info = {col.name, coltype2str(col.type), col.index ? "YES" : "NO"};
         printer.print_record(field_info, context);
+        if (record_output) output << "| " << field_info[0] << " | " << field_info[1] << " | " << field_info[2] << " |\n";
     }
     // Print footer
     printer.print_separator(context);
@@ -625,3 +625,16 @@
     // 2. 调用已经实现的删除索引函数
     drop_index(tab_name, col_names, context);
 }
+
+void SmManager::show_stats(const std::string& table, Context* context) {
+    const auto& meta = db_.get_table(table); size_t rows = 0;
+    for (RmScan scan(fhs_.at(table).get()); !scan.is_end(); scan.next()) ++rows;
+    RecordPrinter printer(4);
+    printer.print_separator(context);
+    printer.print_record({"Table", "Rows", "Columns", "Indexes"}, context);
+    printer.print_separator(context);
+    printer.print_record({table, std::to_string(rows), std::to_string(meta.cols.size()), std::to_string(meta.indexes.size())}, context);
+    printer.print_separator(context);
+    std::ofstream("output.txt", std::ios::app) << "| Table | Rows | Columns | Indexes |\n"
+        << "| " << table << " | " << rows << " | " << meta.cols.size() << " | " << meta.indexes.size() << " |\n";
+}
```

### `src/optimizer/plan.h`

```diff
diff --git a/src/optimizer/plan.h b/src/optimizer/plan.h
--- a/src/optimizer/plan.h
+++ b/src/optimizer/plan.h
@@ -25,6 +25,8 @@
     T_Help,
     T_ShowTable,
     T_ShowIndex,
+    T_ShowColumns,
+    T_ShowStats,
     T_Aggregate,
     T_DescTable,
     T_CreateTable,
```

### `src/execution/execution_manager.cpp`

```diff
diff --git a/src/execution/execution_manager.cpp b/src/execution/execution_manager.cpp
--- a/src/execution/execution_manager.cpp
+++ b/src/execution/execution_manager.cpp
@@ -95,6 +95,8 @@
                 sm_manager_->show_tables(context);
                 break;
             }
+            case T_ShowColumns: sm_manager_->desc_table(x->tab_name_, context, true); break;
+            case T_ShowStats: sm_manager_->show_stats(x->tab_name_, context); break;
             case T_DescTable:
             {
                 sm_manager_->desc_table(x->tab_name_, context);
```

### `src/rmdb.cpp`

```diff
diff --git a/src/rmdb.cpp b/src/rmdb.cpp
--- a/src/rmdb.cpp
+++ b/src/rmdb.cpp
@@ -108,6 +108,8 @@
         for (const auto& table : query->tabs) {
             lock_manager->lock_shared_on_table(txn, table_fd(table));
         }
+    } else if (const auto* stats = dynamic_cast<const ast::ShowStats*>(&statement)) {
+        lock_manager->lock_shared_on_table(txn, table_fd(stats->table));
     } else if (const auto* insert = dynamic_cast<const ast::InsertStmt*>(&statement)) {
         lock_manager->lock_IX_on_table(txn, table_fd(insert->tab_name));
     } else if (const auto* update = dynamic_cast<const ast::UpdateStmt*>(&statement)) {
```

### `src/optimizer/optimizer.h`

```diff
diff --git a/src/optimizer/optimizer.h b/src/optimizer/optimizer.h
--- a/src/optimizer/optimizer.h
+++ b/src/optimizer/optimizer.h
@@ -42,6 +42,10 @@
             return std::make_shared<OtherPlan>(T_ShowTable, std::string());
         } else if (auto x = std::dynamic_pointer_cast<ast::ShowIndex>(query->parse)) {
             return std::make_shared<OtherPlan>(T_ShowIndex, x->tab_name);
+        } else if (auto x = std::dynamic_pointer_cast<ast::ShowColumns>(query->parse)) {
+            return std::make_shared<OtherPlan>(T_ShowColumns, x->table);
+        } else if (auto x = std::dynamic_pointer_cast<ast::ShowStats>(query->parse)) {
+            return std::make_shared<OtherPlan>(T_ShowStats, x->table);
         } else if (auto x = std::dynamic_pointer_cast<ast::DescTable>(query->parse)) {
             // desc table;
             return std::make_shared<OtherPlan>(T_DescTable, x->tab_name);
```

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table t(id int, b bigint, x float, s char(8));
insert into t values(1, 3000000000, 1.0, 'abc');
insert into t values(3, -3000000001, 3.0, 'a_c');
insert into t values(5, 0, 3.0, 'zz');
create index t(id);
show columns from t;
show stats from t;
```

**结果核对（output.txt 增量）**

```text
--- 第 6 条 ---
| Field | Type | Index |
| id | INT | YES |
| b | BIGINT | NO |
| x | FLOAT | NO |
| s | STRING | NO |
--- 第 7 条 ---
| Table | Rows | Columns | Indexes |
| t | 3 | 4 | 1 |
```

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：73 CREATE TABLE LIKE 复制表结构](./73_CREATE_TABLE_LIKE_复制表结构.md) | [下一篇：75 UPDATE / DELETE 支持 ORDER BY 与 LIMIT →](./75_UPDATE_DELETE_支持_ORDER_BY_与_LIMIT.md)
