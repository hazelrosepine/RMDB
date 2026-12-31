# 67 CREATE UNIQUE INDEX 唯一索引

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：66 INSERT INTO SELECT](./66_INSERT_INTO_SELECT.md) | [下一篇：68 ALTER TABLE RENAME →](./68_ALTER_TABLE_RENAME.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 6 章 · 表管理、数据写入和诊断 |
| 补丁编号与难度 | `64.patch` （高频 · 易） |
| SQL 写法 | `CREATE UNIQUE INDEX ...` |
| 同构变体 | UNIQUE 约束 / CREATE INDEX |
| 验收记录 | 12 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：基线已支持无名 CREATE INDEX，但考题常用 CREATE UNIQUE INDEX [name] ON t(c)。
- **代码变更**：扩展语法与 IndexMeta::unique 元数据，并在建索引遇到重复键时先 delete_file_pages 再关闭销毁，防止脏页残留。
- **实现范围**：已独立于基线实现并验收（含重复数据回滚测试）。

## 代码文件修改顺序

1. `src/parser/lex.l`。在词法分析中识别新增关键字或操作符记号。
2. `src/parser/yacc.y`。在语法规则中接纳新语句或子句并构造 AST 节点。
3. `src/parser/ast.h`。扩充语法树节点、枚举或语义值字段。
4. `src/system/sm_meta.h`。扩充元数据字段及其 db.meta 序列化逻辑。
5. `src/system/sm_manager.cpp`。实现建表、删表、索引、元数据或 DDL 管理逻辑。

## 完整代码 Diff

### `src/parser/lex.l`

```diff
diff --git a/src/parser/lex.l b/src/parser/lex.l
--- a/src/parser/lex.l
+++ b/src/parser/lex.l
@@ -107,6 +107,8 @@
 "CHAR" { return CHAR; /* 指定长度的字符列类型。 */ }
 "FLOAT" { return FLOAT; /* 浮点列类型。 */ }
 "INDEX" { return INDEX; /* 指定操作对象是索引。 */ }
+"UNIQUE" { return UNIQUE; }
+"ON" { return ON; }
 "AND" { return AND; /* 连接多个比较条件。 */ }
 "JOIN" {return JOIN; /* 引入另一张参与查询的表。 */}
 "EXIT" { return EXIT; /* 退出命令。 */ }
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
+%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT UNIQUE ON
 
 // 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。
 %token <sv_str> IDENTIFIER VALUE_STRING
@@ -163,7 +163,19 @@
     |   CREATE INDEX tbName '(' colNameList ')'
     {
         // 用表名和有序列名列表定义索引。
-        $$ = std::make_shared<CreateIndex>($3, $5);
+        $$ = std::make_shared<CreateIndex>($3, $5, true);
+    }
+    |   CREATE UNIQUE INDEX tbName '(' colNameList ')'
+    {
+        $$ = std::make_shared<CreateIndex>($4, $6, true);
+    }
+    |   CREATE INDEX IDENTIFIER ON tbName '(' colNameList ')'
+    {
+        $$ = std::make_shared<CreateIndex>($5, $7, true);
+    }
+    |   CREATE UNIQUE INDEX IDENTIFIER ON tbName '(' colNameList ')'
+    {
+        $$ = std::make_shared<CreateIndex>($6, $8, true);
     }
     |   DROP INDEX tbName '(' colNameList ')'
     {
```

### `src/parser/ast.h`

```diff
diff --git a/src/parser/ast.h b/src/parser/ast.h
--- a/src/parser/ast.h
+++ b/src/parser/ast.h
@@ -141,10 +141,11 @@
 struct CreateIndex : public TreeNode {
     std::string tab_name;  // 索引所在的表名。
     std::vector<std::string> col_names;  // 按 SQL 声明顺序组成索引键的列名。
+    bool is_unique = true;
 
     // 保存 CREATE INDEX 的目标表名和按声明顺序排列的索引列。
-    CreateIndex(std::string tab_name_, std::vector<std::string> col_names_) :
-            tab_name(std::move(tab_name_)), col_names(std::move(col_names_)) {}
+    CreateIndex(std::string tab_name_, std::vector<std::string> col_names_, bool is_unique_ = true) :
+            tab_name(std::move(tab_name_)), col_names(std::move(col_names_)), is_unique(is_unique_) {}
 };
 
 // DROP INDEX 语句节点。
```

### `src/system/sm_meta.h`

```diff
diff --git a/src/system/sm_meta.h b/src/system/sm_meta.h
--- a/src/system/sm_meta.h
+++ b/src/system/sm_meta.h
@@ -46,6 +46,7 @@
     int col_tot_len;                // 索引字段长度总和
     int col_num;                    // 索引字段数量
     std::vector<ColMeta> cols;      // 索引包含的字段
+    bool unique = true;
 
     // 将索引所属表、键总长度、列数及各索引列的定义写入流。
     friend std::ostream &operator<<(std::ostream &os, const IndexMeta &index) {
```

### `src/system/sm_manager.cpp`

```diff
diff --git a/src/system/sm_manager.cpp b/src/system/sm_manager.cpp
--- a/src/system/sm_manager.cpp
+++ b/src/system/sm_manager.cpp
@@ -494,6 +494,7 @@
     index.tab_name = tab_name;
     index.col_num = static_cast<int>(col_names.size());
     index.col_tot_len = 0;
+    index.unique = true;
 
     for (const auto &col_name : col_names) {
         auto col = tab.get_col(col_name);
@@ -516,6 +517,7 @@
             ih->insert_entry(index_key(index, record->data).data(), rid, context ? context->txn_ : nullptr);
         }
     } catch (...) {
+        buffer_pool_manager_->delete_file_pages(ih->fd());
         ix_manager_->close_index(ih.get());
         ix_manager_->destroy_index(tab_name, index.cols);
         throw;
```

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table t(id int, v int);
insert into t values(1, 10);
create unique index t(v);
show index from t;
insert into t values(2, 10);
insert into t values(2, 20);
update t set v = 10 where id = 2;
create table t2(id int, v int);
insert into t2 values(1, 5);
insert into t2 values(2, 5);
create unique index idx_v on t2(v);
show index from t2;
```

**结果核对（output.txt 增量）**

```text
--- 第 4 条 ---
| t | unique | (v) |
--- 第 5 条 ---
failure
--- 第 7 条 ---
failure
--- 第 11 条 ---
failure
```

> **预期失败**：以上 `insert into t values(2, 10);`、`update t set v = 10 where id = 2;`、`create unique index idx_v on t2(v);` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：66 INSERT INTO SELECT](./66_INSERT_INTO_SELECT.md) | [下一篇：68 ALTER TABLE RENAME →](./68_ALTER_TABLE_RENAME.md)
