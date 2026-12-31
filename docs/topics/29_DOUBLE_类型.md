# 29 DOUBLE 类型

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：28 BOOL 与 BOOLEAN](./28_BOOL_与_BOOLEAN.md) | [下一篇：30 DATE 与 TIME →](./30_DATE_与_TIME.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 3 章 · 数据类型和约束 |
| 补丁编号与难度 | `25.patch` （高频 · 易） |
| SQL 写法 | `col DOUBLE` |
| 同构变体 | TINYINT / SMALLINT |
| 验收记录 | 5 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：双精度列需要从字面量解析到输出都保留精度。
- **代码变更**：增加新存储类型并贯通比较、索引、去重、聚合与结果打印。

## 代码文件修改顺序

1. `src/parser/lex.l`。识别 `DOUBLE`，并按双精度读取小数字面量，避免解析阶段先丢失精度。
2. `src/parser/yacc.y`。把 DOUBLE 声明解析为双精度列，保留该列的物理宽度。
3. `src/parser/ast.h`。添加 DOUBLE 的语法类型，并以双精度保存浮点字面量及其解析语义值。
4. `src/parser/ast_printer.h`。为 DOUBLE 增加类型显示名称，便于调试语法树。
5. `src/defs.h`。登记运行时 DOUBLE 类型及其名称，使元数据和类型报错能够表达它。
6. `src/common/common.h`。在运行时值中保留双精度副本，支持数值赋值转换及双精度记录编码。
7. `src/analyze/analyze.cpp`。按 DOUBLE 列要求绑定数值条件，并容许受支持的混合数值列比较。
8. `src/optimizer/planner.h`。将语法类型 DOUBLE 映射为运行时的双精度存储类型。
9. `src/execution/execution_manager.cpp`。按双精度记录宽度解码字段并格式化 SELECT 输出。
10. `src/execution/executor_abstract.h`。补齐 DOUBLE 的数值读取与比较，使条件执行能处理双精度操作数。
11. `src/execution/executor_aggregate.h`。按实际数值类型读取聚合输入，并为双精度结果生成对应宽度的记录。
12. `src/execution/executor_index_scan.h`。按双精度类型构造无界扫描所需的上下界键值。
13. `src/execution/executor_projection.h`。处理 DOUBLE 去重键，并将正负零归入相同的键。
14. `src/index/ix_index_handle.h`。按双精度数值比较索引键，使索引排序支持 DOUBLE 列。

## 完整代码 Diff

### `src/parser/lex.l`

```diff
diff --git a/src/parser/lex.l b/src/parser/lex.l
--- a/src/parser/lex.l
+++ b/src/parser/lex.l
@@ -106,6 +106,7 @@
 "DATETIME" { return DATETIME; /* 日期时间列类型。 */ }
 "CHAR" { return CHAR; /* 指定长度的字符列类型。 */ }
 "FLOAT" { return FLOAT; /* 浮点列类型。 */ }
+"DOUBLE" { return DOUBLE; }
 "INDEX" { return INDEX; /* 指定操作对象是索引。 */ }
 "AND" { return AND; /* 连接多个比较条件。 */ }
 "JOIN" {return JOIN; /* 引入另一张参与查询的表。 */}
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
+%token DOUBLE
 // 声明双字符比较符、输入状态以及其余关键字。
 %token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT
 
@@ -290,6 +291,7 @@
     {
         $$ = std::make_shared<TypeLen>(SV_TYPE_FLOAT, sizeof(float));
     }
+    |   DOUBLE { $$ = std::make_shared<TypeLen>(SV_TYPE_DOUBLE, sizeof(double)); }
     ;
 
 /* 收集 INSERT 的 VALUES 括号内按逗号分隔的字面量。 */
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
+    SV_TYPE_DATETIME, SV_TYPE_DOUBLE  // 日期时间 DATETIME。
 };
 
 // WHERE 比较条件使用的运算符。
@@ -183,10 +183,10 @@
 
 // 浮点数字面量节点。
 struct FloatLit : public Value {
-    float val;  // 转换后的单精度浮点值。
+    double val;  // 转换后的单精度浮点值。
 
     // 保存 SQL 中的浮点数字面量。
-    FloatLit(float val_) : val(val_) {}
+    FloatLit(double val_) : val(val_) {}
 };
 
 // 字符串字面量节点。
@@ -325,7 +325,7 @@
 struct SemValue {
     int sv_int;  // VALUE_INT 记号的整数值。
     std::optional<std::int64_t> sv_bigint;  // VALUE_BIGINT 记号的 64 位整数，无值表示越界。
-    float sv_float;  // VALUE_FLOAT 记号的浮点值。
+    double sv_float;  // VALUE_FLOAT 记号的浮点值。
     std::string sv_str;  // 标识符和字符串字面量的文本，也用于表名、列名或别名。
     OrderByDir sv_orderby_dir;  // 可选的排序方向。
     std::vector<std::string> sv_strs;  // 表名列表或索引列名列表。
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
+    TYPE_INT, TYPE_FLOAT, TYPE_STRING, TYPE_BIGINT, TYPE_DATETIME, TYPE_DOUBLE
 };
 
 inline bool is_integer_type(ColType type) {
@@ -58,6 +58,7 @@
     std::map<ColType, std::string> m = {
             {TYPE_INT,    "INT"},
             {TYPE_FLOAT,  "FLOAT"},
+            {TYPE_DOUBLE, "DOUBLE"},
             {TYPE_STRING, "STRING"},
             {TYPE_BIGINT, "BIGINT"},
             {TYPE_DATETIME, "DATETIME"}
```

### `src/common/common.h`

```diff
diff --git a/src/common/common.h b/src/common/common.h
--- a/src/common/common.h
+++ b/src/common/common.h
@@ -56,9 +56,11 @@
     }
 
     // 将 Value 标记为 FLOAT，并保存浮点值。
-    void set_float(float float_val_) {
+    double precise_real = 0;
+    void set_float(double float_val_) {
         type = TYPE_FLOAT;
-        float_val = float_val_;
+        precise_real = float_val_;
+        float_val = static_cast<float>(float_val_);
     }
 
     // 将 Value 标记为字符串，并接收字符串内容。
@@ -69,7 +71,11 @@
 
     // INSERT 和 UPDATE 共用写入检查。普通整数字面量可无损扩宽到 BIGINT。
     void coerce_for_assignment(ColType column_type) {
-        if (column_type == TYPE_BIGINT && type == TYPE_INT) {
+        if (column_type == TYPE_DOUBLE && (type == TYPE_FLOAT || is_integer_type(type))) {
+            if (type == TYPE_INT) precise_real = int_val;
+            if (type == TYPE_BIGINT) precise_real = static_cast<double>(bigint_val);
+            type = TYPE_DOUBLE;
+        } else if (column_type == TYPE_BIGINT && type == TYPE_INT) {
             set_bigint(int_val);
         } else if (column_type == TYPE_DATETIME && type == TYPE_STRING) {
             datetime_val = parse_datetime(str_val);
@@ -93,6 +99,9 @@
         } else if (type == TYPE_DATETIME) {
             assert(len == sizeof(datetime_val));
             std::memcpy(raw->data, &datetime_val, sizeof(datetime_val));
+        } else if (type == TYPE_DOUBLE) {
+            assert(len == sizeof(precise_real));
+            std::memcpy(raw->data, &precise_real, sizeof(precise_real));
         } else if (type == TYPE_FLOAT) {
             assert(len == sizeof(float));
             *(float *)(raw->data) = float_val;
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
+            if ((lhs_type == TYPE_DOUBLE && (cond.rhs_val.type == TYPE_FLOAT || is_integer_type(cond.rhs_val.type))) ||
+                (lhs_type == TYPE_DATETIME && cond.rhs_val.type == TYPE_STRING) ||
                 (lhs_type == TYPE_BIGINT && cond.rhs_val.type == TYPE_INT)) {
                 cond.rhs_val.coerce_for_assignment(lhs_type);
             }
@@ -208,7 +209,10 @@
             rhs_type = rhs_col->type;
         }
         // 允许 INT 与 BIGINT 比较。右侧常量保留自己的类型和字节宽度。
+        const auto is_double_in = [](ColType t) { return t == TYPE_FLOAT || is_integer_type(t); };
         const bool mixed_numeric =
+            (lhs_type == TYPE_DOUBLE && is_double_in(rhs_type)) ||
+            (rhs_type == TYPE_DOUBLE && is_double_in(lhs_type)) ||
             (is_integer_type(lhs_type) && is_integer_type(rhs_type)) ||
             (lhs_type == TYPE_INT && rhs_type == TYPE_FLOAT) ||
             (lhs_type == TYPE_FLOAT && rhs_type == TYPE_INT);
@@ -221,6 +225,8 @@
                 raw_len = sizeof(int);
             } else if (rhs_type == TYPE_BIGINT) {
                 raw_len = sizeof(std::int64_t);
+            } else if (rhs_type == TYPE_DOUBLE) {
+                raw_len = sizeof(double);
             } else if (rhs_type == TYPE_FLOAT) {
                 raw_len = sizeof(float);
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
+            {ast::SV_TYPE_DATETIME, TYPE_DATETIME}, {ast::SV_TYPE_DOUBLE, TYPE_DOUBLE}};
         return m.at(sv_type);
     }
 };
```

### `src/execution/executor_abstract.h`

```diff
diff --git a/src/execution/executor_abstract.h b/src/execution/executor_abstract.h
--- a/src/execution/executor_abstract.h
+++ b/src/execution/executor_abstract.h
@@ -137,9 +137,8 @@
 
     // 保留原有 INT 与 FLOAT 的比较规则。
     static double number_at(const char* data, ColType type) {
-        if (type == TYPE_INT) {
-            return static_cast<double>(integer_at(data, type));
-        }
+        if (is_integer_type(type)) return static_cast<double>(integer_at(data, type));
+        if (type == TYPE_DOUBLE) { double v; std::memcpy(&v, data, sizeof(v)); return v; }
         float value;
         std::memcpy(&value, data, sizeof(value));
         return value;
```

### `src/execution/executor_index_scan.h`

```diff
diff --git a/src/execution/executor_index_scan.h b/src/execution/executor_index_scan.h
--- a/src/execution/executor_index_scan.h
+++ b/src/execution/executor_index_scan.h
@@ -32,6 +32,11 @@
                 const int value = maximum ? std::numeric_limits<int>::max() : std::numeric_limits<int>::min();
                 std::memcpy(dest, &value, sizeof(value));
                 break;
+            }
+            case TYPE_DOUBLE: {
+                const double inf = std::numeric_limits<double>::infinity();
+                const double v = maximum ? inf : -inf;
+                std::memcpy(dest, &v, sizeof(v)); break;
             }
             case TYPE_FLOAT: {
                 const float value = maximum ? std::numeric_limits<float>::infinity() : -std::numeric_limits<float>::infinity();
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
+                if (spec.kind == AggregateKind::Sum && input.type != TYPE_INT && input.type != TYPE_FLOAT && input.type != TYPE_DOUBLE) {
                     throw IncompatibleTypeError("SUM", coltype2str(input.type));
                 }
 
@@ -69,7 +69,7 @@
                 //     - 如果是 MIN / MAX（即 != Sum）：输出类型和宽度与输入列完全一致
                 //     - 如果是 SUM 且输入是 FLOAT：输出改为 FLOAT（4 字节）
                 //     - 唯独 SUM(INT) 两个条件都不满足，跳过这里，保留默认的 TYPE_BIGINT（8 字节）
-                if (spec.kind != AggregateKind::Sum || input.type == TYPE_FLOAT) {
+                if (spec.kind != AggregateKind::Sum || input.type == TYPE_FLOAT || input.type == TYPE_DOUBLE) {
                     type = input.type;
                     width = input.len;
                 }
@@ -131,9 +131,10 @@
 
                 } else if (kind == AggregateKind::Sum) {
                     // 2c. SUM(FLOAT)：拷贝出 4 字节 float，累加到更高精度的 state.real（通常是 double）中
-                    float value;
-                    std::memcpy(&value, data, sizeof(value));
-                    state.real += value;
+                    if (input.type == TYPE_DOUBLE) { double v;
+                    std::memcpy(&v, data, sizeof(v));
+                    state.real += v; }
+                    else { float v; std::memcpy(&v, data, sizeof(v)); state.real += v; }
 
                 } else {
                     // 2d. MIN / MAX：直接拿输出缓冲区 dest 当作“当前最值”的存放位置
@@ -162,8 +163,9 @@
                 std::memcpy(dest, &state.integer, sizeof(state.integer));
             } else if (kind == AggregateKind::Sum) {
                 // 3b. SUM(FLOAT)：将累加用的高精度 state.real 转回 4 字节 float 后写入缓冲区
-                const float value = static_cast<float>(state.real);
-                std::memcpy(dest, &value, sizeof(value));
+                if (outputs_[i].type == TYPE_DOUBLE) { std::memcpy(dest, &state.real, sizeof(double)); }
+                else {                 const float v = static_cast<float>(state.real);
+                std::memcpy(dest, &v, sizeof(v)); }
             }
             // （注：MIN / MAX 在阶段 2 已经直接原地更新到 dest 里了，这里不需要再拷贝）
```

### `src/execution/execution_manager.cpp`

```diff
diff --git a/src/execution/execution_manager.cpp b/src/execution/execution_manager.cpp
--- a/src/execution/execution_manager.cpp
+++ b/src/execution/execution_manager.cpp
@@ -184,6 +184,9 @@
                 std::int64_t value;
                 std::memcpy(&value, rec_buf, sizeof(value));
                 col_str = format_datetime(value);
+            } else if (col.type == TYPE_DOUBLE) {
+                double value; std::memcpy(&value, rec_buf, sizeof(value));
+                col_str = std::to_string(value);
             } else if (col.type == TYPE_FLOAT) {
                 float value;
                 std::memcpy(&value, rec_buf, sizeof(value));
```

### `src/index/ix_index_handle.h`

```diff
diff --git a/src/index/ix_index_handle.h b/src/index/ix_index_handle.h
--- a/src/index/ix_index_handle.h
+++ b/src/index/ix_index_handle.h
@@ -34,6 +34,10 @@
             std::int64_t rhs;
             std::memcpy(&lhs, a, sizeof(lhs));
             std::memcpy(&rhs, b, sizeof(rhs));
+            return (lhs > rhs) - (lhs < rhs);
+        }
+        case TYPE_DOUBLE: {
+            double lhs, rhs; std::memcpy(&lhs, a, sizeof(lhs)); std::memcpy(&rhs, b, sizeof(rhs));
             return (lhs > rhs) - (lhs < rhs);
         }
         case TYPE_FLOAT: {
```

### `src/parser/ast_printer.h`

```diff
diff --git a/src/parser/ast_printer.h b/src/parser/ast_printer.h
--- a/src/parser/ast_printer.h
+++ b/src/parser/ast_printer.h
@@ -45,6 +45,7 @@
         static std::map<SvType, std::string> m{
                 {SV_TYPE_INT,    "INT"},
                 {SV_TYPE_FLOAT,  "FLOAT"},
+                {SV_TYPE_DOUBLE, "DOUBLE"},
                 {SV_TYPE_STRING, "STRING"},
                 {SV_TYPE_BIGINT, "BIGINT"},
                 {SV_TYPE_DATETIME, "DATETIME"},
```

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table d(id int, x double);
insert into d values(1, 0.123456789);
insert into d values(2, 2.5);
select id, x from d where x > 1.0 order by id;
select sum(x) from d;
```

**结果核对（output.txt 增量）**

```text
--- 第 4 条 ---
| id | x |
| 2 | 2.500000 |
--- 第 5 条 ---
| SUM(x) |
| 2.623457 |
```

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：28 BOOL 与 BOOLEAN](./28_BOOL_与_BOOLEAN.md) | [下一篇：30 DATE 与 TIME →](./30_DATE_与_TIME.md)
