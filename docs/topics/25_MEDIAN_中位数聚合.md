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

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -99,6 +99,7 @@</div>
<div class="sbs-row sbs-ctx">"MIN" { return MIN; /* 最小值聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"MAX" { return MAX; /* 最大值聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"SUM" { return SUM; /* 求和聚合函数。 */ }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">"AS" { return AS; /* 引出聚合结果的别名。 */ }</div>
<div class="sbs-row sbs-ctx">"LIMIT" { return LIMIT; /* 引出查询返回行数的上限。 */ }</div>
<div class="sbs-row sbs-ctx">"INT" { return INT; /* 整数列类型。 */ }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -99,6 +99,7 @@</div>
<div class="sbs-row sbs-ctx">"MIN" { return MIN; /* 最小值聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"MAX" { return MAX; /* 最大值聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"SUM" { return SUM; /* 求和聚合函数。 */ }</div>
<div class="sbs-row sbs-add">"MEDIAN" { yylval-&gt;sv_str = yytext; return MEDIAN; }</div>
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
<div class="sbs-hunk">@@ -36,7 +36,7 @@</div>
<div class="sbs-row sbs-ctx">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。</div>
<div class="sbs-row sbs-del">%token &lt;sv_str&gt; IDENTIFIER VALUE_STRING</div>
<div class="sbs-row sbs-ctx">%token &lt;sv_int&gt; VALUE_INT</div>
<div class="sbs-row sbs-ctx">%token &lt;sv_bigint&gt; VALUE_BIGINT</div>
<div class="sbs-row sbs-ctx">%token &lt;sv_float&gt; VALUE_FLOAT</div>
<div class="sbs-hunk">@@ -50,7 +50,7 @@</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_expr&gt; expr</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_val&gt; value</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_vals&gt; valueList</div>
<div class="sbs-row sbs-del">%type &lt;sv_str&gt; tbName colName</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_strs&gt; tableList colNameList</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_col&gt; col</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_cols&gt; colList selector</div>
<div class="sbs-hunk">@@ -220,6 +220,7 @@</div>
<div class="sbs-row sbs-ctx">    |   MIN { $$ = AggregateKind::Min; }</div>
<div class="sbs-row sbs-ctx">    |   MAX { $$ = AggregateKind::Max; }</div>
<div class="sbs-row sbs-ctx">    |   SUM { $$ = AggregateKind::Sum; }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 聚合参数可以是列引用或星号。后续语义分析只允许 COUNT 使用星号。 */</div>
<div class="sbs-hunk">@@ -231,7 +232,7 @@</div>
<div class="sbs-row sbs-ctx">/* 识别 AS 后指定的输出列名，省略 AS 时返回空字符串。 */</div>
<div class="sbs-row sbs-ctx">optAlias:</div>
<div class="sbs-row sbs-ctx">        %empty { $$ = {}; }</div>
<div class="sbs-row sbs-del">    |   AS IDENTIFIER { $$ = $2; }</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 按声明顺序收集 CREATE TABLE 的字段定义。 */</div>
<div class="sbs-hunk">@@ -509,8 +510,10 @@</div>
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
<div class="sbs-hunk">@@ -36,7 +36,7 @@</div>
<div class="sbs-row sbs-ctx">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。</div>
<div class="sbs-row sbs-add">%token &lt;sv_str&gt; IDENTIFIER VALUE_STRING MEDIAN</div>
<div class="sbs-row sbs-ctx">%token &lt;sv_int&gt; VALUE_INT</div>
<div class="sbs-row sbs-ctx">%token &lt;sv_bigint&gt; VALUE_BIGINT</div>
<div class="sbs-row sbs-ctx">%token &lt;sv_float&gt; VALUE_FLOAT</div>
<div class="sbs-hunk">@@ -50,7 +50,7 @@</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_expr&gt; expr</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_val&gt; value</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_vals&gt; valueList</div>
<div class="sbs-row sbs-add">%type &lt;sv_str&gt; tbName colName identifier</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_strs&gt; tableList colNameList</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_col&gt; col</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_cols&gt; colList selector</div>
<div class="sbs-hunk">@@ -220,6 +220,7 @@</div>
<div class="sbs-row sbs-ctx">    |   MIN { $$ = AggregateKind::Min; }</div>
<div class="sbs-row sbs-ctx">    |   MAX { $$ = AggregateKind::Max; }</div>
<div class="sbs-row sbs-ctx">    |   SUM { $$ = AggregateKind::Sum; }</div>
<div class="sbs-row sbs-add">    |   MEDIAN { $$ = AggregateKind::Median; }</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 聚合参数可以是列引用或星号。后续语义分析只允许 COUNT 使用星号。 */</div>
<div class="sbs-hunk">@@ -231,7 +232,7 @@</div>
<div class="sbs-row sbs-ctx">/* 识别 AS 后指定的输出列名，省略 AS 时返回空字符串。 */</div>
<div class="sbs-row sbs-ctx">optAlias:</div>
<div class="sbs-row sbs-ctx">        %empty { $$ = {}; }</div>
<div class="sbs-row sbs-add">    |   AS identifier { $$ = $2; }</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 按声明顺序收集 CREATE TABLE 的字段定义。 */</div>
<div class="sbs-hunk">@@ -509,8 +510,10 @@</div>
<div class="sbs-row sbs-ctx">    ;    </div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 把标识符的原始文本用作表名。 */</div>
<div class="sbs-row sbs-add">tbName: identifier;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 把标识符的原始文本用作列名。 */</div>
<div class="sbs-row sbs-add">colName: identifier;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">identifier: IDENTIFIER | MEDIAN;</div>
<div class="sbs-row sbs-ctx">%%</div>
</div></div>
</div>
</div>

