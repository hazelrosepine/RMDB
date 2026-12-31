# 21 GROUP BY、HAVING 与分组聚合

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：20 COUNT、SUM、AVG 内部去重](./20_COUNT_SUM_AVG_内部去重.md) | [下一篇：22 SELECT TOP 与 FETCH FIRST →](./22_SELECT_TOP_与_FETCH_FIRST.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 2 章 · 聚合、排序和去重 |
| 补丁编号与难度 | `29.patch` （高频 · 难） |
| SQL 写法 | `SELECT ... FROM ... GROUP BY ... HAVING ...` |
| 验收记录 | 7 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：分组列决定哪些记录需要共享聚合状态。
- **代码变更**：以分组字段组成哈希键，为每组创建一份状态。HAVING 可引用输出别名。
- **实现范围**：HAVING 使用已选分组列或聚合别名。分组后的 ORDER BY 使用输出列名。

## 代码文件修改顺序

1. `src/parser/lex.l`。识别 `GROUP` 和 `HAVING`，供分组与分组过滤语法使用。
2. `src/parser/yacc.y`。解析可混排的普通列和聚合目标以及 GROUP BY、HAVING 子句，保留选择项次序。
3. `src/parser/ast.h`。定义统一的选择项，保存分组列与 HAVING 谓词，并用分组键枚举表示分组列输出。
4. `src/analyze/analyze.h`。在分析结果保存已绑定的分组列，并提供按输出列元数据绑定 HAVING 的接口。
5. `src/analyze/analyze.cpp`。解析分组列及其别名，校验非聚合输出属于分组键，并按 SELECT 顺序生成输出规格。
6. `src/optimizer/plan.h`。为聚合计划附带分组键和 HAVING 表达式，以便按聚合输出绑定过滤条件。
7. `src/optimizer/planner.cpp`。把分组和 HAVING 交给聚合计划，并在聚合结果上安排后续排序和分页。
8. `src/portal.h`。先构造分组聚合算子，再按它的输出列绑定 HAVING，并接上过滤算子。
9. `src/execution/executor_aggregate.h`。按分组字段建立哈希键，为每组维护各聚合项状态并逐组返回结果。

## 完整代码 Diff

### `src/parser/lex.l`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -95,6 +95,8 @@</div>
<div class="sbs-row sbs-ctx">"UPDATE" { return UPDATE; /* 更新记录。 */ }</div>
<div class="sbs-row sbs-ctx">"SET" { return SET; /* 引出 UPDATE 的赋值项。 */ }</div>
<div class="sbs-row sbs-ctx">"SELECT" { return SELECT; /* 查询数据。 */ }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">"COUNT" { return COUNT; /* 计数聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"MIN" { return MIN; /* 最小值聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"MAX" { return MAX; /* 最大值聚合函数。 */ }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -95,6 +95,8 @@</div>
<div class="sbs-row sbs-ctx">"UPDATE" { return UPDATE; /* 更新记录。 */ }</div>
<div class="sbs-row sbs-ctx">"SET" { return SET; /* 引出 UPDATE 的赋值项。 */ }</div>
<div class="sbs-row sbs-ctx">"SELECT" { return SELECT; /* 查询数据。 */ }</div>
<div class="sbs-row sbs-add">"GROUP" { return GROUP; }</div>
<div class="sbs-row sbs-add">"HAVING" { return HAVING; }</div>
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
<div class="sbs-hunk">@@ -33,6 +33,7 @@</div>
<div class="sbs-row sbs-ctx">%token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY</div>
<div class="sbs-row sbs-ctx">WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。</div>
<div class="sbs-hunk">@@ -53,7 +54,7 @@</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_str&gt; tbName colName</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_strs&gt; tableList colNameList</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_col&gt; col</div>
<div class="sbs-row sbs-del">%type &lt;sv_cols&gt; colList selector</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_set_clause&gt; setClause</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_set_clauses&gt; setClauses</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_cond&gt; condition</div>
<div class="sbs-hunk">@@ -64,7 +65,9 @@</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_orderby_dir&gt; opt_asc_desc</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_aggregate_kind&gt; aggregateFunction</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_aggregate&gt; aggregateExpr</div>
<div class="sbs-row sbs-del">%type &lt;sv_aggregates&gt; aggregates</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_col&gt; aggregateArg</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_str&gt; optAlias</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -189,24 +192,52 @@</div>
<div class="sbs-row sbs-ctx">        // 保留目标表、SET 赋值列表及可选的筛选条件。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;UpdateStmt&gt;($2, $4, $5);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-del">    |   SELECT selector FROM tableList optWhereClause opt_order_clause opt_limit</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 普通 SELECT 保存输出列、来源表、过滤、排序和行数上限。</div>
<div class="sbs-row sbs-del">        $$ = std::make_shared&lt;SelectStmt&gt;($2, $4, $5, $6, $7);</div>
<div class="sbs-row sbs-del">    }</div>
<div class="sbs-row sbs-del">    |   SELECT aggregates FROM tableList optWhereClause opt_order_clause opt_limit</div>
<div class="sbs-row sbs-del">    {</div>
<div class="sbs-row sbs-del">        // 聚合 SELECT 将结果项存入 aggregates，普通输出列列表留空。</div>
<div class="sbs-row sbs-del">        auto stmt = std::make_shared&lt;SelectStmt&gt;(std::vector&lt;std::shared_ptr&lt;Col&gt;&gt;{}, $4, $5, $6, $7);</div>
<div class="sbs-row sbs-del">        stmt-&gt;aggregates = $2;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        $$ = std::move(stmt);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 按 SQL 次序收集一个或多个逗号分隔的聚合表达式。 */</div>
<div class="sbs-row sbs-del">aggregates:</div>
<div class="sbs-row sbs-del">        aggregateExpr { $$ = {$1}; }</div>
<div class="sbs-row sbs-del">    |   aggregates ',' aggregateExpr { $$.push_back($3); }</div>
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
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 组合聚合函数、括号中的参数及可选别名。 */</div>
<div class="sbs-hunk">@@ -368,16 +399,6 @@</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 收集普通 SELECT 中逗号分隔的显式输出列。 */</div>
<div class="sbs-row sbs-del">colList:</div>
<div class="sbs-row sbs-del">        col</div>
<div class="sbs-row sbs-del">    {</div>
<div class="sbs-row sbs-del">        $$ = std::vector&lt;std::shared_ptr&lt;Col&gt;&gt;{$1};</div>
<div class="sbs-row sbs-del">    }</div>
<div class="sbs-row sbs-del">    |   colList ',' col</div>
<div class="sbs-row sbs-del">    {</div>
<div class="sbs-row sbs-del">        $$.push_back($3);</div>
<div class="sbs-row sbs-del">    }</div>
<div class="sbs-row sbs-del">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 把比较符号映射为 AST 中统一使用的 SvCompOp 枚举。 */</div>
<div class="sbs-row sbs-ctx">op:</div>
<div class="sbs-hunk">@@ -437,15 +458,6 @@</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;SetClause&gt;($1, $3);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-del">    ;</div>
<div class="sbs-row sbs-del">&nbsp;</div>
<div class="sbs-row sbs-del">/* 普通 SELECT 可以选择星号或列列表。空列列表代表星号，Analyze 会展开它。 */</div>
<div class="sbs-row sbs-del">selector:</div>
<div class="sbs-row sbs-del">        '*'</div>
<div class="sbs-row sbs-del">    {</div>
<div class="sbs-row sbs-del">        $$ = {};</div>
<div class="sbs-row sbs-del">    }</div>
<div class="sbs-row sbs-del">    |   colList</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 收集 FROM 的来源表。逗号和 JOIN 两种写法都向同一个列表追加表名。 */</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -33,6 +33,7 @@</div>
<div class="sbs-row sbs-ctx">%token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY</div>
<div class="sbs-row sbs-ctx">WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-add">%token GROUP HAVING</div>
<div class="sbs-row sbs-ctx">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。</div>
<div class="sbs-hunk">@@ -53,7 +54,7 @@</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_str&gt; tbName colName</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_strs&gt; tableList colNameList</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_col&gt; col</div>
<div class="sbs-row sbs-add">%type &lt;sv_cols&gt; opt_group groupCols</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_set_clause&gt; setClause</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_set_clauses&gt; setClauses</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_cond&gt; condition</div>
<div class="sbs-hunk">@@ -64,7 +65,9 @@</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_orderby_dir&gt; opt_asc_desc</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_aggregate_kind&gt; aggregateFunction</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_aggregate&gt; aggregateExpr</div>
<div class="sbs-row sbs-add">%type &lt;sv_select_item&gt; target</div>
<div class="sbs-row sbs-add">%type &lt;sv_select_items&gt; targets</div>
<div class="sbs-row sbs-add">%type &lt;sv_conds&gt; opt_having</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_col&gt; aggregateArg</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_str&gt; optAlias</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -189,24 +192,52 @@</div>
<div class="sbs-row sbs-ctx">        // 保留目标表、SET 赋值列表及可选的筛选条件。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;UpdateStmt&gt;($2, $4, $5);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    |   SELECT '*' FROM tableList optWhereClause opt_order_clause opt_limit</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 普通 SELECT 保存输出列、来源表、过滤、排序和行数上限。</div>
<div class="sbs-row sbs-add">        $$  = std::make_shared&lt;SelectStmt&gt;(std::vector&lt;std::shared_ptr&lt;Col&gt;&gt;{}, $4, $5, $6, $7);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    |   SELECT targets FROM tableList optWhereClause opt_group opt_having opt_order_clause opt_limit</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        std::vector&lt;std::shared_ptr&lt;Col&gt;&gt; cols;</div>
<div class="sbs-row sbs-add">        std::vector&lt;AggregateExpr&gt; aggs;</div>
<div class="sbs-row sbs-add">        for (const auto&amp; item : $2) {</div>
<div class="sbs-row sbs-add">            if (item.aggregate) aggs.push_back(*item.aggregate);</div>
<div class="sbs-row sbs-add">            else cols.push_back(item.column);</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        auto stmt = std::make_shared&lt;SelectStmt&gt;(std::move(cols), $4, $5, $8, $9);</div>
<div class="sbs-row sbs-add">        stmt-&gt;items = std::move($2);</div>
<div class="sbs-row sbs-add">        stmt-&gt;aggregates = std::move(aggs);</div>
<div class="sbs-row sbs-add">        stmt-&gt;group = std::move( $6);</div>
<div class="sbs-row sbs-add">        stmt-&gt;having = std::move($7);</div>
<div class="sbs-row sbs-ctx">        $$ = std::move(stmt);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 按 SQL 次序收集一个或多个逗号分隔的聚合表达式。 */</div>
<div class="sbs-row sbs-add">targets:</div>
<div class="sbs-row sbs-add">        target { $$ = {$1}; }</div>
<div class="sbs-row sbs-add">    |   targets ',' target { $$ = std::move($1); $$.push_back(std::move($3)); }</div>
<div class="sbs-row sbs-add">    ;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">target:</div>
<div class="sbs-row sbs-add">        col optAlias { $1-&gt;alias = std::move($2); $$ = {$1, std::nullopt}; }</div>
<div class="sbs-row sbs-add">    |   aggregateExpr { $$ = {nullptr, std::move($1)}; }</div>
<div class="sbs-row sbs-add">    ;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">opt_group:</div>
<div class="sbs-row sbs-add">        %empty { $$ = {}; }</div>
<div class="sbs-row sbs-add">    |   GROUP BY groupCols { $$ = std::move($3); }</div>
<div class="sbs-row sbs-add">    ;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">groupCols:</div>
<div class="sbs-row sbs-add">        col { $$ = {$1}; }</div>
<div class="sbs-row sbs-add">    |   groupCols ',' col { $$ = std::move($1); $$.push_back(std::move($3)); }</div>
<div class="sbs-row sbs-add">    ;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">opt_having:</div>
<div class="sbs-row sbs-add">        %empty { $$ = {}; }</div>
<div class="sbs-row sbs-add">    |   HAVING whereClause { $$ = std::move($2); }</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 组合聚合函数、括号中的参数及可选别名。 */</div>
<div class="sbs-hunk">@@ -368,16 +399,6 @@</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 收集普通 SELECT 中逗号分隔的显式输出列。 */</div>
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
<div class="sbs-row sbs-ctx">/* 把比较符号映射为 AST 中统一使用的 SvCompOp 枚举。 */</div>
<div class="sbs-row sbs-ctx">op:</div>
<div class="sbs-hunk">@@ -437,15 +458,6 @@</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;SetClause&gt;($1, $3);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 收集 FROM 的来源表。逗号和 JOIN 两种写法都向同一个列表追加表名。 */</div>
</div></div>
</div>
</div>

### `src/parser/ast.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -199,6 +199,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 列引用，如 id 或 users.id，由语义分析补全省略的表名。</div>
<div class="sbs-row sbs-ctx">struct Col : public Expr {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::string tab_name;  // 限定列所属的表名。SQL 省略表名前缀时为空字符串。</div>
<div class="sbs-row sbs-ctx">    std::string col_name;  // 被引用的列名。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -285,7 +286,7 @@</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 聚合表达式所调用的函数种类。</div>
<div class="sbs-row sbs-del">enum class AggregateKind {</div>
<div class="sbs-row sbs-ctx">    Count,  // COUNT，统计行数或列值的个数。</div>
<div class="sbs-row sbs-ctx">    Min,  // MIN，取最小值。</div>
<div class="sbs-row sbs-ctx">    Max,  // MAX，取最大值。</div>
<div class="sbs-hunk">@@ -300,7 +301,15 @@</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// SELECT 查询节点，供语义分析和查询计划器使用。</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">struct SelectStmt : public TreeNode {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;AggregateExpr&gt; aggregates;  // 按输出顺序排列的聚合项。普通查询时为空。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;Col&gt;&gt; cols;  // 普通查询的显式输出列。SELECT * 时为空，由语义分析展开，聚合查询也留空。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::string&gt; tabs;  // FROM 里的表名，包含逗号或 JOIN 引入的表。</div>
<div class="sbs-hunk">@@ -358,6 +367,8 @@</div>
<div class="sbs-row sbs-ctx">    std::optional&lt;size_t&gt; sv_limit;  // LIMIT 的行数上限，无值表示省略。</div>
<div class="sbs-row sbs-ctx">    AggregateKind sv_aggregate_kind;  // 聚合函数种类。</div>
<div class="sbs-row sbs-ctx">    AggregateExpr sv_aggregate;  // 一个完整的聚合表达式，包含函数、参数和别名。</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;AggregateExpr&gt; sv_aggregates;  // SELECT 的聚合表达式列表。</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -199,6 +199,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 列引用，如 id 或 users.id，由语义分析补全省略的表名。</div>
<div class="sbs-row sbs-ctx">struct Col : public Expr {</div>
<div class="sbs-row sbs-add">    std::string alias;</div>
<div class="sbs-row sbs-ctx">    std::string tab_name;  // 限定列所属的表名。SQL 省略表名前缀时为空字符串。</div>
<div class="sbs-row sbs-ctx">    std::string col_name;  // 被引用的列名。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -285,7 +286,7 @@</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 聚合表达式所调用的函数种类。</div>
<div class="sbs-row sbs-add">enum class AggregateKind { GroupKey, </div>
<div class="sbs-row sbs-ctx">    Count,  // COUNT，统计行数或列值的个数。</div>
<div class="sbs-row sbs-ctx">    Min,  // MIN，取最小值。</div>
<div class="sbs-row sbs-ctx">    Max,  // MAX，取最大值。</div>
<div class="sbs-hunk">@@ -300,7 +301,15 @@</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// SELECT 查询节点，供语义分析和查询计划器使用。</div>
<div class="sbs-row sbs-add">struct SelectItem {</div>
<div class="sbs-row sbs-add">    std::shared_ptr&lt;Col&gt; column;</div>
<div class="sbs-row sbs-add">    std::optional&lt;AggregateExpr&gt; aggregate;</div>
<div class="sbs-row sbs-add">};</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-ctx">struct SelectStmt : public TreeNode {</div>
<div class="sbs-row sbs-add">    std::vector&lt;SelectItem&gt; items;</div>
<div class="sbs-row sbs-add">    std::vector&lt;std::shared_ptr&lt;Col&gt;&gt; group;</div>
<div class="sbs-row sbs-add">    std::vector&lt;std::shared_ptr&lt;BinaryExpr&gt;&gt; having;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;AggregateExpr&gt; aggregates;  // 按输出顺序排列的聚合项。普通查询时为空。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;Col&gt;&gt; cols;  // 普通查询的显式输出列。SELECT * 时为空，由语义分析展开，聚合查询也留空。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::string&gt; tabs;  // FROM 里的表名，包含逗号或 JOIN 引入的表。</div>
<div class="sbs-hunk">@@ -358,6 +367,8 @@</div>
<div class="sbs-row sbs-ctx">    std::optional&lt;size_t&gt; sv_limit;  // LIMIT 的行数上限，无值表示省略。</div>
<div class="sbs-row sbs-ctx">    AggregateKind sv_aggregate_kind;  // 聚合函数种类。</div>
<div class="sbs-row sbs-ctx">    AggregateExpr sv_aggregate;  // 一个完整的聚合表达式，包含函数、参数和别名。</div>
<div class="sbs-row sbs-add">    SelectItem sv_select_item;</div>
<div class="sbs-row sbs-add">    std::vector&lt;SelectItem&gt; sv_select_items;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;AggregateExpr&gt; sv_aggregates;  // SELECT 的聚合表达式列表。</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
</div></div>
</div>
</div>

### `src/analyze/analyze.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/analyze/analyze.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -36,6 +36,7 @@</div>
<div class="sbs-row sbs-ctx">    // 投影列</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;TabCol&gt; cols;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;AggregateSpec&gt; aggregates;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 表名</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::string&gt; tables;</div>
<div class="sbs-row sbs-ctx">    // update 的set 值</div>
<div class="sbs-hunk">@@ -60,6 +61,13 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 将语法树转换成可规划的 Query，并根据当前表结构验证语句。</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Query&gt; do_analyze(std::shared_ptr&lt;ast::TreeNode&gt; root);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">private:</div>
<div class="sbs-row sbs-ctx">    // 解析列引用，确认列存在且引用无歧义，并补齐省略的表名。</div>
<div class="sbs-hunk">@@ -70,6 +78,7 @@</div>
<div class="sbs-row sbs-ctx">    void get_clause(const std::vector&lt;std::shared_ptr&lt;ast::BinaryExpr&gt;&gt; &amp;sv_conds, std::vector&lt;Condition&gt; &amp;conds);</div>
<div class="sbs-row sbs-ctx">    // 解析条件中的列引用并检查比较两侧的数据类型。</div>
<div class="sbs-row sbs-ctx">    void check_clause(const std::vector&lt;std::string&gt; &amp;tab_names, std::vector&lt;Condition&gt; &amp;conds);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 将语法树中的 SQL 字面量转换为内部 Value。</div>
<div class="sbs-row sbs-ctx">    Value convert_sv_value(const std::shared_ptr&lt;ast::Value&gt; &amp;sv_val);</div>
<div class="sbs-row sbs-ctx">    // 将语法树中的关系运算符转换为内部 CompOp。</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/analyze/analyze.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -36,6 +36,7 @@</div>
<div class="sbs-row sbs-ctx">    // 投影列</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;TabCol&gt; cols;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;AggregateSpec&gt; aggregates;</div>
<div class="sbs-row sbs-add">    std::vector&lt;TabCol&gt; group;</div>
<div class="sbs-row sbs-ctx">    // 表名</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::string&gt; tables;</div>
<div class="sbs-row sbs-ctx">    // update 的set 值</div>
<div class="sbs-hunk">@@ -60,6 +61,13 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 将语法树转换成可规划的 Query，并根据当前表结构验证语句。</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Query&gt; do_analyze(std::shared_ptr&lt;ast::TreeNode&gt; root);</div>
<div class="sbs-row sbs-add">    std::vector&lt;Condition&gt; bind_conditions(const std::vector&lt;ColMeta&gt;&amp; cols,</div>
<div class="sbs-row sbs-add">                                           const std::vector&lt;std::shared_ptr&lt;ast::BinaryExpr&gt;&gt;&amp; exprs) {</div>
<div class="sbs-row sbs-add">        std::vector&lt;Condition&gt; result;</div>
<div class="sbs-row sbs-add">        get_clause(exprs, result);</div>
<div class="sbs-row sbs-add">        check_clause(cols, result);</div>
<div class="sbs-row sbs-add">        return result;</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">private:</div>
<div class="sbs-row sbs-ctx">    // 解析列引用，确认列存在且引用无歧义，并补齐省略的表名。</div>
<div class="sbs-hunk">@@ -70,6 +78,7 @@</div>
<div class="sbs-row sbs-ctx">    void get_clause(const std::vector&lt;std::shared_ptr&lt;ast::BinaryExpr&gt;&gt; &amp;sv_conds, std::vector&lt;Condition&gt; &amp;conds);</div>
<div class="sbs-row sbs-ctx">    // 解析条件中的列引用并检查比较两侧的数据类型。</div>
<div class="sbs-row sbs-ctx">    void check_clause(const std::vector&lt;std::string&gt; &amp;tab_names, std::vector&lt;Condition&gt; &amp;conds);</div>
<div class="sbs-row sbs-add">    void check_clause(const std::vector&lt;ColMeta&gt; &amp;all_cols, std::vector&lt;Condition&gt; &amp;conds);</div>
<div class="sbs-row sbs-ctx">    // 将语法树中的 SQL 字面量转换为内部 Value。</div>
<div class="sbs-row sbs-ctx">    Value convert_sv_value(const std::shared_ptr&lt;ast::Value&gt; &amp;sv_val);</div>
<div class="sbs-row sbs-ctx">    // 将语法树中的关系运算符转换为内部 CompOp。</div>
</div></div>
</div>
</div>

### `src/analyze/analyze.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/analyze/analyze.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -34,8 +34,23 @@</div>
<div class="sbs-row sbs-ctx">        </div>
<div class="sbs-row sbs-ctx">        std::vector&lt;ColMeta&gt; all_cols;</div>
<div class="sbs-row sbs-ctx">        get_all_cols(query-&gt;tables, all_cols);</div>
<div class="sbs-row sbs-del">        if (!x-&gt;aggregates.empty()) {</div>
<div class="sbs-row sbs-del">            for (const auto&amp; expr : x-&gt;aggregates) {</div>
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
<div class="sbs-row sbs-ctx">                AggregateSpec spec{expr.kind, std::nullopt, expr.alias};</div>
<div class="sbs-row sbs-ctx">                if (expr.column != nullptr) {</div>
<div class="sbs-row sbs-ctx">                    // 括号里是具体列,调用 check_column，检查这个列在不在 all_cols 里、有没有歧义，并把省略的表名补全</div>
<div class="sbs-hunk">@@ -47,7 +62,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">                // 如果用户没写 AS 别名</div>
<div class="sbs-row sbs-ctx">                if (spec.name.empty()) {</div>
<div class="sbs-row sbs-del">                    const char* names[] = {"COUNT", "MIN", "MAX", "SUM"};</div>
<div class="sbs-row sbs-ctx">                    const std::string argument = expr.column == nullptr ? "*" :</div>
<div class="sbs-row sbs-ctx">                        (expr.column-&gt;tab_name.empty() ? expr.column-&gt;col_name :</div>
<div class="sbs-row sbs-ctx">                         expr.column-&gt;tab_name + "." + expr.column-&gt;col_name);</div>
<div class="sbs-hunk">@@ -111,19 +126,17 @@</div>
<div class="sbs-row sbs-ctx">TabCol Analyze::check_column(const std::vector&lt;ColMeta&gt; &amp;all_cols, TabCol target) {</div>
<div class="sbs-row sbs-ctx">    if (target.tab_name.empty()) {</div>
<div class="sbs-row sbs-ctx">        // Table name not specified, infer table name from column name</div>
<div class="sbs-row sbs-del">        std::string tab_name;</div>
<div class="sbs-row sbs-ctx">        for (auto &amp;col : all_cols) {</div>
<div class="sbs-row sbs-ctx">            if (col.name == target.col_name) {</div>
<div class="sbs-row sbs-del">                if (!tab_name.empty()) {</div>
<div class="sbs-row sbs-ctx">                    throw AmbiguousColumnError(target.col_name);</div>
<div class="sbs-row sbs-del">                }</div>
<div class="sbs-row sbs-ctx">                tab_name = col.tab_name;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-del">        if (tab_name.empty()) {</div>
<div class="sbs-row sbs-ctx">            throw ColumnNotFoundError(target.col_name);</div>
<div class="sbs-row sbs-del">        }</div>
<div class="sbs-row sbs-del">        target.tab_name = tab_name;</div>
<div class="sbs-row sbs-ctx">    } else {</div>
<div class="sbs-row sbs-ctx">        /** TODO: Make sure target column exists */</div>
<div class="sbs-row sbs-ctx">        </div>
<div class="sbs-hunk">@@ -184,15 +197,19 @@</div>
<div class="sbs-row sbs-ctx">    // auto all_cols = get_all_cols(tab_names);</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;ColMeta&gt; all_cols;</div>
<div class="sbs-row sbs-ctx">    get_all_cols(tab_names, all_cols);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // Get raw values in where clause</div>
<div class="sbs-row sbs-ctx">    for (auto &amp;cond : conds) {</div>
<div class="sbs-row sbs-ctx">        // Infer table name from column name</div>
<div class="sbs-row sbs-ctx">        cond.lhs_col = check_column(all_cols, cond.lhs_col);</div>
<div class="sbs-row sbs-del">        if (!cond.is_rhs_val) {</div>
<div class="sbs-row sbs-ctx">            cond.rhs_col = check_column(all_cols, cond.rhs_col);</div>
<div class="sbs-row sbs-del">        }</div>
<div class="sbs-row sbs-del">        TabMeta &amp;lhs_tab = sm_manager_-&gt;db_.get_table(cond.lhs_col.tab_name);</div>
<div class="sbs-row sbs-del">        auto lhs_col = lhs_tab.get_col(cond.lhs_col.col_name);</div>
<div class="sbs-row sbs-ctx">        ColType lhs_type = lhs_col-&gt;type;</div>
<div class="sbs-row sbs-ctx">        ColType rhs_type;</div>
<div class="sbs-row sbs-ctx">        if (cond.is_rhs_val) {</div>
<div class="sbs-hunk">@@ -203,8 +220,9 @@</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            rhs_type = cond.rhs_val.type;</div>
<div class="sbs-row sbs-ctx">        } else {</div>
<div class="sbs-row sbs-del">            TabMeta &amp;rhs_tab = sm_manager_-&gt;db_.get_table(cond.rhs_col.tab_name);</div>
<div class="sbs-row sbs-del">            auto rhs_col = rhs_tab.get_col(cond.rhs_col.col_name);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            rhs_type = rhs_col-&gt;type;</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        // 允许 INT 与 BIGINT 比较。右侧常量保留自己的类型和字节宽度。</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/analyze/analyze.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -34,8 +34,23 @@</div>
<div class="sbs-row sbs-ctx">        </div>
<div class="sbs-row sbs-ctx">        std::vector&lt;ColMeta&gt; all_cols;</div>
<div class="sbs-row sbs-ctx">        get_all_cols(query-&gt;tables, all_cols);</div>
<div class="sbs-row sbs-add">        for (const auto&amp; col : x-&gt;group) {</div>
<div class="sbs-row sbs-add">            query-&gt;group.push_back(check_column(all_cols, {col-&gt;tab_name, col-&gt;col_name}));</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        if (!x-&gt;having.empty() &amp;&amp; query-&gt;group.empty()) throw RMDBError("HAVING requires GROUP BY");</div>
<div class="sbs-row sbs-add">        if (!x-&gt;aggregates.empty() || !query-&gt;group.empty()) {</div>
<div class="sbs-row sbs-add">            for (const auto&amp; item : x-&gt;items) {</div>
<div class="sbs-row sbs-add">                if (!item.aggregate) {</div>
<div class="sbs-row sbs-add">                    const auto&amp; col = item.column;</div>
<div class="sbs-row sbs-add">                    const auto key = check_column(all_cols, {col-&gt;tab_name, col-&gt;col_name});</div>
<div class="sbs-row sbs-add">                    if (std::find_if(query-&gt;group.begin(), query-&gt;group.end(), [&amp;](const TabCol&amp; g) {</div>
<div class="sbs-row sbs-add">                        return key.tab_name == g.tab_name &amp;&amp; key.col_name == g.col_name;</div>
<div class="sbs-row sbs-add">                    }) == query-&gt;group.end()) throw RMDBError("Selected column is not grouped");</div>
<div class="sbs-row sbs-add">                    query-&gt;aggregates.push_back({ast::AggregateKind::GroupKey, key,</div>
<div class="sbs-row sbs-add">                                                col-&gt;alias.empty() ? col-&gt;col_name : col-&gt;alias});</div>
<div class="sbs-row sbs-add">                    continue;</div>
<div class="sbs-row sbs-add">                }</div>
<div class="sbs-row sbs-add">                const auto&amp; expr = *item.aggregate;</div>
<div class="sbs-row sbs-ctx">                AggregateSpec spec{expr.kind, std::nullopt, expr.alias};</div>
<div class="sbs-row sbs-ctx">                if (expr.column != nullptr) {</div>
<div class="sbs-row sbs-ctx">                    // 括号里是具体列,调用 check_column，检查这个列在不在 all_cols 里、有没有歧义，并把省略的表名补全</div>
<div class="sbs-hunk">@@ -47,7 +62,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">                // 如果用户没写 AS 别名</div>
<div class="sbs-row sbs-ctx">                if (spec.name.empty()) {</div>
<div class="sbs-row sbs-add">                    const char* names[] = {"", "COUNT", "MIN", "MAX", "SUM"};</div>
<div class="sbs-row sbs-ctx">                    const std::string argument = expr.column == nullptr ? "*" :</div>
<div class="sbs-row sbs-ctx">                        (expr.column-&gt;tab_name.empty() ? expr.column-&gt;col_name :</div>
<div class="sbs-row sbs-ctx">                         expr.column-&gt;tab_name + "." + expr.column-&gt;col_name);</div>
<div class="sbs-hunk">@@ -111,19 +126,17 @@</div>
<div class="sbs-row sbs-ctx">TabCol Analyze::check_column(const std::vector&lt;ColMeta&gt; &amp;all_cols, TabCol target) {</div>
<div class="sbs-row sbs-ctx">    if (target.tab_name.empty()) {</div>
<div class="sbs-row sbs-ctx">        // Table name not specified, infer table name from column name</div>
<div class="sbs-row sbs-add">        std::optional&lt;std::string&gt; tab_name;</div>
<div class="sbs-row sbs-ctx">        for (auto &amp;col : all_cols) {</div>
<div class="sbs-row sbs-ctx">            if (col.name == target.col_name) {</div>
<div class="sbs-row sbs-add">                if (tab_name.has_value()) </div>
<div class="sbs-row sbs-ctx">                    throw AmbiguousColumnError(target.col_name);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">                tab_name = col.tab_name;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-add">        if (!tab_name.has_value()) </div>
<div class="sbs-row sbs-ctx">            throw ColumnNotFoundError(target.col_name);</div>
<div class="sbs-row sbs-add">        target.tab_name = * tab_name;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    } else {</div>
<div class="sbs-row sbs-ctx">        /** TODO: Make sure target column exists */</div>
<div class="sbs-row sbs-ctx">        </div>
<div class="sbs-hunk">@@ -184,15 +197,19 @@</div>
<div class="sbs-row sbs-ctx">    // auto all_cols = get_all_cols(tab_names);</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;ColMeta&gt; all_cols;</div>
<div class="sbs-row sbs-ctx">    get_all_cols(tab_names, all_cols);</div>
<div class="sbs-row sbs-add">    check_clause(all_cols, conds);</div>
<div class="sbs-row sbs-add">}</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">void Analyze::check_clause(const std::vector&lt;ColMeta&gt; &amp;all_cols, std::vector&lt;Condition&gt; &amp;conds) {</div>
<div class="sbs-row sbs-ctx">    // Get raw values in where clause</div>
<div class="sbs-row sbs-ctx">    for (auto &amp;cond : conds) {</div>
<div class="sbs-row sbs-ctx">        // Infer table name from column name</div>
<div class="sbs-row sbs-ctx">        cond.lhs_col = check_column(all_cols, cond.lhs_col);</div>
<div class="sbs-row sbs-add">        if (!cond.is_rhs_val) </div>
<div class="sbs-row sbs-ctx">            cond.rhs_col = check_column(all_cols, cond.rhs_col);</div>
<div class="sbs-row sbs-add">        const auto lhs_col = std::find_if(all_cols.begin(), all_cols.end(), [ &amp;](const ColMeta&amp; c) {</div>
<div class="sbs-row sbs-add">            return c.tab_name ==cond.lhs_col.tab_name&amp;&amp; c.name ==cond.lhs_col.col_name;</div>
<div class="sbs-row sbs-add">        });</div>
<div class="sbs-row sbs-ctx">        ColType lhs_type = lhs_col-&gt;type;</div>
<div class="sbs-row sbs-ctx">        ColType rhs_type;</div>
<div class="sbs-row sbs-ctx">        if (cond.is_rhs_val) {</div>
<div class="sbs-hunk">@@ -203,8 +220,9 @@</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            rhs_type = cond.rhs_val.type;</div>
<div class="sbs-row sbs-ctx">        } else {</div>
<div class="sbs-row sbs-add">            const auto rhs_col = std::find_if(all_cols.begin(), all_cols.end(), [ &amp;](const ColMeta&amp; c) {</div>
<div class="sbs-row sbs-add">                return c.tab_name ==cond.rhs_col.tab_name&amp;&amp; c.name ==cond.rhs_col.col_name;</div>
<div class="sbs-row sbs-add">            });</div>
<div class="sbs-row sbs-ctx">            rhs_type = rhs_col-&gt;type;</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        // 允许 INT 与 BIGINT 比较。右侧常量保留自己的类型和字节宽度。</div>
</div></div>
</div>
</div>

### `src/optimizer/plan.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/optimizer/plan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -132,6 +132,8 @@</div>
<div class="sbs-row sbs-ctx">public:</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Plan&gt; subplan_;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;AggregateSpec&gt; aggregates_;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    AggregatePlan(std::shared_ptr&lt;Plan&gt; subplan, std::vector&lt;AggregateSpec&gt; aggregates)</div>
<div class="sbs-row sbs-ctx">        : subplan_(std::move(subplan)), aggregates_(std::move(aggregates)) {</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/plan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -132,6 +132,8 @@</div>
<div class="sbs-row sbs-ctx">public:</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Plan&gt; subplan_;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;AggregateSpec&gt; aggregates_;</div>
<div class="sbs-row sbs-add">    std::vector&lt;TabCol&gt; group_;</div>
<div class="sbs-row sbs-add">    std::vector&lt;std::shared_ptr&lt;ast::BinaryExpr&gt;&gt; having_;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    AggregatePlan(std::shared_ptr&lt;Plan&gt; subplan, std::vector&lt;AggregateSpec&gt; aggregates)</div>
<div class="sbs-row sbs-ctx">        : subplan_(std::move(subplan)), aggregates_(std::move(aggregates)) {</div>
</div></div>
</div>
</div>

### `src/optimizer/planner.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/optimizer/planner.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -327,11 +327,23 @@</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Plan&gt; plannerRoot = physical_optimization(query, context);</div>
<div class="sbs-row sbs-ctx">    if (!query-&gt;aggregates.empty()) {</div>
<div class="sbs-row sbs-ctx">        auto aggregate = std::make_shared&lt;AggregatePlan&gt;(std::move(plannerRoot), std::move(query-&gt;aggregates));</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        const auto stmt = std::dynamic_pointer_cast&lt;ast::SelectStmt&gt;(query-&gt;parse);</div>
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
<div class="sbs-row sbs-ctx">        if (stmt-&gt;limit &amp;&amp; *stmt-&gt;limit == 0) {</div>
<div class="sbs-row sbs-del">            return std::make_shared&lt;SortPlan&gt;(std::move(aggregate), std::vector&lt;SortKey&gt;{}, stmt-&gt;limit);</div>
<div class="sbs-row sbs-del">        }</div>
<div class="sbs-row sbs-del">        return aggregate;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    plannerRoot = std::make_shared&lt;ProjectionPlan&gt;(T_Projection, std::move(plannerRoot), </div>
<div class="sbs-row sbs-ctx">                                                        std::move(sel_cols));</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/planner.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -327,11 +327,23 @@</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Plan&gt; plannerRoot = physical_optimization(query, context);</div>
<div class="sbs-row sbs-ctx">    if (!query-&gt;aggregates.empty()) {</div>
<div class="sbs-row sbs-ctx">        auto aggregate = std::make_shared&lt;AggregatePlan&gt;(std::move(plannerRoot), std::move(query-&gt;aggregates));</div>
<div class="sbs-row sbs-add">        aggregate-&gt;group_ = std::move(query-&gt;group);</div>
<div class="sbs-row sbs-ctx">        const auto stmt = std::dynamic_pointer_cast&lt;ast::SelectStmt&gt;(query-&gt;parse);</div>
<div class="sbs-row sbs-add">        aggregate-&gt;having_ = stmt-&gt;having;</div>
<div class="sbs-row sbs-add">        std::shared_ptr&lt;Plan&gt; res = aggregate;</div>
<div class="sbs-row sbs-add">        std::vector&lt;SortKey&gt; keys;</div>
<div class="sbs-row sbs-add">        for (const auto&amp; o : stmt-&gt;order) {</div>
<div class="sbs-row sbs-add">            const auto match = std::count_if(aggregate-&gt;aggregates_.begin(), aggregate-&gt;aggregates_.end(),</div>
<div class="sbs-row sbs-add">                [&amp;](const auto&amp; s) { return s.name == o-&gt;cols-&gt;col_name; });</div>
<div class="sbs-row sbs-add">            if (match &gt; 1) throw AmbiguousColumnError(o-&gt;cols-&gt;col_name);</div>
<div class="sbs-row sbs-add">            if (match == 1) keys.emplace_back(TabCol{"", o-&gt;cols-&gt;col_name}, o-&gt;orderby_dir == ast::OrderBy_DESC);</div>
<div class="sbs-row sbs-add">            else if (!aggregate-&gt;group_.empty()) throw ColumnNotFoundError(o-&gt;cols-&gt;col_name);</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        if (!keys.empty()) res = std::make_shared&lt;SortPlan&gt;(std::move(res), std::move(keys), std::nullopt);</div>
<div class="sbs-row sbs-ctx">        if (stmt-&gt;limit &amp;&amp; *stmt-&gt;limit == 0) {</div>
<div class="sbs-row sbs-add">            res = std::make_shared&lt;SortPlan&gt;(std::move(res), std::vector&lt;SortKey&gt;{}, stmt-&gt;limit);</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        return res;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    plannerRoot = std::make_shared&lt;ProjectionPlan&gt;(T_Projection, std::move(plannerRoot), </div>
<div class="sbs-row sbs-ctx">                                                        std::move(sel_cols));</div>
</div></div>
</div>
</div>

### `src/portal.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/portal.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -16,6 +16,7 @@</div>
<div class="sbs-row sbs-ctx">#include "optimizer/plan.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_abstract.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_aggregate.h"</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_nestedloop_join.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_projection.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_seq_scan.h"</div>
<div class="sbs-hunk">@@ -175,9 +176,14 @@</div>
<div class="sbs-row sbs-ctx">        } else if (auto x = std::dynamic_pointer_cast&lt;AggregatePlan&gt;(plan)) {</div>
<div class="sbs-row sbs-ctx">            // 2. 聚合计划 -&gt; 聚合算子（COUNT / MIN / MAX / SUM / AVG 最终都落在这里）：</div>
<div class="sbs-row sbs-ctx">            //    先递归造出子算子，再把聚合任务列表 aggregates_ 原样交给 AggregateExecutor</div>
<div class="sbs-row sbs-del">            return std::make_unique&lt;AggregateExecutor&gt;(</div>
<div class="sbs-row sbs-ctx">                convert_plan_executor(x-&gt;subplan_, context),</div>
<div class="sbs-row sbs-del">                x-&gt;aggregates_);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">        } else if (auto x = std::dynamic_pointer_cast&lt;ScanPlan&gt;(plan)) {</div>
<div class="sbs-row sbs-ctx">            // 3. 扫描计划 -&gt; 扫描算子（递归终点 / 叶子节点，直接负责从表或索引读数据）</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/portal.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -16,6 +16,7 @@</div>
<div class="sbs-row sbs-ctx">#include "optimizer/plan.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_abstract.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_aggregate.h"</div>
<div class="sbs-row sbs-add">#include "execution/executor_filter.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_nestedloop_join.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_projection.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_seq_scan.h"</div>
<div class="sbs-hunk">@@ -175,9 +176,14 @@</div>
<div class="sbs-row sbs-ctx">        } else if (auto x = std::dynamic_pointer_cast&lt;AggregatePlan&gt;(plan)) {</div>
<div class="sbs-row sbs-ctx">            // 2. 聚合计划 -&gt; 聚合算子（COUNT / MIN / MAX / SUM / AVG 最终都落在这里）：</div>
<div class="sbs-row sbs-ctx">            //    先递归造出子算子，再把聚合任务列表 aggregates_ 原样交给 AggregateExecutor</div>
<div class="sbs-row sbs-add">            auto root = std::make_unique&lt;AggregateExecutor&gt;(</div>
<div class="sbs-row sbs-ctx">                convert_plan_executor(x-&gt;subplan_, context),</div>
<div class="sbs-row sbs-add">                x-&gt;aggregates_, x-&gt;group_);</div>
<div class="sbs-row sbs-add">            if (!x-&gt;having_.empty()) {</div>
<div class="sbs-row sbs-add">                auto preds = Analyze(sm_manager_).bind_conditions(root-&gt;cols(), x-&gt;having_);</div>
<div class="sbs-row sbs-add">                return std::make_unique&lt;FilterExecutor&gt;(std::move(root), std::move(preds));</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            return root;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">        } else if (auto x = std::dynamic_pointer_cast&lt;ScanPlan&gt;(plan)) {</div>
<div class="sbs-row sbs-ctx">            // 3. 扫描计划 -&gt; 扫描算子（递归终点 / 叶子节点，直接负责从表或索引读数据）</div>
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
<div class="sbs-hunk">@@ -25,22 +26,32 @@</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;AggregateSpec&gt; specs_;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::optional&lt;ColMeta&gt;&gt; inputs_;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;ColMeta&gt; outputs_;</div>
<div class="sbs-row sbs-del">    std::vector&lt;bool&gt; nulls_;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    size_t length_ = 0;</div>
<div class="sbs-row sbs-del">    std::unique_ptr&lt;RmRecord&gt; result_;</div>
<div class="sbs-row sbs-del">    bool done_ = true;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">public:</div>
<div class="sbs-row sbs-ctx">    // 聚合算子构造函数：</div>
<div class="sbs-row sbs-ctx">    // 参数 child：底层子算子（如 SeqScanExecutor），负责提供原始数据行</div>
<div class="sbs-row sbs-ctx">    // 参数 specs：语义分析阶段传下来的聚合任务列表（如 COUNT(*)、SUM(id)）</div>
<div class="sbs-row sbs-del">    AggregateExecutor(std::unique_ptr&lt;AbstractExecutor&gt; child, std::vector&lt;AggregateSpec&gt; specs)</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // 初始化列表：</div>
<div class="sbs-row sbs-ctx">        // 1. 接管子算子所有权</div>
<div class="sbs-row sbs-ctx">        // 2. 接管聚合任务列表</div>
<div class="sbs-row sbs-ctx">        // 3. 初始化空值标记数组 nulls_，长度等于聚合项个数，初始全为 false（表示非 NULL）</div>
<div class="sbs-row sbs-del">        : child_(std::move(child)), specs_(std::move(specs)), nulls_(specs_.size(), false) {</div>
<div class="sbs-row sbs-ctx">        using ast::AggregateKind;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // 逐个遍历每个聚合项，提前做好三件事：找输入列、校验类型、算输出布局</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; spec : specs_) {</div>
<div class="sbs-hunk">@@ -86,26 +97,39 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">void beginTuple() override {</div>
<div class="sbs-row sbs-ctx">        using ast::AggregateKind;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // ==================== 阶段 1：初始化状态与输出缓冲区 ====================</div>
<div class="sbs-row sbs-ctx">        // 1. 为每个聚合表达式分配一个临时累加状态 State（保存整数和、浮点/双精度和、是否见过数据 seen）</div>
<div class="sbs-row sbs-del">        std::vector&lt;State&gt; states(specs_.size());</div>
<div class="sbs-row sbs-del">        // 2. 按构造函数算好的总字节长度 length_，开辟最终唯一那一行结果记录的内存空间</div>
<div class="sbs-row sbs-del">        result_ = std::make_unique&lt;RmRecord&gt;(length_);</div>
<div class="sbs-row sbs-del">        // 3. 将结果缓冲区全部清零，避免残留垃圾字节</div>
<div class="sbs-row sbs-del">        std::memset(result_-&gt;data, 0, length_);</div>
<div class="sbs-row sbs-del">        // 4. 重置每个聚合项的 NULL 标记为 false</div>
<div class="sbs-row sbs-del">        std::fill(nulls_.begin(), nulls_.end(), false);</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // ==================== 阶段 2：流式扫描子算子，逐行累加/比大小 ====================</div>
<div class="sbs-row sbs-ctx">        // 驱动底层子算子（如 SeqScanExecutor），把满足 WHERE 条件的每一行逐条拉出来</div>
<div class="sbs-row sbs-ctx">        for (child_-&gt;beginTuple(); !child_-&gt;is_end(); child_-&gt;nextTuple()) {</div>
<div class="sbs-row sbs-ctx">            auto row = child_-&gt;Next();</div>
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
<div class="sbs-row sbs-ctx">            // 对当前读出的这一行，同步更新所有聚合表达式的状态</div>
<div class="sbs-row sbs-ctx">            for (size_t i = 0; i &lt; specs_.size(); ++i) {</div>
<div class="sbs-row sbs-ctx">                const auto kind = specs_[i].kind;</div>
<div class="sbs-row sbs-del">                auto&amp; state = states[i];</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">                // 2a. COUNT：只管行数加 1，不需要读具体列的数据，直接处理下一个聚合项</div>
<div class="sbs-row sbs-ctx">                if (kind == AggregateKind::Count) {</div>
<div class="sbs-hunk">@@ -116,9 +140,11 @@</div>
<div class="sbs-row sbs-ctx">                // 定位当前聚合项的输入列元数据、在当前输入行中的字节地址 data，以及输出缓冲区里的写入地址 dest</div>
<div class="sbs-row sbs-ctx">                const auto&amp; input = inputs_[i].value();</div>
<div class="sbs-row sbs-ctx">                const char* data = row-&gt;data + input.offset;</div>
<div class="sbs-row sbs-del">                char* dest = result_-&gt;data + outputs_[i].offset;</div>
<div class="sbs-row sbs-del">&nbsp;</div>
<div class="sbs-row sbs-del">                if (kind == AggregateKind::Sum &amp;&amp; input.type == TYPE_INT) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">                    // 2b. SUM(INT)：从原始字节安全拷贝出 4 字节 int，累加到 64 位整数 state.integer 中</div>
<div class="sbs-row sbs-ctx">                    int value;</div>
<div class="sbs-row sbs-ctx">                    std::memcpy(&amp;value, data, sizeof(value));</div>
<div class="sbs-hunk">@@ -152,10 +178,11 @@</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // ==================== 阶段 3：扫表结束，把最终结果写进 result_ ====================</div>
<div class="sbs-row sbs-del">        for (size_t i = 0; i &lt; specs_.size(); ++i) {</div>
<div class="sbs-row sbs-del">            char* dest = result_-&gt;data + outputs_[i].offset;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            const auto kind = specs_[i].kind;</div>
<div class="sbs-row sbs-del">            const auto&amp; state = states[i];</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">            // 3a. COUNT 和 SUM(INT)：将 8 字节的 state.integer 拷贝到输出缓冲区对应偏移位置</div>
<div class="sbs-row sbs-ctx">            if (kind == AggregateKind::Count || (kind == AggregateKind::Sum &amp;&amp; outputs_[i].type == TYPE_BIGINT)) {</div>
<div class="sbs-hunk">@@ -168,21 +195,21 @@</div>
<div class="sbs-row sbs-ctx">            // （注：MIN / MAX 在阶段 2 已经直接原地更新到 dest 里了，这里不需要再拷贝）</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">            // 3c. 空表 NULL 判定：除了 COUNT（空表结果是 0）以外，只要一行都没扫到（!state.seen），结果就标为 NULL</div>
<div class="sbs-row sbs-del">            nulls_[i] = kind != AggregateKind::Count &amp;&amp; !state.seen;</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // ==================== 阶段 4：打开输出开关 ====================</div>
<div class="sbs-row sbs-ctx">        // 标记为未输出完，让外层循环调用 is_end() 返回 false，从而通过 Next() 取走这唯一的一行 result_</div>
<div class="sbs-row sbs-del">        done_ = false;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-del">    void nextTuple() override { done_ = true; }</div>
<div class="sbs-row sbs-del">    bool is_end() const override { return done_; }</div>
<div class="sbs-row sbs-del">    bool is_null(size_t column) const override { return nulls_.at(column); }</div>
<div class="sbs-row sbs-ctx">    size_t tupleLen() const override { return length_; }</div>
<div class="sbs-row sbs-ctx">    const std::vector&lt;ColMeta&gt;&amp; cols() const override { return outputs_; }</div>
<div class="sbs-row sbs-ctx">    std::unique_ptr&lt;RmRecord&gt; Next() override {</div>
<div class="sbs-row sbs-del">        return done_ ? nullptr : std::make_unique&lt;RmRecord&gt;(*result_);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    Rid &amp;rid() override { return _abstract_rid; }</div>
<div class="sbs-row sbs-ctx">};</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/executor_aggregate.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -11,6 +11,7 @@</div>
<div class="sbs-row sbs-ctx">#pragma once</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">#include &lt;limits&gt;</div>
<div class="sbs-row sbs-add">#include &lt;unordered_map&gt;</div>
<div class="sbs-row sbs-ctx">#include "analyze/analyze.h"</div>
<div class="sbs-row sbs-ctx">#include "executor_abstract.h"</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -25,22 +26,32 @@</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;AggregateSpec&gt; specs_;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::optional&lt;ColMeta&gt;&gt; inputs_;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;ColMeta&gt; outputs_;</div>
<div class="sbs-row sbs-add">    struct Group {</div>
<div class="sbs-row sbs-add">    std::vector&lt;State&gt; states;</div>
<div class="sbs-row sbs-add">    std::unique_ptr&lt;RmRecord&gt; row;</div>
<div class="sbs-row sbs-add">        std::vector&lt;    bool &gt; nulls;</div>
<div class="sbs-row sbs-add">        Group(size_t n, size_t len) : states(n), row(std::make_unique&lt;RmRecord&gt;(len)), nulls(n, false) {</div>
<div class="sbs-row sbs-add">            std::memset(row-&gt;data, 0, len);</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">    };</div>
<div class="sbs-row sbs-add">    std::vector&lt;ColMeta&gt; keys_;</div>
<div class="sbs-row sbs-add">    std::vector&lt;Group&gt; groups_;</div>
<div class="sbs-row sbs-ctx">    size_t length_ = 0;</div>
<div class="sbs-row sbs-add">    size_t cursor_ = 0;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">public:</div>
<div class="sbs-row sbs-ctx">    // 聚合算子构造函数：</div>
<div class="sbs-row sbs-ctx">    // 参数 child：底层子算子（如 SeqScanExecutor），负责提供原始数据行</div>
<div class="sbs-row sbs-ctx">    // 参数 specs：语义分析阶段传下来的聚合任务列表（如 COUNT(*)、SUM(id)）</div>
<div class="sbs-row sbs-add">    AggregateExecutor(std::unique_ptr&lt;AbstractExecutor&gt; child, std::vector&lt;AggregateSpec&gt; specs,</div>
<div class="sbs-row sbs-add">                      const std::vector&lt;TabCol&gt;&amp; keys = {})</div>
<div class="sbs-row sbs-ctx">        // 初始化列表：</div>
<div class="sbs-row sbs-ctx">        // 1. 接管子算子所有权</div>
<div class="sbs-row sbs-ctx">        // 2. 接管聚合任务列表</div>
<div class="sbs-row sbs-ctx">        // 3. 初始化空值标记数组 nulls_，长度等于聚合项个数，初始全为 false（表示非 NULL）</div>
<div class="sbs-row sbs-add">        : child_(std::move(child)), specs_(std::move(specs)) {</div>
<div class="sbs-row sbs-ctx">        using ast::AggregateKind;</div>
<div class="sbs-row sbs-add">        for (const auto&amp; k : keys) keys_.push_back(*get_col(child_-&gt;cols(), k));</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // 逐个遍历每个聚合项，提前做好三件事：找输入列、校验类型、算输出布局</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; spec : specs_) {</div>
<div class="sbs-hunk">@@ -86,26 +97,39 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">void beginTuple() override {</div>
<div class="sbs-row sbs-ctx">        using ast::AggregateKind;</div>
<div class="sbs-row sbs-add">        cursor_ = 0;</div>
<div class="sbs-row sbs-add">        groups_.clear();</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // ==================== 阶段 1：初始化状态与输出缓冲区 ====================</div>
<div class="sbs-row sbs-ctx">        // 1. 为每个聚合表达式分配一个临时累加状态 State（保存整数和、浮点/双精度和、是否见过数据 seen）</div>
<div class="sbs-row sbs-add">        std::unordered_map&lt;std::string, size_t&gt; ids;</div>
<div class="sbs-row sbs-add">        if (keys_.empty()) groups_.emplace_back(specs_.size(), length_);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // ==================== 阶段 2：流式扫描子算子，逐行累加/比大小 ====================</div>
<div class="sbs-row sbs-ctx">        // 驱动底层子算子（如 SeqScanExecutor），把满足 WHERE 条件的每一行逐条拉出来</div>
<div class="sbs-row sbs-ctx">        for (child_-&gt;beginTuple(); !child_-&gt;is_end(); child_-&gt;nextTuple()) {</div>
<div class="sbs-row sbs-ctx">            auto row = child_-&gt;Next();</div>
<div class="sbs-row sbs-add">            size_t gid = 0;</div>
<div class="sbs-row sbs-add">            if (!keys_.empty()) {</div>
<div class="sbs-row sbs-add">                std::string key;</div>
<div class="sbs-row sbs-add">                for (const auto&amp; col : keys_) {</div>
<div class="sbs-row sbs-add">                    const char* field = row-&gt;data + col.offset;</div>
<div class="sbs-row sbs-add">                    if (col.type == TYPE_FLOAT) {</div>
<div class="sbs-row sbs-add">                        float fv; std::memcpy(&amp;fv, field, sizeof(fv));</div>
<div class="sbs-row sbs-add">                        if (fv == 0.f) { key.append(col.len, '\0'); continue; }</div>
<div class="sbs-row sbs-add">                    }</div>
<div class="sbs-row sbs-add">                    key.append(field, col.len);</div>
<div class="sbs-row sbs-add">                }</div>
<div class="sbs-row sbs-add">                auto [it, ins] = ids.try_emplace(std::move(key), groups_.size());</div>
<div class="sbs-row sbs-add">                gid = it-&gt;second;</div>
<div class="sbs-row sbs-add">                if (ins) groups_.emplace_back(specs_.size(), length_);</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            auto&amp; group = groups_[gid];</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">            // 对当前读出的这一行，同步更新所有聚合表达式的状态</div>
<div class="sbs-row sbs-ctx">            for (size_t i = 0; i &lt; specs_.size(); ++i) {</div>
<div class="sbs-row sbs-ctx">                const auto kind = specs_[i].kind;</div>
<div class="sbs-row sbs-add">                auto&amp; state = group. states[i];</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">                // 2a. COUNT：只管行数加 1，不需要读具体列的数据，直接处理下一个聚合项</div>
<div class="sbs-row sbs-ctx">                if (kind == AggregateKind::Count) {</div>
<div class="sbs-hunk">@@ -116,9 +140,11 @@</div>
<div class="sbs-row sbs-ctx">                // 定位当前聚合项的输入列元数据、在当前输入行中的字节地址 data，以及输出缓冲区里的写入地址 dest</div>
<div class="sbs-row sbs-ctx">                const auto&amp; input = inputs_[i].value();</div>
<div class="sbs-row sbs-ctx">                const char* data = row-&gt;data + input.offset;</div>
<div class="sbs-row sbs-add">                char* dest = group.row-&gt;data + outputs_[i].offset;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">                if (kind == AggregateKind::GroupKey) {</div>
<div class="sbs-row sbs-add">                    if (!state.seen) std::memcpy(dest, data, input.len);</div>
<div class="sbs-row sbs-add">                } else                 if (kind == AggregateKind::Sum &amp;&amp; input.type == TYPE_INT) {</div>
<div class="sbs-row sbs-ctx">                    // 2b. SUM(INT)：从原始字节安全拷贝出 4 字节 int，累加到 64 位整数 state.integer 中</div>
<div class="sbs-row sbs-ctx">                    int value;</div>
<div class="sbs-row sbs-ctx">                    std::memcpy(&amp;value, data, sizeof(value));</div>
<div class="sbs-hunk">@@ -152,10 +178,11 @@</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // ==================== 阶段 3：扫表结束，把最终结果写进 result_ ====================</div>
<div class="sbs-row sbs-add">        for (auto&amp; group : groups_) {</div>
<div class="sbs-row sbs-add">            for (size_t i = 0; i &lt; specs_.size(); ++i) {</div>
<div class="sbs-row sbs-add">            char* dest = group.row-&gt;data + outputs_[i].offset;</div>
<div class="sbs-row sbs-ctx">            const auto kind = specs_[i].kind;</div>
<div class="sbs-row sbs-add">            const auto&amp; state = group. states[i];</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">            // 3a. COUNT 和 SUM(INT)：将 8 字节的 state.integer 拷贝到输出缓冲区对应偏移位置</div>
<div class="sbs-row sbs-ctx">            if (kind == AggregateKind::Count || (kind == AggregateKind::Sum &amp;&amp; outputs_[i].type == TYPE_BIGINT)) {</div>
<div class="sbs-hunk">@@ -168,21 +195,21 @@</div>
<div class="sbs-row sbs-ctx">            // （注：MIN / MAX 在阶段 2 已经直接原地更新到 dest 里了，这里不需要再拷贝）</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">            // 3c. 空表 NULL 判定：除了 COUNT（空表结果是 0）以外，只要一行都没扫到（!state.seen），结果就标为 NULL</div>
<div class="sbs-row sbs-add">            group.nulls[i] = kind != AggregateKind::Count &amp;&amp; !state.seen;</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // ==================== 阶段 4：打开输出开关 ====================</div>
<div class="sbs-row sbs-ctx">        // 标记为未输出完，让外层循环调用 is_end() 返回 false，从而通过 Next() 取走这唯一的一行 result_</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">    void nextTuple() override { if (!is_end()) ++cursor_; }</div>
<div class="sbs-row sbs-add">    bool is_end() const override { return cursor_ &gt;= groups_.size(); }</div>
<div class="sbs-row sbs-add">    bool is_null(size_t column) const override { return groups_.at(cursor_).nulls.at(column); }</div>
<div class="sbs-row sbs-ctx">    size_t tupleLen() const override { return length_; }</div>
<div class="sbs-row sbs-ctx">    const std::vector&lt;ColMeta&gt;&amp; cols() const override { return outputs_; }</div>
<div class="sbs-row sbs-ctx">    std::unique_ptr&lt;RmRecord&gt; Next() override {</div>
<div class="sbs-row sbs-add">        return is_end() ? nullptr : std::make_unique&lt;RmRecord&gt;(*groups_[cursor_].row);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    Rid &amp;rid() override { return _abstract_rid; }</div>
<div class="sbs-row sbs-ctx">};</div>
</div></div>
</div>
</div>

### `src/execution/executor_filter.h` （新增文件）

<div class="sbs-diff sbs-single">
<div class="sbs-pane sbs-right">
<div class="sbs-head">新增文件 <code>src/execution/executor_filter.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -0,0 +1,35 @@</div>
<div class="sbs-row sbs-add">#pragma once</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">#include "executor_abstract.h"</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">class FilterExecutor : public AbstractExecutor {</div>
<div class="sbs-row sbs-add">    std::unique_ptr&lt;AbstractExecutor&gt; child_;</div>
<div class="sbs-row sbs-add">    std::vector&lt;Condition&gt; predicates_;</div>
<div class="sbs-row sbs-add">    std::unique_ptr&lt;RmRecord&gt; current_;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    void seek() {</div>
<div class="sbs-row sbs-add">        current_.reset();</div>
<div class="sbs-row sbs-add">        while (!child_-&gt;is_end()) {</div>
<div class="sbs-row sbs-add">            auto row = child_-&gt;Next();</div>
<div class="sbs-row sbs-add">            if (matches_conditions(*row, child_-&gt;cols(), predicates_)) {</div>
<div class="sbs-row sbs-add">                current_ = std::move(row);</div>
<div class="sbs-row sbs-add">                return;</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            child_-&gt;nextTuple();</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">public:</div>
<div class="sbs-row sbs-add">    FilterExecutor(std::unique_ptr&lt;AbstractExecutor&gt; child, std::vector&lt;Condition&gt; predicates)</div>
<div class="sbs-row sbs-add">        : child_(std::move(child)), predicates_(std::move(predicates)) {}</div>
<div class="sbs-row sbs-add">    void beginTuple() override { child_-&gt;beginTuple(); seek(); }</div>
<div class="sbs-row sbs-add">    void nextTuple() override { if (!is_end()) { child_-&gt;nextTuple(); seek(); } }</div>
<div class="sbs-row sbs-add">    bool is_end() const override { return !current_; }</div>
<div class="sbs-row sbs-add">    bool is_null(size_t index) const override { return child_-&gt;is_null(index); }</div>
<div class="sbs-row sbs-add">    size_t tupleLen() const override { return child_-&gt;tupleLen(); }</div>
<div class="sbs-row sbs-add">    const std::vector&lt;ColMeta&gt;&amp; cols() const override { return child_-&gt;cols(); }</div>
<div class="sbs-row sbs-add">    std::unique_ptr&lt;RmRecord&gt; Next() override {</div>
<div class="sbs-row sbs-add">        return current_ ? std::make_unique&lt;RmRecord&gt;(*current_) : nullptr;</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    Rid&amp; rid() override { return child_-&gt;rid(); }</div>
<div class="sbs-row sbs-add">};</div>
</div></div>
</div>
</div>

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table t(g int, v int);
insert into t values(1, 10);
insert into t values(1, 20);
insert into t values(2, 5);
select g, count(*) as cnt, sum(v) as total from t group by g order by g;
select g, sum(v) as total from t group by g having total > 10 order by g;
select g, v from t group by g;
```

**结果核对（output.txt 增量）**

```text
--- 第 5 条 ---
| g | cnt | total |
| 1 | 2 | 30 |
| 2 | 1 | 5 |
--- 第 6 条 ---
| g | total |
| 1 | 30 |
--- 第 7 条 ---
failure
```

> **预期失败**：以上 `select g, v from t group by g;` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：20 COUNT、SUM、AVG 内部去重](./20_COUNT_SUM_AVG_内部去重.md) | [下一篇：22 SELECT TOP 与 FETCH FIRST →](./22_SELECT_TOP_与_FETCH_FIRST.md)
