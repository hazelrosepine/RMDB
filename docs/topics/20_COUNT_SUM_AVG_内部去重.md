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

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -95,10 +95,12 @@</div>
<div class="sbs-row sbs-ctx">"UPDATE" { return UPDATE; /* 更新记录。 */ }</div>
<div class="sbs-row sbs-ctx">"SET" { return SET; /* 引出 UPDATE 的赋值项。 */ }</div>
<div class="sbs-row sbs-ctx">"SELECT" { return SELECT; /* 查询数据。 */ }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">"COUNT" { return COUNT; /* 计数聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"MIN" { return MIN; /* 最小值聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"MAX" { return MAX; /* 最大值聚合函数。 */ }</div>
<div class="sbs-row sbs-del">"SUM" { return SUM; /* 求和聚合函数。 */ }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">"AS" { return AS; /* 引出聚合结果的别名。 */ }</div>
<div class="sbs-row sbs-ctx">"LIMIT" { return LIMIT; /* 引出查询返回行数的上限。 */ }</div>
<div class="sbs-row sbs-ctx">"INT" { return INT; /* 整数列类型。 */ }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -95,10 +95,12 @@</div>
<div class="sbs-row sbs-ctx">"UPDATE" { return UPDATE; /* 更新记录。 */ }</div>
<div class="sbs-row sbs-ctx">"SET" { return SET; /* 引出 UPDATE 的赋值项。 */ }</div>
<div class="sbs-row sbs-ctx">"SELECT" { return SELECT; /* 查询数据。 */ }</div>
<div class="sbs-row sbs-add">"DISTINCT" { return DISTINCT; }</div>
<div class="sbs-row sbs-ctx">"COUNT" { return COUNT; /* 计数聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"MIN" { return MIN; /* 最小值聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"MAX" { return MAX; /* 最大值聚合函数。 */ }</div>
<div class="sbs-row sbs-add">"SUM" { return SUM; }</div>
<div class="sbs-row sbs-add">"AVG" { yylval-&gt;sv_str = yytext; return AVG; /* 求和聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"AS" { return AS; /* 引出聚合结果的别名。 */ }</div>
<div class="sbs-row sbs-ctx">"LIMIT" { return LIMIT; /* 引出查询返回行数的上限。 */ }</div>
<div class="sbs-row sbs-ctx">"INT" { return INT; /* 整数列类型。 */ }</div>
</div></div>
</div>
</div>

