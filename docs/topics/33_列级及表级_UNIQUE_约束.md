# 33 列级及表级 UNIQUE 约束

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：32 PRIMARY KEY 主键](./32_PRIMARY_KEY_主键.md) | [下一篇：34 DEFAULT 默认值 →](./34_DEFAULT_默认值.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 3 章 · 数据类型和约束 |
| 补丁编号与难度 | `51.patch` （高频 · 中） |
| SQL 写法 | `col INT UNIQUE/UNIQUE (col, ...)` |
| 同构变体 | PRIMARY KEY |
| 验收记录 | 6 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：已有唯一索引可以同时保护单列键和复合键。
- **代码变更**：解析列级和表级的 UNIQUE，校验键列后为每组约束建立唯一索引。
- **实现范围**：沿用基表原有的定长非空记录和唯一索引规则。

## 代码文件修改顺序

1. `src/parser/lex.l`。识别 UNIQUE 关键字，供两种约束声明使用。
2. `src/parser/yacc.y`。解析列上的 UNIQUE 标记及表级 UNIQUE 列列表。
3. `src/parser/ast.h`。保存列级标记和表级约束节点，使规划时能取得各组列。
4. `src/analyze/analyze.cpp`。分析字段和默认值时跳过独立的 UNIQUE 节点，因为它只定义键。
5. `src/optimizer/plan.h`。为建表计划增加唯一键列表，供执行阶段逐组建立索引。
6. `src/optimizer/planner.cpp`。汇总列级和表级声明，将每组键传给建表计划。
7. `src/execution/execution_manager.cpp`。先检查列引用，再创建表和唯一索引。当索引创建失败时清理刚建的表。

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
+"UNIQUE" { return UNIQUE; /* 指定操作对象是表。 */ }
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
+%token UNIQUE
 // 声明双字符比较符、输入状态以及其余关键字。
 %token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT
 
@@ -264,6 +265,16 @@
     {
         $$ = std::make_shared<ColDef>($1, $2);
     }
+    |   colName type UNIQUE
+    {
+        auto col = std::make_shared<ColDef>($1, $2);
+        col->unique = true;
+        $$ = std::move(col);
+    }
+    |   UNIQUE '(' colNameList ')'
+    {
+        $$ = std::make_shared<UniqueDef>(std::move($3));
+    }
     ;
 
 /* 把列类型和存储长度组装为 TypeLen。CHAR 使用用户给出的长度。 */
```

### `src/parser/ast.h`

```diff
diff --git a/src/parser/ast.h b/src/parser/ast.h
--- a/src/parser/ast.h
+++ b/src/parser/ast.h
@@ -103,12 +103,18 @@
 
 // CREATE TABLE 中的一项列定义。
 struct ColDef : public Field {
+    bool unique = false;
     std::string col_name;  // 新列的名称。
     std::shared_ptr<TypeLen> type_len;  // 列的数据类型及存储长度。
 
     // 保存列名及其类型定义，供建表节点使用。
     ColDef(std::string col_name_, std::shared_ptr<TypeLen> type_len_) :
             col_name(std::move(col_name_)), type_len(std::move(type_len_)) {}
+};
+
+struct UniqueDef : public Field {
+    std::vector<std::string> columns;
+    explicit UniqueDef(std::vector<std::string> cols) : columns(std::move(cols)) {}
 };
 
 // CREATE TABLE 语句节点。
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
+        std::vector<std::vector<std::string>> unique_keys_;
         std::vector<ColDef> cols_;
 };
```

### `src/optimizer/planner.cpp`

```diff
diff --git a/src/optimizer/planner.cpp b/src/optimizer/planner.cpp
--- a/src/optimizer/planner.cpp
+++ b/src/optimizer/planner.cpp
@@ -348,17 +348,23 @@
     if (auto x = std::dynamic_pointer_cast<ast::CreateTable>(query->parse)) {
         // CREATE TABLE：把语法树里的列定义逐个翻译成内部 ColDef（列名、类型、长度）
         std::vector<ColDef> col_defs;
+        std::vector<std::vector<std::string>> unique_keys;
         for (auto &field : x->fields) {
             if (auto sv_col_def = std::dynamic_pointer_cast<ast::ColDef>(field)) {
                 ColDef col_def = {.name = sv_col_def->col_name,
                                   .type = interp_sv_type(sv_col_def->type_len->type),
                                   .len = sv_col_def->type_len->len};
+                if (sv_col_def->unique) unique_keys.push_back({col_def.name});
                 col_defs.push_back(col_def);
+            } else if (auto u = std::dynamic_pointer_cast<ast::UniqueDef>(field)) {
+                unique_keys.push_back(u->columns);
             } else {
                 throw InternalError("Unexpected field type");
             }
         }
-        plannerRoot = std::make_shared<DDLPlan>(T_CreateTable, x->tab_name, std::vector<std::string>(), col_defs);
+        auto ddl = std::make_shared<DDLPlan>(T_CreateTable, x->tab_name, std::vector<std::string>(), col_defs);
+        ddl->unique_keys_ = std::move(unique_keys);
+        plannerRoot = std::move(ddl);
 
     } else if (auto x = std::dynamic_pointer_cast<ast::DropTable>(query->parse)) {
         // DROP TABLE：直接打包成删表计划
```

### `src/execution/execution_manager.cpp`

```diff
diff --git a/src/execution/execution_manager.cpp b/src/execution/execution_manager.cpp
--- a/src/execution/execution_manager.cpp
+++ b/src/execution/execution_manager.cpp
@@ -11,6 +11,7 @@
 #include "execution_manager.h"
 
 #include <cstring>
+#include <set>
 
 #include "executor_delete.h"
 #include "executor_index_scan.h"
@@ -52,7 +53,20 @@
         switch(x->tag) {
             case T_CreateTable:
             {
+                std::set<std::vector<std::string>> keys;
+                for (const auto& k : x->unique_keys_) {
+                    for (const auto& name : k) {
+                        const auto m = std::count_if(x->cols_.begin(), x->cols_.end(),
+                            [&](const auto& col) { return col.name == name; });
+                        if (m != 1 || std::count(k.begin(), k.end(), name) != 1)
+                            throw RMDBError("Invalid unique key column: " + name);
+                    }
+                    keys.insert(k);
+                }
                 sm_manager_->create_table(x->tab_name_, x->cols_, context);
+                try {
+                    for (const auto& k : keys) sm_manager_->create_index(x->tab_name_, k, context);
+                } catch (...) { sm_manager_->drop_table(x->tab_name_, context); throw; }
                 break;
             }
             case T_DropTable:
```

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table u(id int unique, a int, b int, unique(a, b));
insert into u values(1, 10, 20);
insert into u values(1, 11, 21);
insert into u values(2, 10, 20);
insert into u values(2, 10, 21);
select id from u order by id;
```

**结果核对（output.txt 增量）**

```text
--- 第 3 条 ---
failure
--- 第 4 条 ---
failure
--- 第 6 条 ---
| id |
| 1 |
| 2 |
```

> **预期失败**：以上 `insert into u values(1, 11, 21);`、`insert into u values(2, 10, 20);` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：32 PRIMARY KEY 主键](./32_PRIMARY_KEY_主键.md) | [下一篇：34 DEFAULT 默认值 →](./34_DEFAULT_默认值.md)
