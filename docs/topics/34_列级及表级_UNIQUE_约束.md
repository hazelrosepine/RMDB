# 34 列级及表级 UNIQUE 约束

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：33 PRIMARY KEY 主键](./33_PRIMARY_KEY_主键.md) | [下一篇：35 DEFAULT 默认值 →](./35_DEFAULT_默认值.md)

| 项目 | 说明 |
| --- | --- |
| 所属模块 | 模块 3 · 数据类型和约束 |
| 功能用途 | 保证单列或多列组合在表内不出现重复值，防止业务唯一键冲突。 |
| 相关已有功能 | 基线 `CREATE TABLE` 仅接受纯列定义，无列级或表级唯一约束。 |
| 目标语法 | `col INT UNIQUE/UNIQUE (col, ...)` |
| 关联特性 | PRIMARY KEY |
| 本地实测 | 已通过 6 条本地 SQL 用例测试。 |

## 实现思路

- **切入点**：已有唯一索引可以同时保护单列键和复合键。
- **改动概览**：解析列级和表级的 UNIQUE，校验键列后为每组约束建立唯一索引。
- **边界说明**：沿用基表原有的定长非空记录和唯一索引规则。

## 改动文件与步骤

1. `src/parser/lex.l`。识别 UNIQUE 关键字，供两种约束声明使用。
2. `src/parser/yacc.y`。解析列上的 UNIQUE 标记及表级 UNIQUE 列列表。
3. `src/parser/ast.h`。保存列级标记和表级约束节点，使规划时能取得各组列。
4. `src/analyze/analyze.cpp`。分析字段和默认值时跳过独立的 UNIQUE 节点，因为它只定义键。
5. `src/optimizer/plan.h`。为建表计划增加唯一键列表，供执行阶段逐组建立索引。
6. `src/optimizer/planner.cpp`。汇总列级和表级声明，将每组键传给建表计划。
7. `src/execution/execution_manager.cpp`。先检查列引用，再创建表和唯一索引。当索引创建失败时清理刚建的表。

## 代码改动对照

### `src/parser/lex.l`

```diff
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

## 本地测试 SQL 与输出

### 测试用例

```sql
create table u(id int unique, a int, b int, unique(a, b));
insert into u values(1, 10, 20);
insert into u values(1, 11, 21);
insert into u values(2, 10, 20);
insert into u values(2, 10, 21);
select id from u order by id;
```

**实测输出（output.txt）**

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

> **预期报错**：以上 `insert into u values(1, 11, 21);`、`insert into u values(2, 10, 20);` 均按预期返回 `failure` 或 `abort`。

---

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：33 PRIMARY KEY 主键](./33_PRIMARY_KEY_主键.md) | [下一篇：35 DEFAULT 默认值 →](./35_DEFAULT_默认值.md)
