# 28 BOOL 与 BOOLEAN

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：27 定长简化版 VARCHAR](./27_定长简化版_VARCHAR.md) | [下一篇：29 DOUBLE 类型 →](./29_DOUBLE_类型.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 3 章 · 数据类型和约束 |
| 补丁编号与难度 | `24.patch` （高频 · 易） |
| SQL 写法 | `col BOOL/col BOOLEAN` |
| 同构变体 | TINYINT / SMALLINT |
| 验收记录 | 6 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：真假值可用固定宽度编码。
- **代码变更**：接受 TRUE、FALSE、0 和 1，并为比较、索引及输出补齐类型处理。

## 代码文件修改顺序

1. `src/parser/lex.l`。识别两种类型拼写和 TRUE、FALSE 字面量。
2. `src/parser/yacc.y`。将两种声明解析为同一固定宽度类型，并把真假字面量解析为整数 1 和 0。
3. `src/parser/ast.h`。增加布尔类型枚举，以便建表语法树保留布尔列的类型身份。
4. `src/parser/ast_printer.h`。添加布尔类型的显示名称，使语法树输出能正确显示列类型。
5. `src/defs.h`。注册运行时布尔列类型及名称，供目录、类型检查和错误信息使用。
6. `src/common/common.h`。只接受 0 和 1 作为布尔赋值，并支持按整数宽度把布尔值写入记录。
7. `src/analyze/analyze.cpp`。在谓词绑定时将整数字面量转换为布尔列可比较的值，并沿用布尔赋值的值域检查。
8. `src/optimizer/planner.h`。将语法类型映射到运行时布尔列类型，使 DDL 建立正确的表结构。
9. `src/execution/execution_manager.cpp`。把布尔记录中的整数编码格式化为 `TRUE` 或 `FALSE`。
10. `src/execution/executor_abstract.h`。让布尔比较进入整数表示对应的比较路径，使扫描过滤能解释布尔字段。
11. `src/execution/executor_index_scan.h`。为布尔索引列生成整数边界，使它可参与索引扫描。
12. `src/index/ix_index_handle.h`。按整数编码比较布尔索引键，使索引顺序与谓词比较相符。

## 完整代码 Diff

### `src/parser/lex.l`

```diff
diff --git a/src/parser/lex.l b/src/parser/lex.l
--- a/src/parser/lex.l
+++ b/src/parser/lex.l
@@ -102,6 +102,10 @@
 "AS" { return AS; /* 引出聚合结果的别名。 */ }
 "LIMIT" { return LIMIT; /* 引出查询返回行数的上限。 */ }
 "INT" { return INT; /* 整数列类型。 */ }
+"BOOL" { return BOOL; }
+"BOOLEAN" { return BOOLEAN; }
+"TRUE" { return TRUE; }
+"FALSE" { return FALSE; }
 "BIGINT" { return BIGINT; /* 64 位整数列类型。 */ }
 "DATETIME" { return DATETIME; /* 日期时间列类型。 */ }
 "CHAR" { return CHAR; /* 指定长度的字符列类型。 */ }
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
+%token BOOL BOOLEAN TRUE FALSE
 // 声明双字符比较符、输入状态以及其余关键字。
 %token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT
 
@@ -272,6 +273,8 @@
     {
         $$ = std::make_shared<TypeLen>(SV_TYPE_INT, sizeof(int));
     }
+    |   BOOL { $$ = std::make_shared<TypeLen>(SV_TYPE_BOOL, sizeof(int)); }
+    |   BOOLEAN { $$ = std::make_shared<TypeLen>(SV_TYPE_BOOL, sizeof(int)); }
     |   BIGINT
     {
         $$ = std::make_shared<TypeLen>(SV_TYPE_BIGINT, sizeof(std::int64_t));
@@ -322,6 +325,9 @@
     |   VALUE_STRING
     {
         $$ = std::make_shared<StringLit>($1);
+    }
+    |   TRUE { $$ = std::make_shared<IntLit>(1); }
+    |   FALSE { $$ = std::make_shared<IntLit>(0);
     }
     ;
```

### `src/parser/ast.h`

```diff
diff --git a/src/parser/ast.h b/src/parser/ast.h
--- a/src/parser/ast.h
+++ b/src/parser/ast.h
@@ -30,7 +30,7 @@
     SV_TYPE_FLOAT,  // 浮点数 FLOAT。
     SV_TYPE_STRING,  // 定长字符类型 CHAR。
     SV_TYPE_BIGINT,  // 64 位整数 BIGINT。
-    SV_TYPE_DATETIME  // 日期时间 DATETIME。
+    SV_TYPE_DATETIME, SV_TYPE_BOOL  // 日期时间 DATETIME。
 };
 
 // WHERE 比较条件使用的运算符。
```

### `src/defs.h`

```diff
diff --git a/src/defs.h b/src/defs.h
--- a/src/defs.h
+++ b/src/defs.h
@@ -46,7 +46,7 @@
 
 enum ColType {
     // 元数据保存枚举整数值，新增类型追加在末尾。
-    TYPE_INT, TYPE_FLOAT, TYPE_STRING, TYPE_BIGINT, TYPE_DATETIME
+    TYPE_INT, TYPE_FLOAT, TYPE_STRING, TYPE_BIGINT, TYPE_DATETIME, TYPE_BOOL
 };
 
 inline bool is_integer_type(ColType type) {
@@ -60,6 +60,7 @@
             {TYPE_FLOAT,  "FLOAT"},
             {TYPE_STRING, "STRING"},
             {TYPE_BIGINT, "BIGINT"},
+            {TYPE_BOOL, "BOOL"},
             {TYPE_DATETIME, "DATETIME"}
     };
     return m.at(type);
```

### `src/common/common.h`

```diff
diff --git a/src/common/common.h b/src/common/common.h
--- a/src/common/common.h
+++ b/src/common/common.h
@@ -69,7 +69,10 @@
 
     // INSERT 和 UPDATE 共用写入检查。普通整数字面量可无损扩宽到 BIGINT。
     void coerce_for_assignment(ColType column_type) {
-        if (column_type == TYPE_BIGINT && type == TYPE_INT) {
+        if (column_type == TYPE_BOOL && type == TYPE_INT) {
+            if (int_val != 0 && int_val != 1) throw RMDBError("BOOL requires TRUE, FALSE, 0 or 1");
+            type = TYPE_BOOL;
+        } else if (column_type == TYPE_BIGINT && type == TYPE_INT) {
             set_bigint(int_val);
         } else if (column_type == TYPE_DATETIME && type == TYPE_STRING) {
             datetime_val = parse_datetime(str_val);
@@ -84,7 +87,7 @@
     void init_raw(int len) {
         assert(raw == nullptr);
         raw = std::make_shared<RmRecord>(len);
-        if (type == TYPE_INT) {
+        if (type == TYPE_INT || type == TYPE_BOOL) {
             assert(len == sizeof(int));
             *(int *)(raw->data) = int_val;
         } else if (type == TYPE_BIGINT) {
```

### `src/analyze/analyze.cpp`

```diff
diff --git a/src/analyze/analyze.cpp b/src/analyze/analyze.cpp
--- a/src/analyze/analyze.cpp
+++ b/src/analyze/analyze.cpp
@@ -197,7 +197,8 @@
         ColType rhs_type;
         if (cond.is_rhs_val) {
             // 带引号的日期字面量保留字符串形式，直到知道目标列是 DATETIME。
-            if ((lhs_type == TYPE_DATETIME && cond.rhs_val.type == TYPE_STRING) ||
+            if ((lhs_type == TYPE_BOOL && cond.rhs_val.type == TYPE_INT) ||
+                (lhs_type == TYPE_DATETIME && cond.rhs_val.type == TYPE_STRING) ||
                 (lhs_type == TYPE_BIGINT && cond.rhs_val.type == TYPE_INT)) {
                 cond.rhs_val.coerce_for_assignment(lhs_type);
             }
```

### `src/optimizer/planner.h`

```diff
diff --git a/src/optimizer/planner.h b/src/optimizer/planner.h
--- a/src/optimizer/planner.h
+++ b/src/optimizer/planner.h
@@ -63,7 +63,7 @@
         std::map<ast::SvType, ColType> m = {
             {ast::SV_TYPE_INT, TYPE_INT}, {ast::SV_TYPE_FLOAT, TYPE_FLOAT},
             {ast::SV_TYPE_STRING, TYPE_STRING}, {ast::SV_TYPE_BIGINT, TYPE_BIGINT},
-            {ast::SV_TYPE_DATETIME, TYPE_DATETIME}};
+            {ast::SV_TYPE_DATETIME, TYPE_DATETIME}, {ast::SV_TYPE_BOOL, TYPE_BOOL}};
         return m.at(sv_type);
     }
 };
```

### `src/execution/executor_abstract.h`

```diff
diff --git a/src/execution/executor_abstract.h b/src/execution/executor_abstract.h
--- a/src/execution/executor_abstract.h
+++ b/src/execution/executor_abstract.h
@@ -95,7 +95,7 @@
                 if (!compare(string_at(lhs_data, lhs.len), string_at(rhs_data, rhs_len), condition.op)) {
                     return false;
                 }
-            } else if (lhs.type == TYPE_DATETIME ||
+            } else if (lhs.type == TYPE_BOOL || lhs.type == TYPE_DATETIME ||
                        (is_integer_type(lhs.type) && is_integer_type(rhs_type))) {
                 // double 无法区分所有相邻的 64 位整数，整型条件统一用 int64_t 比较。
                 if (!compare(integer_at(lhs_data, lhs.type), integer_at(rhs_data, rhs_type), condition.op)) {
```

### `src/execution/executor_index_scan.h`

```diff
diff --git a/src/execution/executor_index_scan.h b/src/execution/executor_index_scan.h
--- a/src/execution/executor_index_scan.h
+++ b/src/execution/executor_index_scan.h
@@ -28,6 +28,7 @@
 
     static void fill_extreme(char* dest, const ColMeta& column, bool maximum) {
         switch (column.type) {
+            case TYPE_BOOL:
             case TYPE_INT: {
                 const int value = maximum ? std::numeric_limits<int>::max() : std::numeric_limits<int>::min();
                 std::memcpy(dest, &value, sizeof(value));
```

### `src/execution/execution_manager.cpp`

```diff
diff --git a/src/execution/execution_manager.cpp b/src/execution/execution_manager.cpp
--- a/src/execution/execution_manager.cpp
+++ b/src/execution/execution_manager.cpp
@@ -172,7 +172,10 @@
             std::string col_str;
             // 投影后的数值字段可能不在自然对齐的位置，使用 memcpy 安全读出数值。
             char *rec_buf = Tuple->data + col.offset;
-            if (col.type == TYPE_INT) {
+            if (col.type == TYPE_BOOL) {
+                int value; std::memcpy(&value, rec_buf, sizeof(value));
+                col_str = value == 0 ? "FALSE" : "TRUE";
+            } else if (col.type == TYPE_INT) {
                 int value;
                 std::memcpy(&value, rec_buf, sizeof(value));
                 col_str = std::to_string(value);
```

### `src/index/ix_index_handle.h`

```diff
diff --git a/src/index/ix_index_handle.h b/src/index/ix_index_handle.h
--- a/src/index/ix_index_handle.h
+++ b/src/index/ix_index_handle.h
@@ -22,6 +22,7 @@
 
 inline int ix_compare(const char *a, const char *b, ColType type, int col_len) {
     switch (type) {
+        case TYPE_BOOL:
         case TYPE_INT: {
             int ia = *(int *)a;
             int ib = *(int *)b;
```

### `src/parser/ast_printer.h`

```diff
diff --git a/src/parser/ast_printer.h b/src/parser/ast_printer.h
--- a/src/parser/ast_printer.h
+++ b/src/parser/ast_printer.h
@@ -44,6 +44,7 @@
     static std::string type2str(SvType type) {
         static std::map<SvType, std::string> m{
                 {SV_TYPE_INT,    "INT"},
+                {SV_TYPE_BOOL, "BOOL"},
                 {SV_TYPE_FLOAT,  "FLOAT"},
                 {SV_TYPE_STRING, "STRING"},
                 {SV_TYPE_BIGINT, "BIGINT"},
```

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table flags(id int, ok bool, active boolean);
insert into flags values(1, true, false);
insert into flags values(2, 0, 1);
select id, ok, active from flags order by id;
select id from flags where ok = true;
insert into flags values(3, 2, 0);
```

**结果核对（output.txt 增量）**

```text
--- 第 4 条 ---
| id | ok | active |
| 1 | TRUE | FALSE |
| 2 | FALSE | TRUE |
--- 第 5 条 ---
| id |
| 1 |
--- 第 6 条 ---
failure
```

> **预期失败**：以上 `insert into flags values(3, 2, 0);` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：27 定长简化版 VARCHAR](./27_定长简化版_VARCHAR.md) | [下一篇：29 DOUBLE 类型 →](./29_DOUBLE_类型.md)
