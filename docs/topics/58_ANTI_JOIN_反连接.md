# 58 ANTI JOIN 反连接

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：57 NATURAL JOIN 自然连接](./57_NATURAL_JOIN_自然连接.md) | [下一篇：59 INTERSECT 集合交集 →](./59_INTERSECT_集合交集.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 5 章 · 连接和集合 |
| 补丁编号与难度 | `53d.patch` （中频 · 难） |
| SQL 写法 | `t1 ANTI JOIN t2 ON ...` |
| 同构变体 | SEMI JOIN |
| 验收记录 | 10 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：反连接只保留左表中在右表没有任何匹配行的记录。
- **代码变更**：新增 AntiJoinExecutor，对每条左行检查右表是否存在满足 ON 的行，不存在则输出左行。
- **实现范围**：已独立于基线实现并验收（由原 53 拆分）。

## 代码文件修改顺序

1. `src/parser/lex.l`。在词法分析中识别新增关键字或操作符记号。
2. `src/parser/yacc.y`。在语法规则中接纳新语句或子句并构造 AST 节点。
3. `src/parser/ast.h`。扩充语法树节点、枚举或语义值字段。
4. `src/analyze/analyze.h`。扩充 Query 中间表示结构。
5. `src/analyze/analyze.cpp`。完成语义校验、列解析、类型检查与 AST 转换。
6. `src/optimizer/plan.h`。新增计划节点标签与 Plan 子类。
7. `src/optimizer/planner.cpp`。将 Query 转化为对应的扫描、过滤、连接、排序或 DDL 计划。
8. `src/portal.h`。把新计划节点实例化为对应执行器算子。
9. `src/execution/executor_semi.h`。新增独立执行算子头文件。

## 完整代码 Diff

### `src/parser/lex.l`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -109,6 +109,8 @@</div>
<div class="sbs-row sbs-ctx">"INDEX" { return INDEX; /* 指定操作对象是索引。 */ }</div>
<div class="sbs-row sbs-ctx">"AND" { return AND; /* 连接多个比较条件。 */ }</div>
<div class="sbs-row sbs-ctx">"JOIN" {return JOIN; /* 引入另一张参与查询的表。 */}</div>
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
<div class="sbs-hunk">@@ -109,6 +109,8 @@</div>
<div class="sbs-row sbs-ctx">"INDEX" { return INDEX; /* 指定操作对象是索引。 */ }</div>
<div class="sbs-row sbs-ctx">"AND" { return AND; /* 连接多个比较条件。 */ }</div>
<div class="sbs-row sbs-ctx">"JOIN" {return JOIN; /* 引入另一张参与查询的表。 */}</div>
<div class="sbs-row sbs-add">"ANTI" { return ANTI; }</div>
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
<div class="sbs-hunk">@@ -33,6 +33,7 @@</div>
<div class="sbs-row sbs-ctx">%token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY</div>
<div class="sbs-row sbs-ctx">WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。</div>
<div class="sbs-hunk">@@ -51,7 +52,8 @@</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_val&gt; value</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_vals&gt; valueList</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_str&gt; tbName colName</div>
<div class="sbs-row sbs-del">%type &lt;sv_strs&gt; tableList colNameList</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_col&gt; col</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_cols&gt; colList selector</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_set_clause&gt; setClause</div>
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
<div class="sbs-hunk">@@ -452,15 +457,17 @@</div>
<div class="sbs-row sbs-ctx">tableList:</div>
<div class="sbs-row sbs-ctx">        tbName</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-del">        $$ = std::vector&lt;std::string&gt;{$1};</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    |   tableList ',' tbName</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-del">        $$.push_back($3);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    |   tableList JOIN tbName</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-del">        $$.push_back($3);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -33,6 +33,7 @@</div>
<div class="sbs-row sbs-ctx">%token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY</div>
<div class="sbs-row sbs-ctx">WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-add">%token ANTI ON</div>
<div class="sbs-row sbs-ctx">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。</div>
<div class="sbs-hunk">@@ -51,7 +52,8 @@</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_val&gt; value</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_vals&gt; valueList</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_str&gt; tbName colName</div>
<div class="sbs-row sbs-add">%type &lt;sv_strs&gt; colNameList</div>
<div class="sbs-row sbs-add">%type &lt;sv_sources&gt; tableList </div>
<div class="sbs-row sbs-ctx">%type &lt;sv_col&gt; col</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_cols&gt; colList selector</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_set_clause&gt; setClause</div>
<div class="sbs-hunk">@@ -192,12 +194,15 @@</div>
<div class="sbs-row sbs-ctx">    |   SELECT selector FROM tableList optWhereClause opt_order_clause opt_limit</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 普通 SELECT 保存输出列、来源表、过滤、排序和行数上限。</div>
<div class="sbs-row sbs-add">        auto stmt = std::make_shared&lt;SelectStmt&gt;($2, $4.tables, $5, $6, $7);</div>
<div class="sbs-row sbs-add">        stmt-&gt;is_semi = $4.is_semi; stmt-&gt;semi_on = std::move($4.on);</div>
<div class="sbs-row sbs-add">        $$ = std::move(stmt);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    |   SELECT aggregates FROM tableList optWhereClause opt_order_clause opt_limit</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 聚合 SELECT 将结果项存入 aggregates，普通输出列列表留空。</div>
<div class="sbs-row sbs-add">        auto stmt = std::make_shared&lt;SelectStmt&gt;(std::vector&lt;std::shared_ptr&lt;Col&gt;&gt;{}, $4.tables, $5, $6, $7);</div>
<div class="sbs-row sbs-add">        stmt-&gt;is_semi = $4.is_semi; stmt-&gt;semi_on = std::move($4.on);</div>
<div class="sbs-row sbs-ctx">        stmt-&gt;aggregates = $2;</div>
<div class="sbs-row sbs-ctx">        $$ = std::move(stmt);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-hunk">@@ -452,15 +457,17 @@</div>
<div class="sbs-row sbs-ctx">tableList:</div>
<div class="sbs-row sbs-ctx">        tbName</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-add">        $$ = {}; $$.tables.push_back( std::move($1));</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    |   tableList ',' tbName</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-add">        $$ = std::move($1); $$.tables.push_back(std::move($3));</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    |   tableList JOIN tbName</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-add">        $$ = std::move($1); $$.tables.push_back(std::move($3)); }</div>
<div class="sbs-row sbs-add">    |   tableList ANTI JOIN tbName ON whereClause</div>
<div class="sbs-row sbs-add">        { $$ = std::move($1); $$.is_semi = true; $$.tables.push_back(std::move($4)); $$.on.insert($$.on.end(), $6.begin(), $6.end());</div>
<div class="sbs-row sbs-ctx">    }</div>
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
<div class="sbs-hunk">@@ -300,7 +300,11 @@</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// SELECT 查询节点，供语义分析和查询计划器使用。</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">struct SelectStmt : public TreeNode {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;AggregateExpr&gt; aggregates;  // 按输出顺序排列的聚合项。普通查询时为空。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;Col&gt;&gt; cols;  // 普通查询的显式输出列。SELECT * 时为空，由语义分析展开，聚合查询也留空。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::string&gt; tabs;  // FROM 里的表名，包含逗号或 JOIN 引入的表。</div>
<div class="sbs-hunk">@@ -329,6 +333,7 @@</div>
<div class="sbs-row sbs-ctx">    std::string sv_str;  // 标识符和字符串字面量的文本，也用于表名、列名或别名。</div>
<div class="sbs-row sbs-ctx">    OrderByDir sv_orderby_dir;  // 可选的排序方向。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::string&gt; sv_strs;  // 表名列表或索引列名列表。</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;TreeNode&gt; sv_node;  // 已解析的语句节点，如 SELECT 或 CREATE TABLE。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -300,7 +300,11 @@</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// SELECT 查询节点，供语义分析和查询计划器使用。</div>
<div class="sbs-row sbs-add">struct TableSource { bool is_semi = false; std::vector&lt;std::string&gt; tables; std::vector&lt;std::shared_ptr&lt;BinaryExpr&gt;&gt; on; };</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-ctx">struct SelectStmt : public TreeNode {</div>
<div class="sbs-row sbs-add">    bool is_semi = false;</div>
<div class="sbs-row sbs-add">    std::vector&lt;std::shared_ptr&lt;BinaryExpr&gt;&gt; semi_on;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;AggregateExpr&gt; aggregates;  // 按输出顺序排列的聚合项。普通查询时为空。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;Col&gt;&gt; cols;  // 普通查询的显式输出列。SELECT * 时为空，由语义分析展开，聚合查询也留空。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::string&gt; tabs;  // FROM 里的表名，包含逗号或 JOIN 引入的表。</div>
<div class="sbs-hunk">@@ -329,6 +333,7 @@</div>
<div class="sbs-row sbs-ctx">    std::string sv_str;  // 标识符和字符串字面量的文本，也用于表名、列名或别名。</div>
<div class="sbs-row sbs-ctx">    OrderByDir sv_orderby_dir;  // 可选的排序方向。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::string&gt; sv_strs;  // 表名列表或索引列名列表。</div>
<div class="sbs-row sbs-add">    TableSource sv_sources;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;TreeNode&gt; sv_node;  // 已解析的语句节点，如 SELECT 或 CREATE TABLE。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
</div></div>
</div>
</div>

### `src/analyze/analyze.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/analyze/analyze.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -33,6 +33,7 @@</div>
<div class="sbs-row sbs-ctx">    // TODO jointree</div>
<div class="sbs-row sbs-ctx">    // where条件</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;Condition&gt; conds;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 投影列</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;TabCol&gt; cols;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;AggregateSpec&gt; aggregates;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/analyze/analyze.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -33,6 +33,7 @@</div>
<div class="sbs-row sbs-ctx">    // TODO jointree</div>
<div class="sbs-row sbs-ctx">    // where条件</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;Condition&gt; conds;</div>
<div class="sbs-row sbs-add">    std::vector&lt;Condition&gt; semi_on;</div>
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
<div class="sbs-hunk">@@ -34,6 +34,14 @@</div>
<div class="sbs-row sbs-ctx">        </div>
<div class="sbs-row sbs-ctx">        std::vector&lt;ColMeta&gt; all_cols;</div>
<div class="sbs-row sbs-ctx">        get_all_cols(query-&gt;tables, all_cols);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        if (!x-&gt;aggregates.empty()) {</div>
<div class="sbs-row sbs-ctx">            for (const auto&amp; expr : x-&gt;aggregates) {</div>
<div class="sbs-row sbs-ctx">                AggregateSpec spec{expr.kind, std::nullopt, expr.alias};</div>
<div class="sbs-hunk">@@ -69,7 +77,8 @@</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        //处理where条件</div>
<div class="sbs-row sbs-ctx">        get_clause(x-&gt;conds, query-&gt;conds);</div>
<div class="sbs-row sbs-del">        check_clause(query-&gt;tables, query-&gt;conds);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::UpdateStmt&gt;(parse)) {</div>
<div class="sbs-row sbs-ctx">        /** TODO: */</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/analyze/analyze.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -34,6 +34,14 @@</div>
<div class="sbs-row sbs-ctx">        </div>
<div class="sbs-row sbs-ctx">        std::vector&lt;ColMeta&gt; all_cols;</div>
<div class="sbs-row sbs-ctx">        get_all_cols(query-&gt;tables, all_cols);</div>
<div class="sbs-row sbs-add">        if (x-&gt;is_semi) {</div>
<div class="sbs-row sbs-add">            if (query-&gt;tables.size() != 2) throw RMDBError("ANTI JOIN supports two inputs");</div>
<div class="sbs-row sbs-add">            get_clause(x-&gt;semi_on, query-&gt;semi_on);</div>
<div class="sbs-row sbs-add">            check_clause(query-&gt;tables, query-&gt;semi_on);</div>
<div class="sbs-row sbs-add">            all_cols.erase(std::remove_if(all_cols.begin(), all_cols.end(), [&amp;](const ColMeta&amp; c){</div>
<div class="sbs-row sbs-add">                return c.tab_name != query-&gt;tables.front();</div>
<div class="sbs-row sbs-add">            }), all_cols.end());</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-ctx">        if (!x-&gt;aggregates.empty()) {</div>
<div class="sbs-row sbs-ctx">            for (const auto&amp; expr : x-&gt;aggregates) {</div>
<div class="sbs-row sbs-ctx">                AggregateSpec spec{expr.kind, std::nullopt, expr.alias};</div>
<div class="sbs-hunk">@@ -69,7 +77,8 @@</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        //处理where条件</div>
<div class="sbs-row sbs-ctx">        get_clause(x-&gt;conds, query-&gt;conds);</div>
<div class="sbs-row sbs-add">        if (x-&gt;is_semi) check_clause({query-&gt;tables.front()}, query-&gt;conds);</div>
<div class="sbs-row sbs-add">        else         check_clause(query-&gt;tables, query-&gt;conds);</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::UpdateStmt&gt;(parse)) {</div>
<div class="sbs-row sbs-ctx">        /** TODO: */</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
</div></div>
</div>
</div>

### `src/optimizer/plan.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/optimizer/plan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -107,6 +107,8 @@</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;Condition&gt; conds_;</div>
<div class="sbs-row sbs-ctx">        // future TODO: 后续可以支持的连接类型</div>
<div class="sbs-row sbs-ctx">        JoinType type;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        </div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/plan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -107,6 +107,8 @@</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;Condition&gt; conds_;</div>
<div class="sbs-row sbs-ctx">        // future TODO: 后续可以支持的连接类型</div>
<div class="sbs-row sbs-ctx">        JoinType type;</div>
<div class="sbs-row sbs-add">        bool semi_ = false;</div>
<div class="sbs-row sbs-add">        bool anti_ = false;</div>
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
<div class="sbs-hunk">@@ -156,7 +156,17 @@</div>
<div class="sbs-row sbs-ctx">// 先生成扫描和连接计划，再按 ORDER BY 处理排序。</div>
<div class="sbs-row sbs-ctx">std::shared_ptr&lt;Plan&gt; Planner::physical_optimization(std::shared_ptr&lt;Query&gt; query, Context *context)</div>
<div class="sbs-row sbs-ctx">{</div>
<div class="sbs-row sbs-del">    std::shared_ptr&lt;Plan&gt; plan = make_one_rel(query);</div>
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
<div class="sbs-row sbs-ctx">    </div>
<div class="sbs-row sbs-ctx">    // 其他物理优化</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -291,6 +301,7 @@</div>
<div class="sbs-row sbs-ctx">    for (const auto&amp; order : stmt-&gt;order) {</div>
<div class="sbs-row sbs-ctx">        std::optional&lt;TabCol&gt; match;</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; table : query-&gt;tables) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            if (!order-&gt;cols-&gt;tab_name.empty() &amp;&amp; table != order-&gt;cols-&gt;tab_name) {</div>
<div class="sbs-row sbs-ctx">                continue;</div>
<div class="sbs-row sbs-ctx">            }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/planner.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -156,7 +156,17 @@</div>
<div class="sbs-row sbs-ctx">// 先生成扫描和连接计划，再按 ORDER BY 处理排序。</div>
<div class="sbs-row sbs-ctx">std::shared_ptr&lt;Plan&gt; Planner::physical_optimization(std::shared_ptr&lt;Query&gt; query, Context *context)</div>
<div class="sbs-row sbs-ctx">{</div>
<div class="sbs-row sbs-add">    const auto stmt = std::dynamic_pointer_cast&lt;ast::SelectStmt&gt;(query-&gt;parse);</div>
<div class="sbs-row sbs-add">    std::shared_ptr&lt;Plan&gt; plan;</div>
<div class="sbs-row sbs-add">    if (stmt-&gt;is_semi) {</div>
<div class="sbs-row sbs-add">        auto l = std::make_shared&lt;ScanPlan&gt;(T_SeqScan, sm_manager_, query-&gt;tables[0], query-&gt;conds, std::vector&lt;std::string&gt;{});</div>
<div class="sbs-row sbs-add">        auto r = std::make_shared&lt;ScanPlan&gt;(T_SeqScan, sm_manager_, query-&gt;tables[1], std::vector&lt;Condition&gt;{}, std::vector&lt;std::string&gt;{});</div>
<div class="sbs-row sbs-add">        auto jp = std::make_shared&lt;JoinPlan&gt;(T_NestLoop, std::move(l), std::move(r), std::move(query-&gt;semi_on));</div>
<div class="sbs-row sbs-add">        jp-&gt;semi_ = true; jp-&gt;anti_ = true;</div>
<div class="sbs-row sbs-add">        plan = std::move(jp);</div>
<div class="sbs-row sbs-add">    } else {</div>
<div class="sbs-row sbs-add">        plan = make_one_rel(query);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">    </div>
<div class="sbs-row sbs-ctx">    // 其他物理优化</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -291,6 +301,7 @@</div>
<div class="sbs-row sbs-ctx">    for (const auto&amp; order : stmt-&gt;order) {</div>
<div class="sbs-row sbs-ctx">        std::optional&lt;TabCol&gt; match;</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; table : query-&gt;tables) {</div>
<div class="sbs-row sbs-add">            if (stmt-&gt;is_semi &amp;&amp; table != query-&gt;tables.front()) continue;</div>
<div class="sbs-row sbs-ctx">            if (!order-&gt;cols-&gt;tab_name.empty() &amp;&amp; table != order-&gt;cols-&gt;tab_name) {</div>
<div class="sbs-row sbs-ctx">                continue;</div>
<div class="sbs-row sbs-ctx">            }</div>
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
<div class="sbs-hunk">@@ -195,6 +196,7 @@</div>
<div class="sbs-row sbs-ctx">            // 4. 连接计划 -&gt; 嵌套循环连接算子：分别递归造出左右两个子算子，再组装成 Join 算子</div>
<div class="sbs-row sbs-ctx">            std::unique_ptr&lt;AbstractExecutor&gt; left = convert_plan_executor(x-&gt;left_, context);</div>
<div class="sbs-row sbs-ctx">            std::unique_ptr&lt;AbstractExecutor&gt; right = convert_plan_executor(x-&gt;right_, context);</div>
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
<div class="sbs-row sbs-add">#include "execution/executor_semi.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_projection.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_seq_scan.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_index_scan.h"</div>
<div class="sbs-hunk">@@ -195,6 +196,7 @@</div>
<div class="sbs-row sbs-ctx">            // 4. 连接计划 -&gt; 嵌套循环连接算子：分别递归造出左右两个子算子，再组装成 Join 算子</div>
<div class="sbs-row sbs-ctx">            std::unique_ptr&lt;AbstractExecutor&gt; left = convert_plan_executor(x-&gt;left_, context);</div>
<div class="sbs-row sbs-ctx">            std::unique_ptr&lt;AbstractExecutor&gt; right = convert_plan_executor(x-&gt;right_, context);</div>
<div class="sbs-row sbs-add">            if (x-&gt;semi_) return std::make_unique&lt;SemiJoinExecutor&gt;(std::move(left), std::move(right), std::move(x-&gt;conds_), x-&gt;anti_);</div>
<div class="sbs-row sbs-ctx">            std::unique_ptr&lt;AbstractExecutor&gt; join = std::make_unique&lt;NestedLoopJoinExecutor&gt;(</div>
<div class="sbs-row sbs-ctx">                std::move(left),</div>
<div class="sbs-row sbs-ctx">                std::move(right),</div>
</div></div>
</div>
</div>

### `src/execution/executor_semi.h` （新增文件）

<div class="sbs-diff sbs-single">
<div class="sbs-pane sbs-right">
<div class="sbs-head">新增文件 <code>src/execution/executor_semi.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -0,0 +1,41 @@</div>
<div class="sbs-row sbs-add">#pragma once</div>
<div class="sbs-row sbs-add">#include "executor_abstract.h"</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">class SemiJoinExecutor : public AbstractExecutor {</div>
<div class="sbs-row sbs-add">    std::unique_ptr&lt;AbstractExecutor&gt; left_, right_;</div>
<div class="sbs-row sbs-add">    std::vector&lt;Condition&gt; predicates_;</div>
<div class="sbs-row sbs-add">    std::vector&lt;ColMeta&gt; scope_;</div>
<div class="sbs-row sbs-add">    bool anti_;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    void seek() {</div>
<div class="sbs-row sbs-add">        for (; !left_-&gt;is_end(); left_-&gt;nextTuple()) {</div>
<div class="sbs-row sbs-add">            auto left = left_-&gt;Next();</div>
<div class="sbs-row sbs-add">            RmRecord combined(left_-&gt;tupleLen() + right_-&gt;tupleLen());</div>
<div class="sbs-row sbs-add">            std::memcpy(combined.data, left-&gt;data, left_-&gt;tupleLen());</div>
<div class="sbs-row sbs-add">            bool matched = false;</div>
<div class="sbs-row sbs-add">            for (right_-&gt;beginTuple(); !right_-&gt;is_end(); right_-&gt;nextTuple()) {</div>
<div class="sbs-row sbs-add">                auto right = right_-&gt;Next();</div>
<div class="sbs-row sbs-add">                std::memcpy(combined.data + left_-&gt;tupleLen(), right-&gt;data, right_-&gt;tupleLen());</div>
<div class="sbs-row sbs-add">                if (matches_conditions(combined, scope_, predicates_)) { matched = true; break; }</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            if (matched != anti_) return;</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">public:</div>
<div class="sbs-row sbs-add">    SemiJoinExecutor(std::unique_ptr&lt;AbstractExecutor&gt; left, std::unique_ptr&lt;AbstractExecutor&gt; right,</div>
<div class="sbs-row sbs-add">                     std::vector&lt;Condition&gt; predicates, bool anti = false)</div>
<div class="sbs-row sbs-add">        : left_(std::move(left)), right_(std::move(right)), predicates_(std::move(predicates)),</div>
<div class="sbs-row sbs-add">          scope_(left_-&gt;cols()), anti_(anti) {</div>
<div class="sbs-row sbs-add">        for (auto col : right_-&gt;cols()) {</div>
<div class="sbs-row sbs-add">            col.offset += left_-&gt;tupleLen();</div>
<div class="sbs-row sbs-add">            scope_.push_back(std::move(col));</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    void beginTuple() override { left_-&gt;beginTuple(); seek(); }</div>
<div class="sbs-row sbs-add">    void nextTuple() override { if (!is_end()) { left_-&gt;nextTuple(); seek(); } }</div>
<div class="sbs-row sbs-add">    bool is_end() const override { return left_-&gt;is_end(); }</div>
<div class="sbs-row sbs-add">    size_t tupleLen() const override { return left_-&gt;tupleLen(); }</div>
<div class="sbs-row sbs-add">    const std::vector&lt;ColMeta&gt;&amp; cols() const override { return left_-&gt;cols(); }</div>
<div class="sbs-row sbs-add">    std::unique_ptr&lt;RmRecord&gt; Next() override { return left_-&gt;Next(); }</div>
<div class="sbs-row sbs-add">    Rid&amp; rid() override { return left_-&gt;rid(); }</div>
<div class="sbs-row sbs-add">};</div>
</div></div>
</div>
</div>

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table l(id int, a int);
create table r(id int, b int);
insert into l values(1, 10);
insert into l values(2, 20);
insert into l values(3, 30);
insert into r values(2, 200);
insert into r values(2, 201);
insert into r values(4, 400);
select id, a from l anti join r on l.id = r.id order by id;
select count(*) from l anti join r on l.id = r.id and r.b < 0;
```

**结果核对（output.txt 增量）**

```text
--- 第 9 条 ---
| id | a |
| 1 | 10 |
| 3 | 30 |
--- 第 10 条 ---
| COUNT(*) |
| 3 |
```

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：57 NATURAL JOIN 自然连接](./57_NATURAL_JOIN_自然连接.md) | [下一篇：59 INTERSECT 集合交集 →](./59_INTERSECT_集合交集.md)
