# 20 COUNT、SUM、AVG 内部去重

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：19 SELECT DISTINCT 去重](./19_SELECT_DISTINCT_去重.md) | [下一篇：21 GROUP BY、HAVING 与分组聚合 →](./21_GROUP_BY_HAVING_与分组聚合.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 2 章 · 聚合、排序和去重 |
| 补丁编号与难度 | `12.patch` （高频 · 中） |
| SQL 写法 | `COUNT(DISTINCT ...)/SUM(DISTINCT ...)/AVG(DISTINCT ...)` |
| 验收记录 | 7 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：每个聚合表达式可能需要独立的去重集合。
- **代码变更**：对进入聚合器的参数列先去重，再复用已有的聚合状态。

## 代码文件修改顺序

1. `src/parser/yacc.y`。识别聚合调用括号内的 `DISTINCT col`，标记需要去重的参数。
2. `src/parser/ast.h`。在聚合表达式节点保存去重标记，使每个聚合调用能独立配置。
3. `src/analyze/analyze.h`。把去重标记纳入绑定后的聚合规格，供执行器读取。
4. `src/analyze/analyze.cpp`。把去重标记传给聚合规格，并在未显式取别名时把 DISTINCT 写入列名。
5. `src/execution/executor_aggregate.h`。为每个需要去重的聚合维护集合，只让首次出现的参数值进入对应的聚合状态。

## 完整代码 Diff

### `src/parser/lex.l`

```diff
diff --git a/src/parser/lex.l b/src/parser/lex.l
--- a/src/parser/lex.l
+++ b/src/parser/lex.l
@@ -95,10 +95,12 @@
 "UPDATE" { return UPDATE; /* 更新记录。 */ }
 "SET" { return SET; /* 引出 UPDATE 的赋值项。 */ }
 "SELECT" { return SELECT; /* 查询数据。 */ }
+"DISTINCT" { return DISTINCT; }
 "COUNT" { return COUNT; /* 计数聚合函数。 */ }
 "MIN" { return MIN; /* 最小值聚合函数。 */ }
 "MAX" { return MAX; /* 最大值聚合函数。 */ }
-"SUM" { return SUM; /* 求和聚合函数。 */ }
+"SUM" { return SUM; }
+"AVG" { yylval->sv_str = yytext; return AVG; /* 求和聚合函数。 */ }
 "AS" { return AS; /* 引出聚合结果的别名。 */ }
 "LIMIT" { return LIMIT; /* 引出查询返回行数的上限。 */ }
 "INT" { return INT; /* 整数列类型。 */ }
```

### `src/parser/yacc.y`

```diff
diff --git a/src/parser/yacc.y b/src/parser/yacc.y
--- a/src/parser/yacc.y
+++ b/src/parser/yacc.y
@@ -33,10 +33,11 @@
 %token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY
 WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY
 // 声明双字符比较符、输入状态以及其余关键字。
+%token DISTINCT
 %token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT
 
 // 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。
-%token <sv_str> IDENTIFIER VALUE_STRING
+%token <sv_str> IDENTIFIER VALUE_STRING AVG
 %token <sv_int> VALUE_INT
 %token <sv_bigint> VALUE_BIGINT
 %token <sv_float> VALUE_FLOAT
@@ -50,7 +51,7 @@
 %type <sv_expr> expr
 %type <sv_val> value
 %type <sv_vals> valueList
-%type <sv_str> tbName colName
+%type <sv_str> tbName colName identifier
 %type <sv_strs> tableList colNameList
 %type <sv_col> col
 %type <sv_cols> colList selector
@@ -212,6 +213,7 @@
 /* 组合聚合函数、括号中的参数及可选别名。 */
 aggregateExpr:
         aggregateFunction '(' aggregateArg ')' optAlias { $$ = {$1, $3, $5}; }
+    |   aggregateFunction '(' DISTINCT col ')' optAlias { $$ = {$1, $4, $6, true}; }
     ;
 
 /* 将聚合函数关键字转换为 AST 的 AggregateKind 枚举值。 */
@@ -220,6 +222,7 @@
     |   MIN { $$ = AggregateKind::Min; }
     |   MAX { $$ = AggregateKind::Max; }
     |   SUM { $$ = AggregateKind::Sum; }
+    |   AVG { $$ = AggregateKind::Avg; }
     ;
 
 /* 聚合参数可以是列引用或星号。后续语义分析只允许 COUNT 使用星号。 */
@@ -231,7 +234,7 @@
 /* 识别 AS 后指定的输出列名，省略 AS 时返回空字符串。 */
 optAlias:
         %empty { $$ = {}; }
-    |   AS IDENTIFIER { $$ = $2; }
+    |   AS identifier { $$ = $2; }
     ;
 
 /* 按声明顺序收集 CREATE TABLE 的字段定义。 */
@@ -509,8 +512,10 @@
     ;    
 
 /* 把标识符的原始文本用作表名。 */
-tbName: IDENTIFIER;
+tbName: identifier;
 
 /* 把标识符的原始文本用作列名。 */
-colName: IDENTIFIER;
+colName: identifier;
+
+identifier: IDENTIFIER | AVG;
 %%
```

### `src/parser/ast.h`

```diff
diff --git a/src/parser/ast.h b/src/parser/ast.h
--- a/src/parser/ast.h
+++ b/src/parser/ast.h
@@ -289,14 +289,15 @@
     Count,  // COUNT，统计行数或列值的个数。
     Min,  // MIN，取最小值。
     Max,  // MAX，取最大值。
-    Sum  // SUM，对值求和。
+    Sum, Avg  // SUM，对值求和。
 };
 
 // SELECT 列表中的一个聚合表达式，如 COUNT(*) AS total。
 struct AggregateExpr {
     AggregateKind kind;  // 要调用的聚合函数。
     std::shared_ptr<Col> column;  // 聚合的列引用。参数为 * 时为空指针，语义分析只允许 COUNT 使用它。
-    std::string alias;  // AS 指定的输出名称。省略时为空字符串。
+    std::string alias;
+    bool distinct = false;  // AS 指定的输出名称。省略时为空字符串。
 };
 
 // SELECT 查询节点，供语义分析和查询计划器使用。
```

### `src/analyze/analyze.h`

```diff
diff --git a/src/analyze/analyze.h b/src/analyze/analyze.h
--- a/src/analyze/analyze.h
+++ b/src/analyze/analyze.h
@@ -25,6 +25,7 @@
     ast::AggregateKind kind;
     std::optional<TabCol> column;
     std::string name;
+    bool distinct = false;
 };
 
 class Query{
```

### `src/analyze/analyze.cpp`

```diff
diff --git a/src/analyze/analyze.cpp b/src/analyze/analyze.cpp
--- a/src/analyze/analyze.cpp
+++ b/src/analyze/analyze.cpp
@@ -36,7 +36,7 @@
         get_all_cols(query->tables, all_cols);
         if (!x->aggregates.empty()) {
             for (const auto& expr : x->aggregates) {
-                AggregateSpec spec{expr.kind, std::nullopt, expr.alias};
+                AggregateSpec spec{expr.kind, std::nullopt, expr.alias, expr.distinct};
                 if (expr.column != nullptr) {
                     // 括号里是具体列,调用 check_column，检查这个列在不在 all_cols 里、有没有歧义，并把省略的表名补全
                     spec.column = check_column(all_cols, {expr.column->tab_name, expr.column->col_name});
@@ -47,11 +47,11 @@
 
                 // 如果用户没写 AS 别名
                 if (spec.name.empty()) {
-                    const char* names[] = {"COUNT", "MIN", "MAX", "SUM"};
+                    const char* names[] = {"COUNT", "MIN", "MAX", "SUM", "AVG"};
                     const std::string argument = expr.column == nullptr ? "*" :
                         (expr.column->tab_name.empty() ? expr.column->col_name :
                          expr.column->tab_name + "." + expr.column->col_name);
-                    spec.name = std::string(names[static_cast<int>(expr.kind)]) + "(" + argument + ")";
+                    spec.name = std::string(names[static_cast<int>(expr.kind)]) + (expr.distinct ? "(DISTINCT " : "(") + argument + ")";
                 }
                 query->aggregates.push_back(std::move(spec));
             }
```

### `src/execution/executor_aggregate.h`

```diff
diff --git a/src/execution/executor_aggregate.h b/src/execution/executor_aggregate.h
--- a/src/execution/executor_aggregate.h
+++ b/src/execution/executor_aggregate.h
@@ -11,6 +11,7 @@
 #pragma once
 
 #include <limits>
+#include <unordered_set>
 #include "analyze/analyze.h"
 #include "executor_abstract.h"
 
@@ -18,7 +19,9 @@
     struct State {
         std::int64_t integer = 0;
         double real = 0;
+        long double avg_sum = 0;
         bool seen = false;
+        std::unordered_set<std::string> distinct;
     };
 
     std::unique_ptr<AbstractExecutor> child_;
@@ -29,6 +32,11 @@
     size_t length_ = 0;
     std::unique_ptr<RmRecord> result_;
     bool done_ = true;
+    static long double numeric_value(const char* data, ColType type) {
+        if (type == TYPE_INT) { int v; std::memcpy(&v, data, sizeof(v)); return v; }
+        if (type == TYPE_BIGINT) { std::int64_t v; std::memcpy(&v, data, sizeof(v)); return v; }
+        float v; std::memcpy(&v, data, sizeof(v)); return v;
+    }
 
 public:
     // 聚合算子构造函数：
@@ -61,9 +69,14 @@
                 const auto& input = inputs_.back().value();
 
                 // 3a. 类型合法性校验：SUM 只能作用于 INT 或 FLOAT，遇到字符串等类型直接报错
-                if (spec.kind == AggregateKind::Sum && input.type != TYPE_INT && input.type != TYPE_FLOAT) {
+                if (spec.kind == AggregateKind::Avg) {
+                    if (!is_integer_type(input.type) && input.type != TYPE_FLOAT)
+                        throw IncompatibleTypeError("AVG", coltype2str(input.type));
+                    type = TYPE_FLOAT;
+                    width = sizeof(float);
+                } else if (spec.kind == AggregateKind::Sum && input.type != TYPE_INT && input.type != TYPE_FLOAT) {
                     throw IncompatibleTypeError("SUM", coltype2str(input.type));
-                }
+                } else 
 
                 // 3b. 确定最终输出类型和字节宽度：
                 //     - 如果是 MIN / MAX（即 != Sum）：输出类型和宽度与输入列完全一致
@@ -108,6 +121,15 @@
                 auto& state = states[i];
 
                 // 2a. COUNT：只管行数加 1，不需要读具体列的数据，直接处理下一个聚合项
+                if (specs_[i].distinct) {
+                    const auto& input = inputs_[i].value();
+                    const char* data = row->data + input.offset;
+                    std::string key(data, input.len);
+                    if (input.type == TYPE_FLOAT && numeric_value(data, TYPE_FLOAT) == 0) {
+                        float z = 0.f; std::memcpy(key.data(), &z, sizeof(z));
+                    }
+                    if (!state.distinct.insert(std::move(key)).second) continue;
+                }
                 if (kind == AggregateKind::Count) {
                     ++state.integer;
                     continue;
@@ -118,7 +140,10 @@
                 const char* data = row->data + input.offset;
                 char* dest = result_->data + outputs_[i].offset;
 
-                if (kind == AggregateKind::Sum && input.type == TYPE_INT) {
+                if (kind == AggregateKind::Avg) {
+                    state.avg_sum += numeric_value(data, input.type);
+                    ++state.integer;
+                } else                 if (kind == AggregateKind::Sum && input.type == TYPE_INT) {
                     // 2b. SUM(INT)：从原始字节安全拷贝出 4 字节 int，累加到 64 位整数 state.integer 中
                     int value;
                     std::memcpy(&value, data, sizeof(value));
@@ -165,6 +190,10 @@
                 const float value = static_cast<float>(state.real);
                 std::memcpy(dest, &value, sizeof(value));
             }
+            if (kind == AggregateKind::Avg && state.seen) {
+                const float value = static_cast<float>(state.avg_sum / state.integer);
+                std::memcpy(dest, &value, sizeof(value));
+            }
             // （注：MIN / MAX 在阶段 2 已经直接原地更新到 dest 里了，这里不需要再拷贝）
 
             // 3c. 空表 NULL 判定：除了 COUNT（空表结果是 0）以外，只要一行都没扫到（!state.seen），结果就标为 NULL
```

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table t(id int, b bigint, x float, s char(8));
insert into t values(1, 3000000000, 1.0, 'abc');
insert into t values(3, -3000000001, 3.0, 'a_c');
insert into t values(5, 0, 3.0, 'zz');
select count(distinct x) from t;
select sum(distinct x) from t;
select avg(distinct x) from t;
```

**结果核对（output.txt 增量）**

```text
--- 第 5 条 ---
| COUNT(DISTINCT x) |
| 2 |
--- 第 6 条 ---
| SUM(DISTINCT x) |
| 4.000000 |
--- 第 7 条 ---
| AVG(DISTINCT x) |
| 2.000000 |
```

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：19 SELECT DISTINCT 去重](./19_SELECT_DISTINCT_去重.md) | [下一篇：21 GROUP BY、HAVING 与分组聚合 →](./21_GROUP_BY_HAVING_与分组聚合.md)
