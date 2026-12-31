# 48 SUBSTR、CONCAT 与 TRIM 字符串函数

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：47 CEIL 与 FLOOR 取整函数](./47_CEIL_与_FLOOR_取整函数.md) | [下一篇：49 NOW 当前时间函数 →](./49_NOW_当前时间函数.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 4 章 · 标量表达式 |
| 补丁编号与难度 | `48c.patch` （中频 · 中） |
| SQL 写法 | `SUBSTR(...)/CONCAT(...)/TRIM(...)` |
| 同构变体 | SUBSTRING / UPPER / LOWER |
| 验收记录 | 2 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：数值查询常需向上或向下取整。
- **代码变更**：支持 CEIL/CEILING 与 FLOOR，调用标准库 std::ceil/std::floor。
- **实现范围**：已独立于基线实现并验收（由原 48 拆分）。

## 代码文件修改顺序

1. `src/parser/lex.l`。在词法分析中识别新增关键字或操作符记号。
2. `src/parser/yacc.y`。在语法规则中接纳新语句或子句并构造 AST 节点。
3. `src/parser/ast.h`。扩充语法树节点、枚举或语义值字段。
4. `src/defs.h`。扩充类型枚举与基础显示/转换工具。
5. `src/common/common.h`。扩充 Value / CompOp / Condition 等内部数据结构。
6. `src/analyze/analyze.h`。扩充 Query 中间表示结构。
7. `src/analyze/analyze.cpp`。完成语义校验、列解析、类型检查与 AST 转换。
8. `src/optimizer/plan.h`。新增计划节点标签与 Plan 子类。
9. `src/optimizer/planner.cpp`。将 Query 转化为对应的扫描、过滤、连接、排序或 DDL 计划。
10. `src/portal.h`。把新计划节点实例化为对应执行器算子。
11. `src/execution/executor_abstract.h`。调整公共谓词求值或空值接口。
12. `src/execution/executor_projection.h`。在投影算子中传递列布局与空值标记。
13. `src/execution/execution_manager.cpp`。分派新增 DDL/工具命令或调整结果输出。
14. `src/execution/executor_calculate.h`。新增独立执行算子头文件。
15. `src/execution/executor_filter.h`。新增独立执行算子头文件。
16. `src/index/ix_index_handle.h`。配合本专题调整对应逻辑。

## 完整代码 Diff

### `src/parser/lex.l`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -95,6 +95,9 @@</div>
<div class="sbs-row sbs-ctx">"UPDATE" { return UPDATE; /* 更新记录。 */ }</div>
<div class="sbs-row sbs-ctx">"SET" { return SET; /* 引出 UPDATE 的赋值项。 */ }</div>
<div class="sbs-row sbs-ctx">"SELECT" { return SELECT; /* 查询数据。 */ }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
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
<div class="sbs-hunk">@@ -95,6 +95,9 @@</div>
<div class="sbs-row sbs-ctx">"UPDATE" { return UPDATE; /* 更新记录。 */ }</div>
<div class="sbs-row sbs-ctx">"SET" { return SET; /* 引出 UPDATE 的赋值项。 */ }</div>
<div class="sbs-row sbs-ctx">"SELECT" { return SELECT; /* 查询数据。 */ }</div>
<div class="sbs-row sbs-add">"SUBSTR"|"SUBSTRING" { return SUBSTR; }</div>
<div class="sbs-row sbs-add">"CONCAT" { return CONCAT; }</div>
<div class="sbs-row sbs-add">"TRIM" { return TRIM; }</div>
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
<div class="sbs-hunk">@@ -48,12 +49,13 @@</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_type_len&gt; type</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_comp_op&gt; op</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_expr&gt; expr</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_val&gt; value</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_vals&gt; valueList</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_str&gt; tbName colName</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_strs&gt; tableList colNameList</div>
<div class="sbs-row sbs-del">%type &lt;sv_col&gt; col</div>
<div class="sbs-row sbs-del">%type &lt;sv_cols&gt; colList selector</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_set_clause&gt; setClause</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_set_clauses&gt; setClauses</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_cond&gt; condition</div>
<div class="sbs-hunk">@@ -194,6 +196,11 @@</div>
<div class="sbs-row sbs-ctx">        // 普通 SELECT 保存输出列、来源表、过滤、排序和行数上限。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;SelectStmt&gt;($2, $4, $5, $6, $7);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    |   SELECT aggregates FROM tableList optWhereClause opt_order_clause opt_limit</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 聚合 SELECT 将结果项存入 aggregates，普通输出列列表留空。</div>
<div class="sbs-hunk">@@ -331,6 +338,10 @@</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;BinaryExpr&gt;($1, $2, $3);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 允许省略 WHERE，也可返回 WHERE 后的条件列表。 */</div>
<div class="sbs-hunk">@@ -367,18 +378,6 @@</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-del">/* 收集普通 SELECT 中逗号分隔的显式输出列。 */</div>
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
<div class="sbs-row sbs-del">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 把比较符号映射为 AST 中统一使用的 SvCompOp 枚举。 */</div>
<div class="sbs-row sbs-ctx">op:</div>
<div class="sbs-row sbs-ctx">        '='</div>
<div class="sbs-hunk">@@ -445,7 +444,29 @@</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = {};</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-del">    |   colList</div>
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
<div class="sbs-row sbs-add">%token SUBSTR CONCAT TRIM</div>
<div class="sbs-row sbs-ctx">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。</div>
<div class="sbs-hunk">@@ -48,12 +49,13 @@</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_type_len&gt; type</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_comp_op&gt; op</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_expr&gt; expr</div>
<div class="sbs-row sbs-add">%type &lt;sv_exprs&gt; scalarArgs</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_val&gt; value</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_vals&gt; valueList</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_str&gt; tbName colName</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_strs&gt; tableList colNameList</div>
<div class="sbs-row sbs-add">%type &lt;sv_col&gt; col selectItem calculated</div>
<div class="sbs-row sbs-add">%type &lt;sv_cols&gt;  selector selectItems</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_set_clause&gt; setClause</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_set_clauses&gt; setClauses</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_cond&gt; condition</div>
<div class="sbs-hunk">@@ -194,6 +196,11 @@</div>
<div class="sbs-row sbs-ctx">        // 普通 SELECT 保存输出列、来源表、过滤、排序和行数上限。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;SelectStmt&gt;($2, $4, $5, $6, $7);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    |   SELECT selectItems</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        $$ = std::make_shared&lt;SelectStmt&gt;($2, std::vector&lt;std::string&gt;{},</div>
<div class="sbs-row sbs-add">            std::vector&lt;std::shared_ptr&lt;BinaryExpr&gt;&gt;{}, std::vector&lt;std::shared_ptr&lt;OrderBy&gt;&gt;{}, std::nullopt);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">    |   SELECT aggregates FROM tableList optWhereClause opt_order_clause opt_limit</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 聚合 SELECT 将结果项存入 aggregates，普通输出列列表留空。</div>
<div class="sbs-hunk">@@ -331,6 +338,10 @@</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;BinaryExpr&gt;($1, $2, $3);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    |   calculated op expr</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        $$ = std::make_shared&lt;BinaryExpr&gt;($1, $2, $3);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 允许省略 WHERE，也可返回 WHERE 后的条件列表。 */</div>
<div class="sbs-hunk">@@ -367,18 +378,6 @@</div>
<div class="sbs-row sbs-ctx">    }</div>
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
<div class="sbs-row sbs-ctx">/* 把比较符号映射为 AST 中统一使用的 SvCompOp 枚举。 */</div>
<div class="sbs-row sbs-ctx">op:</div>
<div class="sbs-row sbs-ctx">        '='</div>
<div class="sbs-hunk">@@ -445,7 +444,29 @@</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = {};</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    |   selectItems</div>
<div class="sbs-row sbs-add">    ;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">selectItems:</div>
<div class="sbs-row sbs-add">        selectItem { $$ = {$1}; }</div>
<div class="sbs-row sbs-add">    |   selectItems ',' selectItem { $$ = std::move($1); $$.push_back($3); }</div>
<div class="sbs-row sbs-add">    ;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">calculated:</div>
<div class="sbs-row sbs-add">        TRIM '(' expr ')' { $$ = std::make_shared&lt;CalculatedCol&gt;(std::make_shared&lt;ScalarCall&gt;(ScalarFunction::Trim, std::vector&lt;std::shared_ptr&lt;Expr&gt;&gt;{$3})); }</div>
<div class="sbs-row sbs-add">    |   CONCAT '(' scalarArgs ')' { $$ = std::make_shared&lt;CalculatedCol&gt;(std::make_shared&lt;ScalarCall&gt;(ScalarFunction::Concat, std::move($3))); }</div>
<div class="sbs-row sbs-add">    |   SUBSTR '(' expr ',' expr ')' { $$ = std::make_shared&lt;CalculatedCol&gt;(std::make_shared&lt;ScalarCall&gt;(ScalarFunction::Substr, std::vector&lt;std::shared_ptr&lt;Expr&gt;&gt;{$3, $5})); }</div>
<div class="sbs-row sbs-add">    |   SUBSTR '(' expr ',' expr ',' expr ')' { $$ = std::make_shared&lt;CalculatedCol&gt;(std::make_shared&lt;ScalarCall&gt;(ScalarFunction::Substr, std::vector&lt;std::shared_ptr&lt;Expr&gt;&gt;{$3, $5, $7})); }</div>
<div class="sbs-row sbs-add">    ;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">scalarArgs:</div>
<div class="sbs-row sbs-add">        expr { $$ = {$1}; }</div>
<div class="sbs-row sbs-add">    |   scalarArgs ',' expr { $$ = std::move($1); $$.push_back(std::move($3)); }</div>
<div class="sbs-row sbs-add">    ;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">selectItem:</div>
<div class="sbs-row sbs-add">        col optAlias { $$ = std::move($1); $$-&gt;alias = std::move($2); }</div>
<div class="sbs-row sbs-add">    |   calculated optAlias { $$ = std::move($1); $$-&gt;alias = std::move($2); }</div>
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
<div class="sbs-hunk">@@ -199,12 +199,25 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 列引用，如 id 或 users.id，由语义分析补全省略的表名。</div>
<div class="sbs-row sbs-ctx">struct Col : public Expr {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::string tab_name;  // 限定列所属的表名。SQL 省略表名前缀时为空字符串。</div>
<div class="sbs-row sbs-ctx">    std::string col_name;  // 被引用的列名。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保存列引用的列名和可选的表名限定。</div>
<div class="sbs-row sbs-ctx">    Col(std::string tab_name_, std::string col_name_) :</div>
<div class="sbs-row sbs-ctx">            tab_name(std::move(tab_name_)), col_name(std::move(col_name_)) {}</div>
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
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// UPDATE 中的一项赋值，列和值的类型匹配在 Analyze 阶段处理。</div>
<div class="sbs-hunk">@@ -341,6 +354,8 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Expr&gt; sv_expr;  // 比较条件右侧的列引用或字面量表达式。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Value&gt; sv_val;  // 单个字面量节点。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;Value&gt;&gt; sv_vals;  // INSERT 语句的字面量列表。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -199,12 +199,25 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 列引用，如 id 或 users.id，由语义分析补全省略的表名。</div>
<div class="sbs-row sbs-ctx">struct Col : public Expr {</div>
<div class="sbs-row sbs-add">    std::string alias;</div>
<div class="sbs-row sbs-ctx">    std::string tab_name;  // 限定列所属的表名。SQL 省略表名前缀时为空字符串。</div>
<div class="sbs-row sbs-ctx">    std::string col_name;  // 被引用的列名。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保存列引用的列名和可选的表名限定。</div>
<div class="sbs-row sbs-ctx">    Col(std::string tab_name_, std::string col_name_) :</div>
<div class="sbs-row sbs-ctx">            tab_name(std::move(tab_name_)), col_name(std::move(col_name_)) {}</div>
<div class="sbs-row sbs-add">};</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">// 语法树里的单项赋值保存原始列名和字面量，类型匹配在 Analyze 阶段完成。</div>
<div class="sbs-row sbs-add">enum class ScalarFunction { Substr, Concat, Trim };</div>
<div class="sbs-row sbs-add">struct ScalarCall : public Expr {</div>
<div class="sbs-row sbs-add">    ScalarFunction function; std::vector&lt;std::shared_ptr&lt;Expr&gt;&gt; arguments;</div>
<div class="sbs-row sbs-add">    ScalarCall(ScalarFunction op, std::vector&lt;std::shared_ptr&lt;Expr&gt;&gt; a) : function(op), arguments(std::move(a)) {}</div>
<div class="sbs-row sbs-add">};</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">struct CalculatedCol : public Col {</div>
<div class="sbs-row sbs-add">    std::shared_ptr&lt;Expr&gt; formula;</div>
<div class="sbs-row sbs-add">    explicit CalculatedCol(std::shared_ptr&lt;Expr&gt; f) : Col("", ""), formula(std::move(f)) {}</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// UPDATE 中的一项赋值，列和值的类型匹配在 Analyze 阶段处理。</div>
<div class="sbs-hunk">@@ -341,6 +354,8 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Expr&gt; sv_expr;  // 比较条件右侧的列引用或字面量表达式。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">    std::vector&lt;std::shared_ptr&lt;Expr&gt;&gt; sv_exprs;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Value&gt; sv_val;  // 单个字面量节点。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;Value&gt;&gt; sv_vals;  // INSERT 语句的字面量列表。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
</div></div>
</div>
</div>

### `src/defs.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/defs.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -46,7 +46,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">enum ColType {</div>
<div class="sbs-row sbs-ctx">    // 元数据保存枚举整数值，新增类型追加在末尾。</div>
<div class="sbs-row sbs-del">    TYPE_INT, TYPE_FLOAT, TYPE_STRING, TYPE_BIGINT, TYPE_DATETIME</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">inline bool is_integer_type(ColType type) {</div>
<div class="sbs-hunk">@@ -58,6 +58,7 @@</div>
<div class="sbs-row sbs-ctx">    std::map&lt;ColType, std::string&gt; m = {</div>
<div class="sbs-row sbs-ctx">            {TYPE_INT,    "INT"},</div>
<div class="sbs-row sbs-ctx">            {TYPE_FLOAT,  "FLOAT"},</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            {TYPE_STRING, "STRING"},</div>
<div class="sbs-row sbs-ctx">            {TYPE_BIGINT, "BIGINT"},</div>
<div class="sbs-row sbs-ctx">            {TYPE_DATETIME, "DATETIME"}</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/defs.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -46,7 +46,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">enum ColType {</div>
<div class="sbs-row sbs-ctx">    // 元数据保存枚举整数值，新增类型追加在末尾。</div>
<div class="sbs-row sbs-add">    TYPE_INT, TYPE_FLOAT, TYPE_STRING, TYPE_BIGINT, TYPE_DATETIME, TYPE_DOUBLE</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">inline bool is_integer_type(ColType type) {</div>
<div class="sbs-hunk">@@ -58,6 +58,7 @@</div>
<div class="sbs-row sbs-ctx">    std::map&lt;ColType, std::string&gt; m = {</div>
<div class="sbs-row sbs-ctx">            {TYPE_INT,    "INT"},</div>
<div class="sbs-row sbs-ctx">            {TYPE_FLOAT,  "FLOAT"},</div>
<div class="sbs-row sbs-add">            {TYPE_DOUBLE, "DOUBLE"},</div>
<div class="sbs-row sbs-ctx">            {TYPE_STRING, "STRING"},</div>
<div class="sbs-row sbs-ctx">            {TYPE_BIGINT, "BIGINT"},</div>
<div class="sbs-row sbs-ctx">            {TYPE_DATETIME, "DATETIME"}</div>
</div></div>
</div>
</div>

### `src/common/common.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/common/common.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -56,9 +56,11 @@</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 将 Value 标记为 FLOAT，并保存浮点值。</div>
<div class="sbs-row sbs-del">    void set_float(float float_val_) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        type = TYPE_FLOAT;</div>
<div class="sbs-row sbs-del">        float_val = float_val_;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 将 Value 标记为字符串，并接收字符串内容。</div>
<div class="sbs-hunk">@@ -69,7 +71,11 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // INSERT 和 UPDATE 共用写入检查。普通整数字面量可无损扩宽到 BIGINT。</div>
<div class="sbs-row sbs-ctx">    void coerce_for_assignment(ColType column_type) {</div>
<div class="sbs-row sbs-del">        if (column_type == TYPE_BIGINT &amp;&amp; type == TYPE_INT) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            set_bigint(int_val);</div>
<div class="sbs-row sbs-ctx">        } else if (column_type == TYPE_DATETIME &amp;&amp; type == TYPE_STRING) {</div>
<div class="sbs-row sbs-ctx">            datetime_val = parse_datetime(str_val);</div>
<div class="sbs-hunk">@@ -93,6 +99,9 @@</div>
<div class="sbs-row sbs-ctx">        } else if (type == TYPE_DATETIME) {</div>
<div class="sbs-row sbs-ctx">            assert(len == sizeof(datetime_val));</div>
<div class="sbs-row sbs-ctx">            std::memcpy(raw-&gt;data, &amp;datetime_val, sizeof(datetime_val));</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        } else if (type == TYPE_FLOAT) {</div>
<div class="sbs-row sbs-ctx">            assert(len == sizeof(float));</div>
<div class="sbs-row sbs-ctx">            *(float *)(raw-&gt;data) = float_val;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/common/common.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -56,9 +56,11 @@</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 将 Value 标记为 FLOAT，并保存浮点值。</div>
<div class="sbs-row sbs-add">    double precise_real = 0;</div>
<div class="sbs-row sbs-add">    void set_float(double float_val_) {</div>
<div class="sbs-row sbs-ctx">        type = TYPE_FLOAT;</div>
<div class="sbs-row sbs-add">        precise_real = float_val_;</div>
<div class="sbs-row sbs-add">        float_val = static_cast&lt;float&gt;(float_val_);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 将 Value 标记为字符串，并接收字符串内容。</div>
<div class="sbs-hunk">@@ -69,7 +71,11 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // INSERT 和 UPDATE 共用写入检查。普通整数字面量可无损扩宽到 BIGINT。</div>
<div class="sbs-row sbs-ctx">    void coerce_for_assignment(ColType column_type) {</div>
<div class="sbs-row sbs-add">        if (column_type == TYPE_DOUBLE &amp;&amp; (type == TYPE_FLOAT || is_integer_type(type))) {</div>
<div class="sbs-row sbs-add">            if (type == TYPE_INT) precise_real = int_val;</div>
<div class="sbs-row sbs-add">            if (type == TYPE_BIGINT) precise_real = static_cast&lt;double&gt;(bigint_val);</div>
<div class="sbs-row sbs-add">            type = TYPE_DOUBLE;</div>
<div class="sbs-row sbs-add">        } else if (column_type == TYPE_BIGINT &amp;&amp; type == TYPE_INT) {</div>
<div class="sbs-row sbs-ctx">            set_bigint(int_val);</div>
<div class="sbs-row sbs-ctx">        } else if (column_type == TYPE_DATETIME &amp;&amp; type == TYPE_STRING) {</div>
<div class="sbs-row sbs-ctx">            datetime_val = parse_datetime(str_val);</div>
<div class="sbs-hunk">@@ -93,6 +99,9 @@</div>
<div class="sbs-row sbs-ctx">        } else if (type == TYPE_DATETIME) {</div>
<div class="sbs-row sbs-ctx">            assert(len == sizeof(datetime_val));</div>
<div class="sbs-row sbs-ctx">            std::memcpy(raw-&gt;data, &amp;datetime_val, sizeof(datetime_val));</div>
<div class="sbs-row sbs-add">        } else if (type == TYPE_DOUBLE) {</div>
<div class="sbs-row sbs-add">            assert(len == sizeof(precise_real));</div>
<div class="sbs-row sbs-add">            std::memcpy(raw-&gt;data, &amp;precise_real, sizeof(precise_real));</div>
<div class="sbs-row sbs-ctx">        } else if (type == TYPE_FLOAT) {</div>
<div class="sbs-row sbs-ctx">            assert(len == sizeof(float));</div>
<div class="sbs-row sbs-ctx">            *(float *)(raw-&gt;data) = float_val;</div>
</div></div>
</div>
</div>

### `src/analyze/analyze.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/analyze/analyze.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -35,6 +35,8 @@</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;Condition&gt; conds;</div>
<div class="sbs-row sbs-ctx">    // 投影列</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;TabCol&gt; cols;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;AggregateSpec&gt; aggregates;</div>
<div class="sbs-row sbs-ctx">    // 表名</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::string&gt; tables;</div>
<div class="sbs-hunk">@@ -60,6 +62,12 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 将语法树转换成可规划的 Query，并根据当前表结构验证语句。</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Query&gt; do_analyze(std::shared_ptr&lt;ast::TreeNode&gt; root);</div>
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
<div class="sbs-hunk">@@ -35,6 +35,8 @@</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;Condition&gt; conds;</div>
<div class="sbs-row sbs-ctx">    // 投影列</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;TabCol&gt; cols;</div>
<div class="sbs-row sbs-add">    std::vector&lt;std::shared_ptr&lt;ast::CalculatedCol&gt;&gt; calculated;</div>
<div class="sbs-row sbs-add">    std::vector&lt;std::shared_ptr&lt;ast::BinaryExpr&gt;&gt; late_filters;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;AggregateSpec&gt; aggregates;</div>
<div class="sbs-row sbs-ctx">    // 表名</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::string&gt; tables;</div>
<div class="sbs-hunk">@@ -60,6 +62,12 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 将语法树转换成可规划的 Query，并根据当前表结构验证语句。</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Query&gt; do_analyze(std::shared_ptr&lt;ast::TreeNode&gt; root);</div>
<div class="sbs-row sbs-add">    Value literal(const std::shared_ptr&lt;ast::Value&gt;&amp; e) { return convert_sv_value(e); }</div>
<div class="sbs-row sbs-add">    std::vector&lt;Condition&gt; bind_conditions(const std::vector&lt;ColMeta&gt;&amp; cols,</div>
<div class="sbs-row sbs-add">                                           const std::vector&lt;std::shared_ptr&lt;ast::BinaryExpr&gt;&gt;&amp; exprs) {</div>
<div class="sbs-row sbs-add">        std::vector&lt;Condition&gt; res; get_clause(exprs, res);</div>
<div class="sbs-row sbs-add">        check_clause_cols(cols, res); return res;</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">private:</div>
<div class="sbs-row sbs-ctx">    // 解析列引用，确认列存在且引用无歧义，并补齐省略的表名。</div>
<div class="sbs-hunk">@@ -70,6 +78,7 @@</div>
<div class="sbs-row sbs-ctx">    void get_clause(const std::vector&lt;std::shared_ptr&lt;ast::BinaryExpr&gt;&gt; &amp;sv_conds, std::vector&lt;Condition&gt; &amp;conds);</div>
<div class="sbs-row sbs-ctx">    // 解析条件中的列引用并检查比较两侧的数据类型。</div>
<div class="sbs-row sbs-ctx">    void check_clause(const std::vector&lt;std::string&gt; &amp;tab_names, std::vector&lt;Condition&gt; &amp;conds);</div>
<div class="sbs-row sbs-add">    void check_clause_cols(const std::vector&lt;ColMeta&gt; &amp;all_cols, std::vector&lt;Condition&gt; &amp;conds);</div>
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
<div class="sbs-hunk">@@ -26,6 +26,17 @@</div>
<div class="sbs-row sbs-ctx">        query-&gt;tables = std::move(x-&gt;tabs);</div>
<div class="sbs-row sbs-ctx">        /** TODO: 检查表是否存在 */</div>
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
<div class="sbs-row sbs-ctx">        // 处理target list，再target list中添加上表名，例如 a.id</div>
<div class="sbs-row sbs-ctx">        for (auto &amp;sv_sel_col : x-&gt;cols) {</div>
<div class="sbs-row sbs-ctx">            TabCol sel_col = {.tab_name = sv_sel_col-&gt;tab_name, .col_name = sv_sel_col-&gt;col_name};</div>
<div class="sbs-hunk">@@ -64,11 +75,16 @@</div>
<div class="sbs-row sbs-ctx">        } else {</div>
<div class="sbs-row sbs-ctx">            // infer table name from column name</div>
<div class="sbs-row sbs-ctx">            for (auto &amp;sel_col : query-&gt;cols) {</div>
<div class="sbs-row sbs-del">                sel_col = check_column(all_cols, sel_col);  // 列元数据校验</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        //处理where条件</div>
<div class="sbs-row sbs-del">        get_clause(x-&gt;conds, query-&gt;conds);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        check_clause(query-&gt;tables, query-&gt;conds);</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::UpdateStmt&gt;(parse)) {</div>
<div class="sbs-row sbs-ctx">        /** TODO: */</div>
<div class="sbs-hunk">@@ -184,15 +200,19 @@</div>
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
<div class="sbs-hunk">@@ -203,12 +223,16 @@</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            rhs_type = cond.rhs_val.type;</div>
<div class="sbs-row sbs-ctx">        } else {</div>
<div class="sbs-row sbs-del">            TabMeta &amp;rhs_tab = sm_manager_-&gt;db_.get_table(cond.rhs_col.tab_name);</div>
<div class="sbs-row sbs-del">            auto rhs_col = rhs_tab.get_col(cond.rhs_col.col_name);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            rhs_type = rhs_col-&gt;type;</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        // 允许 INT 与 BIGINT 比较。右侧常量保留自己的类型和字节宽度。</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        const bool mixed_numeric =</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            (is_integer_type(lhs_type) &amp;&amp; is_integer_type(rhs_type)) ||</div>
<div class="sbs-row sbs-ctx">            (lhs_type == TYPE_INT &amp;&amp; rhs_type == TYPE_FLOAT) ||</div>
<div class="sbs-row sbs-ctx">            (lhs_type == TYPE_FLOAT &amp;&amp; rhs_type == TYPE_INT);</div>
<div class="sbs-hunk">@@ -221,6 +245,8 @@</div>
<div class="sbs-row sbs-ctx">                raw_len = sizeof(int);</div>
<div class="sbs-row sbs-ctx">            } else if (rhs_type == TYPE_BIGINT) {</div>
<div class="sbs-row sbs-ctx">                raw_len = sizeof(std::int64_t);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            } else if (rhs_type == TYPE_FLOAT) {</div>
<div class="sbs-row sbs-ctx">                raw_len = sizeof(float);</div>
<div class="sbs-row sbs-ctx">            }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/analyze/analyze.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -26,6 +26,17 @@</div>
<div class="sbs-row sbs-ctx">        query-&gt;tables = std::move(x-&gt;tabs);</div>
<div class="sbs-row sbs-ctx">        /** TODO: 检查表是否存在 */</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">        const auto reg = [&amp;](const std::shared_ptr&lt;ast::Col&gt;&amp; c) {</div>
<div class="sbs-row sbs-add">            auto calc = std::dynamic_pointer_cast&lt;ast::CalculatedCol&gt;(c);</div>
<div class="sbs-row sbs-add">            if (!calc) return false;</div>
<div class="sbs-row sbs-add">            calc-&gt;tab_name = "#calc";</div>
<div class="sbs-row sbs-add">            calc-&gt;col_name = "expr" + std::to_string(query-&gt;calculated.size() + 1);</div>
<div class="sbs-row sbs-add">            query-&gt;calculated.push_back(std::move(calc));</div>
<div class="sbs-row sbs-add">            return true;</div>
<div class="sbs-row sbs-add">        };</div>
<div class="sbs-row sbs-add">        for (const auto&amp; c : x-&gt;cols) reg(c);</div>
<div class="sbs-row sbs-add">        /** TODO: 检查表是否存在 */</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // 处理target list，再target list中添加上表名，例如 a.id</div>
<div class="sbs-row sbs-ctx">        for (auto &amp;sv_sel_col : x-&gt;cols) {</div>
<div class="sbs-row sbs-ctx">            TabCol sel_col = {.tab_name = sv_sel_col-&gt;tab_name, .col_name = sv_sel_col-&gt;col_name};</div>
<div class="sbs-hunk">@@ -64,11 +75,16 @@</div>
<div class="sbs-row sbs-ctx">        } else {</div>
<div class="sbs-row sbs-ctx">            // infer table name from column name</div>
<div class="sbs-row sbs-ctx">            for (auto &amp;sel_col : query-&gt;cols) {</div>
<div class="sbs-row sbs-add">                if (sel_col.tab_name != "#calc")                 sel_col = check_column(all_cols, sel_col);  // 列元数据校验</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        //处理where条件</div>
<div class="sbs-row sbs-add">        std::vector&lt;std::shared_ptr&lt;ast::BinaryExpr&gt;&gt; eager;</div>
<div class="sbs-row sbs-add">        for(const auto&amp; c : x-&gt;conds) {</div>
<div class="sbs-row sbs-add">            if (c-&gt;lhs &amp;&amp; reg(c-&gt;lhs)) query-&gt;late_filters.push_back(c);</div>
<div class="sbs-row sbs-add">            else eager.push_back(c);</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        get_clause(eager, query-&gt;conds);</div>
<div class="sbs-row sbs-ctx">        check_clause(query-&gt;tables, query-&gt;conds);</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::UpdateStmt&gt;(parse)) {</div>
<div class="sbs-row sbs-ctx">        /** TODO: */</div>
<div class="sbs-hunk">@@ -184,15 +200,19 @@</div>
<div class="sbs-row sbs-ctx">    // auto all_cols = get_all_cols(tab_names);</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;ColMeta&gt; all_cols;</div>
<div class="sbs-row sbs-ctx">    get_all_cols(tab_names, all_cols);</div>
<div class="sbs-row sbs-add">    check_clause_cols(all_cols, conds);</div>
<div class="sbs-row sbs-add">}</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">void Analyze::check_clause_cols(const std::vector&lt;ColMeta&gt; &amp;all_cols, std::vector&lt;Condition&gt; &amp;conds) {</div>
<div class="sbs-row sbs-ctx">    // Get raw values in where clause</div>
<div class="sbs-row sbs-ctx">    for (auto &amp;cond : conds) {</div>
<div class="sbs-row sbs-ctx">        // Infer table name from column name</div>
<div class="sbs-row sbs-ctx">        cond.lhs_col = check_column(all_cols, cond.lhs_col);</div>
<div class="sbs-row sbs-add">        if (!cond.is_rhs_val) </div>
<div class="sbs-row sbs-ctx">            cond.rhs_col = check_column(all_cols, cond.rhs_col);</div>
<div class="sbs-row sbs-add">        auto lhs_col = std::find_if(all_cols.begin(), all_cols.end(), [ &amp;](const ColMeta&amp; c) {</div>
<div class="sbs-row sbs-add">            return c.tab_name ==cond.lhs_col.tab_name&amp;&amp; c.name ==cond.lhs_col.col_name;</div>
<div class="sbs-row sbs-add">        });</div>
<div class="sbs-row sbs-ctx">        ColType lhs_type = lhs_col-&gt;type;</div>
<div class="sbs-row sbs-ctx">        ColType rhs_type;</div>
<div class="sbs-row sbs-ctx">        if (cond.is_rhs_val) {</div>
<div class="sbs-hunk">@@ -203,12 +223,16 @@</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            rhs_type = cond.rhs_val.type;</div>
<div class="sbs-row sbs-ctx">        } else {</div>
<div class="sbs-row sbs-add">            auto rhs_col = std::find_if(all_cols.begin(), all_cols.end(), [ &amp;](const ColMeta&amp; c) {</div>
<div class="sbs-row sbs-add">                return c.tab_name ==cond.rhs_col.tab_name&amp;&amp; c.name ==cond.rhs_col.col_name;</div>
<div class="sbs-row sbs-add">            });</div>
<div class="sbs-row sbs-ctx">            rhs_type = rhs_col-&gt;type;</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        // 允许 INT 与 BIGINT 比较。右侧常量保留自己的类型和字节宽度。</div>
<div class="sbs-row sbs-add">        const auto is_dbl_in = [](ColType t) { return t == TYPE_FLOAT || is_integer_type(t); };</div>
<div class="sbs-row sbs-ctx">        const bool mixed_numeric =</div>
<div class="sbs-row sbs-add">            (lhs_type == TYPE_DOUBLE &amp;&amp; is_dbl_in(rhs_type)) ||</div>
<div class="sbs-row sbs-add">            (rhs_type == TYPE_DOUBLE &amp;&amp; is_dbl_in(lhs_type)) ||</div>
<div class="sbs-row sbs-ctx">            (is_integer_type(lhs_type) &amp;&amp; is_integer_type(rhs_type)) ||</div>
<div class="sbs-row sbs-ctx">            (lhs_type == TYPE_INT &amp;&amp; rhs_type == TYPE_FLOAT) ||</div>
<div class="sbs-row sbs-ctx">            (lhs_type == TYPE_FLOAT &amp;&amp; rhs_type == TYPE_INT);</div>
<div class="sbs-hunk">@@ -221,6 +245,8 @@</div>
<div class="sbs-row sbs-ctx">                raw_len = sizeof(int);</div>
<div class="sbs-row sbs-ctx">            } else if (rhs_type == TYPE_BIGINT) {</div>
<div class="sbs-row sbs-ctx">                raw_len = sizeof(std::int64_t);</div>
<div class="sbs-row sbs-add">            } else if (rhs_type == TYPE_DOUBLE) {</div>
<div class="sbs-row sbs-add">                raw_len = sizeof(double);</div>
<div class="sbs-row sbs-ctx">            } else if (rhs_type == TYPE_FLOAT) {</div>
<div class="sbs-row sbs-ctx">                raw_len = sizeof(float);</div>
<div class="sbs-row sbs-ctx">            }</div>
</div></div>
</div>
</div>

### `src/optimizer/plan.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/optimizer/plan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -125,7 +125,28 @@</div>
<div class="sbs-row sbs-ctx">        ~ProjectionPlan(){}</div>
<div class="sbs-row sbs-ctx">        std::shared_ptr&lt;Plan&gt; subplan_;</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;TabCol&gt; sel_cols_;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        </div>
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
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">class AggregatePlan : public Plan {</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/plan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -125,7 +125,28 @@</div>
<div class="sbs-row sbs-ctx">        ~ProjectionPlan(){}</div>
<div class="sbs-row sbs-ctx">        std::shared_ptr&lt;Plan&gt; subplan_;</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;TabCol&gt; sel_cols_;</div>
<div class="sbs-row sbs-add">        std::vector&lt;std::string&gt; aliases_;</div>
<div class="sbs-row sbs-ctx">        </div>
<div class="sbs-row sbs-add">};</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">class SingleRowPlan : public Plan {</div>
<div class="sbs-row sbs-add">public:</div>
<div class="sbs-row sbs-add">    SingleRowPlan() { tag = T_Invalid; }</div>
<div class="sbs-row sbs-add">};</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">class CalculatePlan : public Plan {</div>
<div class="sbs-row sbs-add">public:</div>
<div class="sbs-row sbs-add">    std::shared_ptr&lt;Plan&gt; child_;</div>
<div class="sbs-row sbs-add">    std::vector&lt;std::shared_ptr&lt;ast::CalculatedCol&gt;&gt; expressions_;</div>
<div class="sbs-row sbs-add">    std::vector&lt;std::shared_ptr&lt;ast::BinaryExpr&gt;&gt; filters_;</div>
<div class="sbs-row sbs-add">    explicit CalculatePlan(std::shared_ptr&lt;Plan&gt; c) : child_(std::move(c)) { tag = T_Invalid; }</div>
<div class="sbs-row sbs-add">};</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">class FilterPlan : public Plan {</div>
<div class="sbs-row sbs-add">public:</div>
<div class="sbs-row sbs-add">    std::shared_ptr&lt;Plan&gt; child_;</div>
<div class="sbs-row sbs-add">    std::vector&lt;Condition&gt; predicates_;</div>
<div class="sbs-row sbs-add">    FilterPlan(std::shared_ptr&lt;Plan&gt; c, std::vector&lt;Condition&gt; p) : child_(std::move(c)), predicates_(std::move(p)) { tag = T_Invalid; }</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">class AggregatePlan : public Plan {</div>
</div></div>
</div>
</div>

### `src/optimizer/planner.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/optimizer/planner.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -156,7 +156,15 @@</div>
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
<div class="sbs-row sbs-ctx">    </div>
<div class="sbs-row sbs-ctx">    // 其他物理优化</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -333,10 +341,12 @@</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        return aggregate;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-del">    plannerRoot = std::make_shared&lt;ProjectionPlan&gt;(T_Projection, std::move(plannerRoot), </div>
<div class="sbs-row sbs-ctx">                                                        std::move(sel_cols));</div>
<div class="sbs-row sbs-del">&nbsp;</div>
<div class="sbs-row sbs-del">    return plannerRoot;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">}</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 查询规划总入口：根据 AST 语句类型，将语义分析生成的 Query 转换成对应的执行计划（Plan）</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/planner.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -156,7 +156,15 @@</div>
<div class="sbs-row sbs-ctx">// 先生成扫描和连接计划，再按 ORDER BY 处理排序。</div>
<div class="sbs-row sbs-ctx">std::shared_ptr&lt;Plan&gt; Planner::physical_optimization(std::shared_ptr&lt;Query&gt; query, Context *context)</div>
<div class="sbs-row sbs-ctx">{</div>
<div class="sbs-row sbs-add">    std::shared_ptr&lt;Plan&gt; plan = query-&gt;tables.empty()</div>
<div class="sbs-row sbs-add">        ? std::static_pointer_cast&lt;Plan&gt;(std::make_shared&lt;SingleRowPlan&gt;())</div>
<div class="sbs-row sbs-add">        : make_one_rel(query);</div>
<div class="sbs-row sbs-add">    if (!query-&gt;calculated.empty() || !query-&gt;late_filters.empty()) {</div>
<div class="sbs-row sbs-add">        auto calc = std::make_shared&lt;CalculatePlan&gt;(std::move(plan));</div>
<div class="sbs-row sbs-add">        calc-&gt;expressions_ = query-&gt;calculated;</div>
<div class="sbs-row sbs-add">        calc-&gt;filters_ = query-&gt;late_filters;</div>
<div class="sbs-row sbs-add">        plan = std::move(calc);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">    </div>
<div class="sbs-row sbs-ctx">    // 其他物理优化</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -333,10 +341,12 @@</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        return aggregate;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    auto proj = std::make_shared&lt;ProjectionPlan&gt;(T_Projection, std::move(plannerRoot), </div>
<div class="sbs-row sbs-ctx">                                                        std::move(sel_cols));</div>
<div class="sbs-row sbs-add">    const auto stmt = std::dynamic_pointer_cast&lt;ast::SelectStmt&gt;(query-&gt;parse);</div>
<div class="sbs-row sbs-add">    for (const auto&amp; col : stmt-&gt;cols) proj-&gt;aliases_.push_back(col-&gt;alias);</div>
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
<div class="sbs-hunk">@@ -16,6 +16,8 @@</div>
<div class="sbs-row sbs-ctx">#include "optimizer/plan.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_abstract.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_aggregate.h"</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_nestedloop_join.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_projection.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_seq_scan.h"</div>
<div class="sbs-hunk">@@ -170,7 +172,16 @@</div>
<div class="sbs-row sbs-ctx">            // 1. 投影计划 -&gt; 投影算子：先递归造出子算子，再套一层投影（只保留 sel_cols_ 指定的列）</div>
<div class="sbs-row sbs-ctx">            return std::make_unique&lt;ProjectionExecutor&gt;(</div>
<div class="sbs-row sbs-ctx">                convert_plan_executor(x-&gt;subplan_, context),</div>
<div class="sbs-row sbs-del">                x-&gt;sel_cols_);</div>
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
<div class="sbs-hunk">@@ -16,6 +16,8 @@</div>
<div class="sbs-row sbs-ctx">#include "optimizer/plan.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_abstract.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_aggregate.h"</div>
<div class="sbs-row sbs-add">#include "execution/executor_filter.h"</div>
<div class="sbs-row sbs-add">#include "execution/executor_calculate.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_nestedloop_join.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_projection.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_seq_scan.h"</div>
<div class="sbs-hunk">@@ -170,7 +172,16 @@</div>
<div class="sbs-row sbs-ctx">            // 1. 投影计划 -&gt; 投影算子：先递归造出子算子，再套一层投影（只保留 sel_cols_ 指定的列）</div>
<div class="sbs-row sbs-ctx">            return std::make_unique&lt;ProjectionExecutor&gt;(</div>
<div class="sbs-row sbs-ctx">                convert_plan_executor(x-&gt;subplan_, context),</div>
<div class="sbs-row sbs-add">                x-&gt;sel_cols_, x-&gt;aliases_);</div>
<div class="sbs-row sbs-add">        } else if (std::dynamic_pointer_cast&lt;SingleRowPlan&gt;(plan)) {</div>
<div class="sbs-row sbs-add">            return std::make_unique&lt;SingleRowExecutor&gt;();</div>
<div class="sbs-row sbs-add">        } else if (auto x = std::dynamic_pointer_cast&lt;CalculatePlan&gt;(plan)) {</div>
<div class="sbs-row sbs-add">            auto root = std::make_unique&lt;CalculateExecutor&gt;(sm_manager_, convert_plan_executor(x-&gt;child_, context), x-&gt;expressions_);</div>
<div class="sbs-row sbs-add">            if (!x-&gt;filters_.empty()) {</div>
<div class="sbs-row sbs-add">                auto preds = Analyze(sm_manager_).bind_conditions(root-&gt;cols(), x-&gt;filters_);</div>
<div class="sbs-row sbs-add">                return std::make_unique&lt;FilterExecutor&gt;(std::move(root), std::move(preds));</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            return root;</div>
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
<div class="sbs-hunk">@@ -137,9 +137,8 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保留原有 INT 与 FLOAT 的比较规则。</div>
<div class="sbs-row sbs-ctx">    static double number_at(const char* data, ColType type) {</div>
<div class="sbs-row sbs-del">        if (type == TYPE_INT) {</div>
<div class="sbs-row sbs-del">            return static_cast&lt;double&gt;(integer_at(data, type));</div>
<div class="sbs-row sbs-del">        }</div>
<div class="sbs-row sbs-ctx">        float value;</div>
<div class="sbs-row sbs-ctx">        std::memcpy(&amp;value, data, sizeof(value));</div>
<div class="sbs-row sbs-ctx">        return value;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/executor_abstract.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -137,9 +137,8 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保留原有 INT 与 FLOAT 的比较规则。</div>
<div class="sbs-row sbs-ctx">    static double number_at(const char* data, ColType type) {</div>
<div class="sbs-row sbs-add">        if (is_integer_type(type)) return static_cast&lt;double&gt;(integer_at(data, type));</div>
<div class="sbs-row sbs-add">        if (type == TYPE_DOUBLE) { double v; std::memcpy(&amp;v, data, sizeof(v)); return v; }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        float value;</div>
<div class="sbs-row sbs-ctx">        std::memcpy(&amp;value, data, sizeof(value));</div>
<div class="sbs-row sbs-ctx">        return value;</div>
</div></div>
</div>
</div>

### `src/execution/executor_projection.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/executor_projection.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -27,7 +27,8 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">   public:</div>
<div class="sbs-row sbs-ctx">    // 接收子算子，解析所选列的输入下标并计算投影结果的偏移及长度。</div>
<div class="sbs-row sbs-del">    ProjectionExecutor(std::unique_ptr&lt;AbstractExecutor&gt; prev, const std::vector&lt;TabCol&gt; &amp;sel_cols) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        prev_ = std::move(prev);</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // 按 SELECT 列表保存子记录的列下标，并为输出记录重新计算字段偏移。</div>
<div class="sbs-hunk">@@ -39,6 +40,7 @@</div>
<div class="sbs-row sbs-ctx">            auto col = *pos;</div>
<div class="sbs-row sbs-ctx">            col.offset = curr_offset;</div>
<div class="sbs-row sbs-ctx">            curr_offset += col.len;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            cols_.push_back(col);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        len_ = curr_offset;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/executor_projection.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -27,7 +27,8 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">   public:</div>
<div class="sbs-row sbs-ctx">    // 接收子算子，解析所选列的输入下标并计算投影结果的偏移及长度。</div>
<div class="sbs-row sbs-add">    ProjectionExecutor(std::unique_ptr&lt;AbstractExecutor&gt; prev, const std::vector&lt;TabCol&gt; &amp;sel_cols,</div>
<div class="sbs-row sbs-add">                       const std::vector&lt;std::string&gt;&amp; aliases = {}) {</div>
<div class="sbs-row sbs-ctx">        prev_ = std::move(prev);</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // 按 SELECT 列表保存子记录的列下标，并为输出记录重新计算字段偏移。</div>
<div class="sbs-hunk">@@ -39,6 +40,7 @@</div>
<div class="sbs-row sbs-ctx">            auto col = *pos;</div>
<div class="sbs-row sbs-ctx">            col.offset = curr_offset;</div>
<div class="sbs-row sbs-ctx">            curr_offset += col.len;</div>
<div class="sbs-row sbs-add">            if (!aliases.empty() &amp;&amp; !aliases[cols_.size()].empty()) col.name = aliases[cols_.size()];</div>
<div class="sbs-row sbs-ctx">            cols_.push_back(col);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        len_ = curr_offset;</div>
</div></div>
</div>
</div>

### `src/execution/execution_manager.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/execution_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -184,6 +184,9 @@</div>
<div class="sbs-row sbs-ctx">                std::int64_t value;</div>
<div class="sbs-row sbs-ctx">                std::memcpy(&amp;value, rec_buf, sizeof(value));</div>
<div class="sbs-row sbs-ctx">                col_str = format_datetime(value);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            } else if (col.type == TYPE_FLOAT) {</div>
<div class="sbs-row sbs-ctx">                float value;</div>
<div class="sbs-row sbs-ctx">                std::memcpy(&amp;value, rec_buf, sizeof(value));</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/execution_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -184,6 +184,9 @@</div>
<div class="sbs-row sbs-ctx">                std::int64_t value;</div>
<div class="sbs-row sbs-ctx">                std::memcpy(&amp;value, rec_buf, sizeof(value));</div>
<div class="sbs-row sbs-ctx">                col_str = format_datetime(value);</div>
<div class="sbs-row sbs-add">            } else if (col.type == TYPE_DOUBLE) {</div>
<div class="sbs-row sbs-add">                double value; std::memcpy(&amp;value, rec_buf, sizeof(value));</div>
<div class="sbs-row sbs-add">                col_str = std::to_string(value);</div>
<div class="sbs-row sbs-ctx">            } else if (col.type == TYPE_FLOAT) {</div>
<div class="sbs-row sbs-ctx">                float value;</div>
<div class="sbs-row sbs-ctx">                std::memcpy(&amp;value, rec_buf, sizeof(value));</div>
</div></div>
</div>
</div>

### `src/execution/executor_calculate.h` （新增文件）

<div class="sbs-diff sbs-single">
<div class="sbs-pane sbs-right">
<div class="sbs-head">新增文件 <code>src/execution/executor_calculate.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -0,0 +1,150 @@</div>
<div class="sbs-row sbs-add">#pragma once</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">#include &lt;cctype&gt;</div>
<div class="sbs-row sbs-add">#include &lt;cmath&gt;</div>
<div class="sbs-row sbs-add">#include &lt;ctime&gt;</div>
<div class="sbs-row sbs-add">#include &lt;functional&gt;</div>
<div class="sbs-row sbs-add">#include &lt;limits&gt;</div>
<div class="sbs-row sbs-add">#include "analyze/analyze.h"</div>
<div class="sbs-row sbs-add">#include "executor_update.h"</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">class SingleRowExecutor : public AbstractExecutor {</div>
<div class="sbs-row sbs-add">    std::vector&lt;ColMeta&gt; cols_;</div>
<div class="sbs-row sbs-add">    bool done_ = false;</div>
<div class="sbs-row sbs-add">public:</div>
<div class="sbs-row sbs-add">    void beginTuple() override { done_ = false; }</div>
<div class="sbs-row sbs-add">    void nextTuple() override { done_ = true; }</div>
<div class="sbs-row sbs-add">    bool is_end() const override { return done_; }</div>
<div class="sbs-row sbs-add">    const std::vector&lt;ColMeta&gt;&amp; cols() const override { return cols_; }</div>
<div class="sbs-row sbs-add">    Rid&amp; rid() override { return _abstract_rid; }</div>
<div class="sbs-row sbs-add">    std::unique_ptr&lt;RmRecord&gt; Next() override { return std::make_unique&lt;RmRecord&gt;(0); }</div>
<div class="sbs-row sbs-add">};</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">class CalculateExecutor : public AbstractExecutor {</div>
<div class="sbs-row sbs-add">    struct Program {</div>
<div class="sbs-row sbs-add">        ColType type;</div>
<div class="sbs-row sbs-add">        int len;</div>
<div class="sbs-row sbs-add">        std::function&lt;Value(const RmRecord&amp;)&gt; evaluate;</div>
<div class="sbs-row sbs-add">    };</div>
<div class="sbs-row sbs-add">    SmManager* sm_;</div>
<div class="sbs-row sbs-add">    std::unique_ptr&lt;AbstractExecutor&gt; child_;</div>
<div class="sbs-row sbs-add">    std::vector&lt;ColMeta&gt; cols_;</div>
<div class="sbs-row sbs-add">    std::vector&lt;Program&gt; programs_;</div>
<div class="sbs-row sbs-add">    size_t len_;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    static Value extract(const RmRecord&amp; row, const ColMeta&amp; col) {</div>
<div class="sbs-row sbs-add">        auto* field = row.data + col.offset;</div>
<div class="sbs-row sbs-add">        Value value{}; value.type = col.type;</div>
<div class="sbs-row sbs-add">        switch (col.type) {</div>
<div class="sbs-row sbs-add">            case TYPE_INT: std::memcpy(&amp;value.int_val, field, sizeof(value.int_val)); break;</div>
<div class="sbs-row sbs-add">            case TYPE_BIGINT: std::memcpy(&amp;value.bigint_val, field, sizeof(value.bigint_val)); break;</div>
<div class="sbs-row sbs-add">            case TYPE_FLOAT:</div>
<div class="sbs-row sbs-add">                std::memcpy(&amp;value.float_val, field, sizeof(value.float_val));</div>
<div class="sbs-row sbs-add">                value.precise_real = value.float_val; break;</div>
<div class="sbs-row sbs-add">            case TYPE_DOUBLE: std::memcpy(&amp;value.precise_real, field, sizeof(value.precise_real)); break;</div>
<div class="sbs-row sbs-add">            case TYPE_STRING: {</div>
<div class="sbs-row sbs-add">                std::string_view text(field, col.len);</div>
<div class="sbs-row sbs-add">                value.str_val = text.substr(0, text.find('\0')); break;</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            default: std::memcpy(&amp;value.datetime_val, field, sizeof(value.datetime_val)); break;</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        return value;</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    static int width(ColType type, size_t text_width = 0) {</div>
<div class="sbs-row sbs-add">        if (type == TYPE_INT) return sizeof(int);</div>
<div class="sbs-row sbs-add">        if (type == TYPE_FLOAT) return sizeof(float);</div>
<div class="sbs-row sbs-add">        if (type == TYPE_DOUBLE) return sizeof(double);</div>
<div class="sbs-row sbs-add">        if (type == TYPE_STRING) return std::max&lt;size_t&gt;(1, text_width);</div>
<div class="sbs-row sbs-add">        return sizeof(std::int64_t);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    Program bind(const std::shared_ptr&lt;ast::Expr&gt;&amp; expression) {</div>
<div class="sbs-row sbs-add">        if (auto col = std::dynamic_pointer_cast&lt;ast::Col&gt;(expression)) {</div>
<div class="sbs-row sbs-add">            std::optional&lt;ColMeta&gt; found;</div>
<div class="sbs-row sbs-add">            for (const auto&amp; meta : child_-&gt;cols()) {</div>
<div class="sbs-row sbs-add">                if (meta.name != col-&gt;col_name || (!col-&gt;tab_name.empty() &amp;&amp; meta.tab_name != col-&gt;tab_name)) continue;</div>
<div class="sbs-row sbs-add">                if (found) throw AmbiguousColumnError(col-&gt;col_name);</div>
<div class="sbs-row sbs-add">                found = meta;</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            if (!found) throw ColumnNotFoundError(col-&gt;col_name);</div>
<div class="sbs-row sbs-add">            return {found-&gt;type, found-&gt;len, [meta = *found](const auto&amp; row) { return extract(row, meta); }};</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        if (auto literal = std::dynamic_pointer_cast&lt;ast::Value&gt;(expression)) {</div>
<div class="sbs-row sbs-add">            const auto value = Analyze(sm_).literal(literal);</div>
<div class="sbs-row sbs-add">            return {value.type, width(value.type, value.str_val.size()), [value](const auto&amp;) { return value; }};</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        if (auto call = std::dynamic_pointer_cast&lt;ast::ScalarCall&gt;(expression)) {</div>
<div class="sbs-row sbs-add">            using ast::ScalarFunction;</div>
<div class="sbs-row sbs-add">            if (call-&gt;function == ScalarFunction::Concat) {</div>
<div class="sbs-row sbs-add">                std::vector&lt;Program&gt; args; int len = 0;</div>
<div class="sbs-row sbs-add">                for (const auto&amp; a : call-&gt;arguments) {</div>
<div class="sbs-row sbs-add">                    auto b = bind(a); if (b.type != TYPE_STRING) throw RMDBError("CONCAT requires string arguments");</div>
<div class="sbs-row sbs-add">                    len += b.len; args.push_back(std::move(b));</div>
<div class="sbs-row sbs-add">                }</div>
<div class="sbs-row sbs-add">                return {TYPE_STRING, width(TYPE_STRING, len), [args = std::move(args)](const auto&amp; row) {</div>
<div class="sbs-row sbs-add">                    std::string t; for (const auto&amp; a : args) t += a.evaluate(row).str_val;</div>
<div class="sbs-row sbs-add">                    Value v{}; v.set_str(std::move(t)); return v;</div>
<div class="sbs-row sbs-add">                }};</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            if (call-&gt;function == ScalarFunction::Substr) {</div>
<div class="sbs-row sbs-add">                auto s = bind(call-&gt;arguments[0]), st = bind(call-&gt;arguments[1]);</div>
<div class="sbs-row sbs-add">                std::optional&lt;Program&gt; cnt;</div>
<div class="sbs-row sbs-add">                if (call-&gt;arguments.size() == 3) cnt = bind(call-&gt;arguments[2]);</div>
<div class="sbs-row sbs-add">                if (s.type != TYPE_STRING || !is_integer_type(st.type) || (cnt &amp;&amp; !is_integer_type(cnt-&gt;type)))</div>
<div class="sbs-row sbs-add">                    throw RMDBError("Invalid SUBSTR arguments");</div>
<div class="sbs-row sbs-add">                return {TYPE_STRING, s.len, [s, st, cnt](const auto&amp; row) {</div>
<div class="sbs-row sbs-add">                    auto in = s.evaluate(row);</div>
<div class="sbs-row sbs-add">                    auto iv = [](const Value&amp; x) -&gt; std::int64_t { return x.type == TYPE_BIGINT ? x.bigint_val : x.int_val; };</div>
<div class="sbs-row sbs-add">                    auto from = iv(st.evaluate(row)), sz = static_cast&lt;std::int64_t&gt;(in.str_val.size());</div>
<div class="sbs-row sbs-add">                    auto len = cnt ? iv(cnt-&gt;evaluate(row)) : sz;</div>
<div class="sbs-row sbs-add">                    auto off = from &lt; 0 ? sz + from : from - 1;</div>
<div class="sbs-row sbs-add">                    if (off &lt; 0 || off &gt;= sz || len &lt;= 0) in.str_val.clear();</div>
<div class="sbs-row sbs-add">                    else in.str_val = in.str_val.substr(off, len);</div>
<div class="sbs-row sbs-add">                    return in;</div>
<div class="sbs-row sbs-add">                }};</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            auto arg = bind(call-&gt;arguments[0]);</div>
<div class="sbs-row sbs-add">            if (arg.type != TYPE_STRING) throw RMDBError("TRIM requires string argument");</div>
<div class="sbs-row sbs-add">            return {TYPE_STRING, arg.len, [arg](const auto&amp; row) {</div>
<div class="sbs-row sbs-add">                auto v = arg.evaluate(row);</div>
<div class="sbs-row sbs-add">                auto f = v.str_val.find_first_not_of(' '), l = v.str_val.find_last_not_of(' ');</div>
<div class="sbs-row sbs-add">                v.str_val = f == std::string::npos ? "" : v.str_val.substr(f, l - f + 1);</div>
<div class="sbs-row sbs-add">                return v;</div>
<div class="sbs-row sbs-add">            }};</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        throw RMDBError("Unsupported calculated expression");</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">public:</div>
<div class="sbs-row sbs-add">    CalculateExecutor(SmManager* sm, std::unique_ptr&lt;AbstractExecutor&gt; child,</div>
<div class="sbs-row sbs-add">                      const std::vector&lt;std::shared_ptr&lt;ast::CalculatedCol&gt;&gt;&amp; expressions)</div>
<div class="sbs-row sbs-add">        : sm_(sm), child_(std::move(child)), cols_(child_-&gt;cols()), len_(child_-&gt;tupleLen()) {</div>
<div class="sbs-row sbs-add">        for (const auto&amp; expr : expressions) {</div>
<div class="sbs-row sbs-add">            auto program = bind(expr-&gt;formula);</div>
<div class="sbs-row sbs-add">            cols_.push_back({expr-&gt;tab_name, expr-&gt;col_name, program.type, program.len, static_cast&lt;int&gt;(len_), false});</div>
<div class="sbs-row sbs-add">            len_ += program.len;</div>
<div class="sbs-row sbs-add">            programs_.push_back(std::move(program));</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    void beginTuple() override { child_-&gt;beginTuple(); }</div>
<div class="sbs-row sbs-add">    void nextTuple() override { child_-&gt;nextTuple(); }</div>
<div class="sbs-row sbs-add">    bool is_end() const override { return child_-&gt;is_end(); }</div>
<div class="sbs-row sbs-add">    size_t tupleLen() const override { return len_; }</div>
<div class="sbs-row sbs-add">    const std::vector&lt;ColMeta&gt;&amp; cols() const override { return cols_; }</div>
<div class="sbs-row sbs-add">    std::unique_ptr&lt;RmRecord&gt; Next() override {</div>
<div class="sbs-row sbs-add">        auto input = child_-&gt;Next();</div>
<div class="sbs-row sbs-add">        if (!input) return nullptr;</div>
<div class="sbs-row sbs-add">        auto result = std::make_unique&lt;RmRecord&gt;(len_);</div>
<div class="sbs-row sbs-add">        if (input-&gt;size &gt; 0) std::memcpy(result-&gt;data, input-&gt;data, input-&gt;size);</div>
<div class="sbs-row sbs-add">        auto offset = input-&gt;size;</div>
<div class="sbs-row sbs-add">        for (const auto&amp; program : programs_) {</div>
<div class="sbs-row sbs-add">            auto value = program.evaluate(*input);</div>
<div class="sbs-row sbs-add">            value.init_raw(program.len);</div>
<div class="sbs-row sbs-add">            std::memcpy(result-&gt;data + offset, value.raw-&gt;data, program.len);</div>
<div class="sbs-row sbs-add">            offset += program.len;</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        return result;</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    Rid&amp; rid() override { return child_-&gt;rid(); }</div>
<div class="sbs-row sbs-add">};</div>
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

### `src/index/ix_index_handle.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/index/ix_index_handle.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -34,6 +34,10 @@</div>
<div class="sbs-row sbs-ctx">            std::int64_t rhs;</div>
<div class="sbs-row sbs-ctx">            std::memcpy(&amp;lhs, a, sizeof(lhs));</div>
<div class="sbs-row sbs-ctx">            std::memcpy(&amp;rhs, b, sizeof(rhs));</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            return (lhs &gt; rhs) - (lhs &lt; rhs);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        case TYPE_FLOAT: {</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/index/ix_index_handle.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -34,6 +34,10 @@</div>
<div class="sbs-row sbs-ctx">            std::int64_t rhs;</div>
<div class="sbs-row sbs-ctx">            std::memcpy(&amp;lhs, a, sizeof(lhs));</div>
<div class="sbs-row sbs-ctx">            std::memcpy(&amp;rhs, b, sizeof(rhs));</div>
<div class="sbs-row sbs-add">            return (lhs &gt; rhs) - (lhs &lt; rhs);</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        case TYPE_DOUBLE: {</div>
<div class="sbs-row sbs-add">            double lhs, rhs; std::memcpy(&amp;lhs, a, sizeof(lhs)); std::memcpy(&amp;rhs, b, sizeof(rhs));</div>
<div class="sbs-row sbs-ctx">            return (lhs &gt; rhs) - (lhs &lt; rhs);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        case TYPE_FLOAT: {</div>
</div></div>
</div>
</div>

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
select substr('abcd', 2, 2) as p1, substr('abcd', -2) as p2, substring('abcd', 1, 3) as p3;
select concat('a', 'b', 'c') as cat, trim('  hi  ') as tr;
```

**结果核对（output.txt 增量）**

```text
--- 第 1 条 ---
| p1 | p2 | p3 |
| bc | cd | abc |
--- 第 2 条 ---
| cat | tr |
| abc | hi |
```

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：47 CEIL 与 FLOOR 取整函数](./47_CEIL_与_FLOOR_取整函数.md) | [下一篇：49 NOW 当前时间函数 →](./49_NOW_当前时间函数.md)
