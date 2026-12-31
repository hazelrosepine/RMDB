# 55 LEFT JOIN 与 RIGHT JOIN 外连接

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：54 UNION 与 UNION ALL](./54_UNION_与_UNION_ALL.md) | [下一篇：56 JOIN USING 同名列连接 →](./56_JOIN_USING_同名列连接.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 5 章 · 连接和集合 |
| 补丁编号与难度 | `62.patch` （高频 · 难） |
| SQL 写法 | `LEFT [OUTER] JOIN ... ON .../RIGHT [OUTER] JOIN ... ON ...` |
| 同构变体 | INNER JOIN / SEMI / ANTI |
| 验收记录 | 10 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：基线 NestedLoopJoinExecutor 只输出匹配行，未匹配侧需要补 NULL 保留。
- **代码变更**：新增 OuterJoinExecutor 与 FilterExecutor，将 ON 与 WHERE 分离，在 ProjectionExecutor/SortExecutor 中传递 NULL 标记。
- **实现范围**：已独立于基线实现并验收（含 OUTER 关键字与排序）。

## 代码文件修改顺序

1. `src/parser/lex.l`。在词法分析中识别新增关键字或操作符记号。
2. `src/parser/yacc.y`。在语法规则中接纳新语句或子句并构造 AST 节点。
3. `src/parser/ast.h`。扩充语法树节点、枚举或语义值字段。
4. `src/analyze/analyze.h`。扩充 Query 中间表示结构。
5. `src/analyze/analyze.cpp`。完成语义校验、列解析、类型检查与 AST 转换。
6. `src/optimizer/plan.h`。新增计划节点标签与 Plan 子类。
7. `src/optimizer/planner.cpp`。将 Query 转化为对应的扫描、过滤、连接、排序或 DDL 计划。
8. `src/portal.h`。把新计划节点实例化为对应执行器算子。
9. `src/execution/executor_projection.h`。在投影算子中传递列布局与空值标记。
10. `src/execution/execution_sort.h`。在排序算子中维护排序键、NULL 顺序与 Rid。
11. `src/execution/executor_outer_join.h`。新增独立执行算子头文件。

## 完整代码 Diff

### `src/parser/lex.l`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -109,6 +109,10 @@</div>
<div class="sbs-row sbs-ctx">"INDEX" { return INDEX; /* 指定操作对象是索引。 */ }</div>
<div class="sbs-row sbs-ctx">"AND" { return AND; /* 连接多个比较条件。 */ }</div>
<div class="sbs-row sbs-ctx">"JOIN" {return JOIN; /* 引入另一张参与查询的表。 */}</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">"EXIT" { return EXIT; /* 退出命令。 */ }</div>
<div class="sbs-row sbs-ctx">"HELP" { return HELP; /* 帮助命令。 */ }</div>
<div class="sbs-row sbs-ctx">"ORDER" { return ORDER; /* 开始 ORDER BY 子句。 */ }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -109,6 +109,10 @@</div>
<div class="sbs-row sbs-ctx">"INDEX" { return INDEX; /* 指定操作对象是索引。 */ }</div>
<div class="sbs-row sbs-ctx">"AND" { return AND; /* 连接多个比较条件。 */ }</div>
<div class="sbs-row sbs-ctx">"JOIN" {return JOIN; /* 引入另一张参与查询的表。 */}</div>
<div class="sbs-row sbs-add">"LEFT" { return LEFT; }</div>
<div class="sbs-row sbs-add">"RIGHT" { return RIGHT; }</div>
<div class="sbs-row sbs-add">"OUTER" { return OUTER; }</div>
<div class="sbs-row sbs-add">"ON" { return ON; }</div>
<div class="sbs-row sbs-ctx">"EXIT" { return EXIT; /* 退出命令。 */ }</div>
<div class="sbs-row sbs-ctx">"HELP" { return HELP; /* 帮助命令。 */ }</div>
<div class="sbs-row sbs-ctx">"ORDER" { return ORDER; /* 开始 ORDER BY 子句。 */ }</div>
</div></div>
</div>
</div>

### `src/parser/yacc.y`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -33,7 +33,7 @@</div>
<div class="sbs-row sbs-ctx">%token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY</div>
<div class="sbs-row sbs-ctx">WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-del">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。</div>
<div class="sbs-row sbs-ctx">%token &lt;sv_str&gt; IDENTIFIER VALUE_STRING</div>
<div class="sbs-hunk">@@ -67,6 +67,7 @@</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_aggregates&gt; aggregates</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_col&gt; aggregateArg</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_str&gt; optAlias</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">%%</div>
<div class="sbs-row sbs-ctx">/* 语法入口。每次 yyparse 处理一条语句，结果放到 ast::parse_tree 中。 */</div>
<div class="sbs-hunk">@@ -193,6 +194,12 @@</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 普通 SELECT 保存输出列、来源表、过滤、排序和行数上限。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;SelectStmt&gt;($2, $4, $5, $6, $7);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    |   SELECT aggregates FROM tableList optWhereClause opt_order_clause opt_limit</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-hunk">@@ -500,6 +507,18 @@</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;OrderBy&gt;($1, $2);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    ;   </div>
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
<div class="sbs-row sbs-ctx">/* 识别升序、降序或省略方向，计划器把省略方向当作升序。 */</div>
<div class="sbs-row sbs-ctx">opt_asc_desc:</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -33,7 +33,7 @@</div>
<div class="sbs-row sbs-ctx">%token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY</div>
<div class="sbs-row sbs-ctx">WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-add">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT LEFT RIGHT OUTER ON</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。</div>
<div class="sbs-row sbs-ctx">%token &lt;sv_str&gt; IDENTIFIER VALUE_STRING</div>
<div class="sbs-hunk">@@ -67,6 +67,7 @@</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_aggregates&gt; aggregates</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_col&gt; aggregateArg</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_str&gt; optAlias</div>
<div class="sbs-row sbs-add">%type &lt;sv_join&gt; outerJoinClause</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">%%</div>
<div class="sbs-row sbs-ctx">/* 语法入口。每次 yyparse 处理一条语句，结果放到 ast::parse_tree 中。 */</div>
<div class="sbs-hunk">@@ -193,6 +194,12 @@</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 普通 SELECT 保存输出列、来源表、过滤、排序和行数上限。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;SelectStmt&gt;($2, $4, $5, $6, $7);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    |   SELECT selector FROM outerJoinClause optWhereClause opt_order_clause opt_limit</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        auto stmt = std::make_shared&lt;SelectStmt&gt;($2, std::vector&lt;std::string&gt;{$4-&gt;left, $4-&gt;right}, $5, $6, $7);</div>
<div class="sbs-row sbs-add">        stmt-&gt;jointree.push_back($4);</div>
<div class="sbs-row sbs-add">        $$ = std::move(stmt);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    |   SELECT aggregates FROM tableList optWhereClause opt_order_clause opt_limit</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-hunk">@@ -500,6 +507,18 @@</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;OrderBy&gt;($1, $2);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    ;   </div>
<div class="sbs-row sbs-add">optOuter: %empty | OUTER ;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">outerJoinClause:</div>
<div class="sbs-row sbs-add">        tbName LEFT optOuter JOIN tbName ON whereClause</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        $$ = std::make_shared&lt;JoinExpr&gt;($1, $5, $7, LEFT_JOIN);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    |   tbName RIGHT optOuter JOIN tbName ON whereClause</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        $$ = std::make_shared&lt;JoinExpr&gt;($1, $5, $7, RIGHT_JOIN);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 识别升序、降序或省略方向，计划器把省略方向当作升序。 */</div>
<div class="sbs-row sbs-ctx">opt_asc_desc:</div>
</div></div>
</div>
</div>

### `src/parser/ast.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -359,6 +359,8 @@</div>
<div class="sbs-row sbs-ctx">    AggregateKind sv_aggregate_kind;  // 聚合函数种类。</div>
<div class="sbs-row sbs-ctx">    AggregateExpr sv_aggregate;  // 一个完整的聚合表达式，包含函数、参数和别名。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;AggregateExpr&gt; sv_aggregates;  // SELECT 的聚合表达式列表。</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// yyparse 成功时写入的语句根节点。EXIT 或输入结束时为空。</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -359,6 +359,8 @@</div>
<div class="sbs-row sbs-ctx">    AggregateKind sv_aggregate_kind;  // 聚合函数种类。</div>
<div class="sbs-row sbs-ctx">    AggregateExpr sv_aggregate;  // 一个完整的聚合表达式，包含函数、参数和别名。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;AggregateExpr&gt; sv_aggregates;  // SELECT 的聚合表达式列表。</div>
<div class="sbs-row sbs-add">    bool sv_bool;</div>
<div class="sbs-row sbs-add">    std::shared_ptr&lt;JoinExpr&gt; sv_join;</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// yyparse 成功时写入的语句根节点。EXIT 或输入结束时为空。</div>
</div></div>
</div>
</div>

### `src/analyze/analyze.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/analyze/analyze.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -33,6 +33,8 @@</div>
<div class="sbs-row sbs-ctx">    // TODO jointree</div>
<div class="sbs-row sbs-ctx">    // where条件</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;Condition&gt; conds;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 投影列</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;TabCol&gt; cols;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;AggregateSpec&gt; aggregates;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/analyze/analyze.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -33,6 +33,8 @@</div>
<div class="sbs-row sbs-ctx">    // TODO jointree</div>
<div class="sbs-row sbs-ctx">    // where条件</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;Condition&gt; conds;</div>
<div class="sbs-row sbs-add">    std::optional&lt;JoinType&gt; outer_join_type;</div>
<div class="sbs-row sbs-add">    std::vector&lt;Condition&gt; join_on_conds;</div>
<div class="sbs-row sbs-ctx">    // 投影列</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;TabCol&gt; cols;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;AggregateSpec&gt; aggregates;</div>
</div></div>
</div>
</div>

### `src/analyze/analyze.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/analyze/analyze.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -67,6 +67,11 @@</div>
<div class="sbs-row sbs-ctx">                sel_col = check_column(all_cols, sel_col);  // 列元数据校验</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        //处理where条件</div>
<div class="sbs-row sbs-ctx">        get_clause(x-&gt;conds, query-&gt;conds);</div>
<div class="sbs-row sbs-ctx">        check_clause(query-&gt;tables, query-&gt;conds);</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/analyze/analyze.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -67,6 +67,11 @@</div>
<div class="sbs-row sbs-ctx">                sel_col = check_column(all_cols, sel_col);  // 列元数据校验</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-add">        if (!x-&gt;jointree.empty()) {</div>
<div class="sbs-row sbs-add">            query-&gt;outer_join_type = x-&gt;jointree.front()-&gt;type;</div>
<div class="sbs-row sbs-add">            get_clause(x-&gt;jointree.front()-&gt;conds, query-&gt;join_on_conds);</div>
<div class="sbs-row sbs-add">            check_clause(query-&gt;tables, query-&gt;join_on_conds);</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-ctx">        //处理where条件</div>
<div class="sbs-row sbs-ctx">        get_clause(x-&gt;conds, query-&gt;conds);</div>
<div class="sbs-row sbs-ctx">        check_clause(query-&gt;tables, query-&gt;conds);</div>
</div></div>
</div>
</div>

### `src/optimizer/plan.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/optimizer/plan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -43,7 +43,8 @@</div>
<div class="sbs-row sbs-ctx">    T_IndexScan,</div>
<div class="sbs-row sbs-ctx">    T_NestLoop,</div>
<div class="sbs-row sbs-ctx">    T_Sort,</div>
<div class="sbs-row sbs-del">    T_Projection</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">} PlanTag;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 查询执行计划</div>
<div class="sbs-hunk">@@ -111,6 +112,16 @@</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 保存子计划和最终列顺序，执行时根据子记录布局取字段。</div>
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
<div class="sbs-row sbs-ctx">class ProjectionPlan : public Plan</div>
<div class="sbs-row sbs-ctx">{</div>
<div class="sbs-row sbs-ctx">    public:</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/plan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -43,7 +43,8 @@</div>
<div class="sbs-row sbs-ctx">    T_IndexScan,</div>
<div class="sbs-row sbs-ctx">    T_NestLoop,</div>
<div class="sbs-row sbs-ctx">    T_Sort,</div>
<div class="sbs-row sbs-add">    T_Projection,</div>
<div class="sbs-row sbs-add">    T_Filter</div>
<div class="sbs-row sbs-ctx">} PlanTag;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 查询执行计划</div>
<div class="sbs-hunk">@@ -111,6 +112,16 @@</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 保存子计划和最终列顺序，执行时根据子记录布局取字段。</div>
<div class="sbs-row sbs-add">class FilterPlan : public Plan {</div>
<div class="sbs-row sbs-add">public:</div>
<div class="sbs-row sbs-add">    std::shared_ptr&lt;Plan&gt; subplan_;</div>
<div class="sbs-row sbs-add">    std::vector&lt;Condition&gt; conds_;</div>
<div class="sbs-row sbs-add">    FilterPlan(std::shared_ptr&lt;Plan&gt; subplan, std::vector&lt;Condition&gt; conds)</div>
<div class="sbs-row sbs-add">        : subplan_(std::move(subplan)), conds_(std::move(conds)) {</div>
<div class="sbs-row sbs-add">        tag = T_Filter;</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">};</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-ctx">class ProjectionPlan : public Plan</div>
<div class="sbs-row sbs-ctx">{</div>
<div class="sbs-row sbs-ctx">    public:</div>
</div></div>
</div>
</div>

### `src/optimizer/planner.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/optimizer/planner.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -175,6 +175,17 @@</div>
<div class="sbs-row sbs-ctx">{</div>
<div class="sbs-row sbs-ctx">    auto x = std::dynamic_pointer_cast&lt;ast::SelectStmt&gt;(query-&gt;parse);</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::string&gt; tables = query-&gt;tables;</div>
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
<div class="sbs-row sbs-ctx">    // // Scan table , 生成表算子列表tab_nodes</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;Plan&gt;&gt; table_scan_executors(tables.size());</div>
<div class="sbs-row sbs-ctx">    for (size_t i = 0; i &lt; tables.size(); i++) {</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/planner.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -175,6 +175,17 @@</div>
<div class="sbs-row sbs-ctx">{</div>
<div class="sbs-row sbs-ctx">    auto x = std::dynamic_pointer_cast&lt;ast::SelectStmt&gt;(query-&gt;parse);</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::string&gt; tables = query-&gt;tables;</div>
<div class="sbs-row sbs-add">    if (query-&gt;outer_join_type &amp;&amp; tables.size() == 2) {</div>
<div class="sbs-row sbs-add">        auto left = std::make_shared&lt;ScanPlan&gt;(T_SeqScan, sm_manager_, tables[0], std::vector&lt;Condition&gt;{}, std::vector&lt;std::string&gt;{});</div>
<div class="sbs-row sbs-add">        auto right = std::make_shared&lt;ScanPlan&gt;(T_SeqScan, sm_manager_, tables[1], std::vector&lt;Condition&gt;{}, std::vector&lt;std::string&gt;{});</div>
<div class="sbs-row sbs-add">        auto join = std::make_shared&lt;JoinPlan&gt;(T_NestLoop, std::move(left), std::move(right), query-&gt;join_on_conds);</div>
<div class="sbs-row sbs-add">        join-&gt;type = *query-&gt;outer_join_type;</div>
<div class="sbs-row sbs-add">        std::shared_ptr&lt;Plan&gt; root = join;</div>
<div class="sbs-row sbs-add">        if (!query-&gt;conds.empty()) {</div>
<div class="sbs-row sbs-add">            root = std::make_shared&lt;FilterPlan&gt;(std::move(root), query-&gt;conds);</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        return root;</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">    // // Scan table , 生成表算子列表tab_nodes</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;Plan&gt;&gt; table_scan_executors(tables.size());</div>
<div class="sbs-row sbs-ctx">    for (size_t i = 0; i &lt; tables.size(); i++) {</div>
</div></div>
</div>
</div>

### `src/portal.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/portal.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -17,6 +17,7 @@</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_abstract.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_aggregate.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_nestedloop_join.h"</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_projection.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_seq_scan.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_index_scan.h"</div>
<div class="sbs-hunk">@@ -191,10 +192,15 @@</div>
<div class="sbs-row sbs-ctx">                    sm_manager_, x-&gt;tab_name_, x-&gt;conds_, x-&gt;index_col_names_, context);</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-del">        } else if (auto x = std::dynamic_pointer_cast&lt;JoinPlan&gt;(plan)) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            // 4. 连接计划 -&gt; 嵌套循环连接算子：分别递归造出左右两个子算子，再组装成 Join 算子</div>
<div class="sbs-row sbs-ctx">            std::unique_ptr&lt;AbstractExecutor&gt; left = convert_plan_executor(x-&gt;left_, context);</div>
<div class="sbs-row sbs-ctx">            std::unique_ptr&lt;AbstractExecutor&gt; right = convert_plan_executor(x-&gt;right_, context);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            std::unique_ptr&lt;AbstractExecutor&gt; join = std::make_unique&lt;NestedLoopJoinExecutor&gt;(</div>
<div class="sbs-row sbs-ctx">                std::move(left),</div>
<div class="sbs-row sbs-ctx">                std::move(right),</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/portal.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -17,6 +17,7 @@</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_abstract.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_aggregate.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_nestedloop_join.h"</div>
<div class="sbs-row sbs-add">#include "execution/executor_outer_join.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_projection.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_seq_scan.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_index_scan.h"</div>
<div class="sbs-hunk">@@ -191,10 +192,15 @@</div>
<div class="sbs-row sbs-ctx">                    sm_manager_, x-&gt;tab_name_, x-&gt;conds_, x-&gt;index_col_names_, context);</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">        } else if (auto x = std::dynamic_pointer_cast&lt;FilterPlan&gt;(plan)) {</div>
<div class="sbs-row sbs-add">            return std::make_unique&lt;FilterExecutor&gt;(convert_plan_executor(x-&gt;subplan_, context), x-&gt;conds_);</div>
<div class="sbs-row sbs-add">        } else if(auto x = std::dynamic_pointer_cast&lt;JoinPlan&gt;(plan)) {</div>
<div class="sbs-row sbs-ctx">            // 4. 连接计划 -&gt; 嵌套循环连接算子：分别递归造出左右两个子算子，再组装成 Join 算子</div>
<div class="sbs-row sbs-ctx">            std::unique_ptr&lt;AbstractExecutor&gt; left = convert_plan_executor(x-&gt;left_, context);</div>
<div class="sbs-row sbs-ctx">            std::unique_ptr&lt;AbstractExecutor&gt; right = convert_plan_executor(x-&gt;right_, context);</div>
<div class="sbs-row sbs-add">            if (x-&gt;type == LEFT_JOIN || x-&gt;type == RIGHT_JOIN) {</div>
<div class="sbs-row sbs-add">                return std::make_unique&lt;OuterJoinExecutor&gt;(std::move(left), std::move(right), x-&gt;conds_, x-&gt;type);</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-ctx">            std::unique_ptr&lt;AbstractExecutor&gt; join = std::make_unique&lt;NestedLoopJoinExecutor&gt;(</div>
<div class="sbs-row sbs-ctx">                std::move(left),</div>
<div class="sbs-row sbs-ctx">                std::move(right),</div>
</div></div>
</div>
</div>

### `src/execution/executor_projection.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/executor_projection.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -70,6 +70,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 根据子算子的游标状态判断投影结果是否结束。</div>
<div class="sbs-row sbs-ctx">    bool is_end() const override { return prev_-&gt;is_end(); }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 返回所选字段组成的输出记录长度。</div>
<div class="sbs-row sbs-ctx">    size_t tupleLen() const override { return len_; }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/executor_projection.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -70,6 +70,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 根据子算子的游标状态判断投影结果是否结束。</div>
<div class="sbs-row sbs-ctx">    bool is_end() const override { return prev_-&gt;is_end(); }</div>
<div class="sbs-row sbs-add">    bool is_null(size_t column) const override { return prev_-&gt;is_null(sel_idxs_[column]); }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 返回所选字段组成的输出记录长度。</div>
<div class="sbs-row sbs-ctx">    size_t tupleLen() const override { return len_; }</div>
</div></div>
</div>
</div>

### `src/execution/execution_sort.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/execution_sort.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -36,6 +36,7 @@</div>
<div class="sbs-row sbs-ctx">    std::optional&lt;size_t&gt; limit_;</div>
<div class="sbs-row sbs-ctx">    size_t emitted_ = 0;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::unique_ptr&lt;RmRecord&gt;&gt; memory_;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;File&gt; runs_;</div>
<div class="sbs-row sbs-ctx">    std::priority_queue&lt;RunRow, std::vector&lt;RunRow&gt;, MergeOrder&gt; merge_{MergeOrder{this}};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -96,9 +97,21 @@</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    void sort_memory() {</div>
<div class="sbs-row sbs-del">        std::stable_sort(memory_.begin(), memory_.end(), [this](const auto&amp; a, const auto&amp; b) {</div>
<div class="sbs-row sbs-del">            return compare(*a, *b) &lt; 0;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        });</div>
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
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    void spill() {</div>
<div class="sbs-hunk">@@ -108,6 +121,7 @@</div>
<div class="sbs-row sbs-ctx">            write_row(run.get(), *row);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        memory_.clear();</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        runs_.push_back(std::move(run));</div>
<div class="sbs-row sbs-ctx">        if (runs_.size() == 64) {</div>
<div class="sbs-row sbs-ctx">            merge_runs();</div>
<div class="sbs-hunk">@@ -125,6 +139,7 @@</div>
<div class="sbs-row sbs-ctx">    void beginTuple() override {</div>
<div class="sbs-row sbs-ctx">        emitted_ = 0;</div>
<div class="sbs-row sbs-ctx">        memory_.clear();</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        while (!merge_.empty()) {</div>
<div class="sbs-row sbs-ctx">            merge_.pop();</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-hunk">@@ -140,6 +155,9 @@</div>
<div class="sbs-row sbs-ctx">        const size_t max_rows = std::max&lt;size_t&gt;(1, 8 * 1024 * 1024 / (tupleLen() + sizeof(RmRecord) + sizeof(void*)));</div>
<div class="sbs-row sbs-ctx">        for (; !child_-&gt;is_end(); child_-&gt;nextTuple()) {</div>
<div class="sbs-row sbs-ctx">            memory_.push_back(child_-&gt;Next());</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            if (memory_.size() == max_rows) {</div>
<div class="sbs-row sbs-ctx">                spill();</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-hunk">@@ -190,7 +208,14 @@</div>
<div class="sbs-row sbs-ctx">        return std::make_unique&lt;RmRecord&gt;(runs_.empty() ? *memory_[emitted_] : *merge_.top().row);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-del">    bool is_null(size_t column) const override { return keys_.empty() &amp;&amp; child_-&gt;is_null(column); }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    size_t tupleLen() const override { return child_-&gt;tupleLen(); }</div>
<div class="sbs-row sbs-ctx">    const std::vector&lt;ColMeta&gt;&amp; cols() const override { return child_-&gt;cols(); }</div>
<div class="sbs-row sbs-ctx">    Rid &amp;rid() override { return _abstract_rid; }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/execution_sort.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -36,6 +36,7 @@</div>
<div class="sbs-row sbs-ctx">    std::optional&lt;size_t&gt; limit_;</div>
<div class="sbs-row sbs-ctx">    size_t emitted_ = 0;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::unique_ptr&lt;RmRecord&gt;&gt; memory_;</div>
<div class="sbs-row sbs-add">    std::vector&lt;std::vector&lt;bool&gt;&gt; memory_nulls_;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;File&gt; runs_;</div>
<div class="sbs-row sbs-ctx">    std::priority_queue&lt;RunRow, std::vector&lt;RunRow&gt;, MergeOrder&gt; merge_{MergeOrder{this}};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -96,9 +97,21 @@</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    void sort_memory() {</div>
<div class="sbs-row sbs-add">        std::vector&lt;size_t&gt; order(memory_.size());</div>
<div class="sbs-row sbs-add">        for (size_t i = 0; i &lt; order.size(); ++i) order[i] = i;</div>
<div class="sbs-row sbs-add">        std::stable_sort(order.begin(), order.end(), [this](size_t a, size_t b) {</div>
<div class="sbs-row sbs-add">            return compare(*memory_[a], *memory_[b]) &lt; 0;</div>
<div class="sbs-row sbs-ctx">        });</div>
<div class="sbs-row sbs-add">        std::vector&lt;std::unique_ptr&lt;RmRecord&gt;&gt; sorted_m;</div>
<div class="sbs-row sbs-add">        std::vector&lt;std::vector&lt;bool&gt;&gt; sorted_n;</div>
<div class="sbs-row sbs-add">        sorted_m.reserve(order.size());</div>
<div class="sbs-row sbs-add">        sorted_n.reserve(order.size());</div>
<div class="sbs-row sbs-add">        for (size_t idx : order) {</div>
<div class="sbs-row sbs-add">            sorted_m.push_back(std::move(memory_[idx]));</div>
<div class="sbs-row sbs-add">            sorted_n.push_back(std::move(memory_nulls_[idx]));</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        memory_.swap(sorted_m);</div>
<div class="sbs-row sbs-add">        memory_nulls_.swap(sorted_n);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    void spill() {</div>
<div class="sbs-hunk">@@ -108,6 +121,7 @@</div>
<div class="sbs-row sbs-ctx">            write_row(run.get(), *row);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        memory_.clear();</div>
<div class="sbs-row sbs-add">        memory_nulls_.clear();</div>
<div class="sbs-row sbs-ctx">        runs_.push_back(std::move(run));</div>
<div class="sbs-row sbs-ctx">        if (runs_.size() == 64) {</div>
<div class="sbs-row sbs-ctx">            merge_runs();</div>
<div class="sbs-hunk">@@ -125,6 +139,7 @@</div>
<div class="sbs-row sbs-ctx">    void beginTuple() override {</div>
<div class="sbs-row sbs-ctx">        emitted_ = 0;</div>
<div class="sbs-row sbs-ctx">        memory_.clear();</div>
<div class="sbs-row sbs-add">        memory_nulls_.clear();</div>
<div class="sbs-row sbs-ctx">        while (!merge_.empty()) {</div>
<div class="sbs-row sbs-ctx">            merge_.pop();</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-hunk">@@ -140,6 +155,9 @@</div>
<div class="sbs-row sbs-ctx">        const size_t max_rows = std::max&lt;size_t&gt;(1, 8 * 1024 * 1024 / (tupleLen() + sizeof(RmRecord) + sizeof(void*)));</div>
<div class="sbs-row sbs-ctx">        for (; !child_-&gt;is_end(); child_-&gt;nextTuple()) {</div>
<div class="sbs-row sbs-ctx">            memory_.push_back(child_-&gt;Next());</div>
<div class="sbs-row sbs-add">            std::vector&lt;bool&gt; nf(child_-&gt;cols().size(), false);</div>
<div class="sbs-row sbs-add">            for (size_t i = 0; i &lt; nf.size(); ++i) nf[i] = child_-&gt;is_null(i);</div>
<div class="sbs-row sbs-add">            memory_nulls_.push_back(std::move(nf));</div>
<div class="sbs-row sbs-ctx">            if (memory_.size() == max_rows) {</div>
<div class="sbs-row sbs-ctx">                spill();</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-hunk">@@ -190,7 +208,14 @@</div>
<div class="sbs-row sbs-ctx">        return std::make_unique&lt;RmRecord&gt;(runs_.empty() ? *memory_[emitted_] : *merge_.top().row);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">    bool is_null(size_t column) const override {</div>
<div class="sbs-row sbs-add">        if (is_end()) return false;</div>
<div class="sbs-row sbs-add">        if (keys_.empty()) return child_-&gt;is_null(column);</div>
<div class="sbs-row sbs-add">        if (runs_.empty() &amp;&amp; emitted_ &lt; memory_nulls_.size() &amp;&amp; column &lt; memory_nulls_[emitted_].size()) {</div>
<div class="sbs-row sbs-add">            return memory_nulls_[emitted_][column];</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        return false;</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">    size_t tupleLen() const override { return child_-&gt;tupleLen(); }</div>
<div class="sbs-row sbs-ctx">    const std::vector&lt;ColMeta&gt;&amp; cols() const override { return child_-&gt;cols(); }</div>
<div class="sbs-row sbs-ctx">    Rid &amp;rid() override { return _abstract_rid; }</div>
</div></div>
</div>
</div>

### `src/execution/executor_outer_join.h` （新增文件）

<div class="sbs-diff sbs-single">
<div class="sbs-pane sbs-right">
<div class="sbs-head">新增文件 <code>src/execution/executor_outer_join.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -0,0 +1,149 @@</div>
<div class="sbs-row sbs-add">#pragma once</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">#include &lt;cstring&gt;</div>
<div class="sbs-row sbs-add">#include &lt;memory&gt;</div>
<div class="sbs-row sbs-add">#include &lt;vector&gt;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">#include "executor_abstract.h"</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">class OuterJoinExecutor : public AbstractExecutor {</div>
<div class="sbs-row sbs-add">    std::unique_ptr&lt;AbstractExecutor&gt; left_;</div>
<div class="sbs-row sbs-add">    std::unique_ptr&lt;AbstractExecutor&gt; right_;</div>
<div class="sbs-row sbs-add">    std::vector&lt;Condition&gt; on_conds_;</div>
<div class="sbs-row sbs-add">    JoinType type_;</div>
<div class="sbs-row sbs-add">    std::vector&lt;ColMeta&gt; cols_;</div>
<div class="sbs-row sbs-add">    std::vector&lt;std::unique_ptr&lt;RmRecord&gt;&gt; out_rows_;</div>
<div class="sbs-row sbs-add">    std::vector&lt;std::vector&lt;bool&gt;&gt; out_nulls_;</div>
<div class="sbs-row sbs-add">    size_t pos_ = 0;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">public:</div>
<div class="sbs-row sbs-add">    OuterJoinExecutor(std::unique_ptr&lt;AbstractExecutor&gt; left,</div>
<div class="sbs-row sbs-add">                      std::unique_ptr&lt;AbstractExecutor&gt; right,</div>
<div class="sbs-row sbs-add">                      std::vector&lt;Condition&gt; on_conds, JoinType type)</div>
<div class="sbs-row sbs-add">        : left_(std::move(left)), right_(std::move(right)),</div>
<div class="sbs-row sbs-add">          on_conds_(std::move(on_conds)), type_(type) {</div>
<div class="sbs-row sbs-add">        cols_ = left_-&gt;cols();</div>
<div class="sbs-row sbs-add">        for (auto c : right_-&gt;cols()) {</div>
<div class="sbs-row sbs-add">            c.offset += static_cast&lt;int&gt;(left_-&gt;tupleLen());</div>
<div class="sbs-row sbs-add">            cols_.push_back(std::move(c));</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    void beginTuple() override {</div>
<div class="sbs-row sbs-add">        out_rows_.clear();</div>
<div class="sbs-row sbs-add">        out_nulls_.clear();</div>
<div class="sbs-row sbs-add">        pos_ = 0;</div>
<div class="sbs-row sbs-add">        const size_t llen = left_-&gt;tupleLen();</div>
<div class="sbs-row sbs-add">        const size_t rlen = right_-&gt;tupleLen();</div>
<div class="sbs-row sbs-add">        const size_t lc = left_-&gt;cols().size();</div>
<div class="sbs-row sbs-add">        const size_t rc = right_-&gt;cols().size();</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">        std::vector&lt;std::unique_ptr&lt;RmRecord&gt;&gt; lrows, rrows;</div>
<div class="sbs-row sbs-add">        for (left_-&gt;beginTuple(); !left_-&gt;is_end(); left_-&gt;nextTuple()) lrows.push_back(left_-&gt;Next());</div>
<div class="sbs-row sbs-add">        for (right_-&gt;beginTuple(); !right_-&gt;is_end(); right_-&gt;nextTuple()) rrows.push_back(right_-&gt;Next());</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">        auto make_pair_row = [&amp;](const RmRecord* l, const RmRecord* r) {</div>
<div class="sbs-row sbs-add">            auto rec = std::make_unique&lt;RmRecord&gt;(llen + rlen);</div>
<div class="sbs-row sbs-add">            std::memset(rec-&gt;data, 0, llen + rlen);</div>
<div class="sbs-row sbs-add">            if (l) std::memcpy(rec-&gt;data, l-&gt;data, llen);</div>
<div class="sbs-row sbs-add">            if (r) std::memcpy(rec-&gt;data + llen, r-&gt;data, rlen);</div>
<div class="sbs-row sbs-add">            std::vector&lt;bool&gt; nf(lc + rc, false);</div>
<div class="sbs-row sbs-add">            if (!l) for (size_t i = 0; i &lt; lc; ++i) nf[i] = true;</div>
<div class="sbs-row sbs-add">            if (!r) for (size_t i = 0; i &lt; rc; ++i) nf[lc + i] = true;</div>
<div class="sbs-row sbs-add">            out_rows_.push_back(std::move(rec));</div>
<div class="sbs-row sbs-add">            out_nulls_.push_back(std::move(nf));</div>
<div class="sbs-row sbs-add">        };</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">        if (type_ == LEFT_JOIN) {</div>
<div class="sbs-row sbs-add">            for (const auto&amp; l : lrows) {</div>
<div class="sbs-row sbs-add">                bool matched = false;</div>
<div class="sbs-row sbs-add">                for (const auto&amp; r : rrows) {</div>
<div class="sbs-row sbs-add">                    RmRecord cand(llen + rlen);</div>
<div class="sbs-row sbs-add">                    std::memcpy(cand.data, l-&gt;data, llen);</div>
<div class="sbs-row sbs-add">                    std::memcpy(cand.data + llen, r-&gt;data, rlen);</div>
<div class="sbs-row sbs-add">                    if (matches_conditions(cand, cols_, on_conds_)) {</div>
<div class="sbs-row sbs-add">                        make_pair_row(l.get(), r.get());</div>
<div class="sbs-row sbs-add">                        matched = true;</div>
<div class="sbs-row sbs-add">                    }</div>
<div class="sbs-row sbs-add">                }</div>
<div class="sbs-row sbs-add">                if (!matched) make_pair_row(l.get(), nullptr);</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">        } else {</div>
<div class="sbs-row sbs-add">            for (const auto&amp; r : rrows) {</div>
<div class="sbs-row sbs-add">                bool matched = false;</div>
<div class="sbs-row sbs-add">                for (const auto&amp; l : lrows) {</div>
<div class="sbs-row sbs-add">                    RmRecord cand(llen + rlen);</div>
<div class="sbs-row sbs-add">                    std::memcpy(cand.data, l-&gt;data, llen);</div>
<div class="sbs-row sbs-add">                    std::memcpy(cand.data + llen, r-&gt;data, rlen);</div>
<div class="sbs-row sbs-add">                    if (matches_conditions(cand, cols_, on_conds_)) {</div>
<div class="sbs-row sbs-add">                        make_pair_row(l.get(), r.get());</div>
<div class="sbs-row sbs-add">                        matched = true;</div>
<div class="sbs-row sbs-add">                    }</div>
<div class="sbs-row sbs-add">                }</div>
<div class="sbs-row sbs-add">                if (!matched) make_pair_row(nullptr, r.get());</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    void nextTuple() override {</div>
<div class="sbs-row sbs-add">        if (pos_ &lt; out_rows_.size()) ++pos_;</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    bool is_end() const override { return pos_ &gt;= out_rows_.size(); }</div>
<div class="sbs-row sbs-add">    bool is_null(size_t column) const override {</div>
<div class="sbs-row sbs-add">        return !is_end() &amp;&amp; column &lt; out_nulls_[pos_].size() &amp;&amp; out_nulls_[pos_][column];</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    size_t tupleLen() const override { return left_-&gt;tupleLen() + right_-&gt;tupleLen(); }</div>
<div class="sbs-row sbs-add">    const std::vector&lt;ColMeta&gt;&amp; cols() const override { return cols_; }</div>
<div class="sbs-row sbs-add">    std::unique_ptr&lt;RmRecord&gt; Next() override {</div>
<div class="sbs-row sbs-add">        return is_end() ? nullptr : std::make_unique&lt;RmRecord&gt;(*out_rows_[pos_]);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    Rid&amp; rid() override { return _abstract_rid; }</div>
<div class="sbs-row sbs-add">};</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">class FilterExecutor : public AbstractExecutor {</div>
<div class="sbs-row sbs-add">    std::unique_ptr&lt;AbstractExecutor&gt; child_;</div>
<div class="sbs-row sbs-add">    std::vector&lt;Condition&gt; conds_;</div>
<div class="sbs-row sbs-add">    std::unique_ptr&lt;RmRecord&gt; cur_;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    void find_next() {</div>
<div class="sbs-row sbs-add">        cur_.reset();</div>
<div class="sbs-row sbs-add">        while (!child_-&gt;is_end()) {</div>
<div class="sbs-row sbs-add">            auto r = child_-&gt;Next();</div>
<div class="sbs-row sbs-add">            bool ok = true;</div>
<div class="sbs-row sbs-add">            for (const auto&amp; c : conds_) {</div>
<div class="sbs-row sbs-add">                auto lit = get_col(child_-&gt;cols(), c.lhs_col);</div>
<div class="sbs-row sbs-add">                if (child_-&gt;is_null(static_cast&lt;size_t&gt;(lit - child_-&gt;cols().begin()))) {</div>
<div class="sbs-row sbs-add">                    ok = false;</div>
<div class="sbs-row sbs-add">                    break;</div>
<div class="sbs-row sbs-add">                }</div>
<div class="sbs-row sbs-add">                if (!c.is_rhs_val) {</div>
<div class="sbs-row sbs-add">                    auto rit = get_col(child_-&gt;cols(), c.rhs_col);</div>
<div class="sbs-row sbs-add">                    if (child_-&gt;is_null(static_cast&lt;size_t&gt;(rit - child_-&gt;cols().begin()))) {</div>
<div class="sbs-row sbs-add">                        ok = false;</div>
<div class="sbs-row sbs-add">                        break;</div>
<div class="sbs-row sbs-add">                    }</div>
<div class="sbs-row sbs-add">                }</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            if (ok &amp;&amp; matches_conditions(*r, child_-&gt;cols(), conds_)) {</div>
<div class="sbs-row sbs-add">                cur_ = std::move(r);</div>
<div class="sbs-row sbs-add">                return;</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            child_-&gt;nextTuple();</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">public:</div>
<div class="sbs-row sbs-add">    FilterExecutor(std::unique_ptr&lt;AbstractExecutor&gt; child, std::vector&lt;Condition&gt; conds)</div>
<div class="sbs-row sbs-add">        : child_(std::move(child)), conds_(std::move(conds)) {}</div>
<div class="sbs-row sbs-add">    void beginTuple() override { child_-&gt;beginTuple(); find_next(); }</div>
<div class="sbs-row sbs-add">    void nextTuple() override { if (!is_end()) { child_-&gt;nextTuple(); find_next(); } }</div>
<div class="sbs-row sbs-add">    bool is_end() const override { return cur_ == nullptr; }</div>
<div class="sbs-row sbs-add">    bool is_null(size_t column) const override { return child_-&gt;is_null(column); }</div>
<div class="sbs-row sbs-add">    size_t tupleLen() const override { return child_-&gt;tupleLen(); }</div>
<div class="sbs-row sbs-add">    const std::vector&lt;ColMeta&gt;&amp; cols() const override { return child_-&gt;cols(); }</div>
<div class="sbs-row sbs-add">    std::unique_ptr&lt;RmRecord&gt; Next() override {</div>
<div class="sbs-row sbs-add">        return is_end() ? nullptr : std::make_unique&lt;RmRecord&gt;(*cur_);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    Rid&amp; rid() override { return child_-&gt;rid(); }</div>
<div class="sbs-row sbs-add">};</div>
</div></div>
</div>
</div>

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table l(id int, lv int);
create table r(id int, rv int);
insert into l values(1, 10);
insert into l values(2, 20);
insert into r values(2, 200);
insert into r values(3, 300);
select l.id, rv from l left join r on l.id = r.id order by l.id;
select l.id, rv from l left outer join r on l.id = r.id order by l.id;
select l.id, rv from l right join r on l.id = r.id order by r.id;
select l.id, rv from l right outer join r on l.id = r.id order by r.id;
```

**结果核对（output.txt 增量）**

```text
--- 第 7 条 ---
| id | rv |
| 1 | NULL |
| 2 | 200 |
--- 第 8 条 ---
| id | rv |
| 1 | NULL |
| 2 | 200 |
--- 第 9 条 ---
| id | rv |
| 2 | 200 |
| NULL | 300 |
--- 第 10 条 ---
| id | rv |
| 2 | 200 |
| NULL | 300 |
```

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：54 UNION 与 UNION ALL](./54_UNION_与_UNION_ALL.md) | [下一篇：56 JOIN USING 同名列连接 →](./56_JOIN_USING_同名列连接.md)