### `src/parser/yacc.y`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -33,10 +33,11 @@</div>
<div class="sbs-row sbs-ctx">%token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY</div>
<div class="sbs-row sbs-ctx">WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。</div>
<div class="sbs-row sbs-del">%token &lt;sv_str&gt; IDENTIFIER VALUE_STRING</div>
<div class="sbs-row sbs-ctx">%token &lt;sv_int&gt; VALUE_INT</div>
<div class="sbs-row sbs-ctx">%token &lt;sv_bigint&gt; VALUE_BIGINT</div>
<div class="sbs-row sbs-ctx">%token &lt;sv_float&gt; VALUE_FLOAT</div>
<div class="sbs-hunk">@@ -50,7 +51,7 @@</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_expr&gt; expr</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_val&gt; value</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_vals&gt; valueList</div>
<div class="sbs-row sbs-del">%type &lt;sv_str&gt; tbName colName</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_strs&gt; tableList colNameList</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_col&gt; col</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_cols&gt; colList selector</div>
<div class="sbs-hunk">@@ -212,6 +213,7 @@</div>
<div class="sbs-row sbs-ctx">/* 组合聚合函数、括号中的参数及可选别名。 */</div>
<div class="sbs-row sbs-ctx">aggregateExpr:</div>
<div class="sbs-row sbs-ctx">        aggregateFunction '(' aggregateArg ')' optAlias { $$ = {$1, $3, $5}; }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 将聚合函数关键字转换为 AST 的 AggregateKind 枚举值。 */</div>
<div class="sbs-hunk">@@ -220,6 +222,7 @@</div>
<div class="sbs-row sbs-ctx">    |   MIN { $$ = AggregateKind::Min; }</div>
<div class="sbs-row sbs-ctx">    |   MAX { $$ = AggregateKind::Max; }</div>
<div class="sbs-row sbs-ctx">    |   SUM { $$ = AggregateKind::Sum; }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 聚合参数可以是列引用或星号。后续语义分析只允许 COUNT 使用星号。 */</div>
<div class="sbs-hunk">@@ -231,7 +234,7 @@</div>
<div class="sbs-row sbs-ctx">/* 识别 AS 后指定的输出列名，省略 AS 时返回空字符串。 */</div>
<div class="sbs-row sbs-ctx">optAlias:</div>
<div class="sbs-row sbs-ctx">        %empty { $$ = {}; }</div>
<div class="sbs-row sbs-del">    |   AS IDENTIFIER { $$ = $2; }</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 按声明顺序收集 CREATE TABLE 的字段定义。 */</div>
<div class="sbs-hunk">@@ -509,8 +512,10 @@</div>
<div class="sbs-row sbs-ctx">    ;    </div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 把标识符的原始文本用作表名。 */</div>
<div class="sbs-row sbs-del">tbName: IDENTIFIER;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 把标识符的原始文本用作列名。 */</div>
<div class="sbs-row sbs-del">colName: IDENTIFIER;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">%%</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -33,10 +33,11 @@</div>
<div class="sbs-row sbs-ctx">%token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY</div>
<div class="sbs-row sbs-ctx">WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-add">%token DISTINCT</div>
<div class="sbs-row sbs-ctx">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。</div>
<div class="sbs-row sbs-add">%token &lt;sv_str&gt; IDENTIFIER VALUE_STRING AVG</div>
<div class="sbs-row sbs-ctx">%token &lt;sv_int&gt; VALUE_INT</div>
<div class="sbs-row sbs-ctx">%token &lt;sv_bigint&gt; VALUE_BIGINT</div>
<div class="sbs-row sbs-ctx">%token &lt;sv_float&gt; VALUE_FLOAT</div>
<div class="sbs-hunk">@@ -50,7 +51,7 @@</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_expr&gt; expr</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_val&gt; value</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_vals&gt; valueList</div>
<div class="sbs-row sbs-add">%type &lt;sv_str&gt; tbName colName identifier</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_strs&gt; tableList colNameList</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_col&gt; col</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_cols&gt; colList selector</div>
<div class="sbs-hunk">@@ -212,6 +213,7 @@</div>
<div class="sbs-row sbs-ctx">/* 组合聚合函数、括号中的参数及可选别名。 */</div>
<div class="sbs-row sbs-ctx">aggregateExpr:</div>
<div class="sbs-row sbs-ctx">        aggregateFunction '(' aggregateArg ')' optAlias { $$ = {$1, $3, $5}; }</div>
<div class="sbs-row sbs-add">    |   aggregateFunction '(' DISTINCT col ')' optAlias { $$ = {$1, $4, $6, true}; }</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 将聚合函数关键字转换为 AST 的 AggregateKind 枚举值。 */</div>
<div class="sbs-hunk">@@ -220,6 +222,7 @@</div>
<div class="sbs-row sbs-ctx">    |   MIN { $$ = AggregateKind::Min; }</div>
<div class="sbs-row sbs-ctx">    |   MAX { $$ = AggregateKind::Max; }</div>
<div class="sbs-row sbs-ctx">    |   SUM { $$ = AggregateKind::Sum; }</div>
<div class="sbs-row sbs-add">    |   AVG { $$ = AggregateKind::Avg; }</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 聚合参数可以是列引用或星号。后续语义分析只允许 COUNT 使用星号。 */</div>
<div class="sbs-hunk">@@ -231,7 +234,7 @@</div>
<div class="sbs-row sbs-ctx">/* 识别 AS 后指定的输出列名，省略 AS 时返回空字符串。 */</div>
<div class="sbs-row sbs-ctx">optAlias:</div>
<div class="sbs-row sbs-ctx">        %empty { $$ = {}; }</div>
<div class="sbs-row sbs-add">    |   AS identifier { $$ = $2; }</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 按声明顺序收集 CREATE TABLE 的字段定义。 */</div>
<div class="sbs-hunk">@@ -509,8 +512,10 @@</div>
<div class="sbs-row sbs-ctx">    ;    </div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 把标识符的原始文本用作表名。 */</div>
<div class="sbs-row sbs-add">tbName: identifier;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 把标识符的原始文本用作列名。 */</div>
<div class="sbs-row sbs-add">colName: identifier;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">identifier: IDENTIFIER | AVG;</div>
<div class="sbs-row sbs-ctx">%%</div>
</div></div>
</div>
</div>

