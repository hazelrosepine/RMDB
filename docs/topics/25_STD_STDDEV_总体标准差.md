# 25 STD / STDDEV 总体标准差

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：24 方差、标准差、极差与平方和](./24_方差_标准差_极差与平方和.md) | [下一篇：26 MEDIAN 中位数聚合 →](./26_MEDIAN_中位数聚合.md)

| 项目 | 说明 |
| --- | --- |
| 所属模块 | 模块 2 · 聚合、排序和去重 |
| 功能用途 | 计算数值列的总体标准差（支持 `STD` 与 `STDDEV` 两种写法），衡量数据相对均值的波动幅度。 |
| 相关已有功能 | 基线仅含基础聚合函数，缺少标准差统计计算及其常用别名。 |
| 目标语法 | `STD(col) / STDDEV(col)` |
| 关联特性 | VAR / VARIANCE |
| 本地实测 | 已通过 12 条本地 SQL 用例测试。 |

## 实现思路

- **切入点**：题面把 STD 和 STDDEV 都用作总体标准差的函数名。
- **改动概览**：两个词面共用同一个聚合类型。执行器用在线均值和离差平方和累计总体方差，最后取平方根。
- **边界说明**：支持 INT、BIGINT、FLOAT。空集返回 NULL，单行返回 0。未写 AS 时输出表头使用 STDDEV。

## 改动文件与步骤

1. `src/parser/lex.l`。两个词面返回同一个 STDDEV 记号，保留输入原文。
2. `src/parser/yacc.y`。聚合位置解析为 Stddev，同时保留原有同名表和列的可用性。
3. `src/parser/ast.h`。增加标准差聚合枚举。
4. `src/analyze/analyze.cpp`。为两个函数名指定共同的默认输出标题。
5. `src/execution/executor_aggregate.h`。逐行更新均值与离差，并按总体定义用样本数作分母。

## 代码改动对照

### `src/parser/lex.l`

```diff
@@ -99,6 +99,7 @@
 "MIN" { return MIN; /* 最小值聚合函数。 */ }
 "MAX" { return MAX; /* 最大值聚合函数。 */ }
 "SUM" { return SUM; /* 求和聚合函数。 */ }
+"STD"|"STDDEV" { yylval->sv_str = yytext; return STDDEV; }
 "AS" { return AS; /* 引出聚合结果的别名。 */ }
 "LIMIT" { return LIMIT; /* 引出查询返回行数的上限。 */ }
 "INT" { return INT; /* 整数列类型。 */ }
```

### `src/parser/yacc.y`

```diff
@@ -36,7 +36,7 @@
 %token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT
 
 // 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。
-%token <sv_str> IDENTIFIER VALUE_STRING
+%token <sv_str> IDENTIFIER VALUE_STRING STDDEV
 %token <sv_int> VALUE_INT
 %token <sv_bigint> VALUE_BIGINT
 %token <sv_float> VALUE_FLOAT
@@ -50,7 +50,7 @@
 %type <sv_expr> expr
 %type <sv_val> value
 %type <sv_vals> valueList
-%type <sv_str> tbName colName
+%type <sv_str> tbName colName identifier
 %type <sv_strs> tableList colNameList
 %type <sv_col> col
 %type <sv_cols> colList selector
@@ -220,6 +220,7 @@
     |   MIN { $$ = AggregateKind::Min; }
     |   MAX { $$ = AggregateKind::Max; }
     |   SUM { $$ = AggregateKind::Sum; }
+    |   STDDEV { $$ = AggregateKind::Stddev; }
     ;
 
 /* 聚合参数可以是列引用或星号。后续语义分析只允许 COUNT 使用星号。 */
@@ -231,7 +232,7 @@
 /* 识别 AS 后指定的输出列名，省略 AS 时返回空字符串。 */
 optAlias:
         %empty { $$ = {}; }
-    |   AS IDENTIFIER { $$ = $2; }
+    |   AS identifier { $$ = $2; }
     ;
 
 /* 按声明顺序收集 CREATE TABLE 的字段定义。 */
@@ -509,8 +510,10 @@
     ;    
 
 /* 把标识符的原始文本用作表名。 */
-tbName: IDENTIFIER;
+tbName: identifier;
 
 /* 把标识符的原始文本用作列名。 */
-colName: IDENTIFIER;
+colName: identifier;
+
+identifier: IDENTIFIER | STDDEV;
 %%
```

### `src/parser/ast.h`

```diff
@@ -289,7 +289,8 @@
     Count,  // COUNT，统计行数或列值的个数。
     Min,  // MIN，取最小值。
     Max,  // MAX，取最大值。
-    Sum  // SUM，对值求和。
+    Sum,  // SUM，对值求和。
+    Stddev  // STDDEV / STD，总体标准差。
 };
 
 // SELECT 列表中的一个聚合表达式，如 COUNT(*) AS total。
```

### `src/analyze/analyze.cpp`

```diff
@@ -47,7 +47,7 @@
 
                 // 如果用户没写 AS 别名
                 if (spec.name.empty()) {
-                    const char* names[] = {"COUNT", "MIN", "MAX", "SUM"};
+                    const char* names[] = {"COUNT", "MIN", "MAX", "SUM", "STDDEV"};
                     const std::string argument = expr.column == nullptr ? "*" :
                         (expr.column->tab_name.empty() ? expr.column->col_name :
                          expr.column->tab_name + "." + expr.column->col_name);
```

