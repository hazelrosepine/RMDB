# 19 SELECT DISTINCT 去重

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：18 LIMIT OFFSET 与 LIMIT 逗号写法](./18_LIMIT_OFFSET_与_LIMIT_逗号写法.md) | [下一篇：20 COUNT、SUM、AVG 内部去重 →](./20_COUNT_SUM_AVG_内部去重.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 2 章 · 聚合、排序和去重 |
| 补丁编号与难度 | `11.patch` （高频 · 中） |
| SQL 写法 | `SELECT DISTINCT ... FROM ...` |
| 验收记录 | 7 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：去重键只包含用户选出的列。
- **代码变更**：用投影记录作整行去重键，分页在去重后执行，浮点正负零归到同一键。

## 代码文件修改顺序

1. `src/parser/lex.l`。在词法分析中识别新增关键字或操作符记号。
2. `src/parser/yacc.y`。在语法规则中接纳新语句或子句并构造 AST 节点。
3. `src/parser/ast.h`。扩充语法树节点、枚举或语义值字段。
4. `src/optimizer/plan.h`。新增计划节点标签与 Plan 子类。
5. `src/optimizer/planner.cpp`。将 Query 转化为对应的扫描、过滤、连接、排序或 DDL 计划。
6. `src/portal.h`。把新计划节点实例化为对应执行器算子。
7. `src/execution/executor_projection.h`。在投影算子中传递列布局与空值标记。

## 完整代码 Diff

### `src/parser/lex.l`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -95,6 +95,7 @@</div>
<div class="sbs-row sbs-ctx">"UPDATE" { return UPDATE; /* 更新记录。 */ }</div>
<div class="sbs-row sbs-ctx">"SET" { return SET; /* 引出 UPDATE 的赋值项。 */ }</div>
<div class="sbs-row sbs-ctx">"SELECT" { return SELECT; /* 查询数据。 */ }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">"COUNT" { return COUNT; /* 计数聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"MIN" { return MIN; /* 最小值聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"MAX" { return MAX; /* 最大值聚合函数。 */ }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -95,6 +95,7 @@</div>
<div class="sbs-row sbs-ctx">"UPDATE" { return UPDATE; /* 更新记录。 */ }</div>
<div class="sbs-row sbs-ctx">"SET" { return SET; /* 引出 UPDATE 的赋值项。 */ }</div>
<div class="sbs-row sbs-ctx">"SELECT" { return SELECT; /* 查询数据。 */ }</div>
<div class="sbs-row sbs-add">"DISTINCT" { return DISTINCT; }</div>
<div class="sbs-row sbs-ctx">"COUNT" { return COUNT; /* 计数聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"MIN" { return MIN; /* 最小值聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"MAX" { return MAX; /* 最大值聚合函数。 */ }</div>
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
<div class="sbs-hunk">@@ -189,16 +191,18 @@</div>
<div class="sbs-row sbs-ctx">        // 保留目标表、SET 赋值列表及可选的筛选条件。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;UpdateStmt&gt;($2, $4, $5);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-del">    |   SELECT selector FROM tableList optWhereClause opt_order_clause opt_limit</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 普通 SELECT 保存输出列、来源表、过滤、排序和行数上限。</div>
<div class="sbs-row sbs-del">        $$ = std::make_shared&lt;SelectStmt&gt;($2, $4, $5, $6, $7);</div>
<div class="sbs-row sbs-del">    }</div>
<div class="sbs-row sbs-del">    |   SELECT aggregates FROM tableList optWhereClause opt_order_clause opt_limit</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 聚合 SELECT 将结果项存入 aggregates，普通输出列列表留空。</div>
<div class="sbs-row sbs-del">        auto stmt = std::make_shared&lt;SelectStmt&gt;(std::vector&lt;std::shared_ptr&lt;Col&gt;&gt;{}, $4, $5, $6, $7);</div>
<div class="sbs-row sbs-del">        stmt-&gt;aggregates = $2;</div>
<div class="sbs-row sbs-ctx">        $$ = std::move(stmt);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-hunk">@@ -437,6 +441,10 @@</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;SetClause&gt;($1, $3);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 普通 SELECT 可以选择星号或列列表。空列列表代表星号，Analyze 会展开它。 */</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -32,6 +32,7 @@</div>
<div class="sbs-row sbs-ctx">// 声明关键字记号。Flex 的规则返回这里定义的编号。</div>
<div class="sbs-row sbs-ctx">%token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY</div>
<div class="sbs-row sbs-ctx">WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY</div>
<div class="sbs-row sbs-add">%token DISTINCT</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-ctx">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -61,6 +62,7 @@</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_orderby&gt; order_clause</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_orderby_list&gt; order_list opt_order_clause</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_limit&gt; opt_limit</div>
<div class="sbs-row sbs-add">%type &lt;sv_distinct&gt; opt_distinct</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_orderby_dir&gt; opt_asc_desc</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_aggregate_kind&gt; aggregateFunction</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_aggregate&gt; aggregateExpr</div>
<div class="sbs-hunk">@@ -189,16 +191,18 @@</div>
<div class="sbs-row sbs-ctx">        // 保留目标表、SET 赋值列表及可选的筛选条件。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;UpdateStmt&gt;($2, $4, $5);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    |   SELECT opt_distinct selector FROM tableList optWhereClause opt_order_clause opt_limit</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 普通 SELECT 保存输出列、来源表、过滤、排序和行数上限。</div>
<div class="sbs-row sbs-add">        auto stmt = std::make_shared&lt;SelectStmt&gt;($3, $5, $6, $7, $8);</div>
<div class="sbs-row sbs-add">        stmt-&gt;distinct = $2;</div>
<div class="sbs-row sbs-add">        $$ = std::move(stmt);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    |   SELECT opt_distinct aggregates FROM tableList optWhereClause opt_order_clause opt_limit</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 聚合 SELECT 将结果项存入 aggregates，普通输出列列表留空。</div>
<div class="sbs-row sbs-add">        auto stmt = std::make_shared&lt;SelectStmt&gt;(std::vector&lt;std::shared_ptr&lt;Col&gt;&gt;{}, $5, $6, $7, $8);</div>
<div class="sbs-row sbs-add">        stmt-&gt;aggregates = $3;</div>
<div class="sbs-row sbs-ctx">        $$ = std::move(stmt);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-hunk">@@ -437,6 +441,10 @@</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;SetClause&gt;($1, $3);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    ;</div>
<div class="sbs-row sbs-add">opt_distinct:</div>
<div class="sbs-row sbs-add">        %empty { $$ = false; }</div>
<div class="sbs-row sbs-add">    |   DISTINCT { $$ = true; }</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 普通 SELECT 可以选择星号或列列表。空列列表代表星号，Analyze 会展开它。 */</div>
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
<div class="sbs-hunk">@@ -323,7 +324,8 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// Flex 与 Bison 共用的语义值类型。每个记号或语法规则使用与其声明对应的字段。</div>
<div class="sbs-row sbs-ctx">struct SemValue {</div>
<div class="sbs-row sbs-del">    int sv_int;  // VALUE_INT 记号的整数值。</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::optional&lt;std::int64_t&gt; sv_bigint;  // VALUE_BIGINT 记号的 64 位整数，无值表示越界。</div>
<div class="sbs-row sbs-ctx">    float sv_float;  // VALUE_FLOAT 记号的浮点值。</div>
<div class="sbs-row sbs-ctx">    std::string sv_str;  // 标识符和字符串字面量的文本，也用于表名、列名或别名。</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -310,6 +310,7 @@</div>
<div class="sbs-row sbs-ctx">    </div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;OrderBy&gt;&gt; order;  // 按优先级排列的排序键，无 ORDER BY 时为空。</div>
<div class="sbs-row sbs-ctx">    std::optional&lt;size_t&gt; limit;  // 最多返回的行数。无值表示省略 LIMIT，0 表示最多返回零行。</div>
<div class="sbs-row sbs-add">    bool distinct = false;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 初始化输出列、来源表、筛选条件、排序和行数上限。聚合项由对应语法规则填入。</div>
<div class="sbs-hunk">@@ -323,7 +324,8 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// Flex 与 Bison 共用的语义值类型。每个记号或语法规则使用与其声明对应的字段。</div>
<div class="sbs-row sbs-ctx">struct SemValue {</div>
<div class="sbs-row sbs-add">    int sv_int;</div>
<div class="sbs-row sbs-add">    bool sv_distinct = false;  // VALUE_INT 记号的整数值。</div>
<div class="sbs-row sbs-ctx">    std::optional&lt;std::int64_t&gt; sv_bigint;  // VALUE_BIGINT 记号的 64 位整数，无值表示越界。</div>
<div class="sbs-row sbs-ctx">    float sv_float;  // VALUE_FLOAT 记号的浮点值。</div>
<div class="sbs-row sbs-ctx">    std::string sv_str;  // 标识符和字符串字面量的文本，也用于表名、列名或别名。</div>
</div></div>
</div>
</div>

### `src/optimizer/plan.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/optimizer/plan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -125,6 +125,7 @@</div>
<div class="sbs-row sbs-ctx">        ~ProjectionPlan(){}</div>
<div class="sbs-row sbs-ctx">        std::shared_ptr&lt;Plan&gt; subplan_;</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;TabCol&gt; sel_cols_;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        </div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/plan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -125,6 +125,7 @@</div>
<div class="sbs-row sbs-ctx">        ~ProjectionPlan(){}</div>
<div class="sbs-row sbs-ctx">        std::shared_ptr&lt;Plan&gt; subplan_;</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;TabCol&gt; sel_cols_;</div>
<div class="sbs-row sbs-add">        bool distinct_ = false;</div>
<div class="sbs-row sbs-ctx">        </div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
</div></div>
</div>
</div>

### `src/optimizer/planner.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/optimizer/planner.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -333,10 +333,11 @@</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        return aggregate;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-del">    plannerRoot = std::make_shared&lt;ProjectionPlan&gt;(T_Projection, std::move(plannerRoot), </div>
<div class="sbs-row sbs-ctx">                                                        std::move(sel_cols));</div>
<div class="sbs-row sbs-del">&nbsp;</div>
<div class="sbs-row sbs-del">    return plannerRoot;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">}</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 查询规划总入口：根据 AST 语句类型，将语义分析生成的 Query 转换成对应的执行计划（Plan）</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/planner.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -333,10 +333,11 @@</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        return aggregate;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    auto proj = std::make_shared&lt;ProjectionPlan&gt;(T_Projection, std::move(plannerRoot), </div>
<div class="sbs-row sbs-ctx">                                                        std::move(sel_cols));</div>
<div class="sbs-row sbs-add">    proj-&gt;distinct_ = std::dynamic_pointer_cast&lt;ast::SelectStmt&gt;(query-&gt;parse)-&gt;distinct;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    return proj;</div>
<div class="sbs-row sbs-ctx">}</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 查询规划总入口：根据 AST 语句类型，将语义分析生成的 Query 转换成对应的执行计划（Plan）</div>
</div></div>
</div>
</div>

