# 30 DATE 与 TIME

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：29 DOUBLE 类型](./29_DOUBLE_类型.md) | [下一篇：31 NOT NULL 非空约束 →](./31_NOT_NULL_非空约束.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 3 章 · 数据类型和约束 |
| 补丁编号与难度 | `20.patch` （高频 · 中） |
| SQL 写法 | `col DATE/col TIME` |
| 同构变体 | YEAR / TIMESTAMP |
| 验收记录 | 5 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：现有 DATETIME 校验和比较覆盖日历与时分秒。
- **代码变更**：分别补固定时间或固定日期，内部按可比较的整数编码，输出截取对应部分。

## 代码文件修改顺序

1. `src/parser/lex.l`。识别 `DATE` 和 `TIME` 声明所需的类型记号。
2. `src/parser/yacc.y`。把两种声明解析为独立类型，并将物理宽度设为 64 位。
3. `src/parser/ast.h`。为日期和时间增加语法类型枚举，供建表规划区分。
4. `src/parser/ast_printer.h`。登记两种语法类型的名称，使解析树能显示对应声明。
5. `src/defs.h`。登记运行时类型及名称，并用统一判断归类日期、时间和 DATETIME。
6. `src/common/common.h`。为 DATE 补零点、为 TIME 补固定日期，复用 DATETIME 的校验与整数编码。
7. `src/analyze/analyze.cpp`。按左侧日期或时间列的类型转换字符串右值，使比较使用同类编码。
8. `src/optimizer/planner.h`。把两种语法类型分别映射为同名存储类型，便于读取时按声明格式化。
9. `src/execution/execution_manager.cpp`。按内部时间编码还原文本，再截取日期或时间部分作为结果。
10. `src/execution/executor_abstract.h`。把两种类型接入已有的 64 位时间值比较路径。
11. `src/execution/executor_index_scan.h`。为日期和时间索引字段沿用 64 位时间值的扫描边界。
12. `src/index/ix_index_handle.h`。按与记录比较一致的 64 位编码排列日期和时间索引键。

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
+"DATE" { return DATE; }
+"TIME" { return TIME; }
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
+%token DATE TIME
 // 声明双字符比较符、输入状态以及其余关键字。
 %token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT
 
@@ -281,6 +282,8 @@
         // DATETIME 的列长度按 64 位整数计算。
         $$ = std::make_shared<TypeLen>(SV_TYPE_DATETIME, sizeof(std::int64_t));
     }
+    |   DATE { $$ = std::make_shared<TypeLen>(SV_TYPE_DATE, sizeof(std::int64_t)); }
+    |   TIME { $$ = std::make_shared<TypeLen>(SV_TYPE_TIME, sizeof(std::int64_t)); }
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
+    SV_TYPE_DATETIME, SV_TYPE_DATE, SV_TYPE_TIME  // 日期时间 DATETIME。
 };
 
 // WHERE 比较条件使用的运算符。
```

### `src/defs.h`

```diff
diff --git a/src/defs.h b/src/defs.h
--- a/src/defs.h
+++ b/src/defs.h
@@ -46,11 +46,14 @@
 
 enum ColType {
     // 元数据保存枚举整数值，新增类型追加在末尾。
-    TYPE_INT, TYPE_FLOAT, TYPE_STRING, TYPE_BIGINT, TYPE_DATETIME
+    TYPE_INT, TYPE_FLOAT, TYPE_STRING, TYPE_BIGINT, TYPE_DATETIME, TYPE_DATE, TYPE_TIME
 };
 
 inline bool is_integer_type(ColType type) {
     return type == TYPE_INT || type == TYPE_BIGINT;
+}
+inline bool is_temporal_type(ColType type) {
+    return type == TYPE_DATETIME || type == TYPE_DATE || type == TYPE_TIME;
 }
 
 // 将内部列类型转换成供命令输出和错误提示使用的名称。
@@ -60,6 +63,8 @@
             {TYPE_FLOAT,  "FLOAT"},
             {TYPE_STRING, "STRING"},
             {TYPE_BIGINT, "BIGINT"},
+            {TYPE_DATE, "DATE"},
+            {TYPE_TIME, "TIME"},
             {TYPE_DATETIME, "DATETIME"}
     };
     return m.at(type);
