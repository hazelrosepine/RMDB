# 33 PRIMARY KEY 主键

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：32 NOT NULL 非空约束](./32_NOT_NULL_非空约束.md) | [下一篇：34 列级及表级 UNIQUE 约束 →](./34_列级及表级_UNIQUE_约束.md)

| 项目 | 说明 |
| --- | --- |
| 所属模块 | 模块 3 · 数据类型和约束 |
| 功能用途 | 为表声明单列或联合主键，强制记录唯一非空并自动维护主键唯一性检查。 |
| 相关已有功能 | 基线已有普通 B+ 树索引与表元数据管理，但无主键概念和唯一性校验。 |
| 目标语法 | `col INT PRIMARY KEY/PRIMARY KEY (col, ...)` |
| 关联特性 | 列级及表级 UNIQUE |
| 本地实测 | 已通过 7 条本地 SQL 用例测试。 |

## 实现思路

- **切入点**：系统已有唯一索引机制，基表没有 NULL 存储。
- **改动概览**：校验声明列后为单列或复合主键建唯一索引。
- **边界说明**：主键复用现有唯一索引。基础表沿用项目原有的定长非空记录。

## 改动文件与步骤

1. `src/parser/lex.l`。识别 `PRIMARY` 和 `KEY`，供两种主键声明使用。
2. `src/parser/yacc.y`。识别列级主键及表级主键列清单，并分别记录到建表语法树。
3. `src/parser/ast.h`。保存列级主键标记和表级主键列名，供规划阶段组装。
4. `src/optimizer/planner.cpp`。归集主键列并检查重复的主键声明，把列名随建表计划传下去。
5. `src/execution/execution_manager.cpp`。校验每个主键列存在且只列出一次，在创建表后按声明顺序建立唯一索引。

## 代码改动对照

### `src/parser/lex.l`

```diff
@@ -83,7 +83,9 @@
 "ROLLBACK" { return TXN_ROLLBACK; /* 回滚事务。 */ }
 "TABLES" { return TABLES; /* 配合 SHOW 列出表。 */ }
 "CREATE" { return CREATE; /* 创建表或索引。 */ }
-"TABLE" { return TABLE; /* 指定操作对象是表。 */ }
+"TABLE" { return TABLE; }
+"PRIMARY" { return PRIMARY; }
+"KEY" { return KEY; /* 指定操作对象是表。 */ }
 "DROP" { return DROP; /* 删除表或索引。 */ }
 "DESC" { return DESC; /* 查看表结构，或在 ORDER BY 中表示降序。 */ }
 "INSERT" { return INSERT; /* 插入记录。 */ }
```

### `src/parser/yacc.y`

```diff
@@ -33,6 +33,7 @@
 %token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY
 WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY
 // 声明双字符比较符、输入状态以及其余关键字。
+%token PRIMARY KEY
 %token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT
 
 // 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。
@@ -51,7 +52,7 @@
 %type <sv_val> value
 %type <sv_vals> valueList
 %type <sv_str> tbName colName
-%type <sv_strs> tableList colNameList
+%type <sv_strs> tableList colNameList opt_primary_key
 %type <sv_col> col
 %type <sv_cols> colList selector
 %type <sv_set_clause> setClause
@@ -145,10 +146,12 @@
 
 /* 解析创建、删除或查看表结构的语句，以及创建或删除索引的语句。 */
 ddl:
-        CREATE TABLE tbName '(' fieldList ')'
+        CREATE TABLE tbName '(' fieldList opt_primary_key ')'
     {
         // $3 是新表名，$5 是括号内的字段列表。
-        $$ = std::make_shared<CreateTable>($3, $5);
+        auto stmt = std::make_shared<CreateTable>($3, $5);
+        stmt->primary_key = std::move($6);
+        $$ = std::move(stmt);
     }
     |   DROP TABLE tbName
     {
@@ -233,6 +236,10 @@
         %empty { $$ = {}; }
     |   AS IDENTIFIER { $$ = $2; }
     ;
+opt_primary_key:
+        %empty { $$ = {}; }
+    |   ',' PRIMARY KEY '(' colNameList ')' { $$ = std::move($5); }
+    ;
 
 /* 按声明顺序收集 CREATE TABLE 的字段定义。 */
 fieldList:
@@ -263,6 +270,12 @@
         colName type
     {
         $$ = std::make_shared<ColDef>($1, $2);
+    }
+    |   colName type PRIMARY KEY
+    {
+        auto col = std::make_shared<ColDef>($1, $2);
+        col->primary = true;
+        $$ = std::move(col);
     }
     ;
```

