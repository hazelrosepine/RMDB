# 72 CREATE / DROP INDEX IF [NOT] EXISTS

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：71 WITH 公共表表达式 CTE](./71_WITH_公共表表达式_CTE.md) | [下一篇：73 CREATE TABLE LIKE 复制表结构 →](./73_CREATE_TABLE_LIKE_复制表结构.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 6 章 · 表管理、数据写入和诊断 |
| 补丁编号与难度 | `52a.patch` （中频 · 易） |
| SQL 写法 | `DROP INDEX IF EXISTS ...` |
| 同构变体 | 建表/删表 IF EXISTS |
| 验收记录 | 10 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：幂等 DDL 脚本需在索引已存在或不存在时安全跳过。
- **代码变更**：给 CreateIndex / DropIndex 增加条件标记，跳过重复创建或不存在删除。
- **实现范围**：已独立于基线实现并验收（由原 52 拆分）。

## 代码文件修改顺序

1. `src/parser/lex.l`。在词法分析中识别新增关键字或操作符记号。
2. `src/parser/yacc.y`。在语法规则中接纳新语句或子句并构造 AST 节点。
3. `src/parser/ast.h`。扩充语法树节点、枚举或语义值字段。
4. `src/optimizer/plan.h`。新增计划节点标签与 Plan 子类。
5. `src/optimizer/planner.cpp`。将 Query 转化为对应的扫描、过滤、连接、排序或 DDL 计划。
6. `src/execution/execution_manager.cpp`。分派新增 DDL/工具命令或调整结果输出。

## 完整代码 Diff

### `src/parser/lex.l`

```diff
diff --git a/src/parser/lex.l b/src/parser/lex.l
--- a/src/parser/lex.l
+++ b/src/parser/lex.l
@@ -107,6 +107,9 @@
 "CHAR" { return CHAR; /* 指定长度的字符列类型。 */ }
 "FLOAT" { return FLOAT; /* 浮点列类型。 */ }
 "INDEX" { return INDEX; /* 指定操作对象是索引。 */ }
+"IF" { return IF; }
+"NOT" { return NOT; }
+"EXISTS" { return EXISTS; }
 "AND" { return AND; /* 连接多个比较条件。 */ }
 "JOIN" {return JOIN; /* 引入另一张参与查询的表。 */}
 "EXIT" { return EXIT; /* 退出命令。 */ }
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
 
@@ -170,6 +171,14 @@
         // 用表名和有序列名列表定位待删除的索引。
         $$ = std::make_shared<DropIndex>($3, $5);
     }
+    |   CREATE INDEX IF NOT EXISTS tbName '(' colNameList ')'
+    {
+        auto s = std::make_shared<CreateIndex>($6, $8); s->if_not_exists = true; $$ = std::move(s);
+    }
+    |   DROP INDEX IF EXISTS tbName '(' colNameList ')'
+    {
+        auto s = std::make_shared<DropIndex>($5, $7); s->if_exists = true; $$ = std::move(s);
+    }
     ;
 
 /* 解析增删改查，收集各语句的表名、值、赋值、筛选及查询子句。 */
```

### `src/parser/ast.h`

```diff
diff --git a/src/parser/ast.h b/src/parser/ast.h
--- a/src/parser/ast.h
+++ b/src/parser/ast.h
@@ -139,6 +139,7 @@
 
 // CREATE INDEX 语句节点。
 struct CreateIndex : public TreeNode {
+    bool if_not_exists = false;
     std::string tab_name;  // 索引所在的表名。
     std::vector<std::string> col_names;  // 按 SQL 声明顺序组成索引键的列名。
 
@@ -149,6 +150,7 @@
 
 // DROP INDEX 语句节点。
 struct DropIndex : public TreeNode {
+    bool if_exists = false;
     std::string tab_name;  // 索引所在的表名。
     std::vector<std::string> col_names;  // 按索引键顺序排列的列名，用于定位索引。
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
@@ -366,11 +366,13 @@
 
     } else if (auto x = std::dynamic_pointer_cast<ast::CreateIndex>(query->parse)) {
         // CREATE INDEX：打包成建索引计划（传入表名和索引列列表）
-        plannerRoot = std::make_shared<DDLPlan>(T_CreateIndex, x->tab_name, x->col_names, std::vector<ColDef>());
+        auto ip = std::make_shared<DDLPlan>(T_CreateIndex, x->tab_name, x->col_names, std::vector<ColDef>());
+        ip->ignore_exists_error_ = x->if_not_exists; plannerRoot = std::move(ip);
 
     } else if (auto x = std::dynamic_pointer_cast<ast::DropIndex>(query->parse)) {
         // DROP INDEX：打包成删索引计划
-        plannerRoot = std::make_shared<DDLPlan>(T_DropIndex, x->tab_name, x->col_names, std::vector<ColDef>());
+        auto ip = std::make_shared<DDLPlan>(T_DropIndex, x->tab_name, x->col_names, std::vector<ColDef>());
+        ip->ignore_exists_error_ = x->if_exists; plannerRoot = std::move(ip);
 
     // ==================== 2. DML 语句（数据的增删改查） ====================
     } else if (auto x = std::dynamic_pointer_cast<ast::InsertStmt>(query->parse)) {
```

### `src/execution/execution_manager.cpp`

```diff
diff --git a/src/execution/execution_manager.cpp b/src/execution/execution_manager.cpp
--- a/src/execution/execution_manager.cpp
+++ b/src/execution/execution_manager.cpp
@@ -62,12 +62,15 @@
             }
             case T_CreateIndex:
             {
-                sm_manager_->create_index(x->tab_name_, x->tab_col_names_, context);
+                if (!x->ignore_exists_error_ || !sm_manager_->db_.get_table(x->tab_name_).is_index(x->tab_col_names_))
+                    sm_manager_->create_index(x->tab_name_, x->tab_col_names_, context);
                 break;
             }
             case T_DropIndex:
             {
-                sm_manager_->drop_index(x->tab_name_, x->tab_col_names_, context);
+                if (!x->ignore_exists_error_ || (sm_manager_->db_.is_table(x->tab_name_) &&
+                    sm_manager_->db_.get_table(x->tab_name_).is_index(x->tab_col_names_)))
+                    sm_manager_->drop_index(x->tab_name_, x->tab_col_names_, context);
                 break;
             }
             default:
```

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table t(id int, b bigint, x float, s char(8));
insert into t values(1, 3000000000, 1.0, 'abc');
insert into t values(3, -3000000001, 3.0, 'a_c');
insert into t values(5, 0, 3.0, 'zz');
create index if not exists t(id);
create index if not exists t(id);
drop index if exists t(id);
drop index if exists t(id);
drop index if exists missing(id);
select id from t where id = 3;
```

**结果核对（output.txt 增量）**

```text
--- 第 10 条 ---
| id |
| 3 |
```

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：71 WITH 公共表表达式 CTE](./71_WITH_公共表表达式_CTE.md) | [下一篇：73 CREATE TABLE LIKE 复制表结构 →](./73_CREATE_TABLE_LIKE_复制表结构.md)
