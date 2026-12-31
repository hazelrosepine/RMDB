# 39 YEAR 与 TIMESTAMP 时间类型

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：38 TINYINT 与 SMALLINT 短整型](./38_TINYINT_与_SMALLINT_短整型.md) | [下一篇：40 SELECT 与 WHERE 算术表达式 →](./40_SELECT_与_WHERE_算术表达式.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 3 章 · 数据类型和约束 |
| 补丁编号与难度 | `49b.patch` （中频 · 中） |
| SQL 写法 | `col YEAR/col TIMESTAMP` |
| 同构变体 | DATE / TIME / DATETIME |
| 验收记录 | 7 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：窄整数列要求插入、更新和比较阶段执行相应的值域检查。
- **代码变更**：增加 TINYINT（[-128,127]）与 SMALLINT（[-32768,32767]）类型与越界校验。
- **实现范围**：已独立于基线实现并验收（与 49a 拆分）。

## 代码文件修改顺序

1. `src/parser/lex.l`。在词法分析中识别新增关键字或操作符记号。
2. `src/parser/yacc.y`。在语法规则中接纳新语句或子句并构造 AST 节点。
3. `src/parser/ast.h`。扩充语法树节点、枚举或语义值字段。
4. `src/defs.h`。扩充类型枚举与基础显示/转换工具。
5. `src/common/common.h`。扩充 Value / CompOp / Condition 等内部数据结构。
6. `src/analyze/analyze.cpp`。完成语义校验、列解析、类型检查与 AST 转换。
7. `src/optimizer/planner.h`。声明规划器辅助接口。
8. `src/execution/executor_abstract.h`。调整公共谓词求值或空值接口。
9. `src/execution/executor_index_scan.h`。在索引扫描中保持空值位图与残余谓词一致。
10. `src/execution/execution_manager.cpp`。分派新增 DDL/工具命令或调整结果输出。
11. `src/index/ix_index_handle.h`。配合本专题调整对应逻辑。
12. `src/parser/ast_printer.h`。配合本专题调整对应逻辑。

## 完整代码 Diff

### `src/parser/lex.l`

```diff
diff --git a/src/parser/lex.l b/src/parser/lex.l
--- a/src/parser/lex.l
+++ b/src/parser/lex.l
@@ -104,6 +104,8 @@
 "INT" { return INT; /* 整数列类型。 */ }
 "BIGINT" { return BIGINT; /* 64 位整数列类型。 */ }
 "DATETIME" { return DATETIME; /* 日期时间列类型。 */ }
+"YEAR" { return YEAR; }
+"TIMESTAMP" { return TIMESTAMP; }
 "CHAR" { return CHAR; /* 指定长度的字符列类型。 */ }
 "FLOAT" { return FLOAT; /* 浮点列类型。 */ }
 "INDEX" { return INDEX; /* 指定操作对象是索引。 */ }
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
+%token YEAR TIMESTAMP
 // 声明双字符比较符、输入状态以及其余关键字。
 %token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT
 
@@ -281,6 +282,8 @@
         // DATETIME 的列长度按 64 位整数计算。
         $$ = std::make_shared<TypeLen>(SV_TYPE_DATETIME, sizeof(std::int64_t));
     }
+    |   YEAR { $$ = std::make_shared<TypeLen>(SV_TYPE_YEAR, sizeof(int)); }
+    |   TIMESTAMP { $$ = std::make_shared<TypeLen>(SV_TYPE_TIMESTAMP, sizeof(std::int64_t)); }
     |   CHAR '(' VALUE_INT ')'
     {
         // $3 是 CHAR 括号内的长度。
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
+    SV_TYPE_DATETIME, SV_TYPE_YEAR, SV_TYPE_TIMESTAMP  // 日期时间 DATETIME。
 };
 
 // WHERE 比较条件使用的运算符。
```

### `src/defs.h`

```diff
diff --git a/src/defs.h b/src/defs.h
--- a/src/defs.h
+++ b/src/defs.h
@@ -46,12 +46,12 @@
 
 enum ColType {
     // 元数据保存枚举整数值，新增类型追加在末尾。
-    TYPE_INT, TYPE_FLOAT, TYPE_STRING, TYPE_BIGINT, TYPE_DATETIME
+    TYPE_INT, TYPE_FLOAT, TYPE_STRING, TYPE_BIGINT, TYPE_DATETIME, TYPE_YEAR, TYPE_TIMESTAMP
 };
 
-inline bool is_integer_type(ColType type) {
-    return type == TYPE_INT || type == TYPE_BIGINT;
-}
+inline bool is_int32_type(ColType type) { return type == TYPE_INT || type == TYPE_YEAR; }
+inline bool is_integer_type(ColType type) { return is_int32_type(type) || type == TYPE_BIGINT; }
+inline bool is_datetime_type(ColType type) { return type == TYPE_DATETIME || type == TYPE_TIMESTAMP; }
 
 // 将内部列类型转换成供命令输出和错误提示使用的名称。
 inline std::string coltype2str(ColType type) {
@@ -60,6 +60,8 @@
             {TYPE_FLOAT,  "FLOAT"},
             {TYPE_STRING, "STRING"},
             {TYPE_BIGINT, "BIGINT"},
+            {TYPE_YEAR, "YEAR"},
+            {TYPE_TIMESTAMP, "TIMESTAMP"},
             {TYPE_DATETIME, "DATETIME"}
     };
     return m.at(type);
```

### `src/common/common.h`

```diff
diff --git a/src/common/common.h b/src/common/common.h
--- a/src/common/common.h
+++ b/src/common/common.h
@@ -69,11 +69,16 @@
 
     // INSERT 和 UPDATE 共用写入检查。普通整数字面量可无损扩宽到 BIGINT。
     void coerce_for_assignment(ColType column_type) {
-        if (column_type == TYPE_BIGINT && type == TYPE_INT) {
+        if (column_type == TYPE_BIGINT && is_int32_type(type)) {
             set_bigint(int_val);
-        } else if (column_type == TYPE_DATETIME && type == TYPE_STRING) {
-            datetime_val = parse_datetime(str_val);
-            type = TYPE_DATETIME;
+        } else if (column_type == TYPE_YEAR && is_integer_type(type)) {
+            const auto n = type == TYPE_BIGINT ? bigint_val : int_val;
+            if (n != 0 && (n < 1901 || n > 2155)) throw RMDBError("YEAR value out of range");
+            int_val = static_cast<int>(n); type = TYPE_YEAR;
+        } else if (is_datetime_type(column_type) && is_datetime_type(type)) {
+            type = column_type;
+        } else if (is_datetime_type(column_type) && type == TYPE_STRING) {
+            datetime_val = parse_datetime(str_val); type = column_type;
         }
         if (type != column_type) {
             throw IncompatibleTypeError(coltype2str(column_type), coltype2str(type));
@@ -84,13 +89,13 @@
     void init_raw(int len) {
         assert(raw == nullptr);
         raw = std::make_shared<RmRecord>(len);
-        if (type == TYPE_INT) {
+        if (is_int32_type(type)) {
             assert(len == sizeof(int));
             *(int *)(raw->data) = int_val;
         } else if (type == TYPE_BIGINT) {
             assert(len == sizeof(bigint_val));
             std::memcpy(raw->data, &bigint_val, sizeof(bigint_val));
-        } else if (type == TYPE_DATETIME) {
+        } else if (is_datetime_type(type)) {
             assert(len == sizeof(datetime_val));
             std::memcpy(raw->data, &datetime_val, sizeof(datetime_val));
         } else if (type == TYPE_FLOAT) {
```

### `src/analyze/analyze.cpp`

```diff
diff --git a/src/analyze/analyze.cpp b/src/analyze/analyze.cpp
--- a/src/analyze/analyze.cpp
+++ b/src/analyze/analyze.cpp
@@ -197,7 +197,7 @@
         ColType rhs_type;
         if (cond.is_rhs_val) {
             // 带引号的日期字面量保留字符串形式，直到知道目标列是 DATETIME。
-            if ((lhs_type == TYPE_DATETIME && cond.rhs_val.type == TYPE_STRING) ||
+            if ((is_datetime_type(lhs_type ) && cond.rhs_val.type == TYPE_STRING) ||
                 (lhs_type == TYPE_BIGINT && cond.rhs_val.type == TYPE_INT)) {
                 cond.rhs_val.coerce_for_assignment(lhs_type);
             }
@@ -212,7 +212,8 @@
             (is_integer_type(lhs_type) && is_integer_type(rhs_type)) ||
             (lhs_type == TYPE_INT && rhs_type == TYPE_FLOAT) ||
             (lhs_type == TYPE_FLOAT && rhs_type == TYPE_INT);
-        if (lhs_type != rhs_type && !mixed_numeric) {
+        const bool compat_dt = is_datetime_type(lhs_type) && is_datetime_type(rhs_type);
+        if (lhs_type != rhs_type && !mixed_numeric && !compat_dt) {
             throw IncompatibleTypeError(coltype2str(lhs_type), coltype2str(rhs_type));
         }
         if (cond.is_rhs_val) {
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
+            {ast::SV_TYPE_DATETIME, TYPE_DATETIME}, {ast::SV_TYPE_YEAR, TYPE_YEAR}, {ast::SV_TYPE_TIMESTAMP, TYPE_TIMESTAMP}};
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
+            } else if (is_datetime_type(lhs.type) ||
                        (is_integer_type(lhs.type) && is_integer_type(rhs_type))) {
                 // double 无法区分所有相邻的 64 位整数，整型条件统一用 int64_t 比较。
                 if (!compare(integer_at(lhs_data, lhs.type), integer_at(rhs_data, rhs_type), condition.op)) {
@@ -125,7 +125,7 @@
 
     // 记录按列长连续排列，字段地址可能未对齐。
     static std::int64_t integer_at(const char* data, ColType type) {
-        if (type == TYPE_BIGINT || type == TYPE_DATETIME) {
+        if (type == TYPE_BIGINT || is_datetime_type(type)) {
             std::int64_t value;
             std::memcpy(&value, data, sizeof(value));
             return value;
```

### `src/execution/executor_index_scan.h`

```diff
diff --git a/src/execution/executor_index_scan.h b/src/execution/executor_index_scan.h
--- a/src/execution/executor_index_scan.h
+++ b/src/execution/executor_index_scan.h
@@ -28,6 +28,7 @@
 
     static void fill_extreme(char* dest, const ColMeta& column, bool maximum) {
         switch (column.type) {
+            case TYPE_YEAR:
             case TYPE_INT: {
                 const int value = maximum ? std::numeric_limits<int>::max() : std::numeric_limits<int>::min();
                 std::memcpy(dest, &value, sizeof(value));
@@ -39,6 +40,7 @@
                 break;
             }
             case TYPE_BIGINT:
+            case TYPE_TIMESTAMP:
             case TYPE_DATETIME: {
                 const std::int64_t value = maximum ? INT64_MAX : INT64_MIN;
                 std::memcpy(dest, &value, sizeof(value));
```

### `src/execution/execution_manager.cpp`

```diff
diff --git a/src/execution/execution_manager.cpp b/src/execution/execution_manager.cpp
--- a/src/execution/execution_manager.cpp
+++ b/src/execution/execution_manager.cpp
@@ -172,7 +172,7 @@
             std::string col_str;
             // 投影后的数值字段可能不在自然对齐的位置，使用 memcpy 安全读出数值。
             char *rec_buf = Tuple->data + col.offset;
-            if (col.type == TYPE_INT) {
+            if (is_int32_type(col.type)) {
                 int value;
                 std::memcpy(&value, rec_buf, sizeof(value));
                 col_str = std::to_string(value);
@@ -180,7 +180,7 @@
                 std::int64_t value;
                 std::memcpy(&value, rec_buf, sizeof(value));
                 col_str = std::to_string(value);
-            } else if (col.type == TYPE_DATETIME) {
+            } else if (is_datetime_type(col.type)) {
                 std::int64_t value;
                 std::memcpy(&value, rec_buf, sizeof(value));
                 col_str = format_datetime(value);
```

### `src/index/ix_index_handle.h`

```diff
diff --git a/src/index/ix_index_handle.h b/src/index/ix_index_handle.h
--- a/src/index/ix_index_handle.h
+++ b/src/index/ix_index_handle.h
@@ -22,12 +22,14 @@
 
 inline int ix_compare(const char *a, const char *b, ColType type, int col_len) {
     switch (type) {
+        case TYPE_YEAR:
         case TYPE_INT: {
             int ia = *(int *)a;
             int ib = *(int *)b;
             return (ia < ib) ? -1 : ((ia > ib) ? 1 : 0);
         }
         case TYPE_BIGINT:
+        case TYPE_TIMESTAMP:
         case TYPE_DATETIME: {
             // 组合索引中的键可能未对齐，按有符号数值而非字节顺序比较。
             std::int64_t lhs;
```

### `src/parser/ast_printer.h`

```diff
diff --git a/src/parser/ast_printer.h b/src/parser/ast_printer.h
--- a/src/parser/ast_printer.h
+++ b/src/parser/ast_printer.h
@@ -48,6 +48,8 @@
                 {SV_TYPE_STRING, "STRING"},
                 {SV_TYPE_BIGINT, "BIGINT"},
                 {SV_TYPE_DATETIME, "DATETIME"},
+                {SV_TYPE_YEAR, "YEAR"},
+                {SV_TYPE_TIMESTAMP, "TIMESTAMP"},
         };
         return m.at(type);
     }
```

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table ts(id int, yr year, t timestamp);
insert into ts values(1, 2024, '2024-02-29 09:01:02');
insert into ts values(2, 0, '2023-12-31 23:59:59');
create index ts(t);
select id, yr, t from ts where t >= '2024-01-01 00:00:00';
insert into ts values(3, 1900, '2024-02-01 00:00:00');
insert into ts values(3, 2024, '2023-02-29 00:00:00');
```

**结果核对（output.txt 增量）**

```text
--- 第 5 条 ---
| id | yr | t |
| 1 | 2024 | 2024-02-29 09:01:02 |
--- 第 6 条 ---
failure
--- 第 7 条 ---
failure
```

> **预期失败**：以上 `insert into ts values(3, 1900, '2024-02-01 00:00:00');`、`insert into ts values(3, 2024, '2023-02-29 00:00:00');` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：38 TINYINT 与 SMALLINT 短整型](./38_TINYINT_与_SMALLINT_短整型.md) | [下一篇：40 SELECT 与 WHERE 算术表达式 →](./40_SELECT_与_WHERE_算术表达式.md)
