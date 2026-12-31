# 38 TINYINT 与 SMALLINT 短整型

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：37 FOREIGN KEY 外键约束](./37_FOREIGN_KEY_外键约束.md) | [下一篇：39 YEAR 与 TIMESTAMP 时间类型 →](./39_YEAR_与_TIMESTAMP_时间类型.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 3 章 · 数据类型和约束 |
| 补丁编号与难度 | `49a.patch` （中频 · 易） |
| SQL 写法 | `col TINYINT/col SMALLINT` |
| 同构变体 | INT / BIGINT |
| 验收记录 | 6 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：建表常出现年份与时间戳类型，基线仅有 DATETIME。
- **代码变更**：扩充词法、语法、类型检查与序列化，存储并格式化 YEAR 与 TIMESTAMP。
- **实现范围**：已独立于基线实现并验收（与 49b 拆分）。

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
10. `src/execution/executor_aggregate.h`。扩充聚合计算状态与输出格式化。
11. `src/execution/execution_manager.cpp`。分派新增 DDL/工具命令或调整结果输出。
12. `src/index/ix_index_handle.h`。配合本专题调整对应逻辑。
13. `src/parser/ast_printer.h`。配合本专题调整对应逻辑。

## 完整代码 Diff

### `src/parser/lex.l`

```diff
diff --git a/src/parser/lex.l b/src/parser/lex.l
--- a/src/parser/lex.l
+++ b/src/parser/lex.l
@@ -102,6 +102,8 @@
 "AS" { return AS; /* 引出聚合结果的别名。 */ }
 "LIMIT" { return LIMIT; /* 引出查询返回行数的上限。 */ }
 "INT" { return INT; /* 整数列类型。 */ }
+"TINYINT" { return TINYINT; }
+"SMALLINT" { return SMALLINT; }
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
+%token TINYINT SMALLINT
 // 声明双字符比较符、输入状态以及其余关键字。
 %token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT
 
@@ -272,6 +273,8 @@
     {
         $$ = std::make_shared<TypeLen>(SV_TYPE_INT, sizeof(int));
     }
+    |   TINYINT { $$ = std::make_shared<TypeLen>(SV_TYPE_TINYINT, sizeof(int)); }
+    |   SMALLINT { $$ = std::make_shared<TypeLen>(SV_TYPE_SMALLINT, sizeof(int)); }
     |   BIGINT
     {
         $$ = std::make_shared<TypeLen>(SV_TYPE_BIGINT, sizeof(std::int64_t));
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
+    SV_TYPE_DATETIME, SV_TYPE_TINYINT, SV_TYPE_SMALLINT  // 日期时间 DATETIME。
 };
 
 // WHERE 比较条件使用的运算符。
```

### `src/defs.h`

```diff
diff --git a/src/defs.h b/src/defs.h
--- a/src/defs.h
+++ b/src/defs.h
@@ -46,17 +46,22 @@
 
 enum ColType {
     // 元数据保存枚举整数值，新增类型追加在末尾。
-    TYPE_INT, TYPE_FLOAT, TYPE_STRING, TYPE_BIGINT, TYPE_DATETIME
+    TYPE_INT, TYPE_FLOAT, TYPE_STRING, TYPE_BIGINT, TYPE_DATETIME, TYPE_TINYINT, TYPE_SMALLINT
 };
 
+inline bool is_int32_type(ColType type) {
+    return type == TYPE_INT || type == TYPE_TINYINT || type == TYPE_SMALLINT;
+}
 inline bool is_integer_type(ColType type) {
-    return type == TYPE_INT || type == TYPE_BIGINT;
+    return is_int32_type(type) || type == TYPE_BIGINT;
 }
 
 // 将内部列类型转换成供命令输出和错误提示使用的名称。
 inline std::string coltype2str(ColType type) {
     std::map<ColType, std::string> m = {
             {TYPE_INT,    "INT"},
+            {TYPE_TINYINT, "TINYINT"},
+            {TYPE_SMALLINT, "SMALLINT"},
             {TYPE_FLOAT,  "FLOAT"},
             {TYPE_STRING, "STRING"},
             {TYPE_BIGINT, "BIGINT"},
```

### `src/common/common.h`

```diff
diff --git a/src/common/common.h b/src/common/common.h
--- a/src/common/common.h
+++ b/src/common/common.h
@@ -69,7 +69,18 @@
 
     // INSERT 和 UPDATE 共用写入检查。普通整数字面量可无损扩宽到 BIGINT。
     void coerce_for_assignment(ColType column_type) {
-        if (column_type == TYPE_BIGINT && type == TYPE_INT) {
+        if (column_type == TYPE_BIGINT && is_int32_type(type)) {
+            set_bigint(int_val);
+        } else if (is_int32_type(column_type) && (is_int32_type(type) || (column_type != TYPE_INT && type == TYPE_BIGINT))) {
+            const auto n = type == TYPE_BIGINT ? bigint_val : int_val;
+            if (n < INT32_MIN || n > INT32_MAX ||
+                (column_type == TYPE_TINYINT && (n < INT8_MIN || n > INT8_MAX)) ||
+                (column_type == TYPE_SMALLINT && (n < INT16_MIN || n > INT16_MAX))) {
+                throw RMDBError(coltype2str(column_type) + " value out of range");
+            }
+            int_val = static_cast<int>(n);
+            type = column_type;
+        } else if (false) {
             set_bigint(int_val);
         } else if (column_type == TYPE_DATETIME && type == TYPE_STRING) {
             datetime_val = parse_datetime(str_val);
@@ -84,7 +95,7 @@
     void init_raw(int len) {
         assert(raw == nullptr);
         raw = std::make_shared<RmRecord>(len);
-        if (type == TYPE_INT) {
+        if (is_int32_type(type)) {
             assert(len == sizeof(int));
             *(int *)(raw->data) = int_val;
         } else if (type == TYPE_BIGINT) {
```

### `src/analyze/analyze.cpp`

```diff
diff --git a/src/analyze/analyze.cpp b/src/analyze/analyze.cpp
--- a/src/analyze/analyze.cpp
+++ b/src/analyze/analyze.cpp
@@ -210,14 +210,14 @@
         // 允许 INT 与 BIGINT 比较。右侧常量保留自己的类型和字节宽度。
         const bool mixed_numeric =
             (is_integer_type(lhs_type) && is_integer_type(rhs_type)) ||
-            (lhs_type == TYPE_INT && rhs_type == TYPE_FLOAT) ||
-            (lhs_type == TYPE_FLOAT && rhs_type == TYPE_INT);
+            (is_int32_type(lhs_type ) && rhs_type == TYPE_FLOAT) ||
+            (lhs_type == TYPE_FLOAT && is_int32_type( rhs_type ));
         if (lhs_type != rhs_type && !mixed_numeric) {
             throw IncompatibleTypeError(coltype2str(lhs_type), coltype2str(rhs_type));
         }
         if (cond.is_rhs_val) {
             int raw_len = lhs_col->len;
-            if (rhs_type == TYPE_INT) {
+            if (is_int32_type(rhs_type )) {
                 raw_len = sizeof(int);
             } else if (rhs_type == TYPE_BIGINT) {
                 raw_len = sizeof(std::int64_t);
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
+            {ast::SV_TYPE_DATETIME, TYPE_DATETIME}, {ast::SV_TYPE_TINYINT, TYPE_TINYINT}, {ast::SV_TYPE_SMALLINT, TYPE_SMALLINT}};
         return m.at(sv_type);
     }
 };
```

### `src/execution/executor_abstract.h`

```diff
diff --git a/src/execution/executor_abstract.h b/src/execution/executor_abstract.h
--- a/src/execution/executor_abstract.h
+++ b/src/execution/executor_abstract.h
@@ -137,7 +137,7 @@
 
     // 保留原有 INT 与 FLOAT 的比较规则。
     static double number_at(const char* data, ColType type) {
-        if (type == TYPE_INT) {
+        if (is_int32_type(type)) {
             return static_cast<double>(integer_at(data, type));
         }
         float value;
```

### `src/execution/executor_index_scan.h`

```diff
diff --git a/src/execution/executor_index_scan.h b/src/execution/executor_index_scan.h
--- a/src/execution/executor_index_scan.h
+++ b/src/execution/executor_index_scan.h
@@ -28,6 +28,8 @@
 
     static void fill_extreme(char* dest, const ColMeta& column, bool maximum) {
         switch (column.type) {
+            case TYPE_TINYINT:
+            case TYPE_SMALLINT:
             case TYPE_INT: {
                 const int value = maximum ? std::numeric_limits<int>::max() : std::numeric_limits<int>::min();
                 std::memcpy(dest, &value, sizeof(value));
```

### `src/execution/executor_aggregate.h`

```diff
diff --git a/src/execution/executor_aggregate.h b/src/execution/executor_aggregate.h
--- a/src/execution/executor_aggregate.h
+++ b/src/execution/executor_aggregate.h
@@ -61,7 +61,7 @@
                 const auto& input = inputs_.back().value();
 
                 // 3a. 类型合法性校验：SUM 只能作用于 INT 或 FLOAT，遇到字符串等类型直接报错
-                if (spec.kind == AggregateKind::Sum && input.type != TYPE_INT && input.type != TYPE_FLOAT) {
+                if (spec.kind == AggregateKind::Sum && !is_integer_type( input.type ) && input.type != TYPE_FLOAT) {
                     throw IncompatibleTypeError("SUM", coltype2str(input.type));
                 }
 
@@ -118,10 +118,11 @@
                 const char* data = row->data + input.offset;
                 char* dest = result_->data + outputs_[i].offset;
 
-                if (kind == AggregateKind::Sum && input.type == TYPE_INT) {
-                    // 2b. SUM(INT)：从原始字节安全拷贝出 4 字节 int，累加到 64 位整数 state.integer 中
-                    int value;
+                if (kind == AggregateKind::Sum && is_integer_type(input.type)) {
+                    std::int64_t value = 0;
+                    if ( input.type == TYPE_BIGINT) 
                     std::memcpy(&value, data, sizeof(value));
+                    else { int v32; std::memcpy(&v32, data, sizeof(v32)); value = v32; }
                     // 溢出检查：防止加上 value 后超出 int64_t 的正负范围
                     if ((value > 0 && state.integer > INT64_MAX - value) ||
                         (value < 0 && state.integer < INT64_MIN - value)) {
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
```

### `src/index/ix_index_handle.h`

```diff
diff --git a/src/index/ix_index_handle.h b/src/index/ix_index_handle.h
--- a/src/index/ix_index_handle.h
+++ b/src/index/ix_index_handle.h
@@ -22,6 +22,8 @@
 
 inline int ix_compare(const char *a, const char *b, ColType type, int col_len) {
     switch (type) {
+        case TYPE_TINYINT:
+        case TYPE_SMALLINT:
         case TYPE_INT: {
             int ia = *(int *)a;
             int ib = *(int *)b;
```

### `src/parser/ast_printer.h`

```diff
diff --git a/src/parser/ast_printer.h b/src/parser/ast_printer.h
--- a/src/parser/ast_printer.h
+++ b/src/parser/ast_printer.h
@@ -44,6 +44,8 @@
     static std::string type2str(SvType type) {
         static std::map<SvType, std::string> m{
                 {SV_TYPE_INT,    "INT"},
+                {SV_TYPE_TINYINT, "TINYINT"},
+                {SV_TYPE_SMALLINT, "SMALLINT"},
                 {SV_TYPE_FLOAT,  "FLOAT"},
                 {SV_TYPE_STRING, "STRING"},
                 {SV_TYPE_BIGINT, "BIGINT"},
```

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table nums(id int, ti tinyint, si smallint);
insert into nums values(1, -128, -32768);
insert into nums values(2, 127, 32767);
select min(ti), max(si), sum(ti) from nums;
insert into nums values(3, 128, 0);
insert into nums values(3, 0, 32768);
```

**结果核对（output.txt 增量）**

```text
--- 第 4 条 ---
| MIN(ti) | MAX(si) | SUM(ti) |
| -128 | 32767 | -1 |
--- 第 5 条 ---
failure
--- 第 6 条 ---
failure
```

> **预期失败**：以上 `insert into nums values(3, 128, 0);`、`insert into nums values(3, 0, 32768);` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：37 FOREIGN KEY 外键约束](./37_FOREIGN_KEY_外键约束.md) | [下一篇：39 YEAR 与 TIMESTAMP 时间类型 →](./39_YEAR_与_TIMESTAMP_时间类型.md)