### `src/execution/executor_aggregate.h`

```diff
@@ -10,6 +10,7 @@
 
 #pragma once
 
+#include <cmath>
 #include <limits>
 #include "analyze/analyze.h"
 #include "executor_abstract.h"
@@ -18,6 +19,8 @@
     struct State {
         std::int64_t integer = 0;
         double real = 0;
+        long double mean = 0;
+        long double squared_deviations = 0;
         bool seen = false;
     };
 
@@ -61,7 +64,11 @@
                 const auto& input = inputs_.back().value();
 
                 // 3a. 类型合法性校验：SUM 只能作用于 INT 或 FLOAT，遇到字符串等类型直接报错
-                if (spec.kind == AggregateKind::Sum && input.type != TYPE_INT && input.type != TYPE_FLOAT) {
+                if (spec.kind == AggregateKind::Stddev) {
+                    if (!is_integer_type(input.type) && input.type != TYPE_FLOAT) {
+                        throw IncompatibleTypeError("STDDEV", coltype2str(input.type));
+                    }
+                } else if (spec.kind == AggregateKind::Sum && input.type != TYPE_INT && input.type != TYPE_FLOAT) {
                     throw IncompatibleTypeError("SUM", coltype2str(input.type));
                 }
 
@@ -69,7 +76,10 @@
                 //     - 如果是 MIN / MAX（即 != Sum）：输出类型和宽度与输入列完全一致
                 //     - 如果是 SUM 且输入是 FLOAT：输出改为 FLOAT（4 字节）
                 //     - 唯独 SUM(INT) 两个条件都不满足，跳过这里，保留默认的 TYPE_BIGINT（8 字节）
-                if (spec.kind != AggregateKind::Sum || input.type == TYPE_FLOAT) {
+                if (spec.kind == AggregateKind::Stddev) {
+                    type = TYPE_FLOAT;
+                    width = sizeof(float);
+                } else if (spec.kind != AggregateKind::Sum || input.type == TYPE_FLOAT) {
                     type = input.type;
                     width = input.len;
                 }
@@ -118,7 +128,25 @@
                 const char* data = row->data + input.offset;
                 char* dest = result_->data + outputs_[i].offset;
 
-                if (kind == AggregateKind::Sum && input.type == TYPE_INT) {
+                if (kind == AggregateKind::Stddev) {
+                    long double value;
+                    if (input.type == TYPE_BIGINT) {
+                        std::int64_t number;
+                        std::memcpy(&number, data, sizeof(number));
+                        value = number;
+                    } else if (input.type == TYPE_INT) {
+                        int number;
+                        std::memcpy(&number, data, sizeof(number));
+                        value = number;
+                    } else {
+                        float number;
+                        std::memcpy(&number, data, sizeof(number));
+                        value = number;
+                    }
+                    const auto delta = value - state.mean;
+                    state.mean += delta / ++state.integer;
+                    state.squared_deviations += delta * (value - state.mean);
+                } else if (kind == AggregateKind::Sum && input.type == TYPE_INT) {
                     // 2b. SUM(INT)：从原始字节安全拷贝出 4 字节 int，累加到 64 位整数 state.integer 中
                     int value;
                     std::memcpy(&value, data, sizeof(value));
@@ -164,6 +192,11 @@
                 // 3b. SUM(FLOAT)：将累加用的高精度 state.real 转回 4 字节 float 后写入缓冲区
                 const float value = static_cast<float>(state.real);
                 std::memcpy(dest, &value, sizeof(value));
+            }
+            if (kind == AggregateKind::Stddev && state.seen) {
+                const auto variance = std::max(0.0L, state.squared_deviations / state.integer);
+                const auto deviation = static_cast<float>(std::sqrt(variance));
+                std::memcpy(dest, &deviation, sizeof(deviation));
             }
             // （注：MIN / MAX 在阶段 2 已经直接原地更新到 dest 里了，这里不需要再拷贝）
```

## 本地测试 SQL 与输出

### 测试用例

```sql
create table s(n int, b bigint, f float, txt char(5));
insert into s values(1, 9000000000000000001, 0.5, 'hi');
insert into s values(3, 9000000000000000003, 1.5, 'bye');
select std(n), stddev(n) from s;
select std(b) as big_sd, std(f) as float_sd from s;
select std(n) from s where n = 1;
select std(n), count(*) from s where n = 0;
select std(txt) from s;
select std(*) from s;
create table std(stddev int);
insert into std values(5);
select stddev, std.stddev from std;
```

**实测输出（output.txt）**

```text
--- 第 4 条 ---
| STDDEV(n) | STDDEV(n) |
| 1.000000 | 1.000000 |
--- 第 5 条 ---
| big_sd | float_sd |
| 1.000000 | 0.500000 |
--- 第 6 条 ---
| STDDEV(n) |
| 0.000000 |
--- 第 7 条 ---
| STDDEV(n) | COUNT(*) |
| NULL | 0 |
--- 第 8 条 ---
failure
--- 第 9 条 ---
failure
--- 第 12 条 ---
| stddev | stddev |
| 5 | 5 |
```

> **预期报错**：字符列和星号都不能作为标准差参数。

---

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：24 方差、标准差、极差与平方和](./24_方差_标准差_极差与平方和.md) | [下一篇：26 MEDIAN 中位数聚合 →](./26_MEDIAN_中位数聚合.md)