```

### `src/common/common.h`

```diff
diff --git a/src/common/common.h b/src/common/common.h
--- a/src/common/common.h
+++ b/src/common/common.h
@@ -71,9 +71,11 @@
     void coerce_for_assignment(ColType column_type) {
         if (column_type == TYPE_BIGINT && type == TYPE_INT) {
             set_bigint(int_val);
-        } else if (column_type == TYPE_DATETIME && type == TYPE_STRING) {
-            datetime_val = parse_datetime(str_val);
-            type = TYPE_DATETIME;
+        } else if (is_temporal_type(column_type) && type == TYPE_STRING) {
+            if (column_type == TYPE_DATE) datetime_val = parse_datetime(str_val + " 00:00:00");
+            else if (column_type == TYPE_TIME) datetime_val = parse_datetime("2000-01-01 " + str_val);
+            else datetime_val = parse_datetime(str_val);
+            type = column_type;
         }
         if (type != column_type) {
             throw IncompatibleTypeError(coltype2str(column_type), coltype2str(type));
@@ -90,7 +92,7 @@
         } else if (type == TYPE_BIGINT) {
             assert(len == sizeof(bigint_val));
             std::memcpy(raw->data, &bigint_val, sizeof(bigint_val));
-        } else if (type == TYPE_DATETIME) {
+        } else if (is_temporal_type(type)) {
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
+            if ((is_temporal_type(lhs_type ) && cond.rhs_val.type == TYPE_STRING) ||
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
+            {ast::SV_TYPE_DATETIME, TYPE_DATETIME}, {ast::SV_TYPE_DATE, TYPE_DATE}, {ast::SV_TYPE_TIME, TYPE_TIME}};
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
+            } else if (is_temporal_type(lhs.type) ||
                        (is_integer_type(lhs.type) && is_integer_type(rhs_type))) {
                 // double 无法区分所有相邻的 64 位整数，整型条件统一用 int64_t 比较。
                 if (!compare(integer_at(lhs_data, lhs.type), integer_at(rhs_data, rhs_type), condition.op)) {
@@ -125,7 +125,7 @@
 
     // 记录按列长连续排列，字段地址可能未对齐。
     static std::int64_t integer_at(const char* data, ColType type) {
-        if (type == TYPE_BIGINT || type == TYPE_DATETIME) {
+        if (type == TYPE_BIGINT || is_temporal_type(type)) {
             std::int64_t value;
             std::memcpy(&value, data, sizeof(value));
             return value;
```

### `src/execution/executor_index_scan.h`

```diff
diff --git a/src/execution/executor_index_scan.h b/src/execution/executor_index_scan.h
--- a/src/execution/executor_index_scan.h
+++ b/src/execution/executor_index_scan.h
@@ -39,6 +39,8 @@
                 break;
             }
             case TYPE_BIGINT:
+            case TYPE_DATE:
+            case TYPE_TIME:
             case TYPE_DATETIME: {
                 const std::int64_t value = maximum ? INT64_MAX : INT64_MIN;
                 std::memcpy(dest, &value, sizeof(value));
```

### `src/execution/execution_manager.cpp`

```diff
diff --git a/src/execution/execution_manager.cpp b/src/execution/execution_manager.cpp
--- a/src/execution/execution_manager.cpp
+++ b/src/execution/execution_manager.cpp
@@ -180,10 +180,12 @@
                 std::int64_t value;
                 std::memcpy(&value, rec_buf, sizeof(value));
                 col_str = std::to_string(value);
-            } else if (col.type == TYPE_DATETIME) {
+            } else if (is_temporal_type(col.type)) {
                 std::int64_t value;
                 std::memcpy(&value, rec_buf, sizeof(value));
                 col_str = format_datetime(value);
+                if (col.type == TYPE_DATE) col_str.resize(10);
+                if (col.type == TYPE_TIME) col_str = col_str.substr(11);
             } else if (col.type == TYPE_FLOAT) {
                 float value;
                 std::memcpy(&value, rec_buf, sizeof(value));
```

### `src/index/ix_index_handle.h`

```diff
diff --git a/src/index/ix_index_handle.h b/src/index/ix_index_handle.h
--- a/src/index/ix_index_handle.h
+++ b/src/index/ix_index_handle.h
@@ -28,6 +28,8 @@
             return (ia < ib) ? -1 : ((ia > ib) ? 1 : 0);
         }
         case TYPE_BIGINT:
+        case TYPE_DATE:
+        case TYPE_TIME:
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
+                {SV_TYPE_DATE, "DATE"},
+                {SV_TYPE_TIME, "TIME"},
         };
         return m.at(type);
     }
```

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table ev(id int, d date, tm time);
insert into ev values(1, '2024-02-29', '09:01:02');
insert into ev values(2, '2023-12-31', '23:59:59');
select id, d, tm from ev where d >= '2024-01-01';
insert into ev values(3, '2023-02-29', '00:00:00');
```

**结果核对（output.txt 增量）**

```text
--- 第 4 条 ---
| id | d | tm |
| 1 | 2024-02-29 | 09:01:02 |
--- 第 5 条 ---
failure
```

> **预期失败**：以上 `insert into ev values(3, '2023-02-29', '00:00:00');` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：29 DOUBLE 类型](./29_DOUBLE_类型.md) | [下一篇：31 NOT NULL 非空约束 →](./31_NOT_NULL_非空约束.md)
