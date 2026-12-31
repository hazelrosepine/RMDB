# 56 JOIN USING 同名列连接

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：55 LEFT JOIN 与 RIGHT JOIN 外连接](./55_LEFT_JOIN_与_RIGHT_JOIN_外连接.md) | [下一篇：57 NATURAL JOIN 自然连接 →](./57_NATURAL_JOIN_自然连接.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 5 章 · 连接和集合 |
| 补丁编号与难度 | `53b.patch` （中频 · 中） |
| SQL 写法 | `t1 JOIN t2 USING (col)` |
| 同构变体 | NATURAL JOIN |
| 验收记录 | 10 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：USING 省略了重复表前缀并约定按指定同名列做等值连接。
- **代码变更**：把 USING 列展开成 t1.col = t2.col 等值连接条件。
- **实现范围**：已独立于基线实现并验收（由原 53 拆分）。

## 代码文件修改顺序

1. `src/parser/lex.l`。在词法分析中识别新增关键字或操作符记号。
2. `src/parser/yacc.y`。在语法规则中接纳新语句或子句并构造 AST 节点。
3. `src/parser/ast.h`。扩充语法树节点、枚举或语义值字段。
4. `src/system/sm_meta.h`。扩充元数据字段及其 db.meta 序列化逻辑。
5. `src/analyze/analyze.h`。扩充 Query 中间表示结构。
6. `src/analyze/analyze.cpp`。完成语义校验、列解析、类型检查与 AST 转换。

## 完整代码 Diff

### `src/parser/lex.l`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -109,6 +109,7 @@</div>
<div class="sbs-row sbs-ctx">"INDEX" { return INDEX; /* 指定操作对象是索引。 */ }</div>
<div class="sbs-row sbs-ctx">"AND" { return AND; /* 连接多个比较条件。 */ }</div>
<div class="sbs-row sbs-ctx">"JOIN" {return JOIN; /* 引入另一张参与查询的表。 */}</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">"EXIT" { return EXIT; /* 退出命令。 */ }</div>
<div class="sbs-row sbs-ctx">"HELP" { return HELP; /* 帮助命令。 */ }</div>
<div class="sbs-row sbs-ctx">"ORDER" { return ORDER; /* 开始 ORDER BY 子句。 */ }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -109,6 +109,7 @@</div>
<div class="sbs-row sbs-ctx">"INDEX" { return INDEX; /* 指定操作对象是索引。 */ }</div>
<div class="sbs-row sbs-ctx">"AND" { return AND; /* 连接多个比较条件。 */ }</div>
<div class="sbs-row sbs-ctx">"JOIN" {return JOIN; /* 引入另一张参与查询的表。 */}</div>
<div class="sbs-row sbs-add">"USING" { return USING; }</div>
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
<div class="sbs-row sbs-add">%token USING</div>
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
<div class="sbs-row sbs-add">        stmt-&gt;join_columns = std::move($4.join_cols);</div>
<div class="sbs-row sbs-add">        $$ = std::move(stmt);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    |   SELECT aggregates FROM tableList optWhereClause opt_order_clause opt_limit</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 聚合 SELECT 将结果项存入 aggregates，普通输出列列表留空。</div>
<div class="sbs-row sbs-add">        auto stmt = std::make_shared&lt;SelectStmt&gt;(std::vector&lt;std::shared_ptr&lt;Col&gt;&gt;{}, $4.tables, $5, $6, $7);</div>
<div class="sbs-row sbs-add">        stmt-&gt;join_columns = std::move($4.join_cols);</div>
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
<div class="sbs-row sbs-add">    |   tableList JOIN tbName USING '(' colNameList ')'</div>
<div class="sbs-row sbs-add">        { $$ = std::move($1); $$.tables.push_back($3); $$.join_cols.push_back({std::move($3), false, std::move($6)});</div>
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
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">struct SelectStmt : public TreeNode {</div>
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
<div class="sbs-row sbs-add">struct JoinColsSpec { std::string right_tab; bool natural = false; std::vector&lt;std::string&gt; names; };</div>
<div class="sbs-row sbs-add">struct TableSource { std::vector&lt;std::string&gt; tables; std::vector&lt;JoinColsSpec&gt; join_cols; };</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-ctx">struct SelectStmt : public TreeNode {</div>
<div class="sbs-row sbs-add">    std::vector&lt;JoinColsSpec&gt; join_columns;</div>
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

### `src/system/sm_meta.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/system/sm_meta.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -27,6 +27,7 @@</div>
<div class="sbs-row sbs-ctx">    int len;                // 字段长度</div>
<div class="sbs-row sbs-ctx">    int offset;             // 字段位于记录中的偏移量</div>
<div class="sbs-row sbs-ctx">    bool index;             /** unused */</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    friend std::ostream &amp;operator&lt;&lt;(std::ostream &amp;os, const ColMeta &amp;col) {</div>
<div class="sbs-row sbs-ctx">        // ColMeta中有各个基本类型的变量，然后调用重载的这些变量的操作符&lt;&lt;（具体实现逻辑在defs.h）</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/system/sm_meta.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -27,6 +27,7 @@</div>
<div class="sbs-row sbs-ctx">    int len;                // 字段长度</div>
<div class="sbs-row sbs-ctx">    int offset;             // 字段位于记录中的偏移量</div>
<div class="sbs-row sbs-ctx">    bool index;             /** unused */</div>
<div class="sbs-row sbs-add">    bool qualified_only = false;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    friend std::ostream &amp;operator&lt;&lt;(std::ostream &amp;os, const ColMeta &amp;col) {</div>
<div class="sbs-row sbs-ctx">        // ColMeta中有各个基本类型的变量，然后调用重载的这些变量的操作符&lt;&lt;（具体实现逻辑在defs.h）</div>
</div></div>
</div>
</div>

### `src/analyze/analyze.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/analyze/analyze.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -69,7 +69,7 @@</div>
<div class="sbs-row sbs-ctx">    // 将语法树里的比较条件转换为执行计划使用的统一结构。</div>
<div class="sbs-row sbs-ctx">    void get_clause(const std::vector&lt;std::shared_ptr&lt;ast::BinaryExpr&gt;&gt; &amp;sv_conds, std::vector&lt;Condition&gt; &amp;conds);</div>
<div class="sbs-row sbs-ctx">    // 解析条件中的列引用并检查比较两侧的数据类型。</div>
<div class="sbs-row sbs-del">    void check_clause(const std::vector&lt;std::string&gt; &amp;tab_names, std::vector&lt;Condition&gt; &amp;conds);</div>
<div class="sbs-row sbs-ctx">    // 将语法树中的 SQL 字面量转换为内部 Value。</div>
<div class="sbs-row sbs-ctx">    Value convert_sv_value(const std::shared_ptr&lt;ast::Value&gt; &amp;sv_val);</div>
<div class="sbs-row sbs-ctx">    // 将语法树中的关系运算符转换为内部 CompOp。</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/analyze/analyze.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -69,7 +69,7 @@</div>
<div class="sbs-row sbs-ctx">    // 将语法树里的比较条件转换为执行计划使用的统一结构。</div>
<div class="sbs-row sbs-ctx">    void get_clause(const std::vector&lt;std::shared_ptr&lt;ast::BinaryExpr&gt;&gt; &amp;sv_conds, std::vector&lt;Condition&gt; &amp;conds);</div>
<div class="sbs-row sbs-ctx">    // 解析条件中的列引用并检查比较两侧的数据类型。</div>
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
<div class="sbs-hunk">@@ -34,6 +34,35 @@</div>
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
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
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
<div class="sbs-hunk">@@ -57,10 +86,7 @@</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">        } else if (query-&gt;cols.empty()) {</div>
<div class="sbs-row sbs-ctx">            // select all columns</div>
<div class="sbs-row sbs-del">            for (auto &amp;col : all_cols) {</div>
<div class="sbs-row sbs-del">                TabCol sel_col = {.tab_name = col.tab_name, .col_name = col.name};</div>
<div class="sbs-row sbs-del">                query-&gt;cols.push_back(sel_col);</div>
<div class="sbs-row sbs-del">            }</div>
<div class="sbs-row sbs-ctx">        } else {</div>
<div class="sbs-row sbs-ctx">            // infer table name from column name</div>
<div class="sbs-row sbs-ctx">            for (auto &amp;sel_col : query-&gt;cols) {</div>
<div class="sbs-hunk">@@ -68,8 +94,10 @@</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        //处理where条件</div>
<div class="sbs-row sbs-del">        get_clause(x-&gt;conds, query-&gt;conds);</div>
<div class="sbs-row sbs-del">        check_clause(query-&gt;tables, query-&gt;conds);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::UpdateStmt&gt;(parse)) {</div>
<div class="sbs-row sbs-ctx">        /** TODO: */</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -89,11 +117,11 @@</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        get_clause(x-&gt;conds, query-&gt;conds);</div>
<div class="sbs-row sbs-ctx">        // 检查 WHERE 引用的列及比较类型。计划器会把条件交给扫描算子来筛选 RID。</div>
<div class="sbs-row sbs-del">        check_clause({x-&gt;tab_name}, query-&gt;conds);</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::DeleteStmt&gt;(parse)) {</div>
<div class="sbs-row sbs-ctx">        //处理where条件</div>
<div class="sbs-row sbs-ctx">        get_clause(x-&gt;conds, query-&gt;conds);</div>
<div class="sbs-row sbs-del">        check_clause({x-&gt;tab_name}, query-&gt;conds);        </div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::InsertStmt&gt;(parse)) {</div>
<div class="sbs-row sbs-ctx">        // 处理insert 的values值</div>
<div class="sbs-row sbs-ctx">        for (auto &amp;sv_val : x-&gt;vals) {</div>
<div class="sbs-hunk">@@ -113,7 +141,7 @@</div>
<div class="sbs-row sbs-ctx">        // Table name not specified, infer table name from column name</div>
<div class="sbs-row sbs-ctx">        std::string tab_name;</div>
<div class="sbs-row sbs-ctx">        for (auto &amp;col : all_cols) {</div>
<div class="sbs-row sbs-del">            if (col.name == target.col_name) {</div>
<div class="sbs-row sbs-ctx">                if (!tab_name.empty()) {</div>
<div class="sbs-row sbs-ctx">                    throw AmbiguousColumnError(target.col_name);</div>
<div class="sbs-row sbs-ctx">                }</div>
<div class="sbs-hunk">@@ -180,19 +208,20 @@</div>
<div class="sbs-row sbs-ctx">}</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 解析 WHERE 条件中的列引用，校验比较类型并编码右侧常量。</div>
<div class="sbs-row sbs-del">void Analyze::check_clause(const std::vector&lt;std::string&gt; &amp;tab_names, std::vector&lt;Condition&gt; &amp;conds) {</div>
<div class="sbs-row sbs-ctx">    // auto all_cols = get_all_cols(tab_names);</div>
<div class="sbs-row sbs-del">    std::vector&lt;ColMeta&gt; all_cols;</div>
<div class="sbs-row sbs-del">    get_all_cols(tab_names, all_cols);</div>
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
<div class="sbs-hunk">@@ -203,8 +232,7 @@</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            rhs_type = cond.rhs_val.type;</div>
<div class="sbs-row sbs-ctx">        } else {</div>
<div class="sbs-row sbs-del">            TabMeta &amp;rhs_tab = sm_manager_-&gt;db_.get_table(cond.rhs_col.tab_name);</div>
<div class="sbs-row sbs-del">            auto rhs_col = rhs_tab.get_col(cond.rhs_col.col_name);</div>
<div class="sbs-row sbs-ctx">            rhs_type = rhs_col-&gt;type;</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        // 允许 INT 与 BIGINT 比较。右侧常量保留自己的类型和字节宽度。</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/analyze/analyze.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -34,6 +34,35 @@</div>
<div class="sbs-row sbs-ctx">        </div>
<div class="sbs-row sbs-ctx">        std::vector&lt;ColMeta&gt; all_cols;</div>
<div class="sbs-row sbs-ctx">        get_all_cols(query-&gt;tables, all_cols);</div>
<div class="sbs-row sbs-add">        std::vector&lt;TabCol&gt; star_cols;</div>
<div class="sbs-row sbs-add">        for (const auto&amp; c : all_cols) star_cols.push_back({c.tab_name, c.name});</div>
<div class="sbs-row sbs-add">        std::vector&lt;std::shared_ptr&lt;ast::BinaryExpr&gt;&gt; join_conds;</div>
<div class="sbs-row sbs-add">        for (const auto&amp; j : x-&gt;join_columns) {</div>
<div class="sbs-row sbs-add">            auto rbeg = std::find_if(all_cols.begin(), all_cols.end(), [&amp;](const auto&amp; c){ return c.tab_name == j.right_tab; });</div>
<div class="sbs-row sbs-add">            auto rend = std::find_if(rbeg, all_cols.end(), [&amp;](const auto&amp; c){ return c.tab_name != j.right_tab; });</div>
<div class="sbs-row sbs-add">            std::vector&lt;std::string&gt; names = j.names;</div>
<div class="sbs-row sbs-add">            if (j.natural) {</div>
<div class="sbs-row sbs-add">                for (auto c = all_cols.begin(); c != rbeg; ++c)</div>
<div class="sbs-row sbs-add">                    if (!c-&gt;qualified_only &amp;&amp; std::any_of(rbeg, rend, [&amp;](const auto&amp; o){ return o.name == c-&gt;name; }))</div>
<div class="sbs-row sbs-add">                        names.push_back(c-&gt;name);</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            std::vector&lt;TabCol&gt; merged;</div>
<div class="sbs-row sbs-add">            for (const auto&amp; n : names) {</div>
<div class="sbs-row sbs-add">                std::vector&lt;ColMeta&gt; lscope(all_cols.begin(), rbeg);</div>
<div class="sbs-row sbs-add">                auto lhs = check_column(lscope, {"", n});</div>
<div class="sbs-row sbs-add">                auto rhs = std::find_if(rbeg, rend, [&amp;](const auto&amp; c){ return c.name == n; });</div>
<div class="sbs-row sbs-add">                if (rhs == rend) throw ColumnNotFoundError(j.right_tab + "." + n);</div>
<div class="sbs-row sbs-add">                rhs-&gt;qualified_only = true;</div>
<div class="sbs-row sbs-add">                join_conds.push_back(std::make_shared&lt;ast::BinaryExpr&gt;(</div>
<div class="sbs-row sbs-add">                    std::make_shared&lt;ast::Col&gt;(lhs.tab_name, n), ast::SV_OP_EQ,</div>
<div class="sbs-row sbs-add">                    std::make_shared&lt;ast::Col&gt;(j.right_tab, n)));</div>
<div class="sbs-row sbs-add">                star_cols.erase(std::remove_if(star_cols.begin(), star_cols.end(), [&amp;](const auto&amp; c){</div>
<div class="sbs-row sbs-add">                    return c.col_name == n &amp;&amp; (c.tab_name == lhs.tab_name || c.tab_name == j.right_tab);</div>
<div class="sbs-row sbs-add">                }), star_cols.end());</div>
<div class="sbs-row sbs-add">                merged.push_back(lhs);</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            star_cols.insert(star_cols.begin(), merged.begin(), merged.end());</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-ctx">        if (!x-&gt;aggregates.empty()) {</div>
<div class="sbs-row sbs-ctx">            for (const auto&amp; expr : x-&gt;aggregates) {</div>
<div class="sbs-row sbs-ctx">                AggregateSpec spec{expr.kind, std::nullopt, expr.alias};</div>
<div class="sbs-hunk">@@ -57,10 +86,7 @@</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">        } else if (query-&gt;cols.empty()) {</div>
<div class="sbs-row sbs-ctx">            // select all columns</div>
<div class="sbs-row sbs-add">                query-&gt;cols= std::move(star_cols);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        } else {</div>
<div class="sbs-row sbs-ctx">            // infer table name from column name</div>
<div class="sbs-row sbs-ctx">            for (auto &amp;sel_col : query-&gt;cols) {</div>
<div class="sbs-hunk">@@ -68,8 +94,10 @@</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        //处理where条件</div>
<div class="sbs-row sbs-add">        auto combined =x-&gt;conds;</div>
<div class="sbs-row sbs-add">        combined.insert(combined.end(), join_conds.begin(), join_conds.end());</div>
<div class="sbs-row sbs-add">        get_clause(combined, query-&gt;conds);</div>
<div class="sbs-row sbs-add">        check_clause(all_cols, query-&gt;conds);</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::UpdateStmt&gt;(parse)) {</div>
<div class="sbs-row sbs-ctx">        /** TODO: */</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -89,11 +117,11 @@</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        get_clause(x-&gt;conds, query-&gt;conds);</div>
<div class="sbs-row sbs-ctx">        // 检查 WHERE 引用的列及比较类型。计划器会把条件交给扫描算子来筛选 RID。</div>
<div class="sbs-row sbs-add">        { std::vector&lt;ColMeta&gt; sc; get_all_cols({x-&gt;tab_name}, sc); check_clause(sc, query-&gt;conds); }</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::DeleteStmt&gt;(parse)) {</div>
<div class="sbs-row sbs-ctx">        //处理where条件</div>
<div class="sbs-row sbs-ctx">        get_clause(x-&gt;conds, query-&gt;conds);</div>
<div class="sbs-row sbs-add">        { std::vector&lt;ColMeta&gt; sc; get_all_cols({x-&gt;tab_name}, sc); check_clause(sc, query-&gt;conds); }        </div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::InsertStmt&gt;(parse)) {</div>
<div class="sbs-row sbs-ctx">        // 处理insert 的values值</div>
<div class="sbs-row sbs-ctx">        for (auto &amp;sv_val : x-&gt;vals) {</div>
<div class="sbs-hunk">@@ -113,7 +141,7 @@</div>
<div class="sbs-row sbs-ctx">        // Table name not specified, infer table name from column name</div>
<div class="sbs-row sbs-ctx">        std::string tab_name;</div>
<div class="sbs-row sbs-ctx">        for (auto &amp;col : all_cols) {</div>
<div class="sbs-row sbs-add">            if (col.name == target.col_name &amp;&amp; !col.qualified_only) {</div>
<div class="sbs-row sbs-ctx">                if (!tab_name.empty()) {</div>
<div class="sbs-row sbs-ctx">                    throw AmbiguousColumnError(target.col_name);</div>
<div class="sbs-row sbs-ctx">                }</div>
<div class="sbs-hunk">@@ -180,19 +208,20 @@</div>
<div class="sbs-row sbs-ctx">}</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 解析 WHERE 条件中的列引用，校验比较类型并编码右侧常量。</div>
<div class="sbs-row sbs-add">void Analyze::check_clause(const std::vector&lt;ColMeta&gt; &amp;all_cols, std::vector&lt;Condition&gt; &amp;conds) {</div>
<div class="sbs-row sbs-ctx">    // auto all_cols = get_all_cols(tab_names);</div>
<div class="sbs-row sbs-add">    auto find_meta = [&amp;](const TabCol&amp; k) {</div>
<div class="sbs-row sbs-add">        return     std::find_if( all_cols.begin(), all_cols.end(), [&amp;](const ColMeta&amp; c) {</div>
<div class="sbs-row sbs-add">            return c.tab_name == k.tab_name &amp;&amp; c.name == k.col_name;</div>
<div class="sbs-row sbs-add">        });</div>
<div class="sbs-row sbs-add">    };</div>
<div class="sbs-row sbs-ctx">    // Get raw values in where clause</div>
<div class="sbs-row sbs-ctx">    for (auto &amp;cond : conds) {</div>
<div class="sbs-row sbs-ctx">        // Infer table name from column name</div>
<div class="sbs-row sbs-ctx">        cond.lhs_col = check_column(all_cols, cond.lhs_col);</div>
<div class="sbs-row sbs-add">        if (!cond.is_rhs_val) </div>
<div class="sbs-row sbs-ctx">            cond.rhs_col = check_column(all_cols, cond.rhs_col);</div>
<div class="sbs-row sbs-add">        auto lhs_col = find_meta(cond.lhs_col);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        ColType lhs_type = lhs_col-&gt;type;</div>
<div class="sbs-row sbs-ctx">        ColType rhs_type;</div>
<div class="sbs-row sbs-ctx">        if (cond.is_rhs_val) {</div>
<div class="sbs-hunk">@@ -203,8 +232,7 @@</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            rhs_type = cond.rhs_val.type;</div>
<div class="sbs-row sbs-ctx">        } else {</div>
<div class="sbs-row sbs-add">            auto rhs_col = find_meta(cond.rhs_col);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            rhs_type = rhs_col-&gt;type;</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        // 允许 INT 与 BIGINT 比较。右侧常量保留自己的类型和字节宽度。</div>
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
select * from l join r using(id) order by b;
select id, a, b from l join r using(id) order by b;
```

**结果核对（output.txt 增量）**

```text
--- 第 9 条 ---
| id | a | b |
| 2 | 20 | 200 |
| 2 | 20 | 201 |
--- 第 10 条 ---
| id | a | b |
| 2 | 20 | 200 |
| 2 | 20 | 201 |
```

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：55 LEFT JOIN 与 RIGHT JOIN 外连接](./55_LEFT_JOIN_与_RIGHT_JOIN_外连接.md) | [下一篇：57 NATURAL JOIN 自然连接 →](./57_NATURAL_JOIN_自然连接.md)