### `src/parser/ast.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -289,14 +289,15 @@</div>
<div class="sbs-row sbs-ctx">    Count,  // COUNT，统计行数或列值的个数。</div>
<div class="sbs-row sbs-ctx">    Min,  // MIN，取最小值。</div>
<div class="sbs-row sbs-ctx">    Max,  // MAX，取最大值。</div>
<div class="sbs-row sbs-del">    Sum  // SUM，对值求和。</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// SELECT 列表中的一个聚合表达式，如 COUNT(*) AS total。</div>
<div class="sbs-row sbs-ctx">struct AggregateExpr {</div>
<div class="sbs-row sbs-ctx">    AggregateKind kind;  // 要调用的聚合函数。</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Col&gt; column;  // 聚合的列引用。参数为 * 时为空指针，语义分析只允许 COUNT 使用它。</div>
<div class="sbs-row sbs-del">    std::string alias;  // AS 指定的输出名称。省略时为空字符串。</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// SELECT 查询节点，供语义分析和查询计划器使用。</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -289,14 +289,15 @@</div>
<div class="sbs-row sbs-ctx">    Count,  // COUNT，统计行数或列值的个数。</div>
<div class="sbs-row sbs-ctx">    Min,  // MIN，取最小值。</div>
<div class="sbs-row sbs-ctx">    Max,  // MAX，取最大值。</div>
<div class="sbs-row sbs-add">    Sum, Avg  // SUM，对值求和。</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// SELECT 列表中的一个聚合表达式，如 COUNT(*) AS total。</div>
<div class="sbs-row sbs-ctx">struct AggregateExpr {</div>
<div class="sbs-row sbs-ctx">    AggregateKind kind;  // 要调用的聚合函数。</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Col&gt; column;  // 聚合的列引用。参数为 * 时为空指针，语义分析只允许 COUNT 使用它。</div>
<div class="sbs-row sbs-add">    std::string alias;</div>
<div class="sbs-row sbs-add">    bool distinct = false;  // AS 指定的输出名称。省略时为空字符串。</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// SELECT 查询节点，供语义分析和查询计划器使用。</div>
</div></div>
</div>
</div>

### `src/analyze/analyze.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/analyze/analyze.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -25,6 +25,7 @@</div>
<div class="sbs-row sbs-ctx">    ast::AggregateKind kind;</div>
<div class="sbs-row sbs-ctx">    std::optional&lt;TabCol&gt; column;</div>
<div class="sbs-row sbs-ctx">    std::string name;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">class Query{</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/analyze/analyze.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -25,6 +25,7 @@</div>
<div class="sbs-row sbs-ctx">    ast::AggregateKind kind;</div>
<div class="sbs-row sbs-ctx">    std::optional&lt;TabCol&gt; column;</div>
<div class="sbs-row sbs-ctx">    std::string name;</div>
<div class="sbs-row sbs-add">    bool distinct = false;</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">class Query{</div>
</div></div>
</div>
</div>

### `src/analyze/analyze.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/analyze/analyze.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -36,7 +36,7 @@</div>
<div class="sbs-row sbs-ctx">        get_all_cols(query-&gt;tables, all_cols);</div>
<div class="sbs-row sbs-ctx">        if (!x-&gt;aggregates.empty()) {</div>
<div class="sbs-row sbs-ctx">            for (const auto&amp; expr : x-&gt;aggregates) {</div>
<div class="sbs-row sbs-del">                AggregateSpec spec{expr.kind, std::nullopt, expr.alias};</div>
<div class="sbs-row sbs-ctx">                if (expr.column != nullptr) {</div>
<div class="sbs-row sbs-ctx">                    // 括号里是具体列,调用 check_column，检查这个列在不在 all_cols 里、有没有歧义，并把省略的表名补全</div>
<div class="sbs-row sbs-ctx">                    spec.column = check_column(all_cols, {expr.column-&gt;tab_name, expr.column-&gt;col_name});</div>
<div class="sbs-hunk">@@ -47,11 +47,11 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">                // 如果用户没写 AS 别名</div>
<div class="sbs-row sbs-ctx">                if (spec.name.empty()) {</div>
<div class="sbs-row sbs-del">                    const char* names[] = {"COUNT", "MIN", "MAX", "SUM"};</div>
<div class="sbs-row sbs-ctx">                    const std::string argument = expr.column == nullptr ? "*" :</div>
<div class="sbs-row sbs-ctx">                        (expr.column-&gt;tab_name.empty() ? expr.column-&gt;col_name :</div>
<div class="sbs-row sbs-ctx">                         expr.column-&gt;tab_name + "." + expr.column-&gt;col_name);</div>
<div class="sbs-row sbs-del">                    spec.name = std::string(names[static_cast&lt;int&gt;(expr.kind)]) + "(" + argument + ")";</div>
<div class="sbs-row sbs-ctx">                }</div>
<div class="sbs-row sbs-ctx">                query-&gt;aggregates.push_back(std::move(spec));</div>
<div class="sbs-row sbs-ctx">            }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/analyze/analyze.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -36,7 +36,7 @@</div>
<div class="sbs-row sbs-ctx">        get_all_cols(query-&gt;tables, all_cols);</div>
<div class="sbs-row sbs-ctx">        if (!x-&gt;aggregates.empty()) {</div>
<div class="sbs-row sbs-ctx">            for (const auto&amp; expr : x-&gt;aggregates) {</div>
<div class="sbs-row sbs-add">                AggregateSpec spec{expr.kind, std::nullopt, expr.alias, expr.distinct};</div>
<div class="sbs-row sbs-ctx">                if (expr.column != nullptr) {</div>
<div class="sbs-row sbs-ctx">                    // 括号里是具体列,调用 check_column，检查这个列在不在 all_cols 里、有没有歧义，并把省略的表名补全</div>
<div class="sbs-row sbs-ctx">                    spec.column = check_column(all_cols, {expr.column-&gt;tab_name, expr.column-&gt;col_name});</div>
<div class="sbs-hunk">@@ -47,11 +47,11 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">                // 如果用户没写 AS 别名</div>
<div class="sbs-row sbs-ctx">                if (spec.name.empty()) {</div>
<div class="sbs-row sbs-add">                    const char* names[] = {"COUNT", "MIN", "MAX", "SUM", "AVG"};</div>
<div class="sbs-row sbs-ctx">                    const std::string argument = expr.column == nullptr ? "*" :</div>
<div class="sbs-row sbs-ctx">                        (expr.column-&gt;tab_name.empty() ? expr.column-&gt;col_name :</div>
<div class="sbs-row sbs-ctx">                         expr.column-&gt;tab_name + "." + expr.column-&gt;col_name);</div>
<div class="sbs-row sbs-add">                    spec.name = std::string(names[static_cast&lt;int&gt;(expr.kind)]) + (expr.distinct ? "(DISTINCT " : "(") + argument + ")";</div>
<div class="sbs-row sbs-ctx">                }</div>
<div class="sbs-row sbs-ctx">                query-&gt;aggregates.push_back(std::move(spec));</div>
<div class="sbs-row sbs-ctx">            }</div>
</div></div>
</div>
</div>

### `src/execution/executor_aggregate.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/executor_aggregate.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -11,6 +11,7 @@</div>
<div class="sbs-row sbs-ctx">#pragma once</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">#include &lt;limits&gt;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">#include "analyze/analyze.h"</div>
<div class="sbs-row sbs-ctx">#include "executor_abstract.h"</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -18,7 +19,9 @@</div>
<div class="sbs-row sbs-ctx">    struct State {</div>
<div class="sbs-row sbs-ctx">        std::int64_t integer = 0;</div>
<div class="sbs-row sbs-ctx">        double real = 0;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        bool seen = false;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    };</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::unique_ptr&lt;AbstractExecutor&gt; child_;</div>
<div class="sbs-hunk">@@ -29,6 +32,11 @@</div>
<div class="sbs-row sbs-ctx">    size_t length_ = 0;</div>
<div class="sbs-row sbs-ctx">    std::unique_ptr&lt;RmRecord&gt; result_;</div>
<div class="sbs-row sbs-ctx">    bool done_ = true;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">public:</div>
<div class="sbs-row sbs-ctx">    // 聚合算子构造函数：</div>
<div class="sbs-hunk">@@ -61,9 +69,14 @@</div>
<div class="sbs-row sbs-ctx">                const auto&amp; input = inputs_.back().value();</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">                // 3a. 类型合法性校验：SUM 只能作用于 INT 或 FLOAT，遇到字符串等类型直接报错</div>
<div class="sbs-row sbs-del">                if (spec.kind == AggregateKind::Sum &amp;&amp; input.type != TYPE_INT &amp;&amp; input.type != TYPE_FLOAT) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">                    throw IncompatibleTypeError("SUM", coltype2str(input.type));</div>
<div class="sbs-row sbs-del">                }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">                // 3b. 确定最终输出类型和字节宽度：</div>
<div class="sbs-row sbs-ctx">                //     - 如果是 MIN / MAX（即 != Sum）：输出类型和宽度与输入列完全一致</div>
<div class="sbs-hunk">@@ -108,6 +121,15 @@</div>
<div class="sbs-row sbs-ctx">                auto&amp; state = states[i];</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">                // 2a. COUNT：只管行数加 1，不需要读具体列的数据，直接处理下一个聚合项</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">                if (kind == AggregateKind::Count) {</div>
<div class="sbs-row sbs-ctx">                    ++state.integer;</div>
<div class="sbs-row sbs-ctx">                    continue;</div>
<div class="sbs-hunk">@@ -118,7 +140,10 @@</div>
<div class="sbs-row sbs-ctx">                const char* data = row-&gt;data + input.offset;</div>
<div class="sbs-row sbs-ctx">                char* dest = result_-&gt;data + outputs_[i].offset;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-del">                if (kind == AggregateKind::Sum &amp;&amp; input.type == TYPE_INT) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">                    // 2b. SUM(INT)：从原始字节安全拷贝出 4 字节 int，累加到 64 位整数 state.integer 中</div>
<div class="sbs-row sbs-ctx">                    int value;</div>
<div class="sbs-row sbs-ctx">                    std::memcpy(&amp;value, data, sizeof(value));</div>
<div class="sbs-hunk">@@ -165,6 +190,10 @@</div>
<div class="sbs-row sbs-ctx">                const float value = static_cast&lt;float&gt;(state.real);</div>
<div class="sbs-row sbs-ctx">                std::memcpy(dest, &amp;value, sizeof(value));</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            // （注：MIN / MAX 在阶段 2 已经直接原地更新到 dest 里了，这里不需要再拷贝）</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">            // 3c. 空表 NULL 判定：除了 COUNT（空表结果是 0）以外，只要一行都没扫到（!state.seen），结果就标为 NULL</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/executor_aggregate.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -11,6 +11,7 @@</div>
<div class="sbs-row sbs-ctx">#pragma once</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">#include &lt;limits&gt;</div>
<div class="sbs-row sbs-add">#include &lt;unordered_set&gt;</div>
<div class="sbs-row sbs-ctx">#include "analyze/analyze.h"</div>
<div class="sbs-row sbs-ctx">#include "executor_abstract.h"</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -18,7 +19,9 @@</div>
<div class="sbs-row sbs-ctx">    struct State {</div>
<div class="sbs-row sbs-ctx">        std::int64_t integer = 0;</div>
<div class="sbs-row sbs-ctx">        double real = 0;</div>
<div class="sbs-row sbs-add">        long double avg_sum = 0;</div>
<div class="sbs-row sbs-ctx">        bool seen = false;</div>
<div class="sbs-row sbs-add">        std::unordered_set&lt;std::string&gt; distinct;</div>
<div class="sbs-row sbs-ctx">    };</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::unique_ptr&lt;AbstractExecutor&gt; child_;</div>
<div class="sbs-hunk">@@ -29,6 +32,11 @@</div>
<div class="sbs-row sbs-ctx">    size_t length_ = 0;</div>
<div class="sbs-row sbs-ctx">    std::unique_ptr&lt;RmRecord&gt; result_;</div>
<div class="sbs-row sbs-ctx">    bool done_ = true;</div>
<div class="sbs-row sbs-add">    static long double numeric_value(const char* data, ColType type) {</div>
<div class="sbs-row sbs-add">        if (type == TYPE_INT) { int v; std::memcpy(&amp;v, data, sizeof(v)); return v; }</div>
<div class="sbs-row sbs-add">        if (type == TYPE_BIGINT) { std::int64_t v; std::memcpy(&amp;v, data, sizeof(v)); return v; }</div>
<div class="sbs-row sbs-add">        float v; std::memcpy(&amp;v, data, sizeof(v)); return v;</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">public:</div>
<div class="sbs-row sbs-ctx">    // 聚合算子构造函数：</div>
<div class="sbs-hunk">@@ -61,9 +69,14 @@</div>
<div class="sbs-row sbs-ctx">                const auto&amp; input = inputs_.back().value();</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">                // 3a. 类型合法性校验：SUM 只能作用于 INT 或 FLOAT，遇到字符串等类型直接报错</div>
<div class="sbs-row sbs-add">                if (spec.kind == AggregateKind::Avg) {</div>
<div class="sbs-row sbs-add">                    if (!is_integer_type(input.type) &amp;&amp; input.type != TYPE_FLOAT)</div>
<div class="sbs-row sbs-add">                        throw IncompatibleTypeError("AVG", coltype2str(input.type));</div>
<div class="sbs-row sbs-add">                    type = TYPE_FLOAT;</div>
<div class="sbs-row sbs-add">                    width = sizeof(float);</div>
<div class="sbs-row sbs-add">                } else if (spec.kind == AggregateKind::Sum &amp;&amp; input.type != TYPE_INT &amp;&amp; input.type != TYPE_FLOAT) {</div>
<div class="sbs-row sbs-ctx">                    throw IncompatibleTypeError("SUM", coltype2str(input.type));</div>
<div class="sbs-row sbs-add">                } else </div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">                // 3b. 确定最终输出类型和字节宽度：</div>
<div class="sbs-row sbs-ctx">                //     - 如果是 MIN / MAX（即 != Sum）：输出类型和宽度与输入列完全一致</div>
<div class="sbs-hunk">@@ -108,6 +121,15 @@</div>
<div class="sbs-row sbs-ctx">                auto&amp; state = states[i];</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">                // 2a. COUNT：只管行数加 1，不需要读具体列的数据，直接处理下一个聚合项</div>
<div class="sbs-row sbs-add">                if (specs_[i].distinct) {</div>
<div class="sbs-row sbs-add">                    const auto&amp; input = inputs_[i].value();</div>
<div class="sbs-row sbs-add">                    const char* data = row-&gt;data + input.offset;</div>
<div class="sbs-row sbs-add">                    std::string key(data, input.len);</div>
<div class="sbs-row sbs-add">                    if (input.type == TYPE_FLOAT &amp;&amp; numeric_value(data, TYPE_FLOAT) == 0) {</div>
<div class="sbs-row sbs-add">                        float z = 0.f; std::memcpy(key.data(), &amp;z, sizeof(z));</div>
<div class="sbs-row sbs-add">                    }</div>
<div class="sbs-row sbs-add">                    if (!state.distinct.insert(std::move(key)).second) continue;</div>
<div class="sbs-row sbs-add">                }</div>
<div class="sbs-row sbs-ctx">                if (kind == AggregateKind::Count) {</div>
<div class="sbs-row sbs-ctx">                    ++state.integer;</div>
<div class="sbs-row sbs-ctx">                    continue;</div>
<div class="sbs-hunk">@@ -118,7 +140,10 @@</div>
<div class="sbs-row sbs-ctx">                const char* data = row-&gt;data + input.offset;</div>
<div class="sbs-row sbs-ctx">                char* dest = result_-&gt;data + outputs_[i].offset;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">                if (kind == AggregateKind::Avg) {</div>
<div class="sbs-row sbs-add">                    state.avg_sum += numeric_value(data, input.type);</div>
<div class="sbs-row sbs-add">                    ++state.integer;</div>
<div class="sbs-row sbs-add">                } else                 if (kind == AggregateKind::Sum &amp;&amp; input.type == TYPE_INT) {</div>
<div class="sbs-row sbs-ctx">                    // 2b. SUM(INT)：从原始字节安全拷贝出 4 字节 int，累加到 64 位整数 state.integer 中</div>
<div class="sbs-row sbs-ctx">                    int value;</div>
<div class="sbs-row sbs-ctx">                    std::memcpy(&amp;value, data, sizeof(value));</div>
<div class="sbs-hunk">@@ -165,6 +190,10 @@</div>
<div class="sbs-row sbs-ctx">                const float value = static_cast&lt;float&gt;(state.real);</div>
<div class="sbs-row sbs-ctx">                std::memcpy(dest, &amp;value, sizeof(value));</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-add">            if (kind == AggregateKind::Avg &amp;&amp; state.seen) {</div>
<div class="sbs-row sbs-add">                const float value = static_cast&lt;float&gt;(state.avg_sum / state.integer);</div>
<div class="sbs-row sbs-add">                std::memcpy(dest, &amp;value, sizeof(value));</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-ctx">            // （注：MIN / MAX 在阶段 2 已经直接原地更新到 dest 里了，这里不需要再拷贝）</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">            // 3c. 空表 NULL 判定：除了 COUNT（空表结果是 0）以外，只要一行都没扫到（!state.seen），结果就标为 NULL</div>
</div></div>
</div>
</div>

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