### `src/parser/ast.h`

```diff
@@ -103,6 +103,7 @@
 
 // CREATE TABLE 中的一项列定义。
 struct ColDef : public Field {
+    bool primary = false;
     std::string col_name;  // 新列的名称。
     std::shared_ptr<TypeLen> type_len;  // 列的数据类型及存储长度。
 
@@ -113,6 +114,7 @@
 
 // CREATE TABLE 语句节点。
 struct CreateTable : public TreeNode {
+    std::vector<std::string> primary_key;
     std::string tab_name;  // 要创建的表名。
     std::vector<std::shared_ptr<Field>> fields;  // 按 SQL 声明顺序保存的字段定义。
```

### `src/optimizer/planner.cpp`

```diff
@@ -348,17 +348,22 @@
     if (auto x = std::dynamic_pointer_cast<ast::CreateTable>(query->parse)) {
         // CREATE TABLE：把语法树里的列定义逐个翻译成内部 ColDef（列名、类型、长度）
         std::vector<ColDef> col_defs;
+        auto primary = x->primary_key;
         for (auto &field : x->fields) {
             if (auto sv_col_def = std::dynamic_pointer_cast<ast::ColDef>(field)) {
                 ColDef col_def = {.name = sv_col_def->col_name,
                                   .type = interp_sv_type(sv_col_def->type_len->type),
                                   .len = sv_col_def->type_len->len};
+                if (sv_col_def->primary) {
+                    if (!primary.empty()) throw RMDBError("Multiple primary keys");
+                    primary.push_back(col_def.name);
+                }
                 col_defs.push_back(col_def);
             } else {
                 throw InternalError("Unexpected field type");
             }
         }
-        plannerRoot = std::make_shared<DDLPlan>(T_CreateTable, x->tab_name, std::vector<std::string>(), col_defs);
+        plannerRoot = std::make_shared<DDLPlan>(T_CreateTable, x->tab_name, primary, col_defs);
 
     } else if (auto x = std::dynamic_pointer_cast<ast::DropTable>(query->parse)) {
         // DROP TABLE：直接打包成删表计划
```

### `src/execution/execution_manager.cpp`

```diff
@@ -52,7 +52,17 @@
         switch(x->tag) {
             case T_CreateTable:
             {
+                for (const auto& name : x->tab_col_names_) {
+                    const auto m = std::count_if(x->cols_.begin(), x->cols_.end(),
+                        [&](const auto& col) { return col.name == name; });
+                    if (m != 1 || std::count(x->tab_col_names_.begin(), x->tab_col_names_.end(), name) != 1)
+                        throw RMDBError("Invalid primary key column: " + name);
+                }
                 sm_manager_->create_table(x->tab_name_, x->cols_, context);
+                if (!x->tab_col_names_.empty()) {
+                    try { sm_manager_->create_index(x->tab_name_, x->tab_col_names_, context); }
+                    catch (...) { sm_manager_->drop_table(x->tab_name_, context); throw; }
+                }
                 break;
             }
             case T_DropTable:
```

## 本地测试 SQL 与输出

### 测试用例

```sql
create table pk1(id int primary key, name char(8));
insert into pk1 values(1, 'a');
insert into pk1 values(1, 'b');
create table pk2(a int, b int, name char(8), primary key(a, b));
insert into pk2 values(1, 1, 'x');
insert into pk2 values(1, 2, 'y');
insert into pk2 values(1, 1, 'z');
```

**实测输出（output.txt）**

```text
--- 第 3 条 ---
failure
--- 第 7 条 ---
failure
```

> **预期报错**：以上 `insert into pk1 values(1, 'b');`、`insert into pk2 values(1, 1, 'z');` 均按预期返回 `failure` 或 `abort`。

---

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：32 NOT NULL 非空约束](./32_NOT_NULL_非空约束.md) | [下一篇：34 列级及表级 UNIQUE 约束 →](./34_列级及表级_UNIQUE_约束.md)
