# 45 COALESCE 与 IFNULL 空值回退

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：44 UPPER、LOWER 与 LENGTH 字符串函数](./44_UPPER_LOWER_与_LENGTH_字符串函数.md) | [下一篇：46 取模运算符 % 与 MOD 函数 →](./46_取模运算符_mod_与_MOD_函数.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 4 章 · 标量表达式 |
| 补丁编号与难度 | `61.patch` （中频 · 中） |
| SQL 写法 | `COALESCE(a, b, ...)/IFNULL(a, b)` |
| 同构变体 | NULL / CASE WHEN |
| 验收记录 | 10 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：报表查询常需将 NULL 替换为默认值或首个非空候选列。
- **代码变更**：结合记录级 NULL 位图新增 CoalesceExecutor，支持无 FROM 常量求值与表查询逐行回退。
- **实现范围**：已独立于基线实现并验收（全 NULL 返回 NULL）。

## 代码文件修改顺序

1. `src/parser/lex.l`。在词法分析中识别新增关键字或操作符记号。
2. `src/parser/yacc.y`。在语法规则中接纳新语句或子句并构造 AST 节点。
3. `src/parser/ast.h`。扩充语法树节点、枚举或语义值字段。
4. `src/common/common.h`。扩充 Value / CompOp / Condition 等内部数据结构。
5. `src/system/sm_meta.h`。扩充元数据字段及其 db.meta 序列化逻辑。
6. `src/system/sm_manager.cpp`。实现建表、删表、索引、元数据或 DDL 管理逻辑。
7. `src/analyze/analyze.h`。扩充 Query 中间表示结构。
8. `src/analyze/analyze.cpp`。完成语义校验、列解析、类型检查与 AST 转换。
9. `src/optimizer/plan.h`。新增计划节点标签与 Plan 子类。
10. `src/optimizer/planner.cpp`。将 Query 转化为对应的扫描、过滤、连接、排序或 DDL 计划。
11. `src/portal.h`。把新计划节点实例化为对应执行器算子。
12. `src/execution/executor_abstract.h`。调整公共谓词求值或空值接口。
13. `src/execution/executor_insert.h`。在插入路径执行值编码、空值或约束检查。
14. `src/execution/executor_update.h`。在更新路径执行值写入、空值或约束检查。
15. `src/execution/executor_seq_scan.h`。在顺序扫描中读取空值位图并求值谓词。
16. `src/execution/executor_index_scan.h`。在索引扫描中保持空值位图与残余谓词一致。
17. `src/execution/executor_projection.h`。在投影算子中传递列布局与空值标记。
18. `src/execution/execution_sort.h`。在排序算子中维护排序键、NULL 顺序与 Rid。
19. `src/execution/executor_coalesce.h`。新增独立执行算子头文件。

## 完整代码 Diff

### `src/parser/lex.l`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -100,6 +100,9 @@</div>
<div class="sbs-row sbs-ctx">"MAX" { return MAX; /* 最大值聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"SUM" { return SUM; /* 求和聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"AS" { return AS; /* 引出聚合结果的别名。 */ }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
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
<div class="sbs-hunk">@@ -100,6 +100,9 @@</div>
<div class="sbs-row sbs-ctx">"MAX" { return MAX; /* 最大值聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"SUM" { return SUM; /* 求和聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"AS" { return AS; /* 引出聚合结果的别名。 */ }</div>
<div class="sbs-row sbs-add">"NULL" { return SQL_NULL; }</div>
<div class="sbs-row sbs-add">"COALESCE" { return COALESCE; }</div>
<div class="sbs-row sbs-add">"IFNULL" { return IFNULL; }</div>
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
<div class="sbs-hunk">@@ -67,6 +67,10 @@</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_aggregates&gt; aggregates</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_col&gt; aggregateArg</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_str&gt; optAlias</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">%%</div>
<div class="sbs-row sbs-ctx">/* 语法入口。每次 yyparse 处理一条语句，结果放到 ast::parse_tree 中。 */</div>
<div class="sbs-hunk">@@ -189,10 +193,28 @@</div>
<div class="sbs-row sbs-ctx">        // 保留目标表、SET 赋值列表及可选的筛选条件。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;UpdateStmt&gt;($2, $4, $5);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-del">    |   SELECT selector FROM tableList optWhereClause opt_order_clause opt_limit</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 普通 SELECT 保存输出列、来源表、过滤、排序和行数上限。</div>
<div class="sbs-row sbs-del">        $$ = std::make_shared&lt;SelectStmt&gt;($2, $4, $5, $6, $7);</div>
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
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    |   SELECT aggregates FROM tableList optWhereClause opt_order_clause opt_limit</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-hunk">@@ -234,6 +256,45 @@</div>
<div class="sbs-row sbs-ctx">    |   AS IDENTIFIER { $$ = $2; }</div>
<div class="sbs-row sbs-ctx">    ;</div>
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
<div class="sbs-row sbs-ctx">/* 按声明顺序收集 CREATE TABLE 的字段定义。 */</div>
<div class="sbs-row sbs-ctx">fieldList:</div>
<div class="sbs-row sbs-ctx">        field</div>
<div class="sbs-hunk">@@ -322,6 +383,10 @@</div>
<div class="sbs-row sbs-ctx">    |   VALUE_STRING</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;StringLit&gt;($1);</div>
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
<div class="sbs-row sbs-add">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT SQL_NULL COALESCE IFNULL</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。</div>
<div class="sbs-row sbs-ctx">%token &lt;sv_str&gt; IDENTIFIER VALUE_STRING</div>
<div class="sbs-hunk">@@ -67,6 +67,10 @@</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_aggregates&gt; aggregates</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_col&gt; aggregateArg</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_str&gt; optAlias</div>
<div class="sbs-row sbs-add">%type &lt;sv_expr&gt; nullFuncExpr funcArg</div>
<div class="sbs-row sbs-add">%type &lt;sv_exprs&gt; funcArgList</div>
<div class="sbs-row sbs-add">%type &lt;sv_sel_item&gt; selectItem</div>
<div class="sbs-row sbs-add">%type &lt;sv_sel_items&gt; selectItemList</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">%%</div>
<div class="sbs-row sbs-ctx">/* 语法入口。每次 yyparse 处理一条语句，结果放到 ast::parse_tree 中。 */</div>
<div class="sbs-hunk">@@ -189,10 +193,28 @@</div>
<div class="sbs-row sbs-ctx">        // 保留目标表、SET 赋值列表及可选的筛选条件。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;UpdateStmt&gt;($2, $4, $5);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    |   SELECT '*' FROM tableList optWhereClause opt_order_clause opt_limit</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 普通 SELECT 保存输出列、来源表、过滤、排序和行数上限。</div>
<div class="sbs-row sbs-add">        $$ = std::make_shared&lt;SelectStmt&gt;(std::vector&lt;std::shared_ptr&lt;Col&gt;&gt;{}, $4, $5, $6, $7);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    |   SELECT selectItemList FROM tableList optWhereClause opt_order_clause opt_limit</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        bool has_func = false;</div>
<div class="sbs-row sbs-add">        std::vector&lt;std::shared_ptr&lt;Col&gt;&gt; cols;</div>
<div class="sbs-row sbs-add">        for (const auto&amp; item : $2) {</div>
<div class="sbs-row sbs-add">            if (item.func) has_func = true;</div>
<div class="sbs-row sbs-add">            else cols.push_back(item.col);</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        auto stmt = std::make_shared&lt;SelectStmt&gt;(has_func ? std::vector&lt;std::shared_ptr&lt;Col&gt;&gt;{} : cols, $4, $5, $6, $7);</div>
<div class="sbs-row sbs-add">        if (has_func) stmt-&gt;select_items = std::move($2);</div>
<div class="sbs-row sbs-add">        $$ = std::move(stmt);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    |   SELECT selectItemList</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        auto stmt = std::make_shared&lt;SelectStmt&gt;(std::vector&lt;std::shared_ptr&lt;Col&gt;&gt;{}, std::vector&lt;std::string&gt;{}, std::vector&lt;std::shared_ptr&lt;BinaryExpr&gt;&gt;{}, std::vector&lt;std::shared_ptr&lt;OrderBy&gt;&gt;{}, std::nullopt);</div>
<div class="sbs-row sbs-add">        stmt-&gt;select_items = std::move($2);</div>
<div class="sbs-row sbs-add">        $$ = std::move(stmt);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    |   SELECT aggregates FROM tableList optWhereClause opt_order_clause opt_limit</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-hunk">@@ -234,6 +256,45 @@</div>
<div class="sbs-row sbs-ctx">    |   AS IDENTIFIER { $$ = $2; }</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">funcArg:</div>
<div class="sbs-row sbs-add">        value { $$ = std::static_pointer_cast&lt;Expr&gt;($1); }</div>
<div class="sbs-row sbs-add">    |   col { $$ = std::static_pointer_cast&lt;Expr&gt;($1); }</div>
<div class="sbs-row sbs-add">    ;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">funcArgList:</div>
<div class="sbs-row sbs-add">        funcArg { $$ = {$1}; }</div>
<div class="sbs-row sbs-add">    |   funcArgList ',' funcArg { $$.push_back($3); }</div>
<div class="sbs-row sbs-add">    ;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">nullFuncExpr:</div>
<div class="sbs-row sbs-add">        COALESCE '(' funcArgList ')' optAlias</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        auto fn = std::make_shared&lt;NullFuncExpr&gt;();</div>
<div class="sbs-row sbs-add">        fn-&gt;func_name = "COALESCE";</div>
<div class="sbs-row sbs-add">        fn-&gt;args = std::move($3);</div>
<div class="sbs-row sbs-add">        fn-&gt;alias = std::move($5);</div>
<div class="sbs-row sbs-add">        $$ = fn;</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    |   IFNULL '(' funcArg ',' funcArg ')' optAlias</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        auto fn = std::make_shared&lt;NullFuncExpr&gt;();</div>
<div class="sbs-row sbs-add">        fn-&gt;func_name = "IFNULL";</div>
<div class="sbs-row sbs-add">        fn-&gt;args = {$3, $5};</div>
<div class="sbs-row sbs-add">        fn-&gt;alias = std::move($7);</div>
<div class="sbs-row sbs-add">        $$ = fn;</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    ;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">selectItem:</div>
<div class="sbs-row sbs-add">        col { $$ = {$1, nullptr}; }</div>
<div class="sbs-row sbs-add">    |   nullFuncExpr { $$ = {nullptr, std::dynamic_pointer_cast&lt;NullFuncExpr&gt;($1)}; }</div>
<div class="sbs-row sbs-add">    ;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">selectItemList:</div>
<div class="sbs-row sbs-add">        selectItem { $$ = {$1}; }</div>
<div class="sbs-row sbs-add">    |   selectItemList ',' selectItem { $$.push_back($3); }</div>
<div class="sbs-row sbs-add">    ;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 按声明顺序收集 CREATE TABLE 的字段定义。 */</div>
<div class="sbs-row sbs-ctx">fieldList:</div>
<div class="sbs-row sbs-ctx">        field</div>
<div class="sbs-hunk">@@ -322,6 +383,10 @@</div>
<div class="sbs-row sbs-ctx">    |   VALUE_STRING</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;StringLit&gt;($1);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    |   SQL_NULL</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        $$ = std::make_shared&lt;NullLit&gt;();</div>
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
<div class="sbs-hunk">@@ -165,6 +165,9 @@</div>
<div class="sbs-row sbs-ctx">struct Value : public Expr {</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 整数字面量节点。</div>
<div class="sbs-row sbs-ctx">struct IntLit : public Value {</div>
<div class="sbs-row sbs-ctx">    int val;  // 转换后的 int 值。</div>
<div class="sbs-hunk">@@ -300,9 +303,21 @@</div>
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
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">struct SelectStmt : public TreeNode {</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;AggregateExpr&gt; aggregates;  // 按输出顺序排列的聚合项。普通查询时为空。</div>
<div class="sbs-row sbs-del">    std::vector&lt;std::shared_ptr&lt;Col&gt;&gt; cols;  // 普通查询的显式输出列。SELECT * 时为空，由语义分析展开，聚合查询也留空。</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::string&gt; tabs;  // FROM 里的表名，包含逗号或 JOIN 引入的表。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;BinaryExpr&gt;&gt; conds;  // WHERE 的 AND 条件，无 WHERE 时为空。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;JoinExpr&gt;&gt; jointree;  // 可记录结构化连接节点，当前 yacc.y 只将 JOIN 的表名收集到 tabs。</div>
<div class="sbs-hunk">@@ -359,6 +374,9 @@</div>
<div class="sbs-row sbs-ctx">    AggregateKind sv_aggregate_kind;  // 聚合函数种类。</div>
<div class="sbs-row sbs-ctx">    AggregateExpr sv_aggregate;  // 一个完整的聚合表达式，包含函数、参数和别名。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;AggregateExpr&gt; sv_aggregates;  // SELECT 的聚合表达式列表。</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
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
<div class="sbs-hunk">@@ -165,6 +165,9 @@</div>
<div class="sbs-row sbs-ctx">struct Value : public Expr {</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">struct NullLit : public Value {</div>
<div class="sbs-row sbs-add">};</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 整数字面量节点。</div>
<div class="sbs-row sbs-ctx">struct IntLit : public Value {</div>
<div class="sbs-row sbs-ctx">    int val;  // 转换后的 int 值。</div>
<div class="sbs-hunk">@@ -300,9 +303,21 @@</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// SELECT 查询节点，供语义分析和查询计划器使用。</div>
<div class="sbs-row sbs-add">struct NullFuncExpr : public Expr {</div>
<div class="sbs-row sbs-add">    std::string func_name;</div>
<div class="sbs-row sbs-add">    std::vector&lt;std::shared_ptr&lt;Expr&gt;&gt; args;</div>
<div class="sbs-row sbs-add">    std::string alias;</div>
<div class="sbs-row sbs-add">};</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">struct SelectItem {</div>
<div class="sbs-row sbs-add">    std::shared_ptr&lt;Col&gt; col;</div>
<div class="sbs-row sbs-add">    std::shared_ptr&lt;NullFuncExpr&gt; func;</div>
<div class="sbs-row sbs-add">};</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-ctx">struct SelectStmt : public TreeNode {</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;AggregateExpr&gt; aggregates;  // 按输出顺序排列的聚合项。普通查询时为空。</div>
<div class="sbs-row sbs-add">    std::vector&lt;std::shared_ptr&lt;Col&gt;&gt; cols;</div>
<div class="sbs-row sbs-add">    std::vector&lt;SelectItem&gt; select_items;  // 普通查询的显式输出列。SELECT * 时为空，由语义分析展开，聚合查询也留空。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::string&gt; tabs;  // FROM 里的表名，包含逗号或 JOIN 引入的表。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;BinaryExpr&gt;&gt; conds;  // WHERE 的 AND 条件，无 WHERE 时为空。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;JoinExpr&gt;&gt; jointree;  // 可记录结构化连接节点，当前 yacc.y 只将 JOIN 的表名收集到 tabs。</div>
<div class="sbs-hunk">@@ -359,6 +374,9 @@</div>
<div class="sbs-row sbs-ctx">    AggregateKind sv_aggregate_kind;  // 聚合函数种类。</div>
<div class="sbs-row sbs-ctx">    AggregateExpr sv_aggregate;  // 一个完整的聚合表达式，包含函数、参数和别名。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;AggregateExpr&gt; sv_aggregates;  // SELECT 的聚合表达式列表。</div>
<div class="sbs-row sbs-add">    std::vector&lt;std::shared_ptr&lt;Expr&gt;&gt; sv_exprs;</div>
<div class="sbs-row sbs-add">    SelectItem sv_sel_item;</div>
<div class="sbs-row sbs-add">    std::vector&lt;SelectItem&gt; sv_sel_items;</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// yyparse 成功时写入的语句根节点。EXIT 或输入结束时为空。</div>
</div></div>
</div>
</div>

### `src/common/common.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/common/common.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -34,6 +34,7 @@</div>
<div class="sbs-row sbs-ctx">// 在字面量的 C++ 值和记录里的定长字节之间传递数据。</div>
<div class="sbs-row sbs-ctx">struct Value {</div>
<div class="sbs-row sbs-ctx">    ColType type;  // type of value</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    union {</div>
<div class="sbs-row sbs-ctx">        int int_val;      // int value</div>
<div class="sbs-row sbs-ctx">        std::int64_t bigint_val;</div>
<div class="sbs-hunk">@@ -84,6 +85,10 @@</div>
<div class="sbs-row sbs-ctx">    void init_raw(int len) {</div>
<div class="sbs-row sbs-ctx">        assert(raw == nullptr);</div>
<div class="sbs-row sbs-ctx">        raw = std::make_shared&lt;RmRecord&gt;(len);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        if (type == TYPE_INT) {</div>
<div class="sbs-row sbs-ctx">            assert(len == sizeof(int));</div>
<div class="sbs-row sbs-ctx">            *(int *)(raw-&gt;data) = int_val;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/common/common.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -34,6 +34,7 @@</div>
<div class="sbs-row sbs-ctx">// 在字面量的 C++ 值和记录里的定长字节之间传递数据。</div>
<div class="sbs-row sbs-ctx">struct Value {</div>
<div class="sbs-row sbs-ctx">    ColType type;  // type of value</div>
<div class="sbs-row sbs-add">    bool is_null = false;</div>
<div class="sbs-row sbs-ctx">    union {</div>
<div class="sbs-row sbs-ctx">        int int_val;      // int value</div>
<div class="sbs-row sbs-ctx">        std::int64_t bigint_val;</div>
<div class="sbs-hunk">@@ -84,6 +85,10 @@</div>
<div class="sbs-row sbs-ctx">    void init_raw(int len) {</div>
<div class="sbs-row sbs-ctx">        assert(raw == nullptr);</div>
<div class="sbs-row sbs-ctx">        raw = std::make_shared&lt;RmRecord&gt;(len);</div>
<div class="sbs-row sbs-add">        if (is_null) {</div>
<div class="sbs-row sbs-add">            std::memset(raw-&gt;data, 0, len);</div>
<div class="sbs-row sbs-add">            return;</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-ctx">        if (type == TYPE_INT) {</div>
<div class="sbs-row sbs-ctx">            assert(len == sizeof(int));</div>
<div class="sbs-row sbs-ctx">            *(int *)(raw-&gt;data) = int_val;</div>
</div></div>
</div>
</div>

### `src/system/sm_meta.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/system/sm_meta.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -178,6 +178,32 @@</div>
<div class="sbs-row sbs-ctx">    }</div>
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
<div class="sbs-row sbs-ctx">// 注意重载了操作符 &lt;&lt; 和 &gt;&gt;，这需要更底层同样重载TabMeta、ColMeta的操作符 &lt;&lt; 和 &gt;&gt;</div>
<div class="sbs-row sbs-ctx">/* 数据库元数据 */</div>
<div class="sbs-row sbs-ctx">class DbMeta {</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/system/sm_meta.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -178,6 +178,32 @@</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">/* NULL 位图辅助函数：位图紧跟定长列数据末尾，每列占 1 bit。 */</div>
<div class="sbs-row sbs-add">inline int null_bitmap_bytes(size_t col_count) {</div>
<div class="sbs-row sbs-add">    return static_cast&lt;int&gt;((col_count + 7) / 8);</div>
<div class="sbs-row sbs-add">}</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">inline int null_bitmap_offset(const TabMeta &amp;tab) {</div>
<div class="sbs-row sbs-add">    return tab.cols.empty() ? 0 : tab.cols.back().offset + tab.cols.back().len;</div>
<div class="sbs-row sbs-add">}</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">inline int null_bitmap_offset(const std::vector&lt;ColMeta&gt; &amp;cols) {</div>
<div class="sbs-row sbs-add">    return cols.empty() ? 0 : cols.back().offset + cols.back().len;</div>
<div class="sbs-row sbs-add">}</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">inline bool record_is_null(const char *data, int bm_off, size_t idx) {</div>
<div class="sbs-row sbs-add">    return ((static_cast&lt;unsigned char&gt;(data[bm_off + idx / 8]) &gt;&gt; (idx % 8)) &amp; 1u) != 0;</div>
<div class="sbs-row sbs-add">}</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">inline void record_set_null(char *data, int bm_off, size_t idx, bool is_null) {</div>
<div class="sbs-row sbs-add">    auto &amp;byte = reinterpret_cast&lt;unsigned char &amp;&gt;(data[bm_off + idx / 8]);</div>
<div class="sbs-row sbs-add">    if (is_null) {</div>
<div class="sbs-row sbs-add">        byte |= static_cast&lt;unsigned char&gt;(1u &lt;&lt; (idx % 8));</div>
<div class="sbs-row sbs-add">    } else {</div>
<div class="sbs-row sbs-add">        byte &amp;= static_cast&lt;unsigned char&gt;(~(1u &lt;&lt; (idx % 8)));</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">}</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 注意重载了操作符 &lt;&lt; 和 &gt;&gt;，这需要更底层同样重载TabMeta、ColMeta的操作符 &lt;&lt; 和 &gt;&gt;</div>
<div class="sbs-row sbs-ctx">/* 数据库元数据 */</div>
<div class="sbs-row sbs-ctx">class DbMeta {</div>
</div></div>
</div>
</div>

### `src/system/sm_manager.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/system/sm_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -287,7 +287,7 @@</div>
<div class="sbs-row sbs-ctx">        tab.cols.push_back(col);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    // Create &amp; open record file</div>
<div class="sbs-row sbs-del">    int record_size = curr_offset;  // record_size就是col meta所占的大小（表的元数据也是以记录的形式进行存储的）</div>
<div class="sbs-row sbs-ctx">    if (context != nullptr &amp;&amp; context-&gt;log_mgr_ != nullptr) {</div>
<div class="sbs-row sbs-ctx">        context-&gt;log_mgr_-&gt;log_reset_table(tab_name);</div>
<div class="sbs-row sbs-ctx">    }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/system/sm_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -287,7 +287,7 @@</div>
<div class="sbs-row sbs-ctx">        tab.cols.push_back(col);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    // Create &amp; open record file</div>
<div class="sbs-row sbs-add">    int record_size = curr_offset + null_bitmap_bytes(tab.cols.size());</div>
<div class="sbs-row sbs-ctx">    if (context != nullptr &amp;&amp; context-&gt;log_mgr_ != nullptr) {</div>
<div class="sbs-row sbs-ctx">        context-&gt;log_mgr_-&gt;log_reset_table(tab_name);</div>
<div class="sbs-row sbs-ctx">    }</div>
</div></div>
</div>
</div>

### `src/analyze/analyze.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/analyze/analyze.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -27,6 +27,19 @@</div>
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
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">class Query{</div>
<div class="sbs-row sbs-ctx">    public:</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;ast::TreeNode&gt; parse;</div>
<div class="sbs-hunk">@@ -36,6 +49,7 @@</div>
<div class="sbs-row sbs-ctx">    // 投影列</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;TabCol&gt; cols;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;AggregateSpec&gt; aggregates;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 表名</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::string&gt; tables;</div>
<div class="sbs-row sbs-ctx">    // update 的set 值</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/analyze/analyze.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -27,6 +27,19 @@</div>
<div class="sbs-row sbs-ctx">    std::string name;</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">struct CoalesceItemSpec {</div>
<div class="sbs-row sbs-add">    bool is_func = false;</div>
<div class="sbs-row sbs-add">    std::string label;</div>
<div class="sbs-row sbs-add">    TabCol col;</div>
<div class="sbs-row sbs-add">    std::string func_name;</div>
<div class="sbs-row sbs-add">    struct Arg {</div>
<div class="sbs-row sbs-add">        bool is_col = false;</div>
<div class="sbs-row sbs-add">        TabCol col;</div>
<div class="sbs-row sbs-add">        Value val;</div>
<div class="sbs-row sbs-add">    };</div>
<div class="sbs-row sbs-add">    std::vector&lt;Arg&gt; args;</div>
<div class="sbs-row sbs-add">};</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-ctx">class Query{</div>
<div class="sbs-row sbs-ctx">    public:</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;ast::TreeNode&gt; parse;</div>
<div class="sbs-hunk">@@ -36,6 +49,7 @@</div>
<div class="sbs-row sbs-ctx">    // 投影列</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;TabCol&gt; cols;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;AggregateSpec&gt; aggregates;</div>
<div class="sbs-row sbs-add">    std::vector&lt;CoalesceItemSpec&gt; coalesce_items;</div>
<div class="sbs-row sbs-ctx">    // 表名</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::string&gt; tables;</div>
<div class="sbs-row sbs-ctx">    // update 的set 值</div>
</div></div>
</div>
</div>

### `src/analyze/analyze.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/analyze/analyze.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -55,6 +55,31 @@</div>
<div class="sbs-row sbs-ctx">                }</div>
<div class="sbs-row sbs-ctx">                query-&gt;aggregates.push_back(std::move(spec));</div>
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
<div class="sbs-row sbs-ctx">        } else if (query-&gt;cols.empty()) {</div>
<div class="sbs-row sbs-ctx">            // select all columns</div>
<div class="sbs-row sbs-ctx">            for (auto &amp;col : all_cols) {</div>
<div class="sbs-hunk">@@ -80,10 +105,15 @@</div>
<div class="sbs-row sbs-ctx">            const auto column = table.get_col(assignment-&gt;col_name);</div>
<div class="sbs-row sbs-ctx">            Value value = convert_sv_value(assignment-&gt;val);</div>
<div class="sbs-row sbs-ctx">            // 浮点列接受整数字面量，例如 SET score = 0。</div>
<div class="sbs-row sbs-del">            if (column-&gt;type == TYPE_FLOAT &amp;&amp; value.type == TYPE_INT) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">                value.set_float(static_cast&lt;float&gt;(value.int_val));</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            value.coerce_for_assignment(column-&gt;type);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            value.init_raw(column-&gt;len);</div>
<div class="sbs-row sbs-ctx">            query-&gt;set_clauses.push_back(SetClause{TabCol{x-&gt;tab_name, assignment-&gt;col_name}, std::move(value)});</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-hunk">@@ -193,6 +223,11 @@</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        TabMeta &amp;lhs_tab = sm_manager_-&gt;db_.get_table(cond.lhs_col.tab_name);</div>
<div class="sbs-row sbs-ctx">        auto lhs_col = lhs_tab.get_col(cond.lhs_col.col_name);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        ColType lhs_type = lhs_col-&gt;type;</div>
<div class="sbs-row sbs-ctx">        ColType rhs_type;</div>
<div class="sbs-row sbs-ctx">        if (cond.is_rhs_val) {</div>
<div class="sbs-hunk">@@ -244,6 +279,9 @@</div>
<div class="sbs-row sbs-ctx">        val.set_float(float_lit-&gt;val);</div>
<div class="sbs-row sbs-ctx">    } else if (auto str_lit = std::dynamic_pointer_cast&lt;ast::StringLit&gt;(sv_val)) {</div>
<div class="sbs-row sbs-ctx">        val.set_str(str_lit-&gt;val);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    } else {</div>
<div class="sbs-row sbs-ctx">        throw InternalError("Unexpected sv value type");</div>
<div class="sbs-row sbs-ctx">    }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/analyze/analyze.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -55,6 +55,31 @@</div>
<div class="sbs-row sbs-ctx">                }</div>
<div class="sbs-row sbs-ctx">                query-&gt;aggregates.push_back(std::move(spec));</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-add">        } else if (!x-&gt;select_items.empty()) {</div>
<div class="sbs-row sbs-add">            for (const auto&amp; item : x-&gt;select_items) {</div>
<div class="sbs-row sbs-add">                CoalesceItemSpec spec;</div>
<div class="sbs-row sbs-add">                if (item.col) {</div>
<div class="sbs-row sbs-add">                    spec.is_func = false;</div>
<div class="sbs-row sbs-add">                    spec.col = check_column(all_cols, {item.col-&gt;tab_name, item.col-&gt;col_name});</div>
<div class="sbs-row sbs-add">                    spec.label = spec.col.col_name;</div>
<div class="sbs-row sbs-add">                } else {</div>
<div class="sbs-row sbs-add">                    spec.is_func = true;</div>
<div class="sbs-row sbs-add">                    spec.func_name = item.func-&gt;func_name;</div>
<div class="sbs-row sbs-add">                    spec.label = item.func-&gt;alias.empty() ? (spec.func_name + "(...)") : item.func-&gt;alias;</div>
<div class="sbs-row sbs-add">                    for (const auto&amp; a : item.func-&gt;args) {</div>
<div class="sbs-row sbs-add">                        CoalesceItemSpec::Arg arg;</div>
<div class="sbs-row sbs-add">                        if (auto c = std::dynamic_pointer_cast&lt;ast::Col&gt;(a)) {</div>
<div class="sbs-row sbs-add">                            arg.is_col = true;</div>
<div class="sbs-row sbs-add">                            arg.col = check_column(all_cols, {c-&gt;tab_name, c-&gt;col_name});</div>
<div class="sbs-row sbs-add">                        } else if (auto v = std::dynamic_pointer_cast&lt;ast::Value&gt;(a)) {</div>
<div class="sbs-row sbs-add">                            arg.is_col = false;</div>
<div class="sbs-row sbs-add">                            arg.val = convert_sv_value(v);</div>
<div class="sbs-row sbs-add">                        }</div>
<div class="sbs-row sbs-add">                        spec.args.push_back(std::move(arg));</div>
<div class="sbs-row sbs-add">                    }</div>
<div class="sbs-row sbs-add">                }</div>
<div class="sbs-row sbs-add">                query-&gt;coalesce_items.push_back(std::move(spec));</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-ctx">        } else if (query-&gt;cols.empty()) {</div>
<div class="sbs-row sbs-ctx">            // select all columns</div>
<div class="sbs-row sbs-ctx">            for (auto &amp;col : all_cols) {</div>
<div class="sbs-hunk">@@ -80,10 +105,15 @@</div>
<div class="sbs-row sbs-ctx">            const auto column = table.get_col(assignment-&gt;col_name);</div>
<div class="sbs-row sbs-ctx">            Value value = convert_sv_value(assignment-&gt;val);</div>
<div class="sbs-row sbs-ctx">            // 浮点列接受整数字面量，例如 SET score = 0。</div>
<div class="sbs-row sbs-add">            if (value.is_null) {</div>
<div class="sbs-row sbs-add">                value.type = column-&gt;type;</div>
<div class="sbs-row sbs-add">            } else {</div>
<div class="sbs-row sbs-add">                // 浮点列接受整数字面量，例如 SET score = 0。</div>
<div class="sbs-row sbs-add">                if (column-&gt;type == TYPE_FLOAT &amp;&amp; value.type == TYPE_INT) {</div>
<div class="sbs-row sbs-ctx">                value.set_float(static_cast&lt;float&gt;(value.int_val));</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            value.coerce_for_assignment(column-&gt;type);</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-ctx">            value.init_raw(column-&gt;len);</div>
<div class="sbs-row sbs-ctx">            query-&gt;set_clauses.push_back(SetClause{TabCol{x-&gt;tab_name, assignment-&gt;col_name}, std::move(value)});</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-hunk">@@ -193,6 +223,11 @@</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        TabMeta &amp;lhs_tab = sm_manager_-&gt;db_.get_table(cond.lhs_col.tab_name);</div>
<div class="sbs-row sbs-ctx">        auto lhs_col = lhs_tab.get_col(cond.lhs_col.col_name);</div>
<div class="sbs-row sbs-add">        if (cond.is_rhs_val &amp;&amp; cond.rhs_val.is_null) {</div>
<div class="sbs-row sbs-add">            cond.rhs_val.type = lhs_col-&gt;type;</div>
<div class="sbs-row sbs-add">            cond.rhs_val.init_raw(lhs_col-&gt;len);</div>
<div class="sbs-row sbs-add">            continue;</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-ctx">        ColType lhs_type = lhs_col-&gt;type;</div>
<div class="sbs-row sbs-ctx">        ColType rhs_type;</div>
<div class="sbs-row sbs-ctx">        if (cond.is_rhs_val) {</div>
<div class="sbs-hunk">@@ -244,6 +279,9 @@</div>
<div class="sbs-row sbs-ctx">        val.set_float(float_lit-&gt;val);</div>
<div class="sbs-row sbs-ctx">    } else if (auto str_lit = std::dynamic_pointer_cast&lt;ast::StringLit&gt;(sv_val)) {</div>
<div class="sbs-row sbs-ctx">        val.set_str(str_lit-&gt;val);</div>
<div class="sbs-row sbs-add">    } else if (std::dynamic_pointer_cast&lt;ast::NullLit&gt;(sv_val)) {</div>
<div class="sbs-row sbs-add">        val.type = TYPE_INT;</div>
<div class="sbs-row sbs-add">        val.is_null = true;</div>
<div class="sbs-row sbs-ctx">    } else {</div>
<div class="sbs-row sbs-ctx">        throw InternalError("Unexpected sv value type");</div>
<div class="sbs-row sbs-ctx">    }</div>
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
<div class="sbs-row sbs-add">    T_Coalesce</div>
<div class="sbs-row sbs-ctx">} PlanTag;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 查询执行计划</div>
<div class="sbs-hunk">@@ -111,6 +112,16 @@</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 保存子计划和最终列顺序，执行时根据子记录布局取字段。</div>
<div class="sbs-row sbs-add">class CoalescePlan : public Plan {</div>
<div class="sbs-row sbs-add">public:</div>
<div class="sbs-row sbs-add">    std::shared_ptr&lt;Plan&gt; subplan_;</div>
<div class="sbs-row sbs-add">    std::vector&lt;CoalesceItemSpec&gt; items_;</div>
<div class="sbs-row sbs-add">    CoalescePlan(std::shared_ptr&lt;Plan&gt; subplan, std::vector&lt;CoalesceItemSpec&gt; items)</div>
<div class="sbs-row sbs-add">        : subplan_(std::move(subplan)), items_(std::move(items)) {</div>
<div class="sbs-row sbs-add">        tag = T_Coalesce;</div>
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
<div class="sbs-hunk">@@ -34,7 +34,7 @@</div>
<div class="sbs-row sbs-ctx">            bool equal = false;</div>
<div class="sbs-row sbs-ctx">            bool range = false;</div>
<div class="sbs-row sbs-ctx">            for (const auto&amp; cond : curr_conds) {</div>
<div class="sbs-row sbs-del">                if (!cond.is_rhs_val || cond.lhs_col.tab_name != tab_name ||</div>
<div class="sbs-row sbs-ctx">                    cond.lhs_col.col_name != column.name || cond.rhs_val.type != column.type) {</div>
<div class="sbs-row sbs-ctx">                    continue;</div>
<div class="sbs-row sbs-ctx">                }</div>
<div class="sbs-hunk">@@ -190,6 +190,10 @@</div>
<div class="sbs-row sbs-ctx">            table_scan_executors[i] =</div>
<div class="sbs-row sbs-ctx">                std::make_shared&lt;ScanPlan&gt;(T_IndexScan, sm_manager_, tables[i], curr_conds, index_col_names);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    // 只有一个表，不需要join。</div>
<div class="sbs-row sbs-ctx">    if(tables.size() == 1)</div>
<div class="sbs-hunk">@@ -325,6 +329,9 @@</div>
<div class="sbs-row sbs-ctx">    //物理优化</div>
<div class="sbs-row sbs-ctx">    auto sel_cols = query-&gt;cols;</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Plan&gt; plannerRoot = physical_optimization(query, context);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    if (!query-&gt;aggregates.empty()) {</div>
<div class="sbs-row sbs-ctx">        auto aggregate = std::make_shared&lt;AggregatePlan&gt;(std::move(plannerRoot), std::move(query-&gt;aggregates));</div>
<div class="sbs-row sbs-ctx">        const auto stmt = std::dynamic_pointer_cast&lt;ast::SelectStmt&gt;(query-&gt;parse);</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/planner.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -34,7 +34,7 @@</div>
<div class="sbs-row sbs-ctx">            bool equal = false;</div>
<div class="sbs-row sbs-ctx">            bool range = false;</div>
<div class="sbs-row sbs-ctx">            for (const auto&amp; cond : curr_conds) {</div>
<div class="sbs-row sbs-add">                if (!cond.is_rhs_val || cond.rhs_val.is_null || cond.lhs_col.tab_name != tab_name ||</div>
<div class="sbs-row sbs-ctx">                    cond.lhs_col.col_name != column.name || cond.rhs_val.type != column.type) {</div>
<div class="sbs-row sbs-ctx">                    continue;</div>
<div class="sbs-row sbs-ctx">                }</div>
<div class="sbs-hunk">@@ -190,6 +190,10 @@</div>
<div class="sbs-row sbs-ctx">            table_scan_executors[i] =</div>
<div class="sbs-row sbs-ctx">                std::make_shared&lt;ScanPlan&gt;(T_IndexScan, sm_manager_, tables[i], curr_conds, index_col_names);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    // 只有一个表，不需要join。</div>
<div class="sbs-row sbs-add">    if (tables.empty()) {</div>
<div class="sbs-row sbs-add">        return nullptr;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    // 只有一个表，不需要join。</div>
<div class="sbs-row sbs-ctx">    if(tables.size() == 1)</div>
<div class="sbs-hunk">@@ -325,6 +329,9 @@</div>
<div class="sbs-row sbs-ctx">    //物理优化</div>
<div class="sbs-row sbs-ctx">    auto sel_cols = query-&gt;cols;</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Plan&gt; plannerRoot = physical_optimization(query, context);</div>
<div class="sbs-row sbs-add">    if (!query-&gt;coalesce_items.empty()) {</div>
<div class="sbs-row sbs-add">        return std::make_shared&lt;CoalescePlan&gt;(std::move(plannerRoot), std::move(query-&gt;coalesce_items));</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">    if (!query-&gt;aggregates.empty()) {</div>
<div class="sbs-row sbs-ctx">        auto aggregate = std::make_shared&lt;AggregatePlan&gt;(std::move(plannerRoot), std::move(query-&gt;aggregates));</div>
<div class="sbs-row sbs-ctx">        const auto stmt = std::dynamic_pointer_cast&lt;ast::SelectStmt&gt;(query-&gt;parse);</div>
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
<div class="sbs-hunk">@@ -172,6 +173,8 @@</div>
<div class="sbs-row sbs-ctx">                convert_plan_executor(x-&gt;subplan_, context),</div>
<div class="sbs-row sbs-ctx">                x-&gt;sel_cols_);</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        } else if (auto x = std::dynamic_pointer_cast&lt;AggregatePlan&gt;(plan)) {</div>
<div class="sbs-row sbs-ctx">            // 2. 聚合计划 -&gt; 聚合算子（COUNT / MIN / MAX / SUM / AVG 最终都落在这里）：</div>
<div class="sbs-row sbs-ctx">            //    先递归造出子算子，再把聚合任务列表 aggregates_ 原样交给 AggregateExecutor</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/portal.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -16,6 +16,7 @@</div>
<div class="sbs-row sbs-ctx">#include "optimizer/plan.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_abstract.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_aggregate.h"</div>
<div class="sbs-row sbs-add">#include "execution/executor_coalesce.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_nestedloop_join.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_projection.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_seq_scan.h"</div>
<div class="sbs-hunk">@@ -172,6 +173,8 @@</div>
<div class="sbs-row sbs-ctx">                convert_plan_executor(x-&gt;subplan_, context),</div>
<div class="sbs-row sbs-ctx">                x-&gt;sel_cols_);</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">        } else if (auto x = std::dynamic_pointer_cast&lt;CoalescePlan&gt;(plan)) {</div>
<div class="sbs-row sbs-add">            return std::make_unique&lt;CoalesceExecutor&gt;(x-&gt;subplan_ ? convert_plan_executor(x-&gt;subplan_, context) : nullptr, x-&gt;items_);</div>
<div class="sbs-row sbs-ctx">        } else if (auto x = std::dynamic_pointer_cast&lt;AggregatePlan&gt;(plan)) {</div>
<div class="sbs-row sbs-ctx">            // 2. 聚合计划 -&gt; 聚合算子（COUNT / MIN / MAX / SUM / AVG 最终都落在这里）：</div>
<div class="sbs-row sbs-ctx">            //    先递归造出子算子，再把聚合任务列表 aggregates_ 原样交给 AggregateExecutor</div>
</div></div>
</div>
</div>

### `src/execution/executor_abstract.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/executor_abstract.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -72,20 +72,27 @@</div>
<div class="sbs-row sbs-ctx">   protected:</div>
<div class="sbs-row sbs-ctx">    // 顺序扫描和连接共用条件判断。记录必须满足所有与 AND 对应的条件。</div>
<div class="sbs-row sbs-ctx">    bool matches_conditions(const RmRecord&amp; record, const std::vector&lt;ColMeta&gt;&amp; columns,</div>
<div class="sbs-row sbs-del">                            const std::vector&lt;Condition&gt;&amp; conditions) {</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; condition : conditions) {</div>
<div class="sbs-row sbs-del">            const auto&amp; lhs = *get_col(columns, condition.lhs_col);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            const char* lhs_data = record.data + lhs.offset;</div>
<div class="sbs-row sbs-ctx">            const char* rhs_data;</div>
<div class="sbs-row sbs-ctx">            ColType rhs_type;</div>
<div class="sbs-row sbs-ctx">            size_t rhs_len;</div>
<div class="sbs-row sbs-ctx">            // 比较右侧可以是分析阶段编码好的常量，也可以是当前记录中的另一列。</div>
<div class="sbs-row sbs-ctx">            if (condition.is_rhs_val) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">                rhs_data = condition.rhs_val.raw-&gt;data;</div>
<div class="sbs-row sbs-ctx">                rhs_type = condition.rhs_val.type;</div>
<div class="sbs-row sbs-ctx">                rhs_len = condition.rhs_val.raw-&gt;size;</div>
<div class="sbs-row sbs-ctx">            } else {</div>
<div class="sbs-row sbs-del">                const auto&amp; rhs = *get_col(columns, condition.rhs_col);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">                rhs_data = record.data + rhs.offset;</div>
<div class="sbs-row sbs-ctx">                rhs_type = rhs.type;</div>
<div class="sbs-row sbs-ctx">                rhs_len = rhs.len;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/executor_abstract.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -72,20 +72,27 @@</div>
<div class="sbs-row sbs-ctx">   protected:</div>
<div class="sbs-row sbs-ctx">    // 顺序扫描和连接共用条件判断。记录必须满足所有与 AND 对应的条件。</div>
<div class="sbs-row sbs-ctx">    bool matches_conditions(const RmRecord&amp; record, const std::vector&lt;ColMeta&gt;&amp; columns,</div>
<div class="sbs-row sbs-add">                            const std::vector&lt;Condition&gt;&amp; conditions, int null_bm_off = -1) {</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; condition : conditions) {</div>
<div class="sbs-row sbs-add">            const auto lhs_it = get_col(columns, condition.lhs_col);</div>
<div class="sbs-row sbs-add">            const size_t lhs_idx = static_cast&lt;size_t&gt;(lhs_it - columns.begin());</div>
<div class="sbs-row sbs-add">            if (null_bm_off &gt;= 0 &amp;&amp; record_is_null(record.data, null_bm_off, lhs_idx)) return false;</div>
<div class="sbs-row sbs-add">            const auto&amp; lhs = *lhs_it;</div>
<div class="sbs-row sbs-ctx">            const char* lhs_data = record.data + lhs.offset;</div>
<div class="sbs-row sbs-ctx">            const char* rhs_data;</div>
<div class="sbs-row sbs-ctx">            ColType rhs_type;</div>
<div class="sbs-row sbs-ctx">            size_t rhs_len;</div>
<div class="sbs-row sbs-ctx">            // 比较右侧可以是分析阶段编码好的常量，也可以是当前记录中的另一列。</div>
<div class="sbs-row sbs-ctx">            if (condition.is_rhs_val) {</div>
<div class="sbs-row sbs-add">                if (condition.rhs_val.is_null) return false;</div>
<div class="sbs-row sbs-ctx">                rhs_data = condition.rhs_val.raw-&gt;data;</div>
<div class="sbs-row sbs-ctx">                rhs_type = condition.rhs_val.type;</div>
<div class="sbs-row sbs-ctx">                rhs_len = condition.rhs_val.raw-&gt;size;</div>
<div class="sbs-row sbs-ctx">            } else {</div>
<div class="sbs-row sbs-add">                const auto rhs_it = get_col(columns, condition.rhs_col);</div>
<div class="sbs-row sbs-add">                const size_t rhs_idx = static_cast&lt;size_t&gt;(rhs_it - columns.begin());</div>
<div class="sbs-row sbs-add">                if (null_bm_off &gt;= 0 &amp;&amp; record_is_null(record.data, null_bm_off, rhs_idx)) return false;</div>
<div class="sbs-row sbs-add">                const auto&amp; rhs = *rhs_it;</div>
<div class="sbs-row sbs-ctx">                rhs_data = record.data + rhs.offset;</div>
<div class="sbs-row sbs-ctx">                rhs_type = rhs.type;</div>
<div class="sbs-row sbs-ctx">                rhs_len = rhs.len;</div>
</div></div>
</div>
</div>

### `src/execution/executor_insert.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/executor_insert.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -41,12 +41,19 @@</div>
<div class="sbs-row sbs-ctx">    // 检查并编码各列值，将记录写入数据文件并为已有索引插入键值。</div>
<div class="sbs-row sbs-ctx">    std::unique_ptr&lt;RmRecord&gt; Next() override {</div>
<div class="sbs-row sbs-ctx">        RmRecord rec(fh_-&gt;get_file_hdr().record_size);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        for (size_t i = 0; i &lt; values_.size(); i++) {</div>
<div class="sbs-row sbs-ctx">            auto &amp;col = tab_.cols[i];</div>
<div class="sbs-row sbs-ctx">            auto &amp;val = values_[i];</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            val.coerce_for_assignment(col.type);</div>
<div class="sbs-row sbs-ctx">            val.init_raw(col.len);</div>
<div class="sbs-row sbs-ctx">            memcpy(rec.data + col.offset, val.raw-&gt;data, col.len);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        Transaction* txn = context_ == nullptr ? nullptr : context_-&gt;txn_;</div>
<div class="sbs-row sbs-ctx">        LockManager* lock_mgr = context_ == nullptr ? nullptr : context_-&gt;lock_mgr_;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/executor_insert.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -41,12 +41,19 @@</div>
<div class="sbs-row sbs-ctx">    // 检查并编码各列值，将记录写入数据文件并为已有索引插入键值。</div>
<div class="sbs-row sbs-ctx">    std::unique_ptr&lt;RmRecord&gt; Next() override {</div>
<div class="sbs-row sbs-ctx">        RmRecord rec(fh_-&gt;get_file_hdr().record_size);</div>
<div class="sbs-row sbs-add">        std::memset(rec.data, 0, rec.size);</div>
<div class="sbs-row sbs-add">        const int bm_off = null_bitmap_offset(tab_);</div>
<div class="sbs-row sbs-ctx">        for (size_t i = 0; i &lt; values_.size(); i++) {</div>
<div class="sbs-row sbs-ctx">            auto &amp;col = tab_.cols[i];</div>
<div class="sbs-row sbs-ctx">            auto &amp;val = values_[i];</div>
<div class="sbs-row sbs-add">            if (val.is_null) {</div>
<div class="sbs-row sbs-add">                record_set_null(rec.data, bm_off, i, true);</div>
<div class="sbs-row sbs-add">                continue;</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-ctx">            val.coerce_for_assignment(col.type);</div>
<div class="sbs-row sbs-ctx">            val.init_raw(col.len);</div>
<div class="sbs-row sbs-ctx">            memcpy(rec.data + col.offset, val.raw-&gt;data, col.len);</div>
<div class="sbs-row sbs-add">            record_set_null(rec.data, bm_off, i, false);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        Transaction* txn = context_ == nullptr ? nullptr : context_-&gt;txn_;</div>
<div class="sbs-row sbs-ctx">        LockManager* lock_mgr = context_ == nullptr ? nullptr : context_-&gt;lock_mgr_;</div>
</div></div>
</div>
</div>

### `src/execution/executor_update.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/executor_update.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -67,8 +67,11 @@</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            auto before = fh_-&gt;get_record(rid, context_);</div>
<div class="sbs-row sbs-ctx">            RmRecord after(*before);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            for (const auto&amp; assignment : set_clauses_) {</div>
<div class="sbs-row sbs-ctx">                const auto col = tab_.get_col(assignment.lhs.col_name);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">                std::memcpy(after.data + col-&gt;offset, assignment.rhs.raw-&gt;data, col-&gt;len);</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            sm_manager_-&gt;check_index_keys(tab_, after.data, &amp;rid, txn, lock_mgr);</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/executor_update.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -67,8 +67,11 @@</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            auto before = fh_-&gt;get_record(rid, context_);</div>
<div class="sbs-row sbs-ctx">            RmRecord after(*before);</div>
<div class="sbs-row sbs-add">            const int bm_off = null_bitmap_offset(tab_);</div>
<div class="sbs-row sbs-ctx">            for (const auto&amp; assignment : set_clauses_) {</div>
<div class="sbs-row sbs-ctx">                const auto col = tab_.get_col(assignment.lhs.col_name);</div>
<div class="sbs-row sbs-add">                const size_t col_idx = static_cast&lt;size_t&gt;(col - tab_.cols.begin());</div>
<div class="sbs-row sbs-add">                record_set_null(after.data, bm_off, col_idx, assignment.rhs.is_null);</div>
<div class="sbs-row sbs-ctx">                std::memcpy(after.data + col-&gt;offset, assignment.rhs.raw-&gt;data, col-&gt;len);</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            sm_manager_-&gt;check_index_keys(tab_, after.data, &amp;rid, txn, lock_mgr);</div>
</div></div>
</div>
</div>

### `src/execution/executor_seq_scan.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/executor_seq_scan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -37,7 +37,7 @@</div>
<div class="sbs-row sbs-ctx">        current_record_.reset();</div>
<div class="sbs-row sbs-ctx">        while (!scan_-&gt;is_end()) {</div>
<div class="sbs-row sbs-ctx">            auto record = fh_-&gt;get_record(scan_-&gt;rid(), context_);</div>
<div class="sbs-row sbs-del">            if (matches_conditions(*record, cols_, fed_conds_)) {</div>
<div class="sbs-row sbs-ctx">                rid_ = scan_-&gt;rid();</div>
<div class="sbs-row sbs-ctx">                current_record_ = std::move(record);</div>
<div class="sbs-row sbs-ctx">                return;</div>
<div class="sbs-hunk">@@ -87,6 +87,9 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 判断当前是否还有可输出的记录。</div>
<div class="sbs-row sbs-ctx">    bool is_end() const override { return current_record_ == nullptr; }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 返回表中一条定长记录占用的字节数。</div>
<div class="sbs-row sbs-ctx">    size_t tupleLen() const override { return len_; }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/executor_seq_scan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -37,7 +37,7 @@</div>
<div class="sbs-row sbs-ctx">        current_record_.reset();</div>
<div class="sbs-row sbs-ctx">        while (!scan_-&gt;is_end()) {</div>
<div class="sbs-row sbs-ctx">            auto record = fh_-&gt;get_record(scan_-&gt;rid(), context_);</div>
<div class="sbs-row sbs-add">            if (matches_conditions(*record, cols_, fed_conds_, null_bitmap_offset(cols_))) {</div>
<div class="sbs-row sbs-ctx">                rid_ = scan_-&gt;rid();</div>
<div class="sbs-row sbs-ctx">                current_record_ = std::move(record);</div>
<div class="sbs-row sbs-ctx">                return;</div>
<div class="sbs-hunk">@@ -87,6 +87,9 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 判断当前是否还有可输出的记录。</div>
<div class="sbs-row sbs-ctx">    bool is_end() const override { return current_record_ == nullptr; }</div>
<div class="sbs-row sbs-add">    bool is_null(size_t column) const override {</div>
<div class="sbs-row sbs-add">        return current_record_ != nullptr &amp;&amp; record_is_null(current_record_-&gt;data, null_bitmap_offset(cols_), column);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 返回表中一条定长记录占用的字节数。</div>
<div class="sbs-row sbs-ctx">    size_t tupleLen() const override { return len_; }</div>
</div></div>
</div>
</div>

### `src/execution/executor_index_scan.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/executor_index_scan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -55,7 +55,7 @@</div>
<div class="sbs-row sbs-ctx">        while (!scan_-&gt;is_end()) {</div>
<div class="sbs-row sbs-ctx">            const Rid candidate = scan_-&gt;rid();</div>
<div class="sbs-row sbs-ctx">            auto record = file_-&gt;get_record(candidate, context_);</div>
<div class="sbs-row sbs-del">            if (matches_conditions(*record, columns_, conditions_)) {</div>
<div class="sbs-row sbs-ctx">                current_rid_ = candidate;</div>
<div class="sbs-row sbs-ctx">                current_ = std::move(record);</div>
<div class="sbs-row sbs-ctx">                return;</div>
<div class="sbs-hunk">@@ -147,6 +147,9 @@</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    bool is_end() const override { return current_ == nullptr; }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    size_t tupleLen() const override { return file_-&gt;get_file_hdr().record_size; }</div>
<div class="sbs-row sbs-ctx">    const std::vector&lt;ColMeta&gt;&amp; cols() const override { return columns_; }</div>
<div class="sbs-row sbs-ctx">    std::unique_ptr&lt;RmRecord&gt; Next() override {</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/executor_index_scan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -55,7 +55,7 @@</div>
<div class="sbs-row sbs-ctx">        while (!scan_-&gt;is_end()) {</div>
<div class="sbs-row sbs-ctx">            const Rid candidate = scan_-&gt;rid();</div>
<div class="sbs-row sbs-ctx">            auto record = file_-&gt;get_record(candidate, context_);</div>
<div class="sbs-row sbs-add">            if (matches_conditions(*record, columns_, conditions_, null_bitmap_offset(columns_))) {</div>
<div class="sbs-row sbs-ctx">                current_rid_ = candidate;</div>
<div class="sbs-row sbs-ctx">                current_ = std::move(record);</div>
<div class="sbs-row sbs-ctx">                return;</div>
<div class="sbs-hunk">@@ -147,6 +147,9 @@</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    bool is_end() const override { return current_ == nullptr; }</div>
<div class="sbs-row sbs-add">    bool is_null(size_t column) const override {</div>
<div class="sbs-row sbs-add">        return current_ != nullptr &amp;&amp; record_is_null(current_-&gt;data, null_bitmap_offset(columns_), column);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">    size_t tupleLen() const override { return file_-&gt;get_file_hdr().record_size; }</div>
<div class="sbs-row sbs-ctx">    const std::vector&lt;ColMeta&gt;&amp; cols() const override { return columns_; }</div>
<div class="sbs-row sbs-ctx">    std::unique_ptr&lt;RmRecord&gt; Next() override {</div>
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
<div class="sbs-hunk">@@ -18,30 +18,54 @@</div>
<div class="sbs-row sbs-ctx">class SortExecutor : public AbstractExecutor {</div>
<div class="sbs-row sbs-ctx">    using File = std::unique_ptr&lt;std::FILE, decltype(&amp;std::fclose)&gt;;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    struct RunRow {</div>
<div class="sbs-row sbs-ctx">        size_t run;</div>
<div class="sbs-row sbs-del">        std::shared_ptr&lt;RmRecord&gt; row;</div>
<div class="sbs-row sbs-ctx">    };</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    struct MergeOrder {</div>
<div class="sbs-row sbs-ctx">        const SortExecutor* owner;</div>
<div class="sbs-row sbs-ctx">        bool operator()(const RunRow&amp; a, const RunRow&amp; b) const {</div>
<div class="sbs-row sbs-del">            const int order = owner-&gt;compare(*a.row, *b.row);</div>
<div class="sbs-row sbs-ctx">            return order == 0 ? a.run &gt; b.run : order &gt; 0;</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">    };</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::unique_ptr&lt;AbstractExecutor&gt; child_;</div>
<div class="sbs-row sbs-del">    std::vector&lt;std::pair&lt;ColMeta, bool&gt;&gt; keys_;</div>
<div class="sbs-row sbs-ctx">    std::optional&lt;size_t&gt; limit_;</div>
<div class="sbs-row sbs-ctx">    size_t emitted_ = 0;</div>
<div class="sbs-row sbs-del">    std::vector&lt;std::unique_ptr&lt;RmRecord&gt;&gt; memory_;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;File&gt; runs_;</div>
<div class="sbs-row sbs-ctx">    std::priority_queue&lt;RunRow, std::vector&lt;RunRow&gt;, MergeOrder&gt; merge_{MergeOrder{this}};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-del">    int compare(const RmRecord&amp; lhs, const RmRecord&amp; rhs) const {</div>
<div class="sbs-row sbs-del">        for (const auto&amp; [column, descending] : keys_) {</div>
<div class="sbs-row sbs-del">            const auto result = ix_compare(lhs.data + column.offset, rhs.data + column.offset, column.type, column.len);</div>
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
<div class="sbs-row sbs-ctx">            if (result != 0) {</div>
<div class="sbs-row sbs-ctx">                if (!descending) {</div>
<div class="sbs-row sbs-ctx">                    return result;</div>
<div class="sbs-hunk">@@ -60,16 +84,37 @@</div>
<div class="sbs-row sbs-ctx">        return file;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-del">    void write_row(std::FILE* file, const RmRecord&amp; row) {</div>
<div class="sbs-row sbs-del">        if (std::fwrite(row.data, tupleLen(), 1, file) != 1) {</div>
<div class="sbs-row sbs-ctx">            throw UnixError();</div>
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
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    void read_head(size_t i) {</div>
<div class="sbs-row sbs-ctx">        auto row = std::make_shared&lt;RmRecord&gt;(tupleLen());</div>
<div class="sbs-row sbs-ctx">        if (std::fread(row-&gt;data, tupleLen(), 1, runs_[i].get()) == 1) {</div>
<div class="sbs-row sbs-del">            merge_.push({i, std::move(row)});</div>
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
<div class="sbs-row sbs-ctx">        } else if (std::ferror(runs_[i].get())) {</div>
<div class="sbs-row sbs-ctx">            throw UnixError();</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-hunk">@@ -88,7 +133,7 @@</div>
<div class="sbs-row sbs-ctx">        while (!merge_.empty()) {</div>
<div class="sbs-row sbs-ctx">            const auto row = merge_.top();</div>
<div class="sbs-row sbs-ctx">            merge_.pop();</div>
<div class="sbs-row sbs-del">            write_row(output.get(), *row.row);</div>
<div class="sbs-row sbs-ctx">            read_head(row.run);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        runs_.clear();</div>
<div class="sbs-hunk">@@ -97,7 +142,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    void sort_memory() {</div>
<div class="sbs-row sbs-ctx">        std::stable_sort(memory_.begin(), memory_.end(), [this](const auto&amp; a, const auto&amp; b) {</div>
<div class="sbs-row sbs-del">            return compare(*a, *b) &lt; 0;</div>
<div class="sbs-row sbs-ctx">        });</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -105,7 +150,7 @@</div>
<div class="sbs-row sbs-ctx">        sort_memory();</div>
<div class="sbs-row sbs-ctx">        auto run = temp_run();</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; row : memory_) {</div>
<div class="sbs-row sbs-del">            write_row(run.get(), *row);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        memory_.clear();</div>
<div class="sbs-row sbs-ctx">        runs_.push_back(std::move(run));</div>
<div class="sbs-hunk">@@ -118,7 +163,8 @@</div>
<div class="sbs-row sbs-ctx">    SortExecutor(std::unique_ptr&lt;AbstractExecutor&gt; child, const std::vector&lt;SortKey&gt;&amp; keys,</div>
<div class="sbs-row sbs-ctx">                 std::optional&lt;size_t&gt; limit) : child_(std::move(child)), limit_(limit) {</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; [column, descending] : keys) {</div>
<div class="sbs-row sbs-del">            keys_.emplace_back(*get_col(child_-&gt;cols(), column), descending);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -139,7 +185,7 @@</div>
<div class="sbs-row sbs-ctx">        // 结果超过内存预算时生成磁盘归并段，输出时每段只保留一行。</div>
<div class="sbs-row sbs-ctx">        const size_t max_rows = std::max&lt;size_t&gt;(1, 8 * 1024 * 1024 / (tupleLen() + sizeof(RmRecord) + sizeof(void*)));</div>
<div class="sbs-row sbs-ctx">        for (; !child_-&gt;is_end(); child_-&gt;nextTuple()) {</div>
<div class="sbs-row sbs-del">            memory_.push_back(child_-&gt;Next());</div>
<div class="sbs-row sbs-ctx">            if (memory_.size() == max_rows) {</div>
<div class="sbs-row sbs-ctx">                spill();</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-hunk">@@ -187,10 +233,15 @@</div>
<div class="sbs-row sbs-ctx">        if (keys_.empty()) {</div>
<div class="sbs-row sbs-ctx">            return child_-&gt;Next();</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-del">        return std::make_unique&lt;RmRecord&gt;(runs_.empty() ? *memory_[emitted_] : *merge_.top().row);</div>
<div class="sbs-row sbs-del">    }</div>
<div class="sbs-row sbs-del">&nbsp;</div>
<div class="sbs-row sbs-del">    bool is_null(size_t column) const override { return keys_.empty() &amp;&amp; child_-&gt;is_null(column); }</div>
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
<div class="sbs-hunk">@@ -18,30 +18,54 @@</div>
<div class="sbs-row sbs-ctx">class SortExecutor : public AbstractExecutor {</div>
<div class="sbs-row sbs-ctx">    using File = std::unique_ptr&lt;std::FILE, decltype(&amp;std::fclose)&gt;;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">    struct SortEntry {</div>
<div class="sbs-row sbs-add">        std::shared_ptr&lt;RmRecord&gt; row;</div>
<div class="sbs-row sbs-add">        std::vector&lt;bool&gt; nulls;</div>
<div class="sbs-row sbs-add">    };</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-ctx">    struct RunRow {</div>
<div class="sbs-row sbs-ctx">        size_t run;</div>
<div class="sbs-row sbs-add">        SortEntry entry;</div>
<div class="sbs-row sbs-ctx">    };</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    struct MergeOrder {</div>
<div class="sbs-row sbs-ctx">        const SortExecutor* owner;</div>
<div class="sbs-row sbs-ctx">        bool operator()(const RunRow&amp; a, const RunRow&amp; b) const {</div>
<div class="sbs-row sbs-add">            const int order = owner-&gt;compare(a.entry, b.entry);</div>
<div class="sbs-row sbs-ctx">            return order == 0 ? a.run &gt; b.run : order &gt; 0;</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">    };</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::unique_ptr&lt;AbstractExecutor&gt; child_;</div>
<div class="sbs-row sbs-add">    std::vector&lt;std::pair&lt;std::pair&lt;ColMeta, size_t&gt;, bool&gt;&gt; keys_;</div>
<div class="sbs-row sbs-ctx">    std::optional&lt;size_t&gt; limit_;</div>
<div class="sbs-row sbs-ctx">    size_t emitted_ = 0;</div>
<div class="sbs-row sbs-add">    std::vector&lt;SortEntry&gt; memory_;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;File&gt; runs_;</div>
<div class="sbs-row sbs-ctx">    std::priority_queue&lt;RunRow, std::vector&lt;RunRow&gt;, MergeOrder&gt; merge_{MergeOrder{this}};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">    size_t null_bytes() const { return (child_-&gt;cols().size() + 7) / 8; }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    std::vector&lt;bool&gt; capture_nulls() const {</div>
<div class="sbs-row sbs-add">        std::vector&lt;bool&gt; flags(child_-&gt;cols().size(), false);</div>
<div class="sbs-row sbs-add">        for (size_t i = 0; i &lt; flags.size(); ++i) {</div>
<div class="sbs-row sbs-add">            flags[i] = child_-&gt;is_null(i);</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        return flags;</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    int compare(const SortEntry&amp; lhs, const SortEntry&amp; rhs) const {</div>
<div class="sbs-row sbs-add">        for (const auto&amp; [col_pair, descending] : keys_) {</div>
<div class="sbs-row sbs-add">            const auto&amp; column = col_pair.first;</div>
<div class="sbs-row sbs-add">            const size_t idx = col_pair.second;</div>
<div class="sbs-row sbs-add">            const bool ln = idx &lt; lhs.nulls.size() &amp;&amp; lhs.nulls[idx];</div>
<div class="sbs-row sbs-add">            const bool rn = idx &lt; rhs.nulls.size() &amp;&amp; rhs.nulls[idx];</div>
<div class="sbs-row sbs-add">            if (ln != rn) {</div>
<div class="sbs-row sbs-add">                const int null_order = ln ? -1 : 1;</div>
<div class="sbs-row sbs-add">                return descending ? -null_order : null_order;</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            if (ln &amp;&amp; rn) continue;</div>
<div class="sbs-row sbs-add">            const auto result = ix_compare(lhs.row-&gt;data + column.offset, rhs.row-&gt;data + column.offset, column.type, column.len);</div>
<div class="sbs-row sbs-ctx">            if (result != 0) {</div>
<div class="sbs-row sbs-ctx">                if (!descending) {</div>
<div class="sbs-row sbs-ctx">                    return result;</div>
<div class="sbs-hunk">@@ -60,16 +84,37 @@</div>
<div class="sbs-row sbs-ctx">        return file;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">    void write_row(std::FILE* file, const SortEntry&amp; entry) {</div>
<div class="sbs-row sbs-add">        if (std::fwrite(entry.row-&gt;data, tupleLen(), 1, file) != 1) {</div>
<div class="sbs-row sbs-ctx">            throw UnixError();</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        const size_t nb = null_bytes();</div>
<div class="sbs-row sbs-add">        if (nb &gt; 0) {</div>
<div class="sbs-row sbs-add">            std::vector&lt;unsigned char&gt; bm(nb, 0);</div>
<div class="sbs-row sbs-add">            for (size_t i = 0; i &lt; entry.nulls.size(); ++i) {</div>
<div class="sbs-row sbs-add">                if (entry.nulls[i]) bm[i / 8] |= static_cast&lt;unsigned char&gt;(1u &lt;&lt; (i % 8));</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            if (std::fwrite(bm.data(), nb, 1, file) != 1) {</div>
<div class="sbs-row sbs-add">                throw UnixError();</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    void read_head(size_t i) {</div>
<div class="sbs-row sbs-ctx">        auto row = std::make_shared&lt;RmRecord&gt;(tupleLen());</div>
<div class="sbs-row sbs-ctx">        if (std::fread(row-&gt;data, tupleLen(), 1, runs_[i].get()) == 1) {</div>
<div class="sbs-row sbs-add">            const size_t nb = null_bytes();</div>
<div class="sbs-row sbs-add">            std::vector&lt;bool&gt; flags(child_-&gt;cols().size(), false);</div>
<div class="sbs-row sbs-add">            if (nb &gt; 0) {</div>
<div class="sbs-row sbs-add">                std::vector&lt;unsigned char&gt; bm(nb, 0);</div>
<div class="sbs-row sbs-add">                if (std::fread(bm.data(), nb, 1, runs_[i].get()) != 1) {</div>
<div class="sbs-row sbs-add">                    throw UnixError();</div>
<div class="sbs-row sbs-add">                }</div>
<div class="sbs-row sbs-add">                for (size_t c = 0; c &lt; flags.size(); ++c) {</div>
<div class="sbs-row sbs-add">                    flags[c] = ((bm[c / 8] &gt;&gt; (c % 8)) &amp; 1u) != 0;</div>
<div class="sbs-row sbs-add">                }</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            merge_.push({i, {std::move(row), std::move(flags)}});</div>
<div class="sbs-row sbs-ctx">        } else if (std::ferror(runs_[i].get())) {</div>
<div class="sbs-row sbs-ctx">            throw UnixError();</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-hunk">@@ -88,7 +133,7 @@</div>
<div class="sbs-row sbs-ctx">        while (!merge_.empty()) {</div>
<div class="sbs-row sbs-ctx">            const auto row = merge_.top();</div>
<div class="sbs-row sbs-ctx">            merge_.pop();</div>
<div class="sbs-row sbs-add">            write_row(output.get(), row.entry);</div>
<div class="sbs-row sbs-ctx">            read_head(row.run);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        runs_.clear();</div>
<div class="sbs-hunk">@@ -97,7 +142,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    void sort_memory() {</div>
<div class="sbs-row sbs-ctx">        std::stable_sort(memory_.begin(), memory_.end(), [this](const auto&amp; a, const auto&amp; b) {</div>
<div class="sbs-row sbs-add">            return compare(a, b) &lt; 0;</div>
<div class="sbs-row sbs-ctx">        });</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -105,7 +150,7 @@</div>
<div class="sbs-row sbs-ctx">        sort_memory();</div>
<div class="sbs-row sbs-ctx">        auto run = temp_run();</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; row : memory_) {</div>
<div class="sbs-row sbs-add">            write_row(run.get(), row);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        memory_.clear();</div>
<div class="sbs-row sbs-ctx">        runs_.push_back(std::move(run));</div>
<div class="sbs-hunk">@@ -118,7 +163,8 @@</div>
<div class="sbs-row sbs-ctx">    SortExecutor(std::unique_ptr&lt;AbstractExecutor&gt; child, const std::vector&lt;SortKey&gt;&amp; keys,</div>
<div class="sbs-row sbs-ctx">                 std::optional&lt;size_t&gt; limit) : child_(std::move(child)), limit_(limit) {</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; [column, descending] : keys) {</div>
<div class="sbs-row sbs-add">            auto pos = get_col(child_-&gt;cols(), column);</div>
<div class="sbs-row sbs-add">            keys_.emplace_back(std::make_pair(*pos, static_cast&lt;size_t&gt;(pos - child_-&gt;cols().begin())), descending);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -139,7 +185,7 @@</div>
<div class="sbs-row sbs-ctx">        // 结果超过内存预算时生成磁盘归并段，输出时每段只保留一行。</div>
<div class="sbs-row sbs-ctx">        const size_t max_rows = std::max&lt;size_t&gt;(1, 8 * 1024 * 1024 / (tupleLen() + sizeof(RmRecord) + sizeof(void*)));</div>
<div class="sbs-row sbs-ctx">        for (; !child_-&gt;is_end(); child_-&gt;nextTuple()) {</div>
<div class="sbs-row sbs-add">            memory_.push_back({std::shared_ptr&lt;RmRecord&gt;(child_-&gt;Next().release()), capture_nulls()});</div>
<div class="sbs-row sbs-ctx">            if (memory_.size() == max_rows) {</div>
<div class="sbs-row sbs-ctx">                spill();</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-hunk">@@ -187,10 +233,15 @@</div>
<div class="sbs-row sbs-ctx">        if (keys_.empty()) {</div>
<div class="sbs-row sbs-ctx">            return child_-&gt;Next();</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-add">        return std::make_unique&lt;RmRecord&gt;(runs_.empty() ? *memory_[emitted_].row : *merge_.top().entry.row);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    bool is_null(size_t column) const override {</div>
<div class="sbs-row sbs-add">        if (is_end()) return false;</div>
<div class="sbs-row sbs-add">        if (keys_.empty()) return child_-&gt;is_null(column);</div>
<div class="sbs-row sbs-add">        const auto&amp; flags = runs_.empty() ? memory_[emitted_].nulls : merge_.top().entry.nulls;</div>
<div class="sbs-row sbs-add">        return column &lt; flags.size() &amp;&amp; flags[column];</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">    size_t tupleLen() const override { return child_-&gt;tupleLen(); }</div>
<div class="sbs-row sbs-ctx">    const std::vector&lt;ColMeta&gt;&amp; cols() const override { return child_-&gt;cols(); }</div>
<div class="sbs-row sbs-ctx">    Rid &amp;rid() override { return _abstract_rid; }</div>
</div></div>
</div>
</div>

### `src/execution/executor_coalesce.h` （新增文件）

<div class="sbs-diff sbs-single">
<div class="sbs-pane sbs-right">
<div class="sbs-head">新增文件 <code>src/execution/executor_coalesce.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -0,0 +1,149 @@</div>
<div class="sbs-row sbs-add">#pragma once</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">#include &lt;cstring&gt;</div>
<div class="sbs-row sbs-add">#include &lt;memory&gt;</div>
<div class="sbs-row sbs-add">#include &lt;string&gt;</div>
<div class="sbs-row sbs-add">#include &lt;vector&gt;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">#include "analyze/analyze.h"</div>
<div class="sbs-row sbs-add">#include "executor_abstract.h"</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">class CoalesceExecutor : public AbstractExecutor {</div>
<div class="sbs-row sbs-add">    std::unique_ptr&lt;AbstractExecutor&gt; child_;</div>
<div class="sbs-row sbs-add">    std::vector&lt;CoalesceItemSpec&gt; items_;</div>
<div class="sbs-row sbs-add">    std::vector&lt;ColMeta&gt; cols_;</div>
<div class="sbs-row sbs-add">    std::vector&lt;bool&gt; cur_nulls_;</div>
<div class="sbs-row sbs-add">    size_t len_ = 0;</div>
<div class="sbs-row sbs-add">    bool fromless_done_ = false;</div>
<div class="sbs-row sbs-add">    std::unique_ptr&lt;RmRecord&gt; cur_rec_;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    ColType resolve_item_type(const CoalesceItemSpec&amp; spec, int&amp; out_len) const {</div>
<div class="sbs-row sbs-add">        if (!spec.is_func) {</div>
<div class="sbs-row sbs-add">            for (const auto&amp; c : child_-&gt;cols()) {</div>
<div class="sbs-row sbs-add">                if (c.tab_name == spec.col.tab_name &amp;&amp; c.name == spec.col.col_name) {</div>
<div class="sbs-row sbs-add">                    out_len = c.len;</div>
<div class="sbs-row sbs-add">                    return c.type;</div>
<div class="sbs-row sbs-add">                }</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            throw ColumnNotFoundError(spec.col.col_name);</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        for (const auto&amp; a : spec.args) {</div>
<div class="sbs-row sbs-add">            if (a.is_col &amp;&amp; child_ != nullptr) {</div>
<div class="sbs-row sbs-add">                for (const auto&amp; c : child_-&gt;cols()) {</div>
<div class="sbs-row sbs-add">                    if (c.tab_name == a.col.tab_name &amp;&amp; c.name == a.col.col_name) {</div>
<div class="sbs-row sbs-add">                        out_len = c.len;</div>
<div class="sbs-row sbs-add">                        return c.type;</div>
<div class="sbs-row sbs-add">                    }</div>
<div class="sbs-row sbs-add">                }</div>
<div class="sbs-row sbs-add">            } else if (!a.is_col &amp;&amp; !a.val.is_null) {</div>
<div class="sbs-row sbs-add">                out_len = (a.val.type == TYPE_STRING) ? std::max&lt;int&gt;(64, static_cast&lt;int&gt;(a.val.str_val.size()))</div>
<div class="sbs-row sbs-add">                        : (a.val.type == TYPE_BIGINT || a.val.type == TYPE_DATETIME ? 8 : 4);</div>
<div class="sbs-row sbs-add">                return a.val.type;</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        out_len = sizeof(int);</div>
<div class="sbs-row sbs-add">        return TYPE_INT;</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    void eval_current(const RmRecord* in_row) {</div>
<div class="sbs-row sbs-add">        cur_rec_ = std::make_unique&lt;RmRecord&gt;(len_);</div>
<div class="sbs-row sbs-add">        std::memset(cur_rec_-&gt;data, 0, len_);</div>
<div class="sbs-row sbs-add">        std::fill(cur_nulls_.begin(), cur_nulls_.end(), true);</div>
<div class="sbs-row sbs-add">        for (size_t i = 0; i &lt; items_.size(); ++i) {</div>
<div class="sbs-row sbs-add">            const auto&amp; spec = items_[i];</div>
<div class="sbs-row sbs-add">            const auto&amp; out_col = cols_[i];</div>
<div class="sbs-row sbs-add">            if (!spec.is_func) {</div>
<div class="sbs-row sbs-add">                const auto&amp; in_cols = child_-&gt;cols();</div>
<div class="sbs-row sbs-add">                auto it = get_col(in_cols, spec.col);</div>
<div class="sbs-row sbs-add">                const size_t idx = static_cast&lt;size_t&gt;(it - in_cols.begin());</div>
<div class="sbs-row sbs-add">                if (child_-&gt;is_null(idx)) {</div>
<div class="sbs-row sbs-add">                    cur_nulls_[i] = true;</div>
<div class="sbs-row sbs-add">                } else {</div>
<div class="sbs-row sbs-add">                    cur_nulls_[i] = false;</div>
<div class="sbs-row sbs-add">                    std::memcpy(cur_rec_-&gt;data + out_col.offset, in_row-&gt;data + it-&gt;offset, out_col.len);</div>
<div class="sbs-row sbs-add">                }</div>
<div class="sbs-row sbs-add">                continue;</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            for (const auto&amp; a : spec.args) {</div>
<div class="sbs-row sbs-add">                if (a.is_col) {</div>
<div class="sbs-row sbs-add">                    const auto&amp; in_cols = child_-&gt;cols();</div>
<div class="sbs-row sbs-add">                    auto it = get_col(in_cols, a.col);</div>
<div class="sbs-row sbs-add">                    const size_t idx = static_cast&lt;size_t&gt;(it - in_cols.begin());</div>
<div class="sbs-row sbs-add">                    if (child_-&gt;is_null(idx)) continue;</div>
<div class="sbs-row sbs-add">                    cur_nulls_[i] = false;</div>
<div class="sbs-row sbs-add">                    const size_t copy_len = std::min&lt;size_t&gt;(out_col.len, it-&gt;len);</div>
<div class="sbs-row sbs-add">                    std::memcpy(cur_rec_-&gt;data + out_col.offset, in_row-&gt;data + it-&gt;offset, copy_len);</div>
<div class="sbs-row sbs-add">                    break;</div>
<div class="sbs-row sbs-add">                } else {</div>
<div class="sbs-row sbs-add">                    if (a.val.is_null) continue;</div>
<div class="sbs-row sbs-add">                    cur_nulls_[i] = false;</div>
<div class="sbs-row sbs-add">                    if (out_col.type == TYPE_INT) {</div>
<div class="sbs-row sbs-add">                        int v = a.val.type == TYPE_INT ? a.val.int_val : static_cast&lt;int&gt;(a.val.bigint_val);</div>
<div class="sbs-row sbs-add">                        std::memcpy(cur_rec_-&gt;data + out_col.offset, &amp;v, sizeof(v));</div>
<div class="sbs-row sbs-add">                    } else if (out_col.type == TYPE_BIGINT || out_col.type == TYPE_DATETIME) {</div>
<div class="sbs-row sbs-add">                        std::int64_t v = a.val.type == TYPE_INT ? a.val.int_val : a.val.bigint_val;</div>
<div class="sbs-row sbs-add">                        std::memcpy(cur_rec_-&gt;data + out_col.offset, &amp;v, sizeof(v));</div>
<div class="sbs-row sbs-add">                    } else if (out_col.type == TYPE_FLOAT) {</div>
<div class="sbs-row sbs-add">                        float v = a.val.type == TYPE_FLOAT ? a.val.float_val : static_cast&lt;float&gt;(a.val.int_val);</div>
<div class="sbs-row sbs-add">                        std::memcpy(cur_rec_-&gt;data + out_col.offset, &amp;v, sizeof(v));</div>
<div class="sbs-row sbs-add">                    } else if (out_col.type == TYPE_STRING) {</div>
<div class="sbs-row sbs-add">                        const size_t n = std::min&lt;size_t&gt;(out_col.len, a.val.str_val.size());</div>
<div class="sbs-row sbs-add">                        std::memcpy(cur_rec_-&gt;data + out_col.offset, a.val.str_val.data(), n);</div>
<div class="sbs-row sbs-add">                    }</div>
<div class="sbs-row sbs-add">                    break;</div>
<div class="sbs-row sbs-add">                }</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">public:</div>
<div class="sbs-row sbs-add">    CoalesceExecutor(std::unique_ptr&lt;AbstractExecutor&gt; child, std::vector&lt;CoalesceItemSpec&gt; items)</div>
<div class="sbs-row sbs-add">        : child_(std::move(child)), items_(std::move(items)), cur_nulls_(items_.size(), true) {</div>
<div class="sbs-row sbs-add">        int off = 0;</div>
<div class="sbs-row sbs-add">        for (const auto&amp; spec : items_) {</div>
<div class="sbs-row sbs-add">            int w = 4;</div>
<div class="sbs-row sbs-add">            ColType t = resolve_item_type(spec, w);</div>
<div class="sbs-row sbs-add">            cols_.push_back({"", spec.label, t, w, off, false});</div>
<div class="sbs-row sbs-add">            off += w;</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        len_ = static_cast&lt;size_t&gt;(off);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    void beginTuple() override {</div>
<div class="sbs-row sbs-add">        cur_rec_.reset();</div>
<div class="sbs-row sbs-add">        if (child_ == nullptr) {</div>
<div class="sbs-row sbs-add">            fromless_done_ = false;</div>
<div class="sbs-row sbs-add">            eval_current(nullptr);</div>
<div class="sbs-row sbs-add">            return;</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        child_-&gt;beginTuple();</div>
<div class="sbs-row sbs-add">        if (!child_-&gt;is_end()) {</div>
<div class="sbs-row sbs-add">            auto row = child_-&gt;Next();</div>
<div class="sbs-row sbs-add">            eval_current(row.get());</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    void nextTuple() override {</div>
<div class="sbs-row sbs-add">        cur_rec_.reset();</div>
<div class="sbs-row sbs-add">        if (child_ == nullptr) {</div>
<div class="sbs-row sbs-add">            fromless_done_ = true;</div>
<div class="sbs-row sbs-add">            return;</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        if (!child_-&gt;is_end()) {</div>
<div class="sbs-row sbs-add">            child_-&gt;nextTuple();</div>
<div class="sbs-row sbs-add">            if (!child_-&gt;is_end()) {</div>
<div class="sbs-row sbs-add">                auto row = child_-&gt;Next();</div>
<div class="sbs-row sbs-add">                eval_current(row.get());</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    bool is_end() const override { return child_ == nullptr ? fromless_done_ : child_-&gt;is_end(); }</div>
<div class="sbs-row sbs-add">    bool is_null(size_t col) const override { return col &lt; cur_nulls_.size() &amp;&amp; cur_nulls_[col]; }</div>
<div class="sbs-row sbs-add">    size_t tupleLen() const override { return len_; }</div>
<div class="sbs-row sbs-add">    const std::vector&lt;ColMeta&gt;&amp; cols() const override { return cols_; }</div>
<div class="sbs-row sbs-add">    std::unique_ptr&lt;RmRecord&gt; Next() override {</div>
<div class="sbs-row sbs-add">        return cur_rec_ == nullptr ? nullptr : std::make_unique&lt;RmRecord&gt;(*cur_rec_);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    Rid&amp; rid() override { return _abstract_rid; }</div>
<div class="sbs-row sbs-add">};</div>
</div></div>
</div>
</div>

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
select coalesce(NULL, 7, 9);
select ifnull(NULL, 'ok');
select ifnull(5, 9);
create table t(id int, a int, b int);
insert into t values(1, NULL, 20);
insert into t values(2, 10, 30);
insert into t values(3, NULL, NULL);
select id, coalesce(a, b, 99) from t order by id;
select id, ifnull(a, 0) from t order by id;
select id, coalesce(a, b) from t order by id;
```

**结果核对（output.txt 增量）**

```text
--- 第 1 条 ---
| COALESCE(...) |
| 7 |
--- 第 2 条 ---
| IFNULL(...) |
| ok |
--- 第 3 条 ---
| IFNULL(...) |
| 5 |
--- 第 8 条 ---
| id | COALESCE(...) |
| 1 | 20 |
| 2 | 10 |
| 3 | 99 |
--- 第 9 条 ---
| id | IFNULL(...) |
| 1 | 0 |
| 2 | 10 |
| 3 | 0 |
--- 第 10 条 ---
| id | COALESCE(...) |
| 1 | 20 |
| 2 | 10 |
| 3 | NULL |
```

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：44 UPPER、LOWER 与 LENGTH 字符串函数](./44_UPPER_LOWER_与_LENGTH_字符串函数.md) | [下一篇：46 取模运算符 % 与 MOD 函数 →](./46_取模运算符_mod_与_MOD_函数.md)
