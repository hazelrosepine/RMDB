# 61 建表和删表的 IF EXISTS 条件

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：60 EXCEPT 集合差集](./60_EXCEPT_集合差集.md) | [下一篇：62 TRUNCATE TABLE →](./62_TRUNCATE_TABLE.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 6 章 · 表管理、数据写入和诊断 |
| 补丁编号与难度 | `07.patch` （高频 · 易） |
| SQL 写法 | `CREATE TABLE IF NOT EXISTS .../DROP TABLE IF EXISTS ...` |
| 同构变体 | 条件式索引 / CREATE LIKE / SHOW 列与统计 |
| 验收记录 | 7 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：现有目录可以直接判断目标表是否存在。
- **代码变更**：在目录锁覆盖范围内检查存在性，并按语法选择跳过或执行 DDL。

## 代码文件修改顺序

1. `src/parser/lex.l`。识别 `IF` 和 `EXISTS`，与已有 NOT 记号组成条件式 DDL。
2. `src/parser/yacc.y`。解析 CREATE TABLE 的 IF NOT EXISTS 和 DROP TABLE 的 IF EXISTS。
3. `src/parser/ast.h`。为建表和删表语法树分别增加条件标记，使可选子句能传给计划器。
4. `src/optimizer/plan.h`。在 DDL 计划中保留存在性处理标记，供执行阶段决定是否跳过。
5. `src/optimizer/planner.cpp`。把建表及删表节点各自的存在性标记写入对应计划。
6. `src/execution/execution_manager.cpp`。在目录保护下检查目标表，按条件跳过重复创建或删除不存在的表。

## 完整代码 Diff

### `src/parser/lex.l`

```diff
diff --git a/src/parser/lex.l b/src/parser/lex.l
--- a/src/parser/lex.l
+++ b/src/parser/lex.l
@@ -83,7 +83,10 @@
 "ROLLBACK" { return TXN_ROLLBACK; /* 回滚事务。 */ }
 "TABLES" { return TABLES; /* 配合 SHOW 列出表。 */ }
 "CREATE" { return CREATE; /* 创建表或索引。 */ }
-"TABLE" { return TABLE; /* 指定操作对象是表。 */ }
+"TABLE" { return TABLE; }
+"IF" { return IF; }
+"NOT" { return NOT; }
+"EXISTS" { return EXISTS; /* 指定操作对象是表。 */ }
 "DROP" { return DROP; /* 删除表或索引。 */ }
 "DESC" { return DESC; /* 查看表结构，或在 ORDER BY 中表示降序。 */ }
 "INSERT" { return INSERT; /* 插入记录。 */ }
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
+%token IF NOT EXISTS
 // 声明双字符比较符、输入状态以及其余关键字。
 %token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT
 
@@ -150,6 +151,14 @@
         // $3 是新表名，$5 是括号内的字段列表。
         $$ = std::make_shared<CreateTable>($3, $5);
     }
+    |   CREATE TABLE IF NOT EXISTS tbName '(' fieldList ')'
+    {
+        auto s = std::make_shared<CreateTable>($6, $8); s->if_not_exists = true; $$ = std::move(s);
+    }
+    |   DROP TABLE IF EXISTS tbName
+    {
+        auto s = std::make_shared<DropTable>($5); s->if_exists = true; $$ = std::move(s);
+    }
     |   DROP TABLE tbName
     {
         // 记录待删除的表。
```

### `src/parser/ast.h`

```diff
diff --git a/src/parser/ast.h b/src/parser/ast.h
--- a/src/parser/ast.h
+++ b/src/parser/ast.h
@@ -113,6 +113,7 @@
 
 // CREATE TABLE 语句节点。
 struct CreateTable : public TreeNode {
+    bool if_not_exists = false;
     std::string tab_name;  // 要创建的表名。
     std::vector<std::shared_ptr<Field>> fields;  // 按 SQL 声明顺序保存的字段定义。
 
@@ -123,6 +124,7 @@
 
 // DROP TABLE 语句节点。
 struct DropTable : public TreeNode {
+    bool if_exists = false;
     std::string tab_name;  // 要删除的表名。
 
     // 保存 DROP TABLE 的目标表名。
```

### `src/optimizer/plan.h`

```diff
diff --git a/src/optimizer/plan.h b/src/optimizer/plan.h
--- a/src/optimizer/plan.h
+++ b/src/optimizer/plan.h
@@ -196,6 +196,7 @@
         ~DDLPlan(){}
         std::string tab_name_;
         std::vector<std::string> tab_col_names_;
+        bool ignore_exists_error_ = false;
         std::vector<ColDef> cols_;
 };
```

### `src/optimizer/planner.cpp`

```diff
diff --git a/src/optimizer/planner.cpp b/src/optimizer/planner.cpp
--- a/src/optimizer/planner.cpp
+++ b/src/optimizer/planner.cpp
@@ -358,11 +358,13 @@
                 throw InternalError("Unexpected field type");
             }
         }
-        plannerRoot = std::make_shared<DDLPlan>(T_CreateTable, x->tab_name, std::vector<std::string>(), col_defs);
+        auto tp = std::make_shared<DDLPlan>(T_CreateTable, x->tab_name, std::vector<std::string>(), col_defs);
+        tp->ignore_exists_error_ = x->if_not_exists; plannerRoot = std::move(tp);
 
     } else if (auto x = std::dynamic_pointer_cast<ast::DropTable>(query->parse)) {
         // DROP TABLE：直接打包成删表计划
-        plannerRoot = std::make_shared<DDLPlan>(T_DropTable, x->tab_name, std::vector<std::string>(), std::vector<ColDef>());
+        auto tp = std::make_shared<DDLPlan>(T_DropTable, x->tab_name, std::vector<std::string>(), std::vector<ColDef>());
+        tp->ignore_exists_error_ = x->if_exists; plannerRoot = std::move(tp);
 
     } else if (auto x = std::dynamic_pointer_cast<ast::CreateIndex>(query->parse)) {
         // CREATE INDEX：打包成建索引计划（传入表名和索引列列表）
```

### `src/execution/execution_manager.cpp`

```diff
diff --git a/src/execution/execution_manager.cpp b/src/execution/execution_manager.cpp
--- a/src/execution/execution_manager.cpp
+++ b/src/execution/execution_manager.cpp
@@ -52,12 +52,14 @@
         switch(x->tag) {
             case T_CreateTable:
             {
-                sm_manager_->create_table(x->tab_name_, x->cols_, context);
+                if (!x->ignore_exists_error_ || !sm_manager_->db_.is_table(x->tab_name_))
+                    sm_manager_->create_table(x->tab_name_, x->cols_, context);
                 break;
             }
             case T_DropTable:
             {
-                sm_manager_->drop_table(x->tab_name_, context);
+                if (!x->ignore_exists_error_ || sm_manager_->db_.is_table(x->tab_name_))
+                    sm_manager_->drop_table(x->tab_name_, context);
                 break;
             }
             case T_CreateIndex:
```

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table if not exists t(id int);
create table if not exists t(id int, s char(8));
insert into t values(1);
select id from t;
drop table if exists t;
drop table if exists t;
select * from t;
```

**结果核对（output.txt 增量）**

```text
--- 第 4 条 ---
| id |
| 1 |
--- 第 7 条 ---
failure
```

> **预期失败**：以上 `select * from t;` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：60 EXCEPT 集合差集](./60_EXCEPT_集合差集.md) | [下一篇：62 TRUNCATE TABLE →](./62_TRUNCATE_TABLE.md)
