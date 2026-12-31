# 18 LIMIT OFFSET 与 LIMIT 逗号写法

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：17 ORDER BY 引用输出列序号](./17_ORDER_BY_引用输出列序号.md) | [下一篇：19 SELECT DISTINCT 去重 →](./19_SELECT_DISTINCT_去重.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 2 章 · 聚合、排序和去重 |
| 补丁编号与难度 | `10.patch` （高频 · 中） |
| SQL 写法 | `LIMIT n OFFSET m/LIMIT m, n` |
| 验收记录 | 8 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：跳过的行属于排序及投影后的结果。
- **代码变更**：把分页放到投影之后，用相同的流式跳过逻辑支持两种语法。

## 代码文件修改顺序

1. `src/parser/lex.l`。识别 `OFFSET`，供 LIMIT 的带偏移量形式使用。
2. `src/parser/yacc.y`。解析关键字和逗号两种分页写法，将它们统一为行数与偏移量。
3. `src/parser/ast.h`。扩展 SELECT 节点与语义值，使语法阶段同时保留 LIMIT 和 OFFSET。
4. `src/optimizer/plan.h`。在排序计划中保存偏移量，供其分页用法传给执行器。
5. `src/optimizer/planner.cpp`。分开布置排序与分页，在投影或聚合输出后再应用 LIMIT 和 OFFSET。
6. `src/portal.h`。将排序计划中的偏移量传入排序算子，使它能够执行分页。
7. `src/execution/execution_sort.h`。从子算子跳过前面的记录，再应用返回行数限制，支持流式分页。

## 完整代码 Diff

### `src/parser/lex.l`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -101,6 +101,7 @@</div>
<div class="sbs-row sbs-ctx">"SUM" { return SUM; /* 求和聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"AS" { return AS; /* 引出聚合结果的别名。 */ }</div>
<div class="sbs-row sbs-ctx">"LIMIT" { return LIMIT; /* 引出查询返回行数的上限。 */ }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">"INT" { return INT; /* 整数列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"BIGINT" { return BIGINT; /* 64 位整数列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"DATETIME" { return DATETIME; /* 日期时间列类型。 */ }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -101,6 +101,7 @@</div>
<div class="sbs-row sbs-ctx">"SUM" { return SUM; /* 求和聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"AS" { return AS; /* 引出聚合结果的别名。 */ }</div>
<div class="sbs-row sbs-ctx">"LIMIT" { return LIMIT; /* 引出查询返回行数的上限。 */ }</div>
<div class="sbs-row sbs-add">"OFFSET" { return OFFSET; }</div>
<div class="sbs-row sbs-ctx">"INT" { return INT; /* 整数列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"BIGINT" { return BIGINT; /* 64 位整数列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"DATETIME" { return DATETIME; /* 日期时间列类型。 */ }</div>
</div></div>
</div>
</div>

### `src/parser/yacc.y`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -32,6 +32,7 @@</div>
<div class="sbs-row sbs-ctx">// 声明关键字记号。Flex 的规则返回这里定义的编号。</div>
<div class="sbs-row sbs-ctx">%token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY</div>
<div class="sbs-row sbs-ctx">WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-ctx">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -61,6 +62,7 @@</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_orderby&gt; order_clause</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_orderby_list&gt; order_list opt_order_clause</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_limit&gt; opt_limit</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_orderby_dir&gt; opt_asc_desc</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_aggregate_kind&gt; aggregateFunction</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_aggregate&gt; aggregateExpr</div>
<div class="sbs-hunk">@@ -192,12 +194,15 @@</div>
<div class="sbs-row sbs-ctx">    |   SELECT selector FROM tableList optWhereClause opt_order_clause opt_limit</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 普通 SELECT 保存输出列、来源表、过滤、排序和行数上限。</div>
<div class="sbs-row sbs-del">        $$ = std::make_shared&lt;SelectStmt&gt;($2, $4, $5, $6, $7);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    |   SELECT aggregates FROM tableList optWhereClause opt_order_clause opt_limit</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 聚合 SELECT 将结果项存入 aggregates，普通输出列列表留空。</div>
<div class="sbs-row sbs-del">        auto stmt = std::make_shared&lt;SelectStmt&gt;(std::vector&lt;std::shared_ptr&lt;Col&gt;&gt;{}, $4, $5, $6, $7);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        stmt-&gt;aggregates = $2;</div>
<div class="sbs-row sbs-ctx">        $$ = std::move(stmt);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-hunk">@@ -478,18 +483,23 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 解析可选的行数上限，接受能表示为 INT 或 BIGINT 的非负整数。 */</div>
<div class="sbs-row sbs-ctx">opt_limit:</div>
<div class="sbs-row sbs-del">        %empty { $$ = std::nullopt; /* 无值表示未指定上限。 */ }</div>
<div class="sbs-row sbs-del">    |   LIMIT VALUE_INT</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        {</div>
<div class="sbs-row sbs-ctx">            // 负数走语法错误路径，避免把它转换成无符号行数。</div>
<div class="sbs-row sbs-del">            if ($2 &lt; 0) { YYERROR; }</div>
<div class="sbs-row sbs-del">            $$ = static_cast&lt;size_t&gt;($2);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-del">    |   LIMIT VALUE_BIGINT</div>
<div class="sbs-row sbs-ctx">        {</div>
<div class="sbs-row sbs-ctx">            // 拒绝越界的 BIGINT 或负值，然后再读取并转换行数。</div>
<div class="sbs-row sbs-del">            if (!$2 || *$2 &lt; 0) { YYERROR; }</div>
<div class="sbs-row sbs-del">            $$ = static_cast&lt;size_t&gt;(*$2);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -32,6 +32,7 @@</div>
<div class="sbs-row sbs-ctx">// 声明关键字记号。Flex 的规则返回这里定义的编号。</div>
<div class="sbs-row sbs-ctx">%token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY</div>
<div class="sbs-row sbs-ctx">WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY</div>
<div class="sbs-row sbs-add">%token OFFSET</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-ctx">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -61,6 +62,7 @@</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_orderby&gt; order_clause</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_orderby_list&gt; order_list opt_order_clause</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_limit&gt; opt_limit</div>
<div class="sbs-row sbs-add">%type &lt;sv_bigint&gt; non_negative</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_orderby_dir&gt; opt_asc_desc</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_aggregate_kind&gt; aggregateFunction</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_aggregate&gt; aggregateExpr</div>
<div class="sbs-hunk">@@ -192,12 +194,15 @@</div>
<div class="sbs-row sbs-ctx">    |   SELECT selector FROM tableList optWhereClause opt_order_clause opt_limit</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 普通 SELECT 保存输出列、来源表、过滤、排序和行数上限。</div>
<div class="sbs-row sbs-add">        auto stmt = std::make_shared&lt;SelectStmt&gt;($2, $4, $5, $6, $7.first);</div>
<div class="sbs-row sbs-add">        stmt-&gt;offset = $7.second;</div>
<div class="sbs-row sbs-add">        $$ = std::move(stmt);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    |   SELECT aggregates FROM tableList optWhereClause opt_order_clause opt_limit</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 聚合 SELECT 将结果项存入 aggregates，普通输出列列表留空。</div>
<div class="sbs-row sbs-add">        auto stmt = std::make_shared&lt;SelectStmt&gt;(std::vector&lt;std::shared_ptr&lt;Col&gt;&gt;{}, $4, $5, $6, $7.first);</div>
<div class="sbs-row sbs-add">        stmt-&gt;offset = $7.second;</div>
<div class="sbs-row sbs-ctx">        stmt-&gt;aggregates = $2;</div>
<div class="sbs-row sbs-ctx">        $$ = std::move(stmt);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-hunk">@@ -478,18 +483,23 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 解析可选的行数上限，接受能表示为 INT 或 BIGINT 的非负整数。 */</div>
<div class="sbs-row sbs-ctx">opt_limit:</div>
<div class="sbs-row sbs-add">        %empty { $$ = { std::nullopt, 0}; /* 无值表示未指定上限。 */ }</div>
<div class="sbs-row sbs-add">    |   LIMIT non_negative { $$ = {static_cast&lt;size_t&gt;(*$2), 0}; }</div>
<div class="sbs-row sbs-add">    |   LIMIT non_negative OFFSET non_negative { $$ = {static_cast&lt;size_t&gt;(*$2), static_cast&lt;size_t&gt;(*$4)}; }</div>
<div class="sbs-row sbs-add">    |   LIMIT non_negative ',' non_negative { $$ = {static_cast&lt;size_t&gt;(*$4), static_cast&lt;size_t&gt;(*$2)}; }</div>
<div class="sbs-row sbs-add">    ;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">non_negative: VALUE_INT</div>
<div class="sbs-row sbs-ctx">        {</div>
<div class="sbs-row sbs-ctx">            // 负数走语法错误路径，避免把它转换成无符号行数。</div>
<div class="sbs-row sbs-add">            if ($1 &lt; 0) { YYERROR; }</div>
<div class="sbs-row sbs-add">            $$ = $1;</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-add">    |    VALUE_BIGINT</div>
<div class="sbs-row sbs-ctx">        {</div>
<div class="sbs-row sbs-ctx">            // 拒绝越界的 BIGINT 或负值，然后再读取并转换行数。</div>
<div class="sbs-row sbs-add">            if (!$1 || *$1 &lt; 0) { YYERROR; }</div>
<div class="sbs-row sbs-add">            $$ = $1;</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
</div></div>
</div>
</div>

### `src/parser/ast.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -310,6 +310,7 @@</div>
<div class="sbs-row sbs-ctx">    </div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;OrderBy&gt;&gt; order;  // 按优先级排列的排序键，无 ORDER BY 时为空。</div>
<div class="sbs-row sbs-ctx">    std::optional&lt;size_t&gt; limit;  // 最多返回的行数。无值表示省略 LIMIT，0 表示最多返回零行。</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 初始化输出列、来源表、筛选条件、排序和行数上限。聚合项由对应语法规则填入。</div>
<div class="sbs-hunk">@@ -355,7 +356,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;OrderBy&gt; sv_orderby;  // 单个 ORDER BY 排序键。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;OrderBy&gt;&gt; sv_orderby_list;  // ORDER BY 的排序键列表。</div>
<div class="sbs-row sbs-del">    std::optional&lt;size_t&gt; sv_limit;  // LIMIT 的行数上限，无值表示省略。</div>
<div class="sbs-row sbs-ctx">    AggregateKind sv_aggregate_kind;  // 聚合函数种类。</div>
<div class="sbs-row sbs-ctx">    AggregateExpr sv_aggregate;  // 一个完整的聚合表达式，包含函数、参数和别名。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;AggregateExpr&gt; sv_aggregates;  // SELECT 的聚合表达式列表。</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -310,6 +310,7 @@</div>
<div class="sbs-row sbs-ctx">    </div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;OrderBy&gt;&gt; order;  // 按优先级排列的排序键，无 ORDER BY 时为空。</div>
<div class="sbs-row sbs-ctx">    std::optional&lt;size_t&gt; limit;  // 最多返回的行数。无值表示省略 LIMIT，0 表示最多返回零行。</div>
<div class="sbs-row sbs-add">    size_t offset = 0;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 初始化输出列、来源表、筛选条件、排序和行数上限。聚合项由对应语法规则填入。</div>
<div class="sbs-hunk">@@ -355,7 +356,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;OrderBy&gt; sv_orderby;  // 单个 ORDER BY 排序键。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;OrderBy&gt;&gt; sv_orderby_list;  // ORDER BY 的排序键列表。</div>
<div class="sbs-row sbs-add">    std::pair&lt;std::optional&lt;size_t&gt;, size_t&gt; sv_limit;  // LIMIT 的行数上限，无值表示省略。</div>
<div class="sbs-row sbs-ctx">    AggregateKind sv_aggregate_kind;  // 聚合函数种类。</div>
<div class="sbs-row sbs-ctx">    AggregateExpr sv_aggregate;  // 一个完整的聚合表达式，包含函数、参数和别名。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;AggregateExpr&gt; sv_aggregates;  // SELECT 的聚合表达式列表。</div>
</div></div>
</div>
</div>

### `src/optimizer/plan.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/optimizer/plan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -146,9 +146,10 @@</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Plan&gt; subplan_;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;SortKey&gt; keys_;</div>
<div class="sbs-row sbs-ctx">    std::optional&lt;size_t&gt; limit_;</div>
<div class="sbs-row sbs-del">&nbsp;</div>
<div class="sbs-row sbs-del">    SortPlan(std::shared_ptr&lt;Plan&gt; subplan, std::vector&lt;SortKey&gt; keys, std::optional&lt;size_t&gt; limit)</div>
<div class="sbs-row sbs-del">        : subplan_(std::move(subplan)), keys_(std::move(keys)), limit_(limit) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        tag = T_Sort;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">};</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/plan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -146,9 +146,10 @@</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Plan&gt; subplan_;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;SortKey&gt; keys_;</div>
<div class="sbs-row sbs-ctx">    std::optional&lt;size_t&gt; limit_;</div>
<div class="sbs-row sbs-add">    size_t offset_;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    SortPlan(std::shared_ptr&lt;Plan&gt; subplan, std::vector&lt;SortKey&gt; keys, std::optional&lt;size_t&gt; limit, size_t offset = 0)</div>
<div class="sbs-row sbs-add">        : subplan_(std::move(subplan)), keys_(std::move(keys)), limit_(limit), offset_(offset) {</div>
<div class="sbs-row sbs-ctx">        tag = T_Sort;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">};</div>
</div></div>
</div>
</div>

### `src/optimizer/planner.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/optimizer/planner.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -284,7 +284,7 @@</div>
<div class="sbs-row sbs-ctx">// 查询带 ORDER BY 时解析排序列和方向，并创建排序计划节点。</div>
<div class="sbs-row sbs-ctx">std::shared_ptr&lt;Plan&gt; Planner::generate_sort_plan(std::shared_ptr&lt;Query&gt; query, std::shared_ptr&lt;Plan&gt; plan) {</div>
<div class="sbs-row sbs-ctx">    const auto stmt = std::dynamic_pointer_cast&lt;ast::SelectStmt&gt;(query-&gt;parse);</div>
<div class="sbs-row sbs-del">    if (stmt-&gt;order.empty() &amp;&amp; !stmt-&gt;limit) {</div>
<div class="sbs-row sbs-ctx">        return plan;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;SortKey&gt; keys;</div>
<div class="sbs-hunk">@@ -307,7 +307,7 @@</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        keys.emplace_back(std::move(*match), order-&gt;orderby_dir == ast::OrderBy_DESC);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-del">    return std::make_shared&lt;SortPlan&gt;(std::move(plan), std::move(keys), stmt-&gt;limit);</div>
<div class="sbs-row sbs-ctx">}</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -328,13 +328,17 @@</div>
<div class="sbs-row sbs-ctx">    if (!query-&gt;aggregates.empty()) {</div>
<div class="sbs-row sbs-ctx">        auto aggregate = std::make_shared&lt;AggregatePlan&gt;(std::move(plannerRoot), std::move(query-&gt;aggregates));</div>
<div class="sbs-row sbs-ctx">        const auto stmt = std::dynamic_pointer_cast&lt;ast::SelectStmt&gt;(query-&gt;parse);</div>
<div class="sbs-row sbs-del">        if (stmt-&gt;limit &amp;&amp; *stmt-&gt;limit == 0) {</div>
<div class="sbs-row sbs-del">            return std::make_shared&lt;SortPlan&gt;(std::move(aggregate), std::vector&lt;SortKey&gt;{}, stmt-&gt;limit);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        return aggregate;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    plannerRoot = std::make_shared&lt;ProjectionPlan&gt;(T_Projection, std::move(plannerRoot), </div>
<div class="sbs-row sbs-ctx">                                                        std::move(sel_cols));</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    return plannerRoot;</div>
<div class="sbs-row sbs-ctx">}</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/planner.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -284,7 +284,7 @@</div>
<div class="sbs-row sbs-ctx">// 查询带 ORDER BY 时解析排序列和方向，并创建排序计划节点。</div>
<div class="sbs-row sbs-ctx">std::shared_ptr&lt;Plan&gt; Planner::generate_sort_plan(std::shared_ptr&lt;Query&gt; query, std::shared_ptr&lt;Plan&gt; plan) {</div>
<div class="sbs-row sbs-ctx">    const auto stmt = std::dynamic_pointer_cast&lt;ast::SelectStmt&gt;(query-&gt;parse);</div>
<div class="sbs-row sbs-add">    if (stmt-&gt;order.empty() ) {</div>
<div class="sbs-row sbs-ctx">        return plan;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;SortKey&gt; keys;</div>
<div class="sbs-hunk">@@ -307,7 +307,7 @@</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        keys.emplace_back(std::move(*match), order-&gt;orderby_dir == ast::OrderBy_DESC);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    return std::make_shared&lt;SortPlan&gt;(std::move(plan), std::move(keys), std::nullopt);</div>
<div class="sbs-row sbs-ctx">}</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -328,13 +328,17 @@</div>
<div class="sbs-row sbs-ctx">    if (!query-&gt;aggregates.empty()) {</div>
<div class="sbs-row sbs-ctx">        auto aggregate = std::make_shared&lt;AggregatePlan&gt;(std::move(plannerRoot), std::move(query-&gt;aggregates));</div>
<div class="sbs-row sbs-ctx">        const auto stmt = std::dynamic_pointer_cast&lt;ast::SelectStmt&gt;(query-&gt;parse);</div>
<div class="sbs-row sbs-add">        if (stmt-&gt;limit ) {</div>
<div class="sbs-row sbs-add">            return std::make_shared&lt;SortPlan&gt;(std::move(aggregate), std::vector&lt;SortKey&gt;{}, stmt-&gt;limit, stmt-&gt;offset);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        return aggregate;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    plannerRoot = std::make_shared&lt;ProjectionPlan&gt;(T_Projection, std::move(plannerRoot), </div>
<div class="sbs-row sbs-ctx">                                                        std::move(sel_cols));</div>
<div class="sbs-row sbs-add">    const auto stmt = std::dynamic_pointer_cast&lt;ast::SelectStmt&gt;(query-&gt;parse);</div>
<div class="sbs-row sbs-add">    if (stmt-&gt;limit) {</div>
<div class="sbs-row sbs-add">        return std::make_shared&lt;SortPlan&gt;(std::move(plannerRoot), std::vector&lt;SortKey&gt;{}, stmt-&gt;limit, stmt-&gt;offset);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    return plannerRoot;</div>
<div class="sbs-row sbs-ctx">}</div>
</div></div>
</div>
</div>

### `src/portal.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/portal.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -205,7 +205,7 @@</div>
<div class="sbs-row sbs-ctx">            // 5. 排序计划 -&gt; 排序算子：先递归造出子算子，再按排序键 keys_ 和 limit_ 排序截断</div>
<div class="sbs-row sbs-ctx">            return std::make_unique&lt;SortExecutor&gt;(</div>
<div class="sbs-row sbs-ctx">                convert_plan_executor(x-&gt;subplan_, context),</div>
<div class="sbs-row sbs-del">                x-&gt;keys_, x-&gt;limit_);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // 未匹配到任何已知计划类型时返回空指针</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/portal.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -205,7 +205,7 @@</div>
<div class="sbs-row sbs-ctx">            // 5. 排序计划 -&gt; 排序算子：先递归造出子算子，再按排序键 keys_ 和 limit_ 排序截断</div>
<div class="sbs-row sbs-ctx">            return std::make_unique&lt;SortExecutor&gt;(</div>
<div class="sbs-row sbs-ctx">                convert_plan_executor(x-&gt;subplan_, context),</div>
<div class="sbs-row sbs-add">                x-&gt;keys_, x-&gt;limit_, x-&gt;offset_);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // 未匹配到任何已知计划类型时返回空指针</div>
</div></div>
</div>
</div>

### `src/execution/execution_sort.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/execution_sort.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -35,6 +35,7 @@</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::pair&lt;ColMeta, bool&gt;&gt; keys_;</div>
<div class="sbs-row sbs-ctx">    std::optional&lt;size_t&gt; limit_;</div>
<div class="sbs-row sbs-ctx">    size_t emitted_ = 0;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::unique_ptr&lt;RmRecord&gt;&gt; memory_;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;File&gt; runs_;</div>
<div class="sbs-row sbs-ctx">    std::priority_queue&lt;RunRow, std::vector&lt;RunRow&gt;, MergeOrder&gt; merge_{MergeOrder{this}};</div>
<div class="sbs-hunk">@@ -116,7 +117,8 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">public:</div>
<div class="sbs-row sbs-ctx">    SortExecutor(std::unique_ptr&lt;AbstractExecutor&gt; child, const std::vector&lt;SortKey&gt;&amp; keys,</div>
<div class="sbs-row sbs-del">                 std::optional&lt;size_t&gt; limit) : child_(std::move(child)), limit_(limit) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; [column, descending] : keys) {</div>
<div class="sbs-row sbs-ctx">            keys_.emplace_back(*get_col(child_-&gt;cols(), column), descending);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-hunk">@@ -134,6 +136,7 @@</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        child_-&gt;beginTuple();</div>
<div class="sbs-row sbs-ctx">        if (keys_.empty()) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            return;</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        // 结果超过内存预算时生成磁盘归并段，输出时每段只保留一行。</div>
<div class="sbs-hunk">@@ -152,6 +155,10 @@</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            initialize_merge();</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    bool is_end() const override {</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/execution_sort.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -35,6 +35,7 @@</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::pair&lt;ColMeta, bool&gt;&gt; keys_;</div>
<div class="sbs-row sbs-ctx">    std::optional&lt;size_t&gt; limit_;</div>
<div class="sbs-row sbs-ctx">    size_t emitted_ = 0;</div>
<div class="sbs-row sbs-add">    size_t offset_;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::unique_ptr&lt;RmRecord&gt;&gt; memory_;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;File&gt; runs_;</div>
<div class="sbs-row sbs-ctx">    std::priority_queue&lt;RunRow, std::vector&lt;RunRow&gt;, MergeOrder&gt; merge_{MergeOrder{this}};</div>
<div class="sbs-hunk">@@ -116,7 +117,8 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">public:</div>
<div class="sbs-row sbs-ctx">    SortExecutor(std::unique_ptr&lt;AbstractExecutor&gt; child, const std::vector&lt;SortKey&gt;&amp; keys,</div>
<div class="sbs-row sbs-add">                 std::optional&lt;size_t&gt; limit, size_t offset = 0)</div>
<div class="sbs-row sbs-add">        : child_(std::move(child)), limit_(limit), offset_(offset) {</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; [column, descending] : keys) {</div>
<div class="sbs-row sbs-ctx">            keys_.emplace_back(*get_col(child_-&gt;cols(), column), descending);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-hunk">@@ -134,6 +136,7 @@</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        child_-&gt;beginTuple();</div>
<div class="sbs-row sbs-ctx">        if (keys_.empty()) {</div>
<div class="sbs-row sbs-add">            for (size_t i = 0; i &lt; offset_ &amp;&amp; !child_-&gt;is_end(); ++i) child_-&gt;nextTuple();</div>
<div class="sbs-row sbs-ctx">            return;</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        // 结果超过内存预算时生成磁盘归并段，输出时每段只保留一行。</div>
<div class="sbs-hunk">@@ -152,6 +155,10 @@</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            initialize_merge();</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-add">        for (size_t i = 0; i &lt; offset_ &amp;&amp; !is_end(); ++i) {</div>
<div class="sbs-row sbs-add">            nextTuple();</div>
<div class="sbs-row sbs-add">            emitted_ = 0;</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    bool is_end() const override {</div>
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
select id from t order by id limit 2 offset 1;
select id from t order by id limit 1, 2;
select id from t order by id limit 2 offset 5;
select count(*) from t limit 1 offset 1;
```

**结果核对（output.txt 增量）**

```text
--- 第 5 条 ---
| id |
| 3 |
| 5 |
--- 第 6 条 ---
| id |
| 3 |
| 5 |
--- 第 7 条 ---
| id |
--- 第 8 条 ---
| COUNT(*) |
```

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：17 ORDER BY 引用输出列序号](./17_ORDER_BY_引用输出列序号.md) | [下一篇：19 SELECT DISTINCT 去重 →](./19_SELECT_DISTINCT_去重.md)
