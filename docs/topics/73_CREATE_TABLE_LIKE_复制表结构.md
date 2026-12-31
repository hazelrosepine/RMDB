# 73 CREATE TABLE LIKE 复制表结构

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：72 CREATE / DROP INDEX IF [NOT] EXISTS](./72_CREATE_DROP_INDEX_IF_NOT_EXISTS.md) | [下一篇：74 SHOW COLUMNS 与 SHOW STATS →](./74_SHOW_COLUMNS_与_SHOW_STATS.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 6 章 · 表管理、数据写入和诊断 |
| 补丁编号与难度 | `52b.patch` （中频 · 中） |
| SQL 写法 | `CREATE TABLE t2 LIKE t1` |
| 同构变体 | CREATE TABLE |
| 验收记录 | 10 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：常需快速创建一个与已有表列定义完全相同的新空表。
- **代码变更**：在系统管理器中读取源表 ColMeta 并以相同列布局新建空表。
- **实现范围**：已独立于基线实现并验收（由原 52 拆分）。

## 代码文件修改顺序

1. `src/parser/lex.l`。在词法分析中识别新增关键字或操作符记号。
2. `src/parser/yacc.y`。在语法规则中接纳新语句或子句并构造 AST 节点。
3. `src/parser/ast.h`。扩充语法树节点、枚举或语义值字段。
4. `src/system/sm_manager.h`。声明新增的系统管理接口或内存状态。
5. `src/system/sm_manager.cpp`。实现建表、删表、索引、元数据或 DDL 管理逻辑。
6. `src/optimizer/plan.h`。新增计划节点标签与 Plan 子类。
7. `src/optimizer/planner.cpp`。将 Query 转化为对应的扫描、过滤、连接、排序或 DDL 计划。
8. `src/execution/execution_manager.cpp`。分派新增 DDL/工具命令或调整结果输出。
9. `src/rmdb.cpp`。调整表锁范围或请求级执行流程。

## 完整代码 Diff

### `src/parser/lex.l`

```diff
diff --git a/src/parser/lex.l b/src/parser/lex.l
--- a/src/parser/lex.l
+++ b/src/parser/lex.l
@@ -83,7 +83,8 @@
 "ROLLBACK" { return TXN_ROLLBACK; /* 回滚事务。 */ }
 "TABLES" { return TABLES; /* 配合 SHOW 列出表。 */ }
 "CREATE" { return CREATE; /* 创建表或索引。 */ }
-"TABLE" { return TABLE; /* 指定操作对象是表。 */ }
+"TABLE" { return TABLE; }
+"LIKE" { return LIKE; /* 指定操作对象是表。 */ }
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
+%token LIKE
 // 声明双字符比较符、输入状态以及其余关键字。
 %token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT
 
@@ -150,6 +151,8 @@
         // $3 是新表名，$5 是括号内的字段列表。
         $$ = std::make_shared<CreateTable>($3, $5);
     }
+    |   CREATE TABLE tbName LIKE tbName { $$ = std::make_shared<CreateTableLike>($3, $5);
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
@@ -111,6 +111,11 @@
             col_name(std::move(col_name_)), type_len(std::move(type_len_)) {}
 };
 
+struct CreateTableLike : public TreeNode {
+    std::string target, source;
+    CreateTableLike(std::string t, std::string s) : target(std::move(t)), source(std::move(s)) {}
+};
+
 // CREATE TABLE 语句节点。
 struct CreateTable : public TreeNode {
     std::string tab_name;  // 要创建的表名。
```

### `src/system/sm_manager.h`

```diff
diff --git a/src/system/sm_manager.h b/src/system/sm_manager.h
--- a/src/system/sm_manager.h
+++ b/src/system/sm_manager.h
@@ -96,6 +96,7 @@
 
     // 根据列定义计算每列的偏移量，创建并打开记录文件，然后保存表元数据。
     void create_table(const std::string& tab_name, const std::vector<ColDef>& col_defs, Context* context);
+    void create_table_like(const std::string& target, const std::string& source, Context* context);
 
     // 删除指定表的记录文件和索引文件，并更新数据库元数据。
     void drop_table(const std::string& tab_name, Context* context);
```

### `src/system/sm_manager.cpp`

```diff
diff --git a/src/system/sm_manager.cpp b/src/system/sm_manager.cpp
--- a/src/system/sm_manager.cpp
+++ b/src/system/sm_manager.cpp
@@ -625,3 +625,17 @@
     // 2. 调用已经实现的删除索引函数
     drop_index(tab_name, col_names, context);
 }
+
+void SmManager::create_table_like(const std::string& target, const std::string& source, Context* context) {
+    const auto& orig = db_.get_table(source);
+    std::vector<ColDef> cols;
+    for (const auto& c : orig.cols) cols.push_back({c.name, c.type, c.len});
+    create_table(target, cols, context);
+    try {
+        for (const auto& idx : orig.indexes) {
+            std::vector<std::string> names;
+            for (const auto& c : idx.cols) names.push_back(c.name);
+            create_index(target, names, context);
+        }
+    } catch (...) { drop_table(target, context); throw; }
+}
```

### `src/optimizer/plan.h`

```diff
diff --git a/src/optimizer/plan.h b/src/optimizer/plan.h
--- a/src/optimizer/plan.h
+++ b/src/optimizer/plan.h
@@ -28,6 +28,7 @@
     T_Aggregate,
     T_DescTable,
     T_CreateTable,
+    T_CreateTableLike,
     T_DropTable,
     T_CreateIndex,
     T_DropIndex,
```

### `src/optimizer/planner.cpp`

```diff
diff --git a/src/optimizer/planner.cpp b/src/optimizer/planner.cpp
--- a/src/optimizer/planner.cpp
+++ b/src/optimizer/planner.cpp
@@ -360,6 +360,8 @@
         }
         plannerRoot = std::make_shared<DDLPlan>(T_CreateTable, x->tab_name, std::vector<std::string>(), col_defs);
 
+    } else if (auto x = std::dynamic_pointer_cast<ast::CreateTableLike>(query->parse)) {
+        plannerRoot = std::make_shared<DDLPlan>(T_CreateTableLike, x->target, std::vector<std::string>{x->source}, std::vector<ColDef>{});
     } else if (auto x = std::dynamic_pointer_cast<ast::DropTable>(query->parse)) {
         // DROP TABLE：直接打包成删表计划
         plannerRoot = std::make_shared<DDLPlan>(T_DropTable, x->tab_name, std::vector<std::string>(), std::vector<ColDef>());
```

### `src/execution/execution_manager.cpp`

```diff
diff --git a/src/execution/execution_manager.cpp b/src/execution/execution_manager.cpp
--- a/src/execution/execution_manager.cpp
+++ b/src/execution/execution_manager.cpp
@@ -55,6 +55,8 @@
                 sm_manager_->create_table(x->tab_name_, x->cols_, context);
                 break;
             }
+            case T_CreateTableLike:
+                sm_manager_->create_table_like(x->tab_name_, x->tab_col_names_.at(0), context); break;
             case T_DropTable:
             {
                 sm_manager_->drop_table(x->tab_name_, context);
```

### `src/rmdb.cpp`

```diff
diff --git a/src/rmdb.cpp b/src/rmdb.cpp
--- a/src/rmdb.cpp
+++ b/src/rmdb.cpp
@@ -94,7 +94,7 @@
         return;
     }
 
-    if (dynamic_cast<const ast::CreateTable*>(&statement) || dynamic_cast<const ast::DropTable*>(&statement) ||
+    if (dynamic_cast<const ast::CreateTable*>(&statement) || dynamic_cast<const ast::CreateTableLike*>(&statement) || dynamic_cast<const ast::DropTable*>(&statement) ||
         dynamic_cast<const ast::CreateIndex*>(&statement) || dynamic_cast<const ast::DropIndex*>(&statement)) {
         lock_manager->lock_exclusive_on_table(txn, catalog_fd);
         return;
```

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table t(id int, b bigint, x float, s char(8));
insert into t values(1, 3000000000, 1.0, 'abc');
insert into t values(3, -3000000001, 3.0, 'a_c');
insert into t values(5, 0, 3.0, 'zz');
create index t(id);
create table t_copy like t;
insert into t_copy values(10, 0, 1.0, 'cp');
insert into t_copy values(10, 0, 2.0, 'dup');
select id, s from t_copy;
select count(*) from t_copy;
```

**结果核对（output.txt 增量）**

```text
--- 第 8 条 ---
failure
--- 第 9 条 ---
| id | s |
| 10 | cp |
--- 第 10 条 ---
| COUNT(*) |
| 1 |
```

> **预期失败**：以上 `insert into t_copy values(10, 0, 2.0, 'dup');` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：72 CREATE / DROP INDEX IF [NOT] EXISTS](./72_CREATE_DROP_INDEX_IF_NOT_EXISTS.md) | [下一篇：74 SHOW COLUMNS 与 SHOW STATS →](./74_SHOW_COLUMNS_与_SHOW_STATS.md)
