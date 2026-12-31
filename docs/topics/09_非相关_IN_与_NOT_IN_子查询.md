# 09 非相关 IN 与 NOT IN 子查询

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：08 非相关标量子查询](./08_非相关标量子查询.md) | [下一篇：10 非相关 EXISTS 与 NOT EXISTS →](./10_非相关_EXISTS_与_NOT_EXISTS.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 1 章 · 比较运算与 WHERE |
| 补丁编号与难度 | `41b.patch` （高频 · 难） |
| SQL 写法 | `... IN (SELECT ...)/... NOT IN (SELECT ...)` |
| 同构变体 | 标量子查询 / EXISTS |
| 验收记录 | 9 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：成员判断需要把外层列与子查询返回的一列集合比较。
- **代码变更**：单独执行非相关子查询并收集值集合，按 IN / NOT IN 过滤外层记录。
- **实现范围**：已独立于基线实现并验收（与 41a 拆分）。

## 代码文件修改顺序

1. `src/parser/lex.l`。在词法分析中识别新增关键字或操作符记号。
2. `src/parser/yacc.y`。在语法规则中接纳新语句或子句并构造 AST 节点。
3. `src/parser/ast.h`。扩充语法树节点、枚举或语义值字段。
4. `src/common/common.h`。扩充 Value / CompOp / Condition 等内部数据结构。
5. `src/analyze/analyze.h`。扩充 Query 中间表示结构。
6. `src/analyze/analyze.cpp`。完成语义校验、列解析、类型检查与 AST 转换。
7. `src/optimizer/plan.h`。新增计划节点标签与 Plan 子类。
8. `src/optimizer/planner.cpp`。将 Query 转化为对应的扫描、过滤、连接、排序或 DDL 计划。
9. `src/portal.h`。把新计划节点实例化为对应执行器算子。
10. `src/execution/executor_abstract.h`。调整公共谓词求值或空值接口。
11. `src/execution/executor_filter.h`。新增独立执行算子头文件。
12. `src/rmdb.cpp`。调整表锁范围或请求级执行流程。
13. `src/parser/ast_printer.h`。配合本专题调整对应逻辑。

## 完整代码 Diff

### `src/parser/lex.l`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -108,6 +108,8 @@</div>
<div class="sbs-row sbs-ctx">"FLOAT" { return FLOAT; /* 浮点列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"INDEX" { return INDEX; /* 指定操作对象是索引。 */ }</div>
<div class="sbs-row sbs-ctx">"AND" { return AND; /* 连接多个比较条件。 */ }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">"JOIN" {return JOIN; /* 引入另一张参与查询的表。 */}</div>
<div class="sbs-row sbs-ctx">"EXIT" { return EXIT; /* 退出命令。 */ }</div>
<div class="sbs-row sbs-ctx">"HELP" { return HELP; /* 帮助命令。 */ }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -108,6 +108,8 @@</div>
<div class="sbs-row sbs-ctx">"FLOAT" { return FLOAT; /* 浮点列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"INDEX" { return INDEX; /* 指定操作对象是索引。 */ }</div>
<div class="sbs-row sbs-ctx">"AND" { return AND; /* 连接多个比较条件。 */ }</div>
<div class="sbs-row sbs-add">"IN" { return IN; }</div>
<div class="sbs-row sbs-add">"NOT" { return NOT; }</div>
<div class="sbs-row sbs-ctx">"JOIN" {return JOIN; /* 引入另一张参与查询的表。 */}</div>
<div class="sbs-row sbs-ctx">"EXIT" { return EXIT; /* 退出命令。 */ }</div>
<div class="sbs-row sbs-ctx">"HELP" { return HELP; /* 帮助命令。 */ }</div>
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
<div class="sbs-hunk">@@ -42,7 +43,7 @@</div>
<div class="sbs-row sbs-ctx">%token &lt;sv_float&gt; VALUE_FLOAT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 给各条语法规则的结果指定 ast::SemValue 字段，例如 value 的 $$ 对应 sv_val。</div>
<div class="sbs-row sbs-del">%type &lt;sv_node&gt; stmt dbStmt ddl dml txnStmt</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_field&gt; field</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_fields&gt; fieldList</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_type_len&gt; type</div>
<div class="sbs-hunk">@@ -189,7 +190,10 @@</div>
<div class="sbs-row sbs-ctx">        // 保留目标表、SET 赋值列表及可选的筛选条件。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;UpdateStmt&gt;($2, $4, $5);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-del">    |   SELECT selector FROM tableList optWhereClause opt_order_clause opt_limit</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 普通 SELECT 保存输出列、来源表、过滤、排序和行数上限。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;SelectStmt&gt;($2, $4, $5, $6, $7);</div>
<div class="sbs-hunk">@@ -330,6 +334,21 @@</div>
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
<div class="sbs-hunk">@@ -33,6 +33,7 @@</div>
<div class="sbs-row sbs-ctx">%token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY</div>
<div class="sbs-row sbs-ctx">WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-add">%token NOT IN</div>
<div class="sbs-row sbs-ctx">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。</div>
<div class="sbs-hunk">@@ -42,7 +43,7 @@</div>
<div class="sbs-row sbs-ctx">%token &lt;sv_float&gt; VALUE_FLOAT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 给各条语法规则的结果指定 ast::SemValue 字段，例如 value 的 $$ 对应 sv_val。</div>
<div class="sbs-row sbs-add">%type &lt;sv_node&gt; stmt dbStmt ddl dml txnStmt selectStmt</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_field&gt; field</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_fields&gt; fieldList</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_type_len&gt; type</div>
<div class="sbs-hunk">@@ -189,7 +190,10 @@</div>
<div class="sbs-row sbs-ctx">        // 保留目标表、SET 赋值列表及可选的筛选条件。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;UpdateStmt&gt;($2, $4, $5);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    |   selectStmt</div>
<div class="sbs-row sbs-add">    ;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">selectStmt:   SELECT selector FROM tableList optWhereClause opt_order_clause opt_limit</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 普通 SELECT 保存输出列、来源表、过滤、排序和行数上限。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;SelectStmt&gt;($2, $4, $5, $6, $7);</div>
<div class="sbs-hunk">@@ -330,6 +334,21 @@</div>
<div class="sbs-row sbs-ctx">        col op expr</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;BinaryExpr&gt;($1, $2, $3);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    |   col IN '(' selectStmt ')'</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        auto test = std::make_shared&lt;BinaryExpr&gt;($1, SV_OP_EQ, nullptr);</div>
<div class="sbs-row sbs-add">        test-&gt;membership = true;</div>
<div class="sbs-row sbs-add">        test-&gt;subquery = std::move($4);</div>
<div class="sbs-row sbs-add">        $$ = std::move(test);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    |   col NOT IN '(' selectStmt ')'</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        auto test = std::make_shared&lt;BinaryExpr&gt;($1, SV_OP_EQ, nullptr);</div>
<div class="sbs-row sbs-add">        test-&gt;membership = true;</div>
<div class="sbs-row sbs-add">        test-&gt;negate = true;</div>
<div class="sbs-row sbs-add">        test-&gt;subquery = std::move($5);</div>
<div class="sbs-row sbs-add">        $$ = std::move(test);</div>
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
<div class="sbs-hunk">@@ -222,6 +222,15 @@</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Col&gt; lhs;  // 比较左侧的列引用。</div>
<div class="sbs-row sbs-ctx">    SvCompOp op;  // 两侧使用的比较运算符。</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Expr&gt; rhs;  // 比较右侧的表达式，可以是列或字面量。</div>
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
<div class="sbs-row sbs-ctx">    // 保存比较条件的左列、比较操作符和右侧表达式。</div>
<div class="sbs-row sbs-ctx">    BinaryExpr(std::shared_ptr&lt;Col&gt; lhs_, SvCompOp op_, std::shared_ptr&lt;Expr&gt; rhs_) :</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -222,6 +222,15 @@</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Col&gt; lhs;  // 比较左侧的列引用。</div>
<div class="sbs-row sbs-ctx">    SvCompOp op;  // 两侧使用的比较运算符。</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Expr&gt; rhs;  // 比较右侧的表达式，可以是列或字面量。</div>
<div class="sbs-row sbs-add">    std::vector&lt;std::vector&lt;std::shared_ptr&lt;BinaryExpr&gt;&gt;&gt; alternatives;</div>
<div class="sbs-row sbs-add">    bool negate = false;</div>
<div class="sbs-row sbs-add">    bool unknown = false;</div>
<div class="sbs-row sbs-add">    bool membership = false;</div>
<div class="sbs-row sbs-add">    int quantifier = 0; // 0:scalar 1:exists 2:any 3:all</div>
<div class="sbs-row sbs-add">    std::shared_ptr&lt;TreeNode&gt; subquery;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    BinaryExpr(std::vector&lt;std::vector&lt;std::shared_ptr&lt;BinaryExpr&gt;&gt;&gt; groups, bool negate_)</div>
<div class="sbs-row sbs-add">        : op(SV_OP_EQ), alternatives(std::move(groups)), negate(negate_) {}</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保存比较条件的左列、比较操作符和右侧表达式。</div>
<div class="sbs-row sbs-ctx">    BinaryExpr(std::shared_ptr&lt;Col&gt; lhs_, SvCompOp op_, std::shared_ptr&lt;Expr&gt; rhs_) :</div>
</div></div>
</div>
</div>

### `src/common/common.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/common/common.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -115,6 +115,9 @@</div>
<div class="sbs-row sbs-ctx">    bool is_rhs_val;  // true if right-hand side is a value (not a column)</div>
<div class="sbs-row sbs-ctx">    TabCol rhs_col;   // right-hand side column</div>
<div class="sbs-row sbs-ctx">    Value rhs_val;    // right-hand side value</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 执行层通过绑定后的目标列和编码值来更新记录的指定字段。</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/common/common.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -115,6 +115,9 @@</div>
<div class="sbs-row sbs-ctx">    bool is_rhs_val;  // true if right-hand side is a value (not a column)</div>
<div class="sbs-row sbs-ctx">    TabCol rhs_col;   // right-hand side column</div>
<div class="sbs-row sbs-ctx">    Value rhs_val;    // right-hand side value</div>
<div class="sbs-row sbs-add">    std::vector&lt;std::vector&lt;Condition&gt;&gt; alternatives;</div>
<div class="sbs-row sbs-add">    bool negate = false;</div>
<div class="sbs-row sbs-add">    bool unknown = false;</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 执行层通过绑定后的目标列和编码值来更新记录的指定字段。</div>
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
<div class="sbs-hunk">@@ -74,5 +75,8 @@</div>
<div class="sbs-row sbs-ctx">    Value convert_sv_value(const std::shared_ptr&lt;ast::Value&gt; &amp;sv_val);</div>
<div class="sbs-row sbs-ctx">    // 将语法树中的关系运算符转换为内部 CompOp。</div>
<div class="sbs-row sbs-ctx">    CompOp convert_sv_comp_op(ast::SvCompOp op);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/analyze/analyze.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -33,6 +33,7 @@</div>
<div class="sbs-row sbs-ctx">    // TODO jointree</div>
<div class="sbs-row sbs-ctx">    // where条件</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;Condition&gt; conds;</div>
<div class="sbs-row sbs-add">    std::vector&lt;std::shared_ptr&lt;ast::BinaryExpr&gt;&gt; late_filters;</div>
<div class="sbs-row sbs-ctx">    // 投影列</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;TabCol&gt; cols;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;AggregateSpec&gt; aggregates;</div>
<div class="sbs-hunk">@@ -74,5 +75,8 @@</div>
<div class="sbs-row sbs-ctx">    Value convert_sv_value(const std::shared_ptr&lt;ast::Value&gt; &amp;sv_val);</div>
<div class="sbs-row sbs-ctx">    // 将语法树中的关系运算符转换为内部 CompOp。</div>
<div class="sbs-row sbs-ctx">    CompOp convert_sv_comp_op(ast::SvCompOp op);</div>
<div class="sbs-row sbs-add">public:</div>
<div class="sbs-row sbs-add">    std::vector&lt;Condition&gt; bind_conditions(const std::vector&lt;ColMeta&gt;&amp; all_cols,</div>
<div class="sbs-row sbs-add">                                           const std::vector&lt;std::shared_ptr&lt;ast::BinaryExpr&gt;&gt;&amp; sv_conds);</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
</div></div>
</div>
</div>

### `src/analyze/analyze.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/analyze/analyze.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -68,7 +68,19 @@</div>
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
<div class="sbs-row sbs-ctx">        check_clause(query-&gt;tables, query-&gt;conds);</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::UpdateStmt&gt;(parse)) {</div>
<div class="sbs-row sbs-ctx">        /** TODO: */</div>
<div class="sbs-hunk">@@ -155,7 +167,22 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 2. 遍历 WHERE 子句里的每一个二元比较表达式（如 id &gt; 10、a.id = b.id）</div>
<div class="sbs-row sbs-ctx">    for (auto &amp;expr : sv_conds) {</div>
<div class="sbs-row sbs-del">        Condition cond;</div>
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
<div class="sbs-row sbs-ctx">        // 3. 提取左侧列（表名此时可能为空，留给后面的 check_clause 补全）</div>
<div class="sbs-row sbs-ctx">        cond.lhs_col = {.tab_name = expr-&gt;lhs-&gt;tab_name, .col_name = expr-&gt;lhs-&gt;col_name};</div>
<div class="sbs-hunk">@@ -186,6 +213,11 @@</div>
<div class="sbs-row sbs-ctx">    get_all_cols(tab_names, all_cols);</div>
<div class="sbs-row sbs-ctx">    // Get raw values in where clause</div>
<div class="sbs-row sbs-ctx">    for (auto &amp;cond : conds) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // Infer table name from column name</div>
<div class="sbs-row sbs-ctx">        cond.lhs_col = check_column(all_cols, cond.lhs_col);</div>
<div class="sbs-row sbs-ctx">        if (!cond.is_rhs_val) {</div>
<div class="sbs-hunk">@@ -249,6 +281,18 @@</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    return val;</div>
<div class="sbs-row sbs-ctx">}</div>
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
<div class="sbs-row sbs-ctx">// 将 AST 的比较操作符枚举映射到内部 CompOp。</div>
<div class="sbs-row sbs-ctx">CompOp Analyze::convert_sv_comp_op(ast::SvCompOp op) {</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/analyze/analyze.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -68,7 +68,19 @@</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        //处理where条件</div>
<div class="sbs-row sbs-add">        const auto has_sub = [&amp;](const auto&amp; self, const std::shared_ptr&lt;ast::BinaryExpr&gt;&amp; c) -&gt; bool {</div>
<div class="sbs-row sbs-add">            if (c-&gt;subquery) return true;</div>
<div class="sbs-row sbs-add">            for (const auto&amp; alt : c-&gt;alternatives)</div>
<div class="sbs-row sbs-add">                for (const auto&amp; t : alt)</div>
<div class="sbs-row sbs-add">                    if (self(self, t)) return true;</div>
<div class="sbs-row sbs-add">            return false;</div>
<div class="sbs-row sbs-add">        };</div>
<div class="sbs-row sbs-add">        std::vector&lt;std::shared_ptr&lt;ast::BinaryExpr&gt;&gt; eager;</div>
<div class="sbs-row sbs-add">        for (const auto&amp; c : x-&gt;conds) {</div>
<div class="sbs-row sbs-add">            if (has_sub(has_sub, c)) query-&gt;late_filters.push_back(c);</div>
<div class="sbs-row sbs-add">            else eager.push_back(c);</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        get_clause(eager, query-&gt;conds);</div>
<div class="sbs-row sbs-ctx">        check_clause(query-&gt;tables, query-&gt;conds);</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::UpdateStmt&gt;(parse)) {</div>
<div class="sbs-row sbs-ctx">        /** TODO: */</div>
<div class="sbs-hunk">@@ -155,7 +167,22 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 2. 遍历 WHERE 子句里的每一个二元比较表达式（如 id &gt; 10、a.id = b.id）</div>
<div class="sbs-row sbs-ctx">    for (auto &amp;expr : sv_conds) {</div>
<div class="sbs-row sbs-add">        Condition cond{};</div>
<div class="sbs-row sbs-add">        if (expr-&gt;subquery) throw RMDBError("Subqueries require a SELECT filter");</div>
<div class="sbs-row sbs-add">        if (expr-&gt;unknown) {</div>
<div class="sbs-row sbs-add">            cond.unknown = true;</div>
<div class="sbs-row sbs-add">            conds.push_back(std::move(cond));</div>
<div class="sbs-row sbs-add">            continue;</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        if (!expr-&gt;alternatives.empty()) {</div>
<div class="sbs-row sbs-add">            cond.negate = expr-&gt;negate;</div>
<div class="sbs-row sbs-add">            for (const auto&amp; alt : expr-&gt;alternatives) {</div>
<div class="sbs-row sbs-add">                auto&amp; group = cond.alternatives.emplace_back();</div>
<div class="sbs-row sbs-add">                get_clause(alt, group);</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            conds.push_back(std::move(cond));</div>
<div class="sbs-row sbs-add">            continue;</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // 3. 提取左侧列（表名此时可能为空，留给后面的 check_clause 补全）</div>
<div class="sbs-row sbs-ctx">        cond.lhs_col = {.tab_name = expr-&gt;lhs-&gt;tab_name, .col_name = expr-&gt;lhs-&gt;col_name};</div>
<div class="sbs-hunk">@@ -186,6 +213,11 @@</div>
<div class="sbs-row sbs-ctx">    get_all_cols(tab_names, all_cols);</div>
<div class="sbs-row sbs-ctx">    // Get raw values in where clause</div>
<div class="sbs-row sbs-ctx">    for (auto &amp;cond : conds) {</div>
<div class="sbs-row sbs-add">        if (cond.unknown) continue;</div>
<div class="sbs-row sbs-add">        if (!cond.alternatives.empty()) {</div>
<div class="sbs-row sbs-add">            for (auto&amp; group : cond.alternatives) check_clause(tab_names, group);</div>
<div class="sbs-row sbs-add">            continue;</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-ctx">        // Infer table name from column name</div>
<div class="sbs-row sbs-ctx">        cond.lhs_col = check_column(all_cols, cond.lhs_col);</div>
<div class="sbs-row sbs-ctx">        if (!cond.is_rhs_val) {</div>
<div class="sbs-hunk">@@ -249,6 +281,18 @@</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    return val;</div>
<div class="sbs-row sbs-ctx">}</div>
<div class="sbs-row sbs-add">std::vector&lt;Condition&gt; Analyze::bind_conditions(</div>
<div class="sbs-row sbs-add">    const std::vector&lt;ColMeta&gt;&amp; all_cols,</div>
<div class="sbs-row sbs-add">    const std::vector&lt;std::shared_ptr&lt;ast::BinaryExpr&gt;&gt;&amp; sv_conds) {</div>
<div class="sbs-row sbs-add">    std::vector&lt;Condition&gt; out;</div>
<div class="sbs-row sbs-add">    get_clause(sv_conds, out);</div>
<div class="sbs-row sbs-add">    std::vector&lt;std::string&gt; tabs;</div>
<div class="sbs-row sbs-add">    for (const auto&amp; c : all_cols) {</div>
<div class="sbs-row sbs-add">        if (std::find(tabs.begin(), tabs.end(), c.tab_name) == tabs.end()) tabs.push_back(c.tab_name);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    check_clause(tabs, out);</div>
<div class="sbs-row sbs-add">    return out;</div>
<div class="sbs-row sbs-add">}</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 将 AST 的比较操作符枚举映射到内部 CompOp。</div>
<div class="sbs-row sbs-ctx">CompOp Analyze::convert_sv_comp_op(ast::SvCompOp op) {</div>
</div></div>
</div>
</div>

### `src/optimizer/plan.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/optimizer/plan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -128,6 +128,16 @@</div>
<div class="sbs-row sbs-ctx">        </div>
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
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">class AggregatePlan : public Plan {</div>
<div class="sbs-row sbs-ctx">public:</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Plan&gt; subplan_;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/plan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -128,6 +128,16 @@</div>
<div class="sbs-row sbs-ctx">        </div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">class FilterPlan : public Plan {</div>
<div class="sbs-row sbs-add">public:</div>
<div class="sbs-row sbs-add">    std::shared_ptr&lt;Plan&gt; child_;</div>
<div class="sbs-row sbs-add">    std::vector&lt;Condition&gt; predicates_;</div>
<div class="sbs-row sbs-add">    std::vector&lt;std::shared_ptr&lt;ast::BinaryExpr&gt;&gt; late_filters_;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    FilterPlan(std::shared_ptr&lt;Plan&gt; child, std::vector&lt;Condition&gt; predicates)</div>
<div class="sbs-row sbs-add">        : child_(std::move(child)), predicates_(std::move(predicates)) { tag = T_Invalid; }</div>
<div class="sbs-row sbs-add">};</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-ctx">class AggregatePlan : public Plan {</div>
<div class="sbs-row sbs-ctx">public:</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Plan&gt; subplan_;</div>
</div></div>
</div>
</div>

### `src/optimizer/planner.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/optimizer/planner.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -156,7 +156,21 @@</div>
<div class="sbs-row sbs-ctx">// 先生成扫描和连接计划，再按 ORDER BY 处理排序。</div>
<div class="sbs-row sbs-ctx">std::shared_ptr&lt;Plan&gt; Planner::physical_optimization(std::shared_ptr&lt;Query&gt; query, Context *context)</div>
<div class="sbs-row sbs-ctx">{</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Plan&gt; plan = make_one_rel(query);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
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
<div class="sbs-hunk">@@ -156,7 +156,21 @@</div>
<div class="sbs-row sbs-ctx">// 先生成扫描和连接计划，再按 ORDER BY 处理排序。</div>
<div class="sbs-row sbs-ctx">std::shared_ptr&lt;Plan&gt; Planner::physical_optimization(std::shared_ptr&lt;Query&gt; query, Context *context)</div>
<div class="sbs-row sbs-ctx">{</div>
<div class="sbs-row sbs-add">    std::vector&lt;Condition&gt; filters;</div>
<div class="sbs-row sbs-add">    for (auto it = query-&gt;conds.begin(); it != query-&gt;conds.end();) {</div>
<div class="sbs-row sbs-add">        if (it-&gt;alternatives.empty() &amp;&amp; !it-&gt;unknown) {</div>
<div class="sbs-row sbs-add">            ++it;</div>
<div class="sbs-row sbs-add">        } else {</div>
<div class="sbs-row sbs-add">            filters.push_back(std::move(*it));</div>
<div class="sbs-row sbs-add">            it = query-&gt;conds.erase(it);</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Plan&gt; plan = make_one_rel(query);</div>
<div class="sbs-row sbs-add">    if (!filters.empty() || !query-&gt;late_filters.empty()) {</div>
<div class="sbs-row sbs-add">        auto fp = std::make_shared&lt;FilterPlan&gt;(std::move(plan), std::move(filters));</div>
<div class="sbs-row sbs-add">        fp-&gt;late_filters_ = std::move(query-&gt;late_filters);</div>
<div class="sbs-row sbs-add">        plan = std::move(fp);</div>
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
<div class="sbs-hunk">@@ -14,8 +14,10 @@</div>
<div class="sbs-row sbs-ctx">#include &lt;cstring&gt;</div>
<div class="sbs-row sbs-ctx">#include &lt;string&gt;</div>
<div class="sbs-row sbs-ctx">#include "optimizer/plan.h"</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_abstract.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_aggregate.h"</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_nestedloop_join.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_projection.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_seq_scan.h"</div>
<div class="sbs-hunk">@@ -160,6 +162,67 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 清空资源</div>
<div class="sbs-row sbs-ctx">    void drop(){}</div>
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
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 从计划树（Plan）递归构造算子树（Executor）。</div>
<div class="sbs-hunk">@@ -171,6 +234,16 @@</div>
<div class="sbs-row sbs-ctx">            return std::make_unique&lt;ProjectionExecutor&gt;(</div>
<div class="sbs-row sbs-ctx">                convert_plan_executor(x-&gt;subplan_, context),</div>
<div class="sbs-row sbs-ctx">                x-&gt;sel_cols_);</div>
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
<div class="sbs-row sbs-ctx">        } else if (auto x = std::dynamic_pointer_cast&lt;AggregatePlan&gt;(plan)) {</div>
<div class="sbs-row sbs-ctx">            // 2. 聚合计划 -&gt; 聚合算子（COUNT / MIN / MAX / SUM / AVG 最终都落在这里）：</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/portal.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -14,8 +14,10 @@</div>
<div class="sbs-row sbs-ctx">#include &lt;cstring&gt;</div>
<div class="sbs-row sbs-ctx">#include &lt;string&gt;</div>
<div class="sbs-row sbs-ctx">#include "optimizer/plan.h"</div>
<div class="sbs-row sbs-add">#include "optimizer/planner.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_abstract.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_aggregate.h"</div>
<div class="sbs-row sbs-add">#include "execution/executor_filter.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_nestedloop_join.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_projection.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_seq_scan.h"</div>
<div class="sbs-hunk">@@ -160,6 +162,67 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 清空资源</div>
<div class="sbs-row sbs-ctx">    void drop(){}</div>
<div class="sbs-row sbs-add">    static std::shared_ptr&lt;ast::Value&gt; literal_from_record(const RmRecord&amp; row, const ColMeta&amp; col) {</div>
<div class="sbs-row sbs-add">        const char* data = row.data + col.offset;</div>
<div class="sbs-row sbs-add">        if (col.type == TYPE_INT) {</div>
<div class="sbs-row sbs-add">            int value; std::memcpy(&amp;value, data, sizeof(value));</div>
<div class="sbs-row sbs-add">            return std::make_shared&lt;ast::IntLit&gt;(value);</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        if (col.type == TYPE_BIGINT || col.type == TYPE_DATETIME) {</div>
<div class="sbs-row sbs-add">            std::int64_t value; std::memcpy(&amp;value, data, sizeof(value));</div>
<div class="sbs-row sbs-add">            if (col.type == TYPE_BIGINT) return std::make_shared&lt;ast::BigIntLit&gt;(value);</div>
<div class="sbs-row sbs-add">            return std::make_shared&lt;ast::StringLit&gt;(format_datetime(value));</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        if (col.type == TYPE_STRING) {</div>
<div class="sbs-row sbs-add">            const std::string_view text(data, col.len);</div>
<div class="sbs-row sbs-add">            return std::make_shared&lt;ast::StringLit&gt;(std::string(text.substr(0, text.find('\0'))));</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        float value; std::memcpy(&amp;value, data, sizeof(value));</div>
<div class="sbs-row sbs-add">        return std::make_shared&lt;ast::FloatLit&gt;(value);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    std::shared_ptr&lt;ast::BinaryExpr&gt; bind_subquery(const std::shared_ptr&lt;ast::BinaryExpr&gt;&amp; expr, Context* context) {</div>
<div class="sbs-row sbs-add">        using Groups = std::vector&lt;std::vector&lt;std::shared_ptr&lt;ast::BinaryExpr&gt;&gt;&gt;;</div>
<div class="sbs-row sbs-add">        if (!expr-&gt;alternatives.empty()) {</div>
<div class="sbs-row sbs-add">            auto copied = expr-&gt;alternatives;</div>
<div class="sbs-row sbs-add">            for (auto&amp; g : copied) for (auto&amp; t : g) t = bind_subquery(t, context);</div>
<div class="sbs-row sbs-add">            return std::make_shared&lt;ast::BinaryExpr&gt;(std::move(copied), expr-&gt;negate);</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        if (!expr-&gt;subquery) return expr;</div>
<div class="sbs-row sbs-add">        auto query = Analyze(sm_manager_).do_analyze(expr-&gt;subquery);</div>
<div class="sbs-row sbs-add">        auto plan = std::dynamic_pointer_cast&lt;DMLPlan&gt;(Planner(sm_manager_).do_planner(std::move(query), context));</div>
<div class="sbs-row sbs-add">        auto inner = convert_plan_executor(plan-&gt;subplan_, context);</div>
<div class="sbs-row sbs-add">        if (expr-&gt;quantifier == 1) {</div>
<div class="sbs-row sbs-add">            inner-&gt;beginTuple();</div>
<div class="sbs-row sbs-add">            return std::make_shared&lt;ast::BinaryExpr&gt;(Groups&#123;&#123;}}, inner-&gt;is_end());</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        if (inner-&gt;cols().size() != 1) throw RMDBError("Subquery must return one column");</div>
<div class="sbs-row sbs-add">        const bool scalar = (expr-&gt;quantifier == 0 &amp;&amp; !expr-&gt;membership);</div>
<div class="sbs-row sbs-add">        const auto make_unknown = [] {</div>
<div class="sbs-row sbs-add">            auto n = std::make_shared&lt;ast::BinaryExpr&gt;(nullptr, ast::SV_OP_EQ, nullptr);</div>
<div class="sbs-row sbs-add">            n-&gt;unknown = true;</div>
<div class="sbs-row sbs-add">            return n;</div>
<div class="sbs-row sbs-add">        };</div>
<div class="sbs-row sbs-add">        std::vector&lt;std::shared_ptr&lt;ast::BinaryExpr&gt;&gt; comps;</div>
<div class="sbs-row sbs-add">        for (inner-&gt;beginTuple(); !inner-&gt;is_end(); inner-&gt;nextTuple()) {</div>
<div class="sbs-row sbs-add">            if (scalar &amp;&amp; !comps.empty()) throw RMDBError("Scalar subquery returned multiple rows");</div>
<div class="sbs-row sbs-add">            if (inner-&gt;is_null(0)) {</div>
<div class="sbs-row sbs-add">                comps.push_back(make_unknown());</div>
<div class="sbs-row sbs-add">            } else {</div>
<div class="sbs-row sbs-add">                auto row = inner-&gt;Next();</div>
<div class="sbs-row sbs-add">                auto lit = literal_from_record(*row, inner-&gt;cols()[0]);</div>
<div class="sbs-row sbs-add">                comps.push_back(std::make_shared&lt;ast::BinaryExpr&gt;(expr-&gt;lhs, expr-&gt;op, std::move(lit)));</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        if (scalar) return comps.empty() ? make_unknown() : comps.front();</div>
<div class="sbs-row sbs-add">        if (expr-&gt;quantifier == 3) {</div>
<div class="sbs-row sbs-add">            return std::make_shared&lt;ast::BinaryExpr&gt;(Groups{std::move(comps)}, false);</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        Groups alts;</div>
<div class="sbs-row sbs-add">        for (auto&amp; c : comps) alts.push_back({std::move(c)});</div>
<div class="sbs-row sbs-add">        if (alts.empty()) return std::make_shared&lt;ast::BinaryExpr&gt;(Groups&#123;&#123;}}, !expr-&gt;negate);</div>
<div class="sbs-row sbs-add">        return std::make_shared&lt;ast::BinaryExpr&gt;(std::move(alts), expr-&gt;negate);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 从计划树（Plan）递归构造算子树（Executor）。</div>
<div class="sbs-hunk">@@ -171,6 +234,16 @@</div>
<div class="sbs-row sbs-ctx">            return std::make_unique&lt;ProjectionExecutor&gt;(</div>
<div class="sbs-row sbs-ctx">                convert_plan_executor(x-&gt;subplan_, context),</div>
<div class="sbs-row sbs-ctx">                x-&gt;sel_cols_);</div>
<div class="sbs-row sbs-add">        } else if (auto x = std::dynamic_pointer_cast&lt;FilterPlan&gt;(plan)) {</div>
<div class="sbs-row sbs-add">            auto child = convert_plan_executor(x-&gt;child_, context);</div>
<div class="sbs-row sbs-add">            auto preds = x-&gt;predicates_;</div>
<div class="sbs-row sbs-add">            if (!x-&gt;late_filters_.empty()) {</div>
<div class="sbs-row sbs-add">                std::vector&lt;std::shared_ptr&lt;ast::BinaryExpr&gt;&gt; bound;</div>
<div class="sbs-row sbs-add">                for (const auto&amp; f : x-&gt;late_filters_) bound.push_back(bind_subquery(f, context));</div>
<div class="sbs-row sbs-add">                auto extra = Analyze(sm_manager_).bind_conditions(child-&gt;cols(), bound);</div>
<div class="sbs-row sbs-add">                preds.insert(preds.end(), extra.begin(), extra.end());</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            return std::make_unique&lt;FilterExecutor&gt;(std::move(child), std::move(preds));</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">        } else if (auto x = std::dynamic_pointer_cast&lt;AggregatePlan&gt;(plan)) {</div>
<div class="sbs-row sbs-ctx">            // 2. 聚合计划 -&gt; 聚合算子（COUNT / MIN / MAX / SUM / AVG 最终都落在这里）：</div>
</div></div>
</div>
</div>

### `src/execution/executor_abstract.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/executor_abstract.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -73,7 +73,29 @@</div>
<div class="sbs-row sbs-ctx">    // 顺序扫描和连接共用条件判断。记录必须满足所有与 AND 对应的条件。</div>
<div class="sbs-row sbs-ctx">    bool matches_conditions(const RmRecord&amp; record, const std::vector&lt;ColMeta&gt;&amp; columns,</div>
<div class="sbs-row sbs-ctx">                            const std::vector&lt;Condition&gt;&amp; conditions) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; condition : conditions) {</div>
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
<div class="sbs-row sbs-ctx">            const auto&amp; lhs = *get_col(columns, condition.lhs_col);</div>
<div class="sbs-row sbs-ctx">            const char* lhs_data = record.data + lhs.offset;</div>
<div class="sbs-row sbs-ctx">            const char* rhs_data;</div>
<div class="sbs-hunk">@@ -105,10 +127,10 @@</div>
<div class="sbs-row sbs-ctx">                return false;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        return true;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-del">   private:</div>
<div class="sbs-row sbs-ctx">    // 按 CompOp 对两个值执行相等、大小等比较，未知操作符会抛出异常。</div>
<div class="sbs-row sbs-ctx">    template &lt;typename T&gt;</div>
<div class="sbs-row sbs-ctx">    static bool compare(const T&amp; lhs, const T&amp; rhs, CompOp op) {</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/executor_abstract.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -73,7 +73,29 @@</div>
<div class="sbs-row sbs-ctx">    // 顺序扫描和连接共用条件判断。记录必须满足所有与 AND 对应的条件。</div>
<div class="sbs-row sbs-ctx">    bool matches_conditions(const RmRecord&amp; record, const std::vector&lt;ColMeta&gt;&amp; columns,</div>
<div class="sbs-row sbs-ctx">                            const std::vector&lt;Condition&gt;&amp; conditions) {</div>
<div class="sbs-row sbs-add">        return predicate_result(record, columns, conditions).value_or(false);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">   private:</div>
<div class="sbs-row sbs-add">    std::optional&lt;bool&gt; predicate_result(const RmRecord&amp; record, const std::vector&lt;ColMeta&gt;&amp; columns,</div>
<div class="sbs-row sbs-add">                                         const std::vector&lt;Condition&gt;&amp; conditions) {</div>
<div class="sbs-row sbs-add">        bool unknown = false;</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; condition : conditions) {</div>
<div class="sbs-row sbs-add">            if (condition.unknown) {</div>
<div class="sbs-row sbs-add">                unknown = true;</div>
<div class="sbs-row sbs-add">                continue;</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            if (!condition.alternatives.empty()) {</div>
<div class="sbs-row sbs-add">                std::optional&lt;bool&gt; match = false;</div>
<div class="sbs-row sbs-add">                for (const auto&amp; group : condition.alternatives) {</div>
<div class="sbs-row sbs-add">                    const auto res = predicate_result(record, columns, group);</div>
<div class="sbs-row sbs-add">                    if (res.value_or(false)) { match = true; break; }</div>
<div class="sbs-row sbs-add">                    if (!res) match.reset();</div>
<div class="sbs-row sbs-add">                }</div>
<div class="sbs-row sbs-add">                if (!match) unknown = true;</div>
<div class="sbs-row sbs-add">                else if (*match == condition.negate) return false;</div>
<div class="sbs-row sbs-add">                continue;</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-ctx">            const auto&amp; lhs = *get_col(columns, condition.lhs_col);</div>
<div class="sbs-row sbs-ctx">            const char* lhs_data = record.data + lhs.offset;</div>
<div class="sbs-row sbs-ctx">            const char* rhs_data;</div>
<div class="sbs-hunk">@@ -105,10 +127,10 @@</div>
<div class="sbs-row sbs-ctx">                return false;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-add">        if (unknown) return std::nullopt;</div>
<div class="sbs-row sbs-ctx">        return true;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 按 CompOp 对两个值执行相等、大小等比较，未知操作符会抛出异常。</div>
<div class="sbs-row sbs-ctx">    template &lt;typename T&gt;</div>
<div class="sbs-row sbs-ctx">    static bool compare(const T&amp; lhs, const T&amp; rhs, CompOp op) {</div>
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

### `src/rmdb.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/rmdb.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -105,6 +105,12 @@</div>
<div class="sbs-row sbs-ctx">        return sm_manager-&gt;fhs_.at(name)-&gt;fd();</div>
<div class="sbs-row sbs-ctx">    };</div>
<div class="sbs-row sbs-ctx">    if (const auto* query = dynamic_cast&lt;const ast::SelectStmt*&gt;(&amp;statement)) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; table : query-&gt;tabs) {</div>
<div class="sbs-row sbs-ctx">            lock_manager-&gt;lock_shared_on_table(txn, table_fd(table));</div>
<div class="sbs-row sbs-ctx">        }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/rmdb.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -105,6 +105,12 @@</div>
<div class="sbs-row sbs-ctx">        return sm_manager-&gt;fhs_.at(name)-&gt;fd();</div>
<div class="sbs-row sbs-ctx">    };</div>
<div class="sbs-row sbs-ctx">    if (const auto* query = dynamic_cast&lt;const ast::SelectStmt*&gt;(&amp;statement)) {</div>
<div class="sbs-row sbs-add">        const auto lock_sub = [&amp;](const auto&amp; self, const std::shared_ptr&lt;ast::BinaryExpr&gt;&amp; p) -&gt; void {</div>
<div class="sbs-row sbs-add">            if (p-&gt;subquery) lock_statement(*p-&gt;subquery, context);</div>
<div class="sbs-row sbs-add">            for (const auto&amp; g : p-&gt;alternatives)</div>
<div class="sbs-row sbs-add">                for (const auto&amp; t : g) self(self, t);</div>
<div class="sbs-row sbs-add">        };</div>
<div class="sbs-row sbs-add">        for (const auto&amp; p : query-&gt;conds) lock_sub(lock_sub, p);</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; table : query-&gt;tabs) {</div>
<div class="sbs-row sbs-ctx">            lock_manager-&gt;lock_shared_on_table(txn, table_fd(table));</div>
<div class="sbs-row sbs-ctx">        }</div>
</div></div>
</div>
</div>

### `src/parser/ast_printer.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/ast_printer.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -135,6 +135,11 @@</div>
<div class="sbs-row sbs-ctx">            print_val(x-&gt;col_name, offset);</div>
<div class="sbs-row sbs-ctx">            print_node(x-&gt;val, offset);</div>
<div class="sbs-row sbs-ctx">        } else if (auto x = std::dynamic_pointer_cast&lt;BinaryExpr&gt;(node)) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            std::cout &lt;&lt; "BINARY_EXPR\n";</div>
<div class="sbs-row sbs-ctx">            print_node(x-&gt;lhs, offset);</div>
<div class="sbs-row sbs-ctx">            print_val(op2str(x-&gt;op), offset);</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/ast_printer.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -135,6 +135,11 @@</div>
<div class="sbs-row sbs-ctx">            print_val(x-&gt;col_name, offset);</div>
<div class="sbs-row sbs-ctx">            print_node(x-&gt;val, offset);</div>
<div class="sbs-row sbs-ctx">        } else if (auto x = std::dynamic_pointer_cast&lt;BinaryExpr&gt;(node)) {</div>
<div class="sbs-row sbs-add">            if (!x-&gt;alternatives.empty()) {</div>
<div class="sbs-row sbs-add">                print_val(x-&gt;negate ? "NOT" : "OR", offset);</div>
<div class="sbs-row sbs-add">                for (const auto&amp; alt : x-&gt;alternatives) print_node_list(alt, offset + 2);</div>
<div class="sbs-row sbs-add">                return;</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-ctx">            std::cout &lt;&lt; "BINARY_EXPR\n";</div>
<div class="sbs-row sbs-ctx">            print_node(x-&gt;lhs, offset);</div>
<div class="sbs-row sbs-ctx">            print_val(op2str(x-&gt;op), offset);</div>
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
select id from t where id in (select id from t where x = 3.0) order by id;
select id from t where id not in (select id from t where x = 3.0) order by id;
select id from t where id in (select id from t where id < 0);
select id from t where id not in (select id from t where id < 0) order by id;
select id from t where id in (select id, x from t);
```

**结果核对（output.txt 增量）**

```text
--- 第 5 条 ---
| id |
| 3 |
| 5 |
--- 第 6 条 ---
| id |
| 1 |
--- 第 7 条 ---
| id |
--- 第 8 条 ---
| id |
| 1 |
| 3 |
| 5 |
--- 第 9 条 ---
failure
```

> **预期失败**：以上 `select id from t where id in (select id, x from t);` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：08 非相关标量子查询](./08_非相关标量子查询.md) | [下一篇：10 非相关 EXISTS 与 NOT EXISTS →](./10_非相关_EXISTS_与_NOT_EXISTS.md)