### `src/portal.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/portal.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -170,7 +170,7 @@</div>
<div class="sbs-row sbs-ctx">            // 1. 投影计划 -&gt; 投影算子：先递归造出子算子，再套一层投影（只保留 sel_cols_ 指定的列）</div>
<div class="sbs-row sbs-ctx">            return std::make_unique&lt;ProjectionExecutor&gt;(</div>
<div class="sbs-row sbs-ctx">                convert_plan_executor(x-&gt;subplan_, context),</div>
<div class="sbs-row sbs-del">                x-&gt;sel_cols_);</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">        } else if (auto x = std::dynamic_pointer_cast&lt;AggregatePlan&gt;(plan)) {</div>
<div class="sbs-row sbs-ctx">            // 2. 聚合计划 -&gt; 聚合算子（COUNT / MIN / MAX / SUM / AVG 最终都落在这里）：</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/portal.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -170,7 +170,7 @@</div>
<div class="sbs-row sbs-ctx">            // 1. 投影计划 -&gt; 投影算子：先递归造出子算子，再套一层投影（只保留 sel_cols_ 指定的列）</div>
<div class="sbs-row sbs-ctx">            return std::make_unique&lt;ProjectionExecutor&gt;(</div>
<div class="sbs-row sbs-ctx">                convert_plan_executor(x-&gt;subplan_, context),</div>
<div class="sbs-row sbs-add">                x-&gt;sel_cols_, x-&gt;distinct_);</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">        } else if (auto x = std::dynamic_pointer_cast&lt;AggregatePlan&gt;(plan)) {</div>
<div class="sbs-row sbs-ctx">            // 2. 聚合计划 -&gt; 聚合算子（COUNT / MIN / MAX / SUM / AVG 最终都落在这里）：</div>
</div></div>
</div>
</div>

