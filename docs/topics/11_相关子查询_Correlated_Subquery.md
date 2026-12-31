# 11 相关子查询 Correlated Subquery

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：10 非相关 EXISTS 与 NOT EXISTS](./10_非相关_EXISTS_与_NOT_EXISTS.md) | [下一篇：12 非相关 ANY 与 ALL 量化比较 →](./12_非相关_ANY_与_ALL_量化比较.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 1 章 · 比较运算与 WHERE |
| 补丁编号与难度 | `57.patch` （中频 · 难） |
| SQL 写法 | `EXISTS (... outer.k = inner.k)` |
| 同构变体 | 非相关子查询 |
| 验收记录 | 14 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：相关子查询引用外层表列，无法只求值一次，必须逐外层行绑定执行。
- **代码变更**：新增 CorrelatedFilterExecutor，对外层每行将外列引用替换为字面量后重跑内层查询，支持 [NOT] EXISTS 与标量比较。
- **实现范围**：已独立于基线实现并验收（支持内层聚合如 MIN）。

## 代码文件修改顺序

1. `src/parser/lex.l`。在词法分析中识别新增关键字或操作符记号。
2. `src/parser/yacc.y`。在语法规则中接纳新语句或子句并构造 AST 节点。
3. `src/parser/ast.h`。扩充语法树节点、枚举或语义值字段。
4. `src/analyze/analyze.h`。扩充 Query 中间表示结构。
5. `src/analyze/analyze.cpp`。完成语义校验、列解析、类型检查与 AST 转换。
6. `src/optimizer/plan.h`。新增计划节点标签与 Plan 子类。
7. `src/optimizer/planner.cpp`。将 Query 转化为对应的扫描、过滤、连接、排序或 DDL 计划。
8. `src/portal.h`。把新计划节点实例化为对应执行器算子。
9. `src/execution/executor_correlated_filter.h`。新增独立执行算子头文件。

## 完整代码 Diff

### `src/parser/lex.l`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -100,6 +100,8 @@</div>
<div class="sbs-row sbs-ctx">"MAX" { return MAX; /* 最大值聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"SUM" { return SUM; /* 求和聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"AS" { return AS; /* 引出聚合结果的别名。 */ }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">"LIMIT" { return LIMIT; /* 引出查询返回行数的上限。 */ }</div>
<div class="sbs-row sbs-ctx">"INT" { return INT; /* 整数列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"BIGINT" { return BIGINT; /* 64 位整数列类型。 */ }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -100,6 +100,8 @@</div>
<div class="sbs-row sbs-ctx">"MAX" { return MAX; /* 最大值聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"SUM" { return SUM; /* 求和聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"AS" { return AS; /* 引出聚合结果的别名。 */ }</div>
<div class="sbs-row sbs-add">"EXISTS" { return EXISTS; }</div>
<div class="sbs-row sbs-add">"NOT" { return NOT; }</div>
<div class="sbs-row sbs-ctx">"LIMIT" { return LIMIT; /* 引出查询返回行数的上限。 */ }</div>
<div class="sbs-row sbs-ctx">"INT" { return INT; /* 整数列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"BIGINT" { return BIGINT; /* 64 位整数列类型。 */ }</div>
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
<div class="sbs-hunk">@@ -42,7 +42,7 @@</div>
<div class="sbs-row sbs-ctx">%token &lt;sv_float&gt; VALUE_FLOAT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 给各条语法规则的结果指定 ast::SemValue 字段，例如 value 的 $$ 对应 sv_val。</div>
<div class="sbs-row sbs-del">%type &lt;sv_node&gt; stmt dbStmt ddl dml txnStmt</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_field&gt; field</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_fields&gt; fieldList</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_type_len&gt; type</div>
<div class="sbs-hunk">@@ -189,7 +189,13 @@</div>
<div class="sbs-row sbs-ctx">        // 保留目标表、SET 赋值列表及可选的筛选条件。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;UpdateStmt&gt;($2, $4, $5);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-del">    |   SELECT selector FROM tableList optWhereClause opt_order_clause opt_limit</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 普通 SELECT 保存输出列、来源表、过滤、排序和行数上限。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;SelectStmt&gt;($2, $4, $5, $6, $7);</div>
<div class="sbs-hunk">@@ -330,6 +336,18 @@</div>
<div class="sbs-row sbs-ctx">        col op expr</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;BinaryExpr&gt;($1, $2, $3);</div>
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
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -33,7 +33,7 @@</div>
<div class="sbs-row sbs-ctx">%token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY</div>
<div class="sbs-row sbs-ctx">WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-add">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT EXISTS NOT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。</div>
<div class="sbs-row sbs-ctx">%token &lt;sv_str&gt; IDENTIFIER VALUE_STRING</div>
<div class="sbs-hunk">@@ -42,7 +42,7 @@</div>
<div class="sbs-row sbs-ctx">%token &lt;sv_float&gt; VALUE_FLOAT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 给各条语法规则的结果指定 ast::SemValue 字段，例如 value 的 $$ 对应 sv_val。</div>
<div class="sbs-row sbs-add">%type &lt;sv_node&gt; stmt dbStmt ddl dml txnStmt selectStmt</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_field&gt; field</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_fields&gt; fieldList</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_type_len&gt; type</div>
<div class="sbs-hunk">@@ -189,7 +189,13 @@</div>
<div class="sbs-row sbs-ctx">        // 保留目标表、SET 赋值列表及可选的筛选条件。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;UpdateStmt&gt;($2, $4, $5);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    |   selectStmt</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        $$ = $1;</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    ;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">selectStmt:   SELECT selector FROM tableList optWhereClause opt_order_clause opt_limit</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 普通 SELECT 保存输出列、来源表、过滤、排序和行数上限。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;SelectStmt&gt;($2, $4, $5, $6, $7);</div>
<div class="sbs-hunk">@@ -330,6 +336,18 @@</div>
<div class="sbs-row sbs-ctx">        col op expr</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;BinaryExpr&gt;($1, $2, $3);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    |   col op '(' selectStmt ')'</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        $$ = std::make_shared&lt;BinaryExpr&gt;($1, $2, std::make_shared&lt;SubqueryExpr&gt;(std::dynamic_pointer_cast&lt;SelectStmt&gt;($4)));</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    |   EXISTS '(' selectStmt ')'</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        $$ = std::make_shared&lt;BinaryExpr&gt;(nullptr, SV_OP_EXISTS, std::make_shared&lt;SubqueryExpr&gt;(std::dynamic_pointer_cast&lt;SelectStmt&gt;($3)));</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    |   NOT EXISTS '(' selectStmt ')'</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        $$ = std::make_shared&lt;BinaryExpr&gt;(nullptr, SV_OP_NOT_EXISTS, std::make_shared&lt;SubqueryExpr&gt;(std::dynamic_pointer_cast&lt;SelectStmt&gt;($4)));</div>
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
<div class="sbs-hunk">@@ -40,7 +40,7 @@</div>
<div class="sbs-row sbs-ctx">    SV_OP_LT,  // 小于（&lt;）。</div>
<div class="sbs-row sbs-ctx">    SV_OP_GT,  // 大于（&gt;）。</div>
<div class="sbs-row sbs-ctx">    SV_OP_LE,  // 小于等于（&lt;=）。</div>
<div class="sbs-row sbs-del">    SV_OP_GE  // 大于等于（&gt;=）。</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// ORDER BY 中一项排序键的方向。</div>
<div class="sbs-hunk">@@ -300,6 +300,13 @@</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// SELECT 查询节点，供语义分析和查询计划器使用。</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">struct SelectStmt : public TreeNode {</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;AggregateExpr&gt; aggregates;  // 按输出顺序排列的聚合项。普通查询时为空。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;Col&gt;&gt; cols;  // 普通查询的显式输出列。SELECT * 时为空，由语义分析展开，聚合查询也留空。</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -40,7 +40,7 @@</div>
<div class="sbs-row sbs-ctx">    SV_OP_LT,  // 小于（&lt;）。</div>
<div class="sbs-row sbs-ctx">    SV_OP_GT,  // 大于（&gt;）。</div>
<div class="sbs-row sbs-ctx">    SV_OP_LE,  // 小于等于（&lt;=）。</div>
<div class="sbs-row sbs-add">    SV_OP_GE, SV_OP_EXISTS, SV_OP_NOT_EXISTS  // 大于等于（&gt;=）。</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// ORDER BY 中一项排序键的方向。</div>
<div class="sbs-hunk">@@ -300,6 +300,13 @@</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// SELECT 查询节点，供语义分析和查询计划器使用。</div>
<div class="sbs-row sbs-add">struct SelectStmt;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">struct SubqueryExpr : public Expr {</div>
<div class="sbs-row sbs-add">    std::shared_ptr&lt;SelectStmt&gt; subq;</div>
<div class="sbs-row sbs-add">    explicit SubqueryExpr(std::shared_ptr&lt;SelectStmt&gt; s) : subq(std::move(s)) {}</div>
<div class="sbs-row sbs-add">};</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-ctx">struct SelectStmt : public TreeNode {</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;AggregateExpr&gt; aggregates;  // 按输出顺序排列的聚合项。普通查询时为空。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;Col&gt;&gt; cols;  // 普通查询的显式输出列。SELECT * 时为空，由语义分析展开，聚合查询也留空。</div>
</div></div>
</div>
</div>