### `src/parser/ast.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -289,7 +289,7 @@</div>
<div class="sbs-row sbs-ctx">    Count,  // COUNT，统计行数或列值的个数。</div>
<div class="sbs-row sbs-ctx">    Min,  // MIN，取最小值。</div>
<div class="sbs-row sbs-ctx">    Max,  // MAX，取最大值。</div>
<div class="sbs-row sbs-del">    Sum  // SUM，对值求和。</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// SELECT 列表中的一个聚合表达式，如 COUNT(*) AS total。</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -289,7 +289,7 @@</div>
<div class="sbs-row sbs-ctx">    Count,  // COUNT，统计行数或列值的个数。</div>
<div class="sbs-row sbs-ctx">    Min,  // MIN，取最小值。</div>
<div class="sbs-row sbs-ctx">    Max,  // MAX，取最大值。</div>
<div class="sbs-row sbs-add">    Sum, Median  // SUM，对值求和。</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// SELECT 列表中的一个聚合表达式，如 COUNT(*) AS total。</div>
</div></div>
</div>
</div>

### `src/analyze/analyze.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/analyze/analyze.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -47,7 +47,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">                // 如果用户没写 AS 别名</div>
<div class="sbs-row sbs-ctx">                if (spec.name.empty()) {</div>
<div class="sbs-row sbs-del">                    const char* names[] = {"COUNT", "MIN", "MAX", "SUM"};</div>
<div class="sbs-row sbs-ctx">                    const std::string argument = expr.column == nullptr ? "*" :</div>
<div class="sbs-row sbs-ctx">                        (expr.column-&gt;tab_name.empty() ? expr.column-&gt;col_name :</div>
<div class="sbs-row sbs-ctx">                         expr.column-&gt;tab_name + "." + expr.column-&gt;col_name);</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/analyze/analyze.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -47,7 +47,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">                // 如果用户没写 AS 别名</div>
<div class="sbs-row sbs-ctx">                if (spec.name.empty()) {</div>
<div class="sbs-row sbs-add">                    const char* names[] = {"COUNT", "MIN", "MAX", "SUM", "MEDIAN"};</div>
<div class="sbs-row sbs-ctx">                    const std::string argument = expr.column == nullptr ? "*" :</div>
<div class="sbs-row sbs-ctx">                        (expr.column-&gt;tab_name.empty() ? expr.column-&gt;col_name :</div>
<div class="sbs-row sbs-ctx">                         expr.column-&gt;tab_name + "." + expr.column-&gt;col_name);</div>
</div></div>
</div>
</div>

### `src/execution/executor_aggregate.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/executor_aggregate.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -11,6 +11,8 @@</div>
<div class="sbs-row sbs-ctx">#pragma once</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">#include &lt;limits&gt;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">#include "analyze/analyze.h"</div>
<div class="sbs-row sbs-ctx">#include "executor_abstract.h"</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -18,6 +20,9 @@</div>
<div class="sbs-row sbs-ctx">    struct State {</div>
<div class="sbs-row sbs-ctx">        std::int64_t integer = 0;</div>
<div class="sbs-row sbs-ctx">        double real = 0;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        bool seen = false;</div>
<div class="sbs-row sbs-ctx">    };</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -29,6 +34,12 @@</div>
<div class="sbs-row sbs-ctx">    size_t length_ = 0;</div>
<div class="sbs-row sbs-ctx">    std::unique_ptr&lt;RmRecord&gt; result_;</div>
<div class="sbs-row sbs-ctx">    bool done_ = true;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">public:</div>
<div class="sbs-row sbs-ctx">    // 聚合算子构造函数：</div>
<div class="sbs-hunk">@@ -61,9 +72,14 @@</div>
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
<div class="sbs-hunk">@@ -118,7 +134,9 @@</div>
<div class="sbs-row sbs-ctx">                const char* data = row-&gt;data + input.offset;</div>
<div class="sbs-row sbs-ctx">                char* dest = result_-&gt;data + outputs_[i].offset;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-del">                if (kind == AggregateKind::Sum &amp;&amp; input.type == TYPE_INT) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">                    // 2b. SUM(INT)：从原始字节安全拷贝出 4 字节 int，累加到 64 位整数 state.integer 中</div>
<div class="sbs-row sbs-ctx">                    int value;</div>
<div class="sbs-row sbs-ctx">                    std::memcpy(&amp;value, data, sizeof(value));</div>
<div class="sbs-hunk">@@ -165,6 +183,15 @@</div>
<div class="sbs-row sbs-ctx">                const float value = static_cast&lt;float&gt;(state.real);</div>
<div class="sbs-row sbs-ctx">                std::memcpy(dest, &amp;value, sizeof(value));</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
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
<div class="sbs-hunk">@@ -11,6 +11,8 @@</div>
<div class="sbs-row sbs-ctx">#pragma once</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">#include &lt;limits&gt;</div>
<div class="sbs-row sbs-add">#include &lt;algorithm&gt;</div>
<div class="sbs-row sbs-add">#include &lt;cmath&gt;</div>
<div class="sbs-row sbs-ctx">#include "analyze/analyze.h"</div>
<div class="sbs-row sbs-ctx">#include "executor_abstract.h"</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -18,6 +20,9 @@</div>
<div class="sbs-row sbs-ctx">    struct State {</div>
<div class="sbs-row sbs-ctx">        std::int64_t integer = 0;</div>
<div class="sbs-row sbs-ctx">        double real = 0;</div>
<div class="sbs-row sbs-add">        long double mean = 0, m2 = 0;</div>
<div class="sbs-row sbs-add">        std::vector&lt;long double&gt; values;</div>
<div class="sbs-row sbs-add">        std::string concat;</div>
<div class="sbs-row sbs-ctx">        bool seen = false;</div>
<div class="sbs-row sbs-ctx">    };</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -29,6 +34,12 @@</div>
<div class="sbs-row sbs-ctx">    size_t length_ = 0;</div>
<div class="sbs-row sbs-ctx">    std::unique_ptr&lt;RmRecord&gt; result_;</div>
<div class="sbs-row sbs-ctx">    bool done_ = true;</div>
<div class="sbs-row sbs-add">    static constexpr size_t group_concat_limit = 1024;</div>
<div class="sbs-row sbs-add">    static long double numeric_value(const char* data, ColType type) {</div>
<div class="sbs-row sbs-add">        if (type == TYPE_INT) { int v; std::memcpy(&amp;v, data, sizeof(v)); return v; }</div>
<div class="sbs-row sbs-add">        if (type == TYPE_BIGINT) { std::int64_t v; std::memcpy(&amp;v, data, sizeof(v)); return v; }</div>
<div class="sbs-row sbs-add">        float v; std::memcpy(&amp;v, data, sizeof(v)); return v;</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">public:</div>
<div class="sbs-row sbs-ctx">    // 聚合算子构造函数：</div>
<div class="sbs-hunk">@@ -61,9 +72,14 @@</div>
<div class="sbs-row sbs-ctx">                const auto&amp; input = inputs_.back().value();</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">                // 3a. 类型合法性校验：SUM 只能作用于 INT 或 FLOAT，遇到字符串等类型直接报错</div>
<div class="sbs-row sbs-add">                if (spec.kind == AggregateKind::Median) {</div>
<div class="sbs-row sbs-add">                    if (!is_integer_type(input.type) &amp;&amp; input.type != TYPE_FLOAT)</div>
<div class="sbs-row sbs-add">                        throw IncompatibleTypeError("MEDIAN", coltype2str(input.type));</div>
<div class="sbs-row sbs-add">                    type = TYPE_FLOAT;</div>
<div class="sbs-row sbs-add">                    width = sizeof(float);</div>
<div class="sbs-row sbs-add">                } else if (spec.kind == AggregateKind::Sum &amp;&amp; input.type != TYPE_INT &amp;&amp; input.type != TYPE_FLOAT) {</div>
<div class="sbs-row sbs-ctx">                    throw IncompatibleTypeError("SUM", coltype2str(input.type));</div>
<div class="sbs-row sbs-add">                } else </div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">                // 3b. 确定最终输出类型和字节宽度：</div>
<div class="sbs-row sbs-ctx">                //     - 如果是 MIN / MAX（即 != Sum）：输出类型和宽度与输入列完全一致</div>
<div class="sbs-hunk">@@ -118,7 +134,9 @@</div>
<div class="sbs-row sbs-ctx">                const char* data = row-&gt;data + input.offset;</div>
<div class="sbs-row sbs-ctx">                char* dest = result_-&gt;data + outputs_[i].offset;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">                if (kind == AggregateKind::Median) {</div>
<div class="sbs-row sbs-add">                    state.values.push_back(numeric_value(data, input.type));</div>
<div class="sbs-row sbs-add">                } else                 if (kind == AggregateKind::Sum &amp;&amp; input.type == TYPE_INT) {</div>
<div class="sbs-row sbs-ctx">                    // 2b. SUM(INT)：从原始字节安全拷贝出 4 字节 int，累加到 64 位整数 state.integer 中</div>
<div class="sbs-row sbs-ctx">                    int value;</div>
<div class="sbs-row sbs-ctx">                    std::memcpy(&amp;value, data, sizeof(value));</div>
<div class="sbs-hunk">@@ -165,6 +183,15 @@</div>
<div class="sbs-row sbs-ctx">                const float value = static_cast&lt;float&gt;(state.real);</div>
<div class="sbs-row sbs-ctx">                std::memcpy(dest, &amp;value, sizeof(value));</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-add">            if (kind == AggregateKind::Median &amp;&amp; state.seen) {</div>
<div class="sbs-row sbs-add">                auto&amp; vals = const_cast&lt;std::vector&lt;long double&gt;&amp;&gt;(state.values);</div>
<div class="sbs-row sbs-add">                auto mid = vals.begin() + vals.size() / 2;</div>
<div class="sbs-row sbs-add">                std::nth_element(vals.begin(), mid, vals.end());</div>
<div class="sbs-row sbs-add">                long double res = *mid;</div>
<div class="sbs-row sbs-add">                if (vals.size() % 2 == 0) res = (res + *std::max_element(vals.begin(), mid)) / 2;</div>
<div class="sbs-row sbs-add">                const float f = static_cast&lt;float&gt;(res);</div>
<div class="sbs-row sbs-add">                std::memcpy(dest, &amp;f, sizeof(f));</div>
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
