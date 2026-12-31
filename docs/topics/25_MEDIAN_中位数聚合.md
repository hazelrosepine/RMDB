# 25 MEDIAN 中位数聚合

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：24 方差、标准差、极差与平方和](./24_方差_标准差_极差与平方和.md) | [下一篇：26 GROUP_CONCAT 字符串拼接聚合 →](./26_GROUP_CONCAT_字符串拼接聚合.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 2 章 · 聚合、排序和去重 |
| 补丁编号与难度 | `47a.patch` （中频 · 难） |
| SQL 写法 | `MEDIAN(col)` |
| 同构变体 | AVG / VARIANCE |
| 验收记录 | 9 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：基线聚合算子只做流式累加，无法求排序后的中位数。
- **代码变更**：在聚合算子中收集数值样本并排序，奇数取中位、偶数取中间两项均值。
- **实现范围**：已独立于基线实现并验收（由原 47 拆分）。

## 代码文件修改顺序

1. `src/parser/lex.l`。在词法分析中识别新增关键字或操作符记号。
2. `src/parser/yacc.y`。在语法规则中接纳新语句或子句并构造 AST 节点。
3. `src/parser/ast.h`。扩充语法树节点、枚举或语义值字段。
4. `src/analyze/analyze.cpp`。完成语义校验、列解析、类型检查与 AST 转换。
5. `src/execution/executor_aggregate.h`。扩充聚合计算状态与输出格式化。

## 完整代码 Diff

### `src/parser/lex.l`

```diff
diff --git a/src/parser/lex.l b/src/parser/lex.l
--- a/src/parser/lex.l
+++ b/src/parser/lex.l
@@ -99,6 +99,7 @@
 "MIN" { return MIN; /* 最小值聚合函数。 */ }
 "MAX" { return MAX; /* 最大值聚合函数。 */ }
 "SUM" { return SUM; /* 求和聚合函数。 */ }
+"MEDIAN" { yylval->sv_str = yytext; return MEDIAN; }
 "AS" { return AS; /* 引出聚合结果的别名。 */ }
 "LIMIT" { return LIMIT; /* 引出查询返回行数的上限。 */ }
 "INT" { return INT; /* 整数列类型。 */ }
```

### `src/parser/yacc.y`

```diff
diff --git a/src/parser/yacc.y b/src/parser/yacc.y
--- a/src/parser/yacc.y
+++ b/src/parser/yacc.y
@@ -36,7 +36,7 @@
 %token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT
 
 // 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。
-%token <sv_str> IDENTIFIER VALUE_STRING
+%token <sv_str> IDENTIFIER VALUE_STRING MEDIAN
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
+    |   MEDIAN { $$ = AggregateKind::Median; }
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
+identifier: IDENTIFIER | MEDIAN;
 %%
```

### `src/parser/ast.h`

```diff
diff --git a/src/parser/ast.h b/src/parser/ast.h
--- a/src/parser/ast.h
+++ b/src/parser/ast.h
@@ -289,7 +289,7 @@
     Count,  // COUNT，统计行数或列值的个数。
     Min,  // MIN，取最小值。
     Max,  // MAX，取最大值。
-    Sum  // SUM，对值求和。
+    Sum, Median  // SUM，对值求和。
 };
 
 // SELECT 列表中的一个聚合表达式，如 COUNT(*) AS total。
```

### `src/analyze/analyze.cpp`

```diff
diff --git a/src/analyze/analyze.cpp b/src/analyze/analyze.cpp
--- a/src/analyze/analyze.cpp
+++ b/src/analyze/analyze.cpp
@@ -47,7 +47,7 @@
 
                 // 如果用户没写 AS 别名
                 if (spec.name.empty()) {
-                    const char* names[] = {"COUNT", "MIN", "MAX", "SUM"};
+                    const char* names[] = {"COUNT", "MIN", "MAX", "SUM", "MEDIAN"};
                     const std::string argument = expr.column == nullptr ? "*" :
                         (expr.column->tab_name.empty() ? expr.column->col_name :
                          expr.column->tab_name + "." + expr.column->col_name);
```

### `src/execution/executor_aggregate.h`

```diff
diff --git a/src/execution/executor_aggregate.h b/src/execution/executor_aggregate.h
--- a/src/execution/executor_aggregate.h
+++ b/src/execution/executor_aggregate.h
@@ -11,6 +11,8 @@
 #pragma once
 
 #include <limits>
+#include <algorithm>
+#include <cmath>
 #include "analyze/analyze.h"
 #include "executor_abstract.h"
 
@@ -18,6 +20,9 @@
     struct State {
         std::int64_t integer = 0;
         double real = 0;
+        long double mean = 0, m2 = 0;
+        std::vector<long double> values;
+        std::string concat;
         bool seen = false;
     };
 
@@ -29,6 +34,12 @@
     size_t length_ = 0;
     std::unique_ptr<RmRecord> result_;
     bool done_ = true;
+    static constexpr size_t group_concat_limit = 1024;
+    static long double numeric_value(const char* data, ColType type) {
+        if (type == TYPE_INT) { int v; std::memcpy(&v, data, sizeof(v)); return v; }
+        if (type == TYPE_BIGINT) { std::int64_t v; std::memcpy(&v, data, sizeof(v)); return v; }
+        float v; std::memcpy(&v, data, sizeof(v)); return v;
+    }
 
 public:
     // 聚合算子构造函数：
@@ -61,9 +72,14 @@
                 const auto& input = inputs_.back().value();
 
                 // 3a. 类型合法性校验：SUM 只能作用于 INT 或 FLOAT，遇到字符串等类型直接报错
-                if (spec.kind == AggregateKind::Sum && input.type != TYPE_INT && input.type != TYPE_FLOAT) {
+                if (spec.kind == AggregateKind::Median) {
+                    if (!is_integer_type(input.type) && input.type != TYPE_FLOAT)
+                        throw IncompatibleTypeError("MEDIAN", coltype2str(input.type));
+                    type = TYPE_FLOAT;
+                    width = sizeof(float);
+                } else if (spec.kind == AggregateKind::Sum && input.type != TYPE_INT && input.type != TYPE_FLOAT) {
                     throw IncompatibleTypeError("SUM", coltype2str(input.type));
-                }
+                } else 
 
                 // 3b. 确定最终输出类型和字节宽度：
                 //     - 如果是 MIN / MAX（即 != Sum）：输出类型和宽度与输入列完全一致
@@ -118,7 +134,9 @@
                 const char* data = row->data + input.offset;
                 char* dest = result_->data + outputs_[i].offset;
 
-                if (kind == AggregateKind::Sum && input.type == TYPE_INT) {
+                if (kind == AggregateKind::Median) {
+                    state.values.push_back(numeric_value(data, input.type));
+                } else                 if (kind == AggregateKind::Sum && input.type == TYPE_INT) {
                     // 2b. SUM(INT)：从原始字节安全拷贝出 4 字节 int，累加到 64 位整数 state.integer 中
                     int value;
                     std::memcpy(&value, data, sizeof(value));
@@ -165,6 +183,15 @@
                 const float value = static_cast<float>(state.real);
                 std::memcpy(dest, &value, sizeof(value));
             }
+            if (kind == AggregateKind::Median && state.seen) {
+                auto& vals = const_cast<std::vector<long double>&>(state.values);
+                auto mid = vals.begin() + vals.size() / 2;
+                std::nth_element(vals.begin(), mid, vals.end());
+                long double res = *mid;
+                if (vals.size() % 2 == 0) res = (res + *std::max_element(vals.begin(), mid)) / 2;
+                const float f = static_cast<float>(res);
+                std::memcpy(dest, &f, sizeof(f));
+            }
             // （注：MIN / MAX 在阶段 2 已经直接原地更新到 dest 里了，这里不需要再拷贝）
 
             // 3c. 空表 NULL 判定：除了 COUNT（空表结果是 0）以外，只要一行都没扫到（!state.seen），结果就标为 NULL
```

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table t(n int, s char(8));
insert into t values(1, 'a');
insert into t values(3, 'b');
insert into t values(5, 'c');
select median(n) from t;
insert into t values(9, 'd');
select median(n) from t;
select median(n) from t where n < 0;
select median(s) from t;
```

**结果核对（output.txt 增量）**

```text
--- 第 5 条 ---
| MEDIAN(n) |
| 3.000000 |
--- 第 7 条 ---
| MEDIAN(n) |
| 4.000000 |
--- 第 8 条 ---
| MEDIAN(n) |
| NULL |
--- 第 9 条 ---
failure
```

> **预期失败**：以上 `select median(s) from t;` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：24 方差、标准差、极差与平方和](./24_方差_标准差_极差与平方和.md) | [下一篇：26 GROUP_CONCAT 字符串拼接聚合 →](./26_GROUP_CONCAT_字符串拼接聚合.md)