### `src/analyze/analyze.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/analyze/analyze.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -27,12 +27,21 @@</div>
<div class="sbs-row sbs-ctx">    std::string name;</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">class Query{</div>
<div class="sbs-row sbs-ctx">    public:</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;ast::TreeNode&gt; parse;</div>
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
<div class="sbs-hunk">@@ -27,12 +27,21 @@</div>
<div class="sbs-row sbs-ctx">    std::string name;</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">struct CorrelatedCond {</div>
<div class="sbs-row sbs-add">    CompOp op = OP_EQ;</div>
<div class="sbs-row sbs-add">    bool is_exists = false;</div>
<div class="sbs-row sbs-add">    bool negated = false;</div>
<div class="sbs-row sbs-add">    TabCol lhs_col;</div>
<div class="sbs-row sbs-add">    std::shared_ptr&lt;ast::SelectStmt&gt; subq;</div>
<div class="sbs-row sbs-add">};</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-ctx">class Query{</div>
<div class="sbs-row sbs-ctx">    public:</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;ast::TreeNode&gt; parse;</div>
<div class="sbs-row sbs-ctx">    // TODO jointree</div>
<div class="sbs-row sbs-ctx">    // where条件</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;Condition&gt; conds;</div>
<div class="sbs-row sbs-add">    std::vector&lt;CorrelatedCond&gt; correlated_conds;</div>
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
<div class="sbs-hunk">@@ -68,7 +68,24 @@</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        //处理where条件</div>
<div class="sbs-row sbs-del">        get_clause(x-&gt;conds, query-&gt;conds);</div>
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
<div class="sbs-row sbs-ctx">        check_clause(query-&gt;tables, query-&gt;conds);</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::UpdateStmt&gt;(parse)) {</div>
<div class="sbs-row sbs-ctx">        /** TODO: */</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/analyze/analyze.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -68,7 +68,24 @@</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        //处理where条件</div>
<div class="sbs-row sbs-add">        std::vector&lt;std::shared_ptr&lt;ast::BinaryExpr&gt;&gt; plain_conds;</div>
<div class="sbs-row sbs-add">        for(const auto&amp; expr : x-&gt;conds) {</div>
<div class="sbs-row sbs-add">            if (auto sq = std::dynamic_pointer_cast&lt;ast::SubqueryExpr&gt;(expr-&gt;rhs)) {</div>
<div class="sbs-row sbs-add">                CorrelatedCond cc;</div>
<div class="sbs-row sbs-add">                if (expr-&gt;op == ast::SV_OP_EXISTS || expr-&gt;op == ast::SV_OP_NOT_EXISTS) {</div>
<div class="sbs-row sbs-add">                    cc.is_exists = true;</div>
<div class="sbs-row sbs-add">                    cc.negated = (expr-&gt;op == ast::SV_OP_NOT_EXISTS);</div>
<div class="sbs-row sbs-add">                } else {</div>
<div class="sbs-row sbs-add">                    cc.op = convert_sv_comp_op(expr-&gt;op);</div>
<div class="sbs-row sbs-add">                    cc.lhs_col = check_column(all_cols, {expr-&gt;lhs-&gt;tab_name, expr-&gt;lhs-&gt;col_name});</div>
<div class="sbs-row sbs-add">                }</div>
<div class="sbs-row sbs-add">                cc.subq = sq-&gt;subq;</div>
<div class="sbs-row sbs-add">                query-&gt;correlated_conds.push_back(std::move(cc));</div>
<div class="sbs-row sbs-add">            } else {</div>
<div class="sbs-row sbs-add">                plain_conds.push_back(expr);</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        get_clause(plain_conds, query-&gt;conds);</div>
<div class="sbs-row sbs-ctx">        check_clause(query-&gt;tables, query-&gt;conds);</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::UpdateStmt&gt;(parse)) {</div>
<div class="sbs-row sbs-ctx">        /** TODO: */</div>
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
<div class="sbs-row sbs-add">    T_CorrelatedFilter</div>
<div class="sbs-row sbs-ctx">} PlanTag;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 查询执行计划</div>
<div class="sbs-hunk">@@ -111,6 +112,16 @@</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 保存子计划和最终列顺序，执行时根据子记录布局取字段。</div>
<div class="sbs-row sbs-add">class CorrelatedFilterPlan : public Plan {</div>
<div class="sbs-row sbs-add">public:</div>
<div class="sbs-row sbs-add">    std::shared_ptr&lt;Plan&gt; subplan_;</div>
<div class="sbs-row sbs-add">    std::vector&lt;CorrelatedCond&gt; conds_;</div>
<div class="sbs-row sbs-add">    CorrelatedFilterPlan(std::shared_ptr&lt;Plan&gt; subplan, std::vector&lt;CorrelatedCond&gt; conds)</div>
<div class="sbs-row sbs-add">        : subplan_(std::move(subplan)), conds_(std::move(conds)) {</div>
<div class="sbs-row sbs-add">        tag = T_CorrelatedFilter;</div>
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
<div class="sbs-hunk">@@ -157,6 +157,9 @@</div>
<div class="sbs-row sbs-ctx">std::shared_ptr&lt;Plan&gt; Planner::physical_optimization(std::shared_ptr&lt;Query&gt; query, Context *context)</div>
<div class="sbs-row sbs-ctx">{</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Plan&gt; plan = make_one_rel(query);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    </div>
<div class="sbs-row sbs-ctx">    // 其他物理优化</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/planner.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -157,6 +157,9 @@</div>
<div class="sbs-row sbs-ctx">std::shared_ptr&lt;Plan&gt; Planner::physical_optimization(std::shared_ptr&lt;Query&gt; query, Context *context)</div>
<div class="sbs-row sbs-ctx">{</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Plan&gt; plan = make_one_rel(query);</div>
<div class="sbs-row sbs-add">    if (!query-&gt;correlated_conds.empty()) {</div>
<div class="sbs-row sbs-add">        plan = std::make_shared&lt;CorrelatedFilterPlan&gt;(std::move(plan), query-&gt;correlated_conds);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">    </div>
<div class="sbs-row sbs-ctx">    // 其他物理优化</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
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
<div class="sbs-hunk">@@ -47,6 +48,8 @@</div>
<div class="sbs-row sbs-ctx">            tag(tag_), sel_cols(std::move(sel_cols_)), root(std::move(root_)), plan(std::move(plan_)) {}</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">class Portal</div>
<div class="sbs-row sbs-ctx">{</div>
<div class="sbs-row sbs-ctx">   private:</div>
<div class="sbs-hunk">@@ -201,7 +204,9 @@</div>
<div class="sbs-row sbs-ctx">                std::move(x-&gt;conds_));</div>
<div class="sbs-row sbs-ctx">            return join;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-del">        } else if (auto x = std::dynamic_pointer_cast&lt;SortPlan&gt;(plan)) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            // 5. 排序计划 -&gt; 排序算子：先递归造出子算子，再按排序键 keys_ 和 limit_ 排序截断</div>
<div class="sbs-row sbs-ctx">            return std::make_unique&lt;SortExecutor&gt;(</div>
<div class="sbs-row sbs-ctx">                convert_plan_executor(x-&gt;subplan_, context),</div>
<div class="sbs-hunk">@@ -212,3 +217,37 @@</div>
<div class="sbs-row sbs-ctx">        return nullptr;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">};</div>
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
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/portal.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -16,6 +16,7 @@</div>
<div class="sbs-row sbs-ctx">#include "optimizer/plan.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_abstract.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_aggregate.h"</div>
<div class="sbs-row sbs-add">#include "execution/executor_correlated_filter.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_nestedloop_join.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_projection.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_seq_scan.h"</div>
<div class="sbs-hunk">@@ -47,6 +48,8 @@</div>
<div class="sbs-row sbs-ctx">            tag(tag_), sel_cols(std::move(sel_cols_)), root(std::move(root_)), plan(std::move(plan_)) {}</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">class Portal;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-ctx">class Portal</div>
<div class="sbs-row sbs-ctx">{</div>
<div class="sbs-row sbs-ctx">   private:</div>
<div class="sbs-hunk">@@ -201,7 +204,9 @@</div>
<div class="sbs-row sbs-ctx">                std::move(x-&gt;conds_));</div>
<div class="sbs-row sbs-ctx">            return join;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">        } else if (auto x = std::dynamic_pointer_cast&lt;CorrelatedFilterPlan&gt;(plan)) {</div>
<div class="sbs-row sbs-add">            return std::make_unique&lt;CorrelatedFilterExecutor&gt;(convert_plan_executor(x-&gt;subplan_, context), x-&gt;conds_, sm_manager_, context);</div>
<div class="sbs-row sbs-add">        } else if(auto x = std::dynamic_pointer_cast&lt;SortPlan&gt;(plan)) {</div>
<div class="sbs-row sbs-ctx">            // 5. 排序计划 -&gt; 排序算子：先递归造出子算子，再按排序键 keys_ 和 limit_ 排序截断</div>
<div class="sbs-row sbs-ctx">            return std::make_unique&lt;SortExecutor&gt;(</div>
<div class="sbs-row sbs-ctx">                convert_plan_executor(x-&gt;subplan_, context),</div>
<div class="sbs-hunk">@@ -212,3 +217,37 @@</div>
<div class="sbs-row sbs-ctx">        return nullptr;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-add">inline bool CorrelatedFilterExecutor::eval_all(const RmRecord&amp; outer_row) {</div>
<div class="sbs-row sbs-add">    Analyze inner_analyze(sm_manager_);</div>
<div class="sbs-row sbs-add">    Planner inner_planner(sm_manager_);</div>
<div class="sbs-row sbs-add">    Portal inner_portal(sm_manager_);</div>
<div class="sbs-row sbs-add">    for (const auto&amp; cc : conds_) {</div>
<div class="sbs-row sbs-add">        auto bound_subq = bind_outer_row(cc.subq, outer_row);</div>
<div class="sbs-row sbs-add">        auto inner_query = inner_analyze.do_analyze(bound_subq);</div>
<div class="sbs-row sbs-add">        auto inner_plan = inner_planner.do_planner(inner_query, context_);</div>
<div class="sbs-row sbs-add">        auto inner_dml = std::dynamic_pointer_cast&lt;DMLPlan&gt;(inner_plan);</div>
<div class="sbs-row sbs-add">        auto inner_exec = inner_portal.convert_plan_executor(inner_dml-&gt;subplan_, context_);</div>
<div class="sbs-row sbs-add">        if (cc.is_exists) {</div>
<div class="sbs-row sbs-add">            inner_exec-&gt;beginTuple();</div>
<div class="sbs-row sbs-add">            const bool has_any = !inner_exec-&gt;is_end();</div>
<div class="sbs-row sbs-add">            if (cc.negated ? has_any : !has_any) return false;</div>
<div class="sbs-row sbs-add">        } else {</div>
<div class="sbs-row sbs-add">            std::unique_ptr&lt;RmRecord&gt; first;</div>
<div class="sbs-row sbs-add">            bool first_null = false;</div>
<div class="sbs-row sbs-add">            size_t count = 0;</div>
<div class="sbs-row sbs-add">            for (inner_exec-&gt;beginTuple(); !inner_exec-&gt;is_end(); inner_exec-&gt;nextTuple()) {</div>
<div class="sbs-row sbs-add">                if (count == 0) {</div>
<div class="sbs-row sbs-add">                    first = inner_exec-&gt;Next();</div>
<div class="sbs-row sbs-add">                    first_null = inner_exec-&gt;is_null(0);</div>
<div class="sbs-row sbs-add">                }</div>
<div class="sbs-row sbs-add">                ++count;</div>
<div class="sbs-row sbs-add">                if (count &gt; 1) throw InternalError("Scalar subquery returned more than one row");</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            if (count == 0 || first_null) return false;</div>
<div class="sbs-row sbs-add">            const auto&amp; lhs_col = *get_col(child_-&gt;cols(), cc.lhs_col);</div>
<div class="sbs-row sbs-add">            const auto&amp; rhs_col = inner_exec-&gt;cols().at(0);</div>
<div class="sbs-row sbs-add">            if (!cmp_values(outer_row, lhs_col, *first, rhs_col, cc.op)) return false;</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    return true;</div>
<div class="sbs-row sbs-add">}</div>
</div></div>
</div>
</div>

### `src/execution/executor_correlated_filter.h` （新增文件）

<div class="sbs-diff sbs-single">
<div class="sbs-pane sbs-right">
<div class="sbs-head">新增文件 <code>src/execution/executor_correlated_filter.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -0,0 +1,212 @@</div>
<div class="sbs-row sbs-add">#pragma once</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">#include &lt;cstring&gt;</div>
<div class="sbs-row sbs-add">#include &lt;memory&gt;</div>
<div class="sbs-row sbs-add">#include &lt;string&gt;</div>
<div class="sbs-row sbs-add">#include &lt;vector&gt;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">#include "analyze/analyze.h"</div>
<div class="sbs-row sbs-add">#include "executor_abstract.h"</div>
<div class="sbs-row sbs-add">#include "optimizer/planner.h"</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">class Portal;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">class CorrelatedFilterExecutor : public AbstractExecutor {</div>
<div class="sbs-row sbs-add">    std::unique_ptr&lt;AbstractExecutor&gt; child_;</div>
<div class="sbs-row sbs-add">    std::vector&lt;CorrelatedCond&gt; conds_;</div>
<div class="sbs-row sbs-add">    SmManager* sm_manager_;</div>
<div class="sbs-row sbs-add">    std::unique_ptr&lt;RmRecord&gt; current_;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    static std::shared_ptr&lt;ast::Value&gt; row_val_to_ast(const RmRecord&amp; row, const ColMeta&amp; col) {</div>
<div class="sbs-row sbs-add">        const char* data = row.data + col.offset;</div>
<div class="sbs-row sbs-add">        if (col.type == TYPE_INT) {</div>
<div class="sbs-row sbs-add">            int v;</div>
<div class="sbs-row sbs-add">            std::memcpy(&amp;v, data, sizeof(v));</div>
<div class="sbs-row sbs-add">            return std::make_shared&lt;ast::IntLit&gt;(v);</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        if (col.type == TYPE_BIGINT) {</div>
<div class="sbs-row sbs-add">            std::int64_t v;</div>
<div class="sbs-row sbs-add">            std::memcpy(&amp;v, data, sizeof(v));</div>
<div class="sbs-row sbs-add">            return std::make_shared&lt;ast::BigIntLit&gt;(v);</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        if (col.type == TYPE_DATETIME) {</div>
<div class="sbs-row sbs-add">            std::int64_t v;</div>
<div class="sbs-row sbs-add">            std::memcpy(&amp;v, data, sizeof(v));</div>
<div class="sbs-row sbs-add">            return std::make_shared&lt;ast::StringLit&gt;(format_datetime(v));</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        if (col.type == TYPE_FLOAT) {</div>
<div class="sbs-row sbs-add">            float v;</div>
<div class="sbs-row sbs-add">            std::memcpy(&amp;v, data, sizeof(v));</div>
<div class="sbs-row sbs-add">            return std::make_shared&lt;ast::FloatLit&gt;(v);</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        std::string s(data, strnlen(data, col.len));</div>
<div class="sbs-row sbs-add">        return std::make_shared&lt;ast::StringLit&gt;(std::move(s));</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    static ast::SvCompOp flip_op(ast::SvCompOp op) {</div>
<div class="sbs-row sbs-add">        switch (op) {</div>
<div class="sbs-row sbs-add">            case ast::SV_OP_LT: return ast::SV_OP_GT;</div>
<div class="sbs-row sbs-add">            case ast::SV_OP_GT: return ast::SV_OP_LT;</div>
<div class="sbs-row sbs-add">            case ast::SV_OP_LE: return ast::SV_OP_GE;</div>
<div class="sbs-row sbs-add">            case ast::SV_OP_GE: return ast::SV_OP_LE;</div>
<div class="sbs-row sbs-add">            default: return op;</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    bool is_inner_col(const std::shared_ptr&lt;ast::SelectStmt&gt;&amp; subq, const ast::Col&amp; col) const {</div>
<div class="sbs-row sbs-add">        if (!col.tab_name.empty()) {</div>
<div class="sbs-row sbs-add">            for (const auto&amp; t : subq-&gt;tabs) {</div>
<div class="sbs-row sbs-add">                if (t == col.tab_name) return true;</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            return false;</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        for (const auto&amp; t : subq-&gt;tabs) {</div>
<div class="sbs-row sbs-add">            if (sm_manager_-&gt;db_.get_table(t).is_col(col.col_name)) return true;</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        return false;</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    bool find_outer_col(const ast::Col&amp; col, ColMeta&amp; out) const {</div>
<div class="sbs-row sbs-add">        for (const auto&amp; c : child_-&gt;cols()) {</div>
<div class="sbs-row sbs-add">            if ((!col.tab_name.empty() &amp;&amp; c.tab_name == col.tab_name &amp;&amp; c.name == col.col_name) ||</div>
<div class="sbs-row sbs-add">                (col.tab_name.empty() &amp;&amp; c.name == col.col_name)) {</div>
<div class="sbs-row sbs-add">                out = c;</div>
<div class="sbs-row sbs-add">                return true;</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        return false;</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    std::shared_ptr&lt;ast::SelectStmt&gt; bind_outer_row(const std::shared_ptr&lt;ast::SelectStmt&gt;&amp; tmpl,</div>
<div class="sbs-row sbs-add">                                                    const RmRecord&amp; outer_row) const {</div>
<div class="sbs-row sbs-add">        auto cloned = std::make_shared&lt;ast::SelectStmt&gt;(tmpl-&gt;cols, tmpl-&gt;tabs,</div>
<div class="sbs-row sbs-add">                                                        std::vector&lt;std::shared_ptr&lt;ast::BinaryExpr&gt;&gt;{},</div>
<div class="sbs-row sbs-add">                                                        tmpl-&gt;order, tmpl-&gt;limit);</div>
<div class="sbs-row sbs-add">        cloned-&gt;aggregates = tmpl-&gt;aggregates;</div>
<div class="sbs-row sbs-add">        for (const auto&amp; cond : tmpl-&gt;conds) {</div>
<div class="sbs-row sbs-add">            if (!cond-&gt;lhs) {</div>
<div class="sbs-row sbs-add">                cloned-&gt;conds.push_back(cond);</div>
<div class="sbs-row sbs-add">                continue;</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            auto lhs = cond-&gt;lhs;</div>
<div class="sbs-row sbs-add">            auto rhs = cond-&gt;rhs;</div>
<div class="sbs-row sbs-add">            auto op = cond-&gt;op;</div>
<div class="sbs-row sbs-add">            ColMeta outer_meta;</div>
<div class="sbs-row sbs-add">            const bool lhs_outer = !is_inner_col(tmpl, *lhs) &amp;&amp; find_outer_col(*lhs, outer_meta);</div>
<div class="sbs-row sbs-add">            if (lhs_outer) {</div>
<div class="sbs-row sbs-add">                auto rhs_col = std::dynamic_pointer_cast&lt;ast::Col&gt;(rhs);</div>
<div class="sbs-row sbs-add">                if (!rhs_col) {</div>
<div class="sbs-row sbs-add">                    cloned-&gt;conds.push_back(cond);</div>
<div class="sbs-row sbs-add">                    continue;</div>
<div class="sbs-row sbs-add">                }</div>
<div class="sbs-row sbs-add">                auto lit = row_val_to_ast(outer_row, outer_meta);</div>
<div class="sbs-row sbs-add">                cloned-&gt;conds.push_back(std::make_shared&lt;ast::BinaryExpr&gt;(rhs_col, flip_op(op), lit));</div>
<div class="sbs-row sbs-add">                continue;</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            if (auto rhs_col = std::dynamic_pointer_cast&lt;ast::Col&gt;(rhs)) {</div>
<div class="sbs-row sbs-add">                if (!is_inner_col(tmpl, *rhs_col) &amp;&amp; find_outer_col(*rhs_col, outer_meta)) {</div>
<div class="sbs-row sbs-add">                    auto lit = row_val_to_ast(outer_row, outer_meta);</div>
<div class="sbs-row sbs-add">                    cloned-&gt;conds.push_back(std::make_shared&lt;ast::BinaryExpr&gt;(lhs, op, lit));</div>
<div class="sbs-row sbs-add">                    continue;</div>
<div class="sbs-row sbs-add">                }</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            cloned-&gt;conds.push_back(cond);</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        return cloned;</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    static bool cmp_values(const RmRecord&amp; lhs_row, const ColMeta&amp; lhs_col,</div>
<div class="sbs-row sbs-add">                           const RmRecord&amp; rhs_row, const ColMeta&amp; rhs_col, CompOp op) {</div>
<div class="sbs-row sbs-add">        const char* ld = lhs_row.data + lhs_col.offset;</div>
<div class="sbs-row sbs-add">        const char* rd = rhs_row.data + rhs_col.offset;</div>
<div class="sbs-row sbs-add">        if (lhs_col.type == TYPE_STRING &amp;&amp; rhs_col.type == TYPE_STRING) {</div>
<div class="sbs-row sbs-add">            std::string_view lv(ld, strnlen(ld, lhs_col.len));</div>
<div class="sbs-row sbs-add">            std::string_view rv(rd, strnlen(rd, rhs_col.len));</div>
<div class="sbs-row sbs-add">            switch (op) {</div>
<div class="sbs-row sbs-add">                case OP_EQ: return lv == rv;</div>
<div class="sbs-row sbs-add">                case OP_NE: return lv != rv;</div>
<div class="sbs-row sbs-add">                case OP_LT: return lv &lt; rv;</div>
<div class="sbs-row sbs-add">                case OP_GT: return lv &gt; rv;</div>
<div class="sbs-row sbs-add">                case OP_LE: return lv &lt;= rv;</div>
<div class="sbs-row sbs-add">                case OP_GE: return lv &gt;= rv;</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            return false;</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        auto as_double = [](const char* p, ColType t) -&gt; double {</div>
<div class="sbs-row sbs-add">            if (t == TYPE_INT) { int v; std::memcpy(&amp;v, p, sizeof(v)); return v; }</div>
<div class="sbs-row sbs-add">            if (t == TYPE_BIGINT || t == TYPE_DATETIME) { std::int64_t v; std::memcpy(&amp;v, p, sizeof(v)); return static_cast&lt;double&gt;(v); }</div>
<div class="sbs-row sbs-add">            float v; std::memcpy(&amp;v, p, sizeof(v)); return v;</div>
<div class="sbs-row sbs-add">        };</div>
<div class="sbs-row sbs-add">        if (is_integer_type(lhs_col.type) &amp;&amp; is_integer_type(rhs_col.type)) {</div>
<div class="sbs-row sbs-add">            auto as_i64 = [](const char* p, ColType t) -&gt; std::int64_t {</div>
<div class="sbs-row sbs-add">                if (t == TYPE_INT) { int v; std::memcpy(&amp;v, p, sizeof(v)); return v; }</div>
<div class="sbs-row sbs-add">                std::int64_t v; std::memcpy(&amp;v, p, sizeof(v)); return v;</div>
<div class="sbs-row sbs-add">            };</div>
<div class="sbs-row sbs-add">            const auto lv = as_i64(ld, lhs_col.type);</div>
<div class="sbs-row sbs-add">            const auto rv = as_i64(rd, rhs_col.type);</div>
<div class="sbs-row sbs-add">            switch (op) {</div>
<div class="sbs-row sbs-add">                case OP_EQ: return lv == rv;</div>
<div class="sbs-row sbs-add">                case OP_NE: return lv != rv;</div>
<div class="sbs-row sbs-add">                case OP_LT: return lv &lt; rv;</div>
<div class="sbs-row sbs-add">                case OP_GT: return lv &gt; rv;</div>
<div class="sbs-row sbs-add">                case OP_LE: return lv &lt;= rv;</div>
<div class="sbs-row sbs-add">                case OP_GE: return lv &gt;= rv;</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            return false;</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        const double lv = as_double(ld, lhs_col.type);</div>
<div class="sbs-row sbs-add">        const double rv = as_double(rd, rhs_col.type);</div>
<div class="sbs-row sbs-add">        switch (op) {</div>
<div class="sbs-row sbs-add">            case OP_EQ: return lv == rv;</div>
<div class="sbs-row sbs-add">            case OP_NE: return lv != rv;</div>
<div class="sbs-row sbs-add">            case OP_LT: return lv &lt; rv;</div>
<div class="sbs-row sbs-add">            case OP_GT: return lv &gt; rv;</div>
<div class="sbs-row sbs-add">            case OP_LE: return lv &lt;= rv;</div>
<div class="sbs-row sbs-add">            case OP_GE: return lv &gt;= rv;</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        return false;</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    bool eval_all(const RmRecord&amp; outer_row);</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    void find_next_match() {</div>
<div class="sbs-row sbs-add">        current_.reset();</div>
<div class="sbs-row sbs-add">        while (!child_-&gt;is_end()) {</div>
<div class="sbs-row sbs-add">            auto row = child_-&gt;Next();</div>
<div class="sbs-row sbs-add">            if (eval_all(*row)) {</div>
<div class="sbs-row sbs-add">                current_ = std::move(row);</div>
<div class="sbs-row sbs-add">                return;</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            child_-&gt;nextTuple();</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">public:</div>
<div class="sbs-row sbs-add">    CorrelatedFilterExecutor(std::unique_ptr&lt;AbstractExecutor&gt; child,</div>
<div class="sbs-row sbs-add">                             std::vector&lt;CorrelatedCond&gt; conds,</div>
<div class="sbs-row sbs-add">                             SmManager* sm_manager, Context* context)</div>
<div class="sbs-row sbs-add">        : child_(std::move(child)), conds_(std::move(conds)), sm_manager_(sm_manager) {</div>
<div class="sbs-row sbs-add">        context_ = context;</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    void beginTuple() override {</div>
<div class="sbs-row sbs-add">        child_-&gt;beginTuple();</div>
<div class="sbs-row sbs-add">        find_next_match();</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    void nextTuple() override {</div>
<div class="sbs-row sbs-add">        if (!is_end()) {</div>
<div class="sbs-row sbs-add">            child_-&gt;nextTuple();</div>
<div class="sbs-row sbs-add">            find_next_match();</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    bool is_end() const override { return current_ == nullptr; }</div>
<div class="sbs-row sbs-add">    bool is_null(size_t column) const override { return child_-&gt;is_null(column); }</div>
<div class="sbs-row sbs-add">    size_t tupleLen() const override { return child_-&gt;tupleLen(); }</div>
<div class="sbs-row sbs-add">    const std::vector&lt;ColMeta&gt;&amp; cols() const override { return child_-&gt;cols(); }</div>
<div class="sbs-row sbs-add">    std::unique_ptr&lt;RmRecord&gt; Next() override {</div>
<div class="sbs-row sbs-add">        return is_end() ? nullptr : std::make_unique&lt;RmRecord&gt;(*current_);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    Rid&amp; rid() override { return child_-&gt;rid(); }</div>
<div class="sbs-row sbs-add">};</div>
</div></div>
</div>
</div>

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table dept(id int, name char(8));
create table emp(id int, dept_id int, salary int);
create table budget(dept_id int, min_sal int);
insert into dept values(1, 'eng');
insert into dept values(2, 'hr');
insert into dept values(3, 'empty');
insert into emp values(10, 1, 100);
insert into emp values(11, 1, 60);
insert into emp values(12, 2, 80);
insert into budget values(1, 80);
insert into budget values(2, 70);
select id from dept where exists (select id from emp where emp.dept_id = dept.id) order by id;
select id from dept where not exists (select id from emp where emp.dept_id = dept.id) order by id;
select id from emp where salary > (select min(min_sal) from budget where budget.dept_id = emp.dept_id) order by id;
```

**结果核对（output.txt 增量）**

```text
--- 第 12 条 ---
| id |
| 1 |
| 2 |
--- 第 13 条 ---
| id |
| 3 |
--- 第 14 条 ---
| id |
| 10 |
| 12 |
```

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：10 非相关 EXISTS 与 NOT EXISTS](./10_非相关_EXISTS_与_NOT_EXISTS.md) | [下一篇：12 非相关 ANY 与 ALL 量化比较 →](./12_非相关_ANY_与_ALL_量化比较.md)