### `src/execution/executor_projection.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/executor_projection.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -11,6 +11,7 @@</div>
<div class="sbs-row sbs-ctx">#pragma once</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">#include &lt;cstring&gt;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">#include "execution_defs.h"</div>
<div class="sbs-row sbs-ctx">#include "execution_manager.h"</div>
<div class="sbs-hunk">@@ -23,11 +24,30 @@</div>
<div class="sbs-row sbs-ctx">    std::unique_ptr&lt;AbstractExecutor&gt; prev_;        // 投影节点的儿子节点</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;ColMeta&gt; cols_;                     // 需要投影的字段</div>
<div class="sbs-row sbs-ctx">    size_t len_;                                    // 字段总长度</div>
<div class="sbs-row sbs-del">    std::vector&lt;size_t&gt; sel_idxs_;                  </div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">   public:</div>
<div class="sbs-row sbs-ctx">    // 接收子算子，解析所选列的输入下标并计算投影结果的偏移及长度。</div>
<div class="sbs-row sbs-del">    ProjectionExecutor(std::unique_ptr&lt;AbstractExecutor&gt; prev, const std::vector&lt;TabCol&gt; &amp;sel_cols) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        prev_ = std::move(prev);</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // 按 SELECT 列表保存子记录的列下标，并为输出记录重新计算字段偏移。</div>
<div class="sbs-hunk">@@ -45,13 +65,24 @@</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 投影跟随子算子的游标，当前行是否有效也由子算子决定。</div>
<div class="sbs-row sbs-del">    void beginTuple() override { prev_-&gt;beginTuple(); }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-del">    // 让子算子游标前进到下一条输入，以更新当前投影行。</div>
<div class="sbs-row sbs-del">    void nextTuple() override { prev_-&gt;nextTuple(); }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-del">    // 从当前输入记录中按 SELECT 的列顺序复制字段，生成投影记录。</div>
<div class="sbs-row sbs-ctx">    std::unique_ptr&lt;RmRecord&gt; Next() override {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        auto input = prev_-&gt;Next();</div>
<div class="sbs-row sbs-ctx">        if (input == nullptr) {</div>
<div class="sbs-row sbs-ctx">            return nullptr;</div>
<div class="sbs-hunk">@@ -69,7 +100,8 @@</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 根据子算子的游标状态判断投影结果是否结束。</div>
<div class="sbs-row sbs-del">    bool is_end() const override { return prev_-&gt;is_end(); }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 返回所选字段组成的输出记录长度。</div>
<div class="sbs-row sbs-ctx">    size_t tupleLen() const override { return len_; }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/executor_projection.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -11,6 +11,7 @@</div>
<div class="sbs-row sbs-ctx">#pragma once</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">#include &lt;cstring&gt;</div>
<div class="sbs-row sbs-add">#include &lt;unordered_set&gt;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">#include "execution_defs.h"</div>
<div class="sbs-row sbs-ctx">#include "execution_manager.h"</div>
<div class="sbs-hunk">@@ -23,11 +24,30 @@</div>
<div class="sbs-row sbs-ctx">    std::unique_ptr&lt;AbstractExecutor&gt; prev_;        // 投影节点的儿子节点</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;ColMeta&gt; cols_;                     // 需要投影的字段</div>
<div class="sbs-row sbs-ctx">    size_t len_;                                    // 字段总长度</div>
<div class="sbs-row sbs-add">    std::vector&lt;size_t&gt; sel_idxs_;</div>
<div class="sbs-row sbs-add">    bool distinct_;</div>
<div class="sbs-row sbs-add">    std::unordered_set&lt;std::string&gt; seen_;</div>
<div class="sbs-row sbs-add">    std::unique_ptr&lt;RmRecord&gt; current_;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    void advance_distinct() {</div>
<div class="sbs-row sbs-add">        current_.reset();</div>
<div class="sbs-row sbs-add">        while (!prev_-&gt;is_end()) {</div>
<div class="sbs-row sbs-add">            auto row = project_current();</div>
<div class="sbs-row sbs-add">            std::string key(row-&gt;data, len_);</div>
<div class="sbs-row sbs-add">            for (const auto&amp; col : cols_) {</div>
<div class="sbs-row sbs-add">                if (col.type != TYPE_FLOAT) continue;</div>
<div class="sbs-row sbs-add">                float value; std::memcpy(&amp;value, row-&gt;data + col.offset, sizeof(value));</div>
<div class="sbs-row sbs-add">                if (value == 0.f) { float z = 0.f; std::memcpy(&amp;key[col.offset], &amp;z, sizeof(z)); }</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            if (seen_.insert(std::move(key)).second) { current_ = std::move(row); return; }</div>
<div class="sbs-row sbs-add">            prev_-&gt;nextTuple();</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">   public:</div>
<div class="sbs-row sbs-ctx">    // 接收子算子，解析所选列的输入下标并计算投影结果的偏移及长度。</div>
<div class="sbs-row sbs-add">    ProjectionExecutor(std::unique_ptr&lt;AbstractExecutor&gt; prev, const std::vector&lt;TabCol&gt; &amp;sel_cols,</div>
<div class="sbs-row sbs-add">                       bool distinct = false) : distinct_(distinct) {</div>
<div class="sbs-row sbs-ctx">        prev_ = std::move(prev);</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // 按 SELECT 列表保存子记录的列下标，并为输出记录重新计算字段偏移。</div>
<div class="sbs-hunk">@@ -45,13 +65,24 @@</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 投影跟随子算子的游标，当前行是否有效也由子算子决定。</div>
<div class="sbs-row sbs-add">    void beginTuple() override {</div>
<div class="sbs-row sbs-add">        prev_-&gt;beginTuple();</div>
<div class="sbs-row sbs-add">        if (distinct_) { seen_.clear(); advance_distinct(); }</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">    void nextTuple() override {</div>
<div class="sbs-row sbs-add">        if (is_end()) return;</div>
<div class="sbs-row sbs-add">        prev_-&gt;nextTuple();</div>
<div class="sbs-row sbs-add">        if (distinct_) advance_distinct();</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::unique_ptr&lt;RmRecord&gt; Next() override {</div>
<div class="sbs-row sbs-add">        if (!distinct_) return project_current();</div>
<div class="sbs-row sbs-add">        return current_ ? std::make_unique&lt;RmRecord&gt;(*current_) : nullptr;</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">   private:</div>
<div class="sbs-row sbs-add">    std::unique_ptr&lt;RmRecord&gt; project_current() {</div>
<div class="sbs-row sbs-ctx">        auto input = prev_-&gt;Next();</div>
<div class="sbs-row sbs-ctx">        if (input == nullptr) {</div>
<div class="sbs-row sbs-ctx">            return nullptr;</div>
<div class="sbs-hunk">@@ -69,7 +100,8 @@</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 根据子算子的游标状态判断投影结果是否结束。</div>
<div class="sbs-row sbs-add">   public:</div>
<div class="sbs-row sbs-add">    bool is_end() const override { return distinct_ ? !current_ : prev_-&gt;is_end(); }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 返回所选字段组成的输出记录长度。</div>
<div class="sbs-row sbs-ctx">    size_t tupleLen() const override { return len_; }</div>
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
select distinct x from t order by x;
select distinct s from t where id >= 3 order by s;
select distinct count(*) from t;
```

**结果核对（output.txt 增量）**

```text
--- 第 5 条 ---
| x |
| 1.000000 |
| 3.000000 |
--- 第 6 条 ---
| s |
| a_c |
| zz |
--- 第 7 条 ---
| COUNT(*) |
| 3 |
```

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：18 LIMIT OFFSET 与 LIMIT 逗号写法](./18_LIMIT_OFFSET_与_LIMIT_逗号写法.md) | [下一篇：20 COUNT、SUM、AVG 内部去重 →](./20_COUNT_SUM_AVG_内部去重.md)
