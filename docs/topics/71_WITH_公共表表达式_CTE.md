# 71 WITH 公共表表达式 CTE

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：70 CREATE / DROP VIEW](./70_CREATE_DROP_VIEW.md) | [下一篇：72 CREATE / DROP INDEX IF [NOT] EXISTS →](./72_CREATE_DROP_INDEX_IF_NOT_EXISTS.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 6 章 · 表管理、数据写入和诊断 |
| 补丁编号与难度 | `65.patch` （中频 · 难） |
| SQL 写法 | `WITH name AS (SELECT ...) SELECT ...` |
| 同构变体 | 派生表 / 子查询 |
| 验收记录 | 11 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：复杂查询常使用 WITH 定义可复用的临时结果集或链式 CTE。
- **代码变更**：在 rmdb.cpp 通过 RAII 守卫按序物化 CTE 到内存表并支持 CteScanExecutor，可供主查询过滤、聚合与 JOIN。
- **实现范围**：已独立于基线实现并验收（含多 CTE 链式引用与基表连接）。

## 代码文件修改顺序

1. `src/parser/lex.l`。在词法分析中识别新增关键字或操作符记号。
2. `src/parser/yacc.y`。在语法规则中接纳新语句或子句并构造 AST 节点。
3. `src/parser/ast.h`。扩充语法树节点、枚举或语义值字段。
4. `src/system/sm_manager.h`。声明新增的系统管理接口或内存状态。
5. `src/analyze/analyze.cpp`。完成语义校验、列解析、类型检查与 AST 转换。
6. `src/optimizer/plan.h`。新增计划节点标签与 Plan 子类。
7. `src/optimizer/planner.cpp`。将 Query 转化为对应的扫描、过滤、连接、排序或 DDL 计划。
8. `src/portal.h`。把新计划节点实例化为对应执行器算子。
9. `src/execution/executor_cte_scan.h`。新增独立执行算子头文件。
10. `src/rmdb.cpp`。调整表锁范围或请求级执行流程。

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
<div class="sbs-row sbs-add">"WITH" { return WITH; }</div>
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
<div class="sbs-hunk">@@ -33,7 +33,7 @@</div>
<div class="sbs-row sbs-ctx">%token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY</div>
<div class="sbs-row sbs-ctx">WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-del">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。</div>
<div class="sbs-row sbs-ctx">%token &lt;sv_str&gt; IDENTIFIER VALUE_STRING</div>
<div class="sbs-hunk">@@ -42,7 +42,9 @@</div>
<div class="sbs-row sbs-ctx">%token &lt;sv_float&gt; VALUE_FLOAT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 给各条语法规则的结果指定 ast::SemValue 字段，例如 value 的 $$ 对应 sv_val。</div>
<div class="sbs-row sbs-del">%type &lt;sv_node&gt; stmt dbStmt ddl dml txnStmt</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_field&gt; field</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_fields&gt; fieldList</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_type_len&gt; type</div>
<div class="sbs-hunk">@@ -189,7 +191,31 @@</div>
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
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 普通 SELECT 保存输出列、来源表、过滤、排序和行数上限。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;SelectStmt&gt;($2, $4, $5, $6, $7);</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -33,7 +33,7 @@</div>
<div class="sbs-row sbs-ctx">%token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY</div>
<div class="sbs-row sbs-ctx">WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-add">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT WITH</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。</div>
<div class="sbs-row sbs-ctx">%token &lt;sv_str&gt; IDENTIFIER VALUE_STRING</div>
<div class="sbs-hunk">@@ -42,7 +42,9 @@</div>
<div class="sbs-row sbs-ctx">%token &lt;sv_float&gt; VALUE_FLOAT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 给各条语法规则的结果指定 ast::SemValue 字段，例如 value 的 $$ 对应 sv_val。</div>
<div class="sbs-row sbs-add">%type &lt;sv_node&gt; stmt dbStmt ddl dml txnStmt selectStmt</div>
<div class="sbs-row sbs-add">%type &lt;sv_cte&gt; cteDef</div>
<div class="sbs-row sbs-add">%type &lt;sv_ctes&gt; cteList</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_field&gt; field</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_fields&gt; fieldList</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_type_len&gt; type</div>
<div class="sbs-hunk">@@ -189,7 +191,31 @@</div>
<div class="sbs-row sbs-ctx">        // 保留目标表、SET 赋值列表及可选的筛选条件。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;UpdateStmt&gt;($2, $4, $5);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    |   selectStmt</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        $$ = $1;</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    |   WITH cteList selectStmt</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        auto stmt = std::dynamic_pointer_cast&lt;SelectStmt&gt;($3);</div>
<div class="sbs-row sbs-add">        stmt-&gt;ctes = std::move($2);</div>
<div class="sbs-row sbs-add">        $$ = std::move(stmt);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    ;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">cteList:</div>
<div class="sbs-row sbs-add">        cteDef { $$ = {$1}; }</div>
<div class="sbs-row sbs-add">    |   cteList ',' cteDef { $$.push_back($3); }</div>
<div class="sbs-row sbs-add">    ;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">cteDef:</div>
<div class="sbs-row sbs-add">        tbName AS '(' selectStmt ')'</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        $$ = {$1, std::dynamic_pointer_cast&lt;SelectStmt&gt;($4)};</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    ;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">selectStmt:   SELECT selector FROM tableList optWhereClause opt_order_clause opt_limit</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 普通 SELECT 保存输出列、来源表、过滤、排序和行数上限。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;SelectStmt&gt;($2, $4, $5, $6, $7);</div>
</div></div>
</div>
</div>

### `src/parser/ast.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -300,7 +300,15 @@</div>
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
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;AggregateExpr&gt; aggregates;  // 按输出顺序排列的聚合项。普通查询时为空。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;Col&gt;&gt; cols;  // 普通查询的显式输出列。SELECT * 时为空，由语义分析展开，聚合查询也留空。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::string&gt; tabs;  // FROM 里的表名，包含逗号或 JOIN 引入的表。</div>
<div class="sbs-hunk">@@ -359,6 +367,8 @@</div>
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
<div class="sbs-hunk">@@ -300,7 +300,15 @@</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// SELECT 查询节点，供语义分析和查询计划器使用。</div>
<div class="sbs-row sbs-add">struct SelectStmt;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">struct CteDef {</div>
<div class="sbs-row sbs-add">    std::string name;</div>
<div class="sbs-row sbs-add">    std::shared_ptr&lt;SelectStmt&gt; query;</div>
<div class="sbs-row sbs-add">};</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-ctx">struct SelectStmt : public TreeNode {</div>
<div class="sbs-row sbs-add">    std::vector&lt;CteDef&gt; ctes;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;AggregateExpr&gt; aggregates;  // 按输出顺序排列的聚合项。普通查询时为空。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;Col&gt;&gt; cols;  // 普通查询的显式输出列。SELECT * 时为空，由语义分析展开，聚合查询也留空。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::string&gt; tabs;  // FROM 里的表名，包含逗号或 JOIN 引入的表。</div>
<div class="sbs-hunk">@@ -359,6 +367,8 @@</div>
<div class="sbs-row sbs-ctx">    AggregateKind sv_aggregate_kind;  // 聚合函数种类。</div>
<div class="sbs-row sbs-ctx">    AggregateExpr sv_aggregate;  // 一个完整的聚合表达式，包含函数、参数和别名。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;AggregateExpr&gt; sv_aggregates;  // SELECT 的聚合表达式列表。</div>
<div class="sbs-row sbs-add">    CteDef sv_cte;</div>
<div class="sbs-row sbs-add">    std::vector&lt;CteDef&gt; sv_ctes;</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// yyparse 成功时写入的语句根节点。EXIT 或输入结束时为空。</div>
</div></div>
</div>
</div>

### `src/system/sm_manager.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/system/sm_manager.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -32,6 +32,24 @@</div>
<div class="sbs-row sbs-ctx">    // SmManager 持有已打开的文件句柄。表文件以表名为键，索引以索引文件名为键。</div>
<div class="sbs-row sbs-ctx">    std::unordered_map&lt;std::string, std::unique_ptr&lt;RmFileHandle&gt;&gt; fhs_;    // file name -&gt; record file handle, 当前数据库中每张表的数据文件</div>
<div class="sbs-row sbs-ctx">    std::unordered_map&lt;std::string, std::unique_ptr&lt;IxIndexHandle&gt;&gt; ihs_;   // file name -&gt; index file handle, 当前数据库中每个索引的文件</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">   private:</div>
<div class="sbs-row sbs-ctx">    DiskManager* disk_manager_;                 // 管理磁盘文件和日志文件</div>
<div class="sbs-row sbs-ctx">    BufferPoolManager* buffer_pool_manager_;    // 管理表页和索引页的缓存与写回</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/system/sm_manager.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -32,6 +32,24 @@</div>
<div class="sbs-row sbs-ctx">    // SmManager 持有已打开的文件句柄。表文件以表名为键，索引以索引文件名为键。</div>
<div class="sbs-row sbs-ctx">    std::unordered_map&lt;std::string, std::unique_ptr&lt;RmFileHandle&gt;&gt; fhs_;    // file name -&gt; record file handle, 当前数据库中每张表的数据文件</div>
<div class="sbs-row sbs-ctx">    std::unordered_map&lt;std::string, std::unique_ptr&lt;IxIndexHandle&gt;&gt; ihs_;   // file name -&gt; index file handle, 当前数据库中每个索引的文件</div>
<div class="sbs-row sbs-add">    struct CteTable {</div>
<div class="sbs-row sbs-add">        std::vector&lt;ColMeta&gt; cols;</div>
<div class="sbs-row sbs-add">        std::vector&lt;RmRecord&gt; rows;</div>
<div class="sbs-row sbs-add">    };</div>
<div class="sbs-row sbs-add">    std::unordered_map&lt;std::string, CteTable&gt; cte_tables_;</div>
<div class="sbs-row sbs-add">    bool has_cte(const std::string&amp; name) const { return cte_tables_.count(name) != 0; }</div>
<div class="sbs-row sbs-add">    const std::vector&lt;ColMeta&gt;&amp; get_table_cols(const std::string&amp; name) {</div>
<div class="sbs-row sbs-add">        auto it = cte_tables_.find(name);</div>
<div class="sbs-row sbs-add">        return it != cte_tables_.end() ? it-&gt;second.cols : db_.get_table(name).cols;</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    bool is_table_col(const std::string&amp; name, const std::string&amp; col) {</div>
<div class="sbs-row sbs-add">        auto it = cte_tables_.find(name);</div>
<div class="sbs-row sbs-add">        if (it != cte_tables_.end()) {</div>
<div class="sbs-row sbs-add">            return std::any_of(it-&gt;second.cols.begin(), it-&gt;second.cols.end(),</div>
<div class="sbs-row sbs-add">                               [&amp;](const ColMeta&amp; c) { return c.name == col; });</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        return db_.get_table(name).is_col(col);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">   private:</div>
<div class="sbs-row sbs-ctx">    DiskManager* disk_manager_;                 // 管理磁盘文件和日志文件</div>
<div class="sbs-row sbs-ctx">    BufferPoolManager* buffer_pool_manager_;    // 管理表页和索引页的缓存与写回</div>
</div></div>
</div>
</div>

### `src/analyze/analyze.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/analyze/analyze.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -142,7 +142,7 @@</div>
<div class="sbs-row sbs-ctx">void Analyze::get_all_cols(const std::vector&lt;std::string&gt; &amp;tab_names, std::vector&lt;ColMeta&gt; &amp;all_cols) {</div>
<div class="sbs-row sbs-ctx">    for (auto &amp;sel_tab_name : tab_names) {</div>
<div class="sbs-row sbs-ctx">        // 这里db_不能写成get_db(), 注意要传指针</div>
<div class="sbs-row sbs-del">        const auto &amp;sel_tab_cols = sm_manager_-&gt;db_.get_table(sel_tab_name).cols;</div>
<div class="sbs-row sbs-ctx">        all_cols.insert(all_cols.end(), sel_tab_cols.begin(), sel_tab_cols.end());</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">}</div>
<div class="sbs-hunk">@@ -191,8 +191,9 @@</div>
<div class="sbs-row sbs-ctx">        if (!cond.is_rhs_val) {</div>
<div class="sbs-row sbs-ctx">            cond.rhs_col = check_column(all_cols, cond.rhs_col);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-del">        TabMeta &amp;lhs_tab = sm_manager_-&gt;db_.get_table(cond.lhs_col.tab_name);</div>
<div class="sbs-row sbs-del">        auto lhs_col = lhs_tab.get_col(cond.lhs_col.col_name);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        ColType lhs_type = lhs_col-&gt;type;</div>
<div class="sbs-row sbs-ctx">        ColType rhs_type;</div>
<div class="sbs-row sbs-ctx">        if (cond.is_rhs_val) {</div>
<div class="sbs-hunk">@@ -203,8 +204,9 @@</div>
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
<div class="sbs-hunk">@@ -142,7 +142,7 @@</div>
<div class="sbs-row sbs-ctx">void Analyze::get_all_cols(const std::vector&lt;std::string&gt; &amp;tab_names, std::vector&lt;ColMeta&gt; &amp;all_cols) {</div>
<div class="sbs-row sbs-ctx">    for (auto &amp;sel_tab_name : tab_names) {</div>
<div class="sbs-row sbs-ctx">        // 这里db_不能写成get_db(), 注意要传指针</div>
<div class="sbs-row sbs-add">        const auto &amp;sel_tab_cols = sm_manager_-&gt;get_table_cols(sel_tab_name);</div>
<div class="sbs-row sbs-ctx">        all_cols.insert(all_cols.end(), sel_tab_cols.begin(), sel_tab_cols.end());</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">}</div>
<div class="sbs-hunk">@@ -191,8 +191,9 @@</div>
<div class="sbs-row sbs-ctx">        if (!cond.is_rhs_val) {</div>
<div class="sbs-row sbs-ctx">            cond.rhs_col = check_column(all_cols, cond.rhs_col);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-add">        const auto &amp;lhs_cols = sm_manager_-&gt;get_table_cols(cond.lhs_col.tab_name);</div>
<div class="sbs-row sbs-add">        auto lhs_col = std::find_if(lhs_cols.begin(), lhs_cols.end(), [&amp;](const ColMeta&amp; c) { return c.name == cond.lhs_col.col_name; });</div>
<div class="sbs-row sbs-add">        if (lhs_col == lhs_cols.end()) throw ColumnNotFoundError(cond.lhs_col.col_name);</div>
<div class="sbs-row sbs-ctx">        ColType lhs_type = lhs_col-&gt;type;</div>
<div class="sbs-row sbs-ctx">        ColType rhs_type;</div>
<div class="sbs-row sbs-ctx">        if (cond.is_rhs_val) {</div>
<div class="sbs-hunk">@@ -203,8 +204,9 @@</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            rhs_type = cond.rhs_val.type;</div>
<div class="sbs-row sbs-ctx">        } else {</div>
<div class="sbs-row sbs-add">            const auto &amp;rhs_cols = sm_manager_-&gt;get_table_cols(cond.rhs_col.tab_name);</div>
<div class="sbs-row sbs-add">            auto rhs_col = std::find_if(rhs_cols.begin(), rhs_cols.end(), [&amp;](const ColMeta&amp; c) { return c.name == cond.rhs_col.col_name; });</div>
<div class="sbs-row sbs-add">            if (rhs_col == rhs_cols.end()) throw ColumnNotFoundError(cond.rhs_col.col_name);</div>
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
<div class="sbs-hunk">@@ -41,6 +41,7 @@</div>
<div class="sbs-row sbs-ctx">    T_Transaction_rollback,</div>
<div class="sbs-row sbs-ctx">    T_SeqScan,</div>
<div class="sbs-row sbs-ctx">    T_IndexScan,</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    T_NestLoop,</div>
<div class="sbs-row sbs-ctx">    T_Sort,</div>
<div class="sbs-row sbs-ctx">    T_Projection</div>
<div class="sbs-hunk">@@ -65,9 +66,8 @@</div>
<div class="sbs-row sbs-ctx">            Plan::tag = tag;</div>
<div class="sbs-row sbs-ctx">            tab_name_ = std::move(tab_name);</div>
<div class="sbs-row sbs-ctx">            conds_ = std::move(conds);</div>
<div class="sbs-row sbs-del">            TabMeta &amp;tab = sm_manager-&gt;db_.get_table(tab_name_);</div>
<div class="sbs-row sbs-del">            cols_ = tab.cols;</div>
<div class="sbs-row sbs-del">            len_ = cols_.back().offset + cols_.back().len;</div>
<div class="sbs-row sbs-ctx">            fed_conds_ = conds_;</div>
<div class="sbs-row sbs-ctx">            index_col_names_ = index_col_names;</div>
<div class="sbs-row sbs-ctx">        </div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/plan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -41,6 +41,7 @@</div>
<div class="sbs-row sbs-ctx">    T_Transaction_rollback,</div>
<div class="sbs-row sbs-ctx">    T_SeqScan,</div>
<div class="sbs-row sbs-ctx">    T_IndexScan,</div>
<div class="sbs-row sbs-add">    T_CteScan,</div>
<div class="sbs-row sbs-ctx">    T_NestLoop,</div>
<div class="sbs-row sbs-ctx">    T_Sort,</div>
<div class="sbs-row sbs-ctx">    T_Projection</div>
<div class="sbs-hunk">@@ -65,9 +66,8 @@</div>
<div class="sbs-row sbs-ctx">            Plan::tag = tag;</div>
<div class="sbs-row sbs-ctx">            tab_name_ = std::move(tab_name);</div>
<div class="sbs-row sbs-ctx">            conds_ = std::move(conds);</div>
<div class="sbs-row sbs-add">            cols_ = sm_manager-&gt;get_table_cols(tab_name_);</div>
<div class="sbs-row sbs-add">            len_ = cols_.empty() ? 0 : cols_.back().offset + cols_.back().len;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            fed_conds_ = conds_;</div>
<div class="sbs-row sbs-ctx">            index_col_names_ = index_col_names;</div>
<div class="sbs-row sbs-ctx">        </div>
</div></div>
</div>
</div>

### `src/optimizer/planner.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/optimizer/planner.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -26,6 +26,7 @@</div>
<div class="sbs-row sbs-ctx">bool Planner::get_index_cols(std::string tab_name, std::vector&lt;Condition&gt; curr_conds,</div>
<div class="sbs-row sbs-ctx">                             std::vector&lt;std::string&gt;&amp; index_col_names) {</div>
<div class="sbs-row sbs-ctx">    index_col_names.clear();</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    const auto&amp; table = sm_manager_-&gt;db_.get_table(tab_name);</div>
<div class="sbs-row sbs-ctx">    int best = 0;</div>
<div class="sbs-row sbs-ctx">    for (const auto&amp; index : table.indexes) {</div>
<div class="sbs-hunk">@@ -182,7 +183,10 @@</div>
<div class="sbs-row sbs-ctx">        // int index_no = get_indexNo(tables[i], curr_conds);</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;std::string&gt; index_col_names;</div>
<div class="sbs-row sbs-ctx">        bool index_exist = get_index_cols(tables[i], curr_conds, index_col_names);</div>
<div class="sbs-row sbs-del">        if (index_exist == false) {  // 该表没有索引</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            index_col_names.clear();</div>
<div class="sbs-row sbs-ctx">            table_scan_executors[i] = </div>
<div class="sbs-row sbs-ctx">                std::make_shared&lt;ScanPlan&gt;(T_SeqScan, sm_manager_, tables[i], curr_conds, index_col_names);</div>
<div class="sbs-hunk">@@ -294,7 +298,7 @@</div>
<div class="sbs-row sbs-ctx">            if (!order-&gt;cols-&gt;tab_name.empty() &amp;&amp; table != order-&gt;cols-&gt;tab_name) {</div>
<div class="sbs-row sbs-ctx">                continue;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-del">            if (!sm_manager_-&gt;db_.get_table(table).is_col(order-&gt;cols-&gt;col_name)) {</div>
<div class="sbs-row sbs-ctx">                continue;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            if (match) {</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/planner.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -26,6 +26,7 @@</div>
<div class="sbs-row sbs-ctx">bool Planner::get_index_cols(std::string tab_name, std::vector&lt;Condition&gt; curr_conds,</div>
<div class="sbs-row sbs-ctx">                             std::vector&lt;std::string&gt;&amp; index_col_names) {</div>
<div class="sbs-row sbs-ctx">    index_col_names.clear();</div>
<div class="sbs-row sbs-add">    if (sm_manager_-&gt;has_cte(tab_name)) return false;</div>
<div class="sbs-row sbs-ctx">    const auto&amp; table = sm_manager_-&gt;db_.get_table(tab_name);</div>
<div class="sbs-row sbs-ctx">    int best = 0;</div>
<div class="sbs-row sbs-ctx">    for (const auto&amp; index : table.indexes) {</div>
<div class="sbs-hunk">@@ -182,7 +183,10 @@</div>
<div class="sbs-row sbs-ctx">        // int index_no = get_indexNo(tables[i], curr_conds);</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;std::string&gt; index_col_names;</div>
<div class="sbs-row sbs-ctx">        bool index_exist = get_index_cols(tables[i], curr_conds, index_col_names);</div>
<div class="sbs-row sbs-add">        if (sm_manager_-&gt;has_cte(tables[i])) {</div>
<div class="sbs-row sbs-add">            table_scan_executors[i] =</div>
<div class="sbs-row sbs-add">                std::make_shared&lt;ScanPlan&gt;(T_CteScan, sm_manager_, tables[i], curr_conds, index_col_names);</div>
<div class="sbs-row sbs-add">        } else         if (index_exist == false) {  // 该表没有索引</div>
<div class="sbs-row sbs-ctx">            index_col_names.clear();</div>
<div class="sbs-row sbs-ctx">            table_scan_executors[i] = </div>
<div class="sbs-row sbs-ctx">                std::make_shared&lt;ScanPlan&gt;(T_SeqScan, sm_manager_, tables[i], curr_conds, index_col_names);</div>
<div class="sbs-hunk">@@ -294,7 +298,7 @@</div>
<div class="sbs-row sbs-ctx">            if (!order-&gt;cols-&gt;tab_name.empty() &amp;&amp; table != order-&gt;cols-&gt;tab_name) {</div>
<div class="sbs-row sbs-ctx">                continue;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-add">            if (!sm_manager_-&gt;is_table_col(table,order-&gt;cols-&gt;col_name)) {</div>
<div class="sbs-row sbs-ctx">                continue;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            if (match) {</div>
</div></div>
</div>
</div>

### `src/portal.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/portal.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -19,6 +19,7 @@</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_nestedloop_join.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_projection.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_seq_scan.h"</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_index_scan.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_update.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_insert.h"</div>
<div class="sbs-hunk">@@ -181,7 +182,9 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">        } else if (auto x = std::dynamic_pointer_cast&lt;ScanPlan&gt;(plan)) {</div>
<div class="sbs-row sbs-ctx">            // 3. 扫描计划 -&gt; 扫描算子（递归终点 / 叶子节点，直接负责从表或索引读数据）</div>
<div class="sbs-row sbs-del">            if (x-&gt;tag == T_SeqScan) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">                // 全表顺序扫描</div>
<div class="sbs-row sbs-ctx">                return std::make_unique&lt;SeqScanExecutor&gt;(</div>
<div class="sbs-row sbs-ctx">                    sm_manager_, x-&gt;tab_name_, x-&gt;conds_, context);</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/portal.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -19,6 +19,7 @@</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_nestedloop_join.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_projection.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_seq_scan.h"</div>
<div class="sbs-row sbs-add">#include "execution/executor_cte_scan.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_index_scan.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_update.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_insert.h"</div>
<div class="sbs-hunk">@@ -181,7 +182,9 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">        } else if (auto x = std::dynamic_pointer_cast&lt;ScanPlan&gt;(plan)) {</div>
<div class="sbs-row sbs-ctx">            // 3. 扫描计划 -&gt; 扫描算子（递归终点 / 叶子节点，直接负责从表或索引读数据）</div>
<div class="sbs-row sbs-add">            if (x-&gt;tag == T_CteScan) {</div>
<div class="sbs-row sbs-add">                return std::make_unique&lt;CteScanExecutor&gt;(sm_manager_, x-&gt;tab_name_, x-&gt;conds_, context);</div>
<div class="sbs-row sbs-add">            } else if(x-&gt;tag == T_SeqScan) {</div>
<div class="sbs-row sbs-ctx">                // 全表顺序扫描</div>
<div class="sbs-row sbs-ctx">                return std::make_unique&lt;SeqScanExecutor&gt;(</div>
<div class="sbs-row sbs-ctx">                    sm_manager_, x-&gt;tab_name_, x-&gt;conds_, context);</div>
</div></div>
</div>
</div>

### `src/execution/executor_cte_scan.h` （新增文件）

<div class="sbs-diff sbs-single">
<div class="sbs-pane sbs-right">
<div class="sbs-head">新增文件 <code>src/execution/executor_cte_scan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -0,0 +1,58 @@</div>
<div class="sbs-row sbs-add">#pragma once</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">#include &lt;memory&gt;</div>
<div class="sbs-row sbs-add">#include &lt;string&gt;</div>
<div class="sbs-row sbs-add">#include &lt;vector&gt;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">#include "executor_abstract.h"</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">class CteScanExecutor : public AbstractExecutor {</div>
<div class="sbs-row sbs-add">    std::string name_;</div>
<div class="sbs-row sbs-add">    std::vector&lt;ColMeta&gt; cols_;</div>
<div class="sbs-row sbs-add">    std::vector&lt;RmRecord&gt; rows_;</div>
<div class="sbs-row sbs-add">    std::vector&lt;Condition&gt; conds_;</div>
<div class="sbs-row sbs-add">    size_t pos_ = 0;</div>
<div class="sbs-row sbs-add">    size_t len_ = 0;</div>
<div class="sbs-row sbs-add">    std::unique_ptr&lt;RmRecord&gt; cur_;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    void find_next() {</div>
<div class="sbs-row sbs-add">        cur_.reset();</div>
<div class="sbs-row sbs-add">        while (pos_ &lt; rows_.size()) {</div>
<div class="sbs-row sbs-add">            if (matches_conditions(rows_[pos_], cols_, conds_)) {</div>
<div class="sbs-row sbs-add">                cur_ = std::make_unique&lt;RmRecord&gt;(rows_[pos_]);</div>
<div class="sbs-row sbs-add">                return;</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            ++pos_;</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">public:</div>
<div class="sbs-row sbs-add">    CteScanExecutor(SmManager* sm, std::string name, std::vector&lt;Condition&gt; conds, Context* context)</div>
<div class="sbs-row sbs-add">        : name_(std::move(name)), conds_(std::move(conds)) {</div>
<div class="sbs-row sbs-add">        const auto&amp; cte = sm-&gt;cte_tables_.at(name_);</div>
<div class="sbs-row sbs-add">        cols_ = cte.cols;</div>
<div class="sbs-row sbs-add">        rows_ = cte.rows;</div>
<div class="sbs-row sbs-add">        len_ = cols_.empty() ? 0 : cols_.back().offset + cols_.back().len;</div>
<div class="sbs-row sbs-add">        context_ = context;</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    void beginTuple() override {</div>
<div class="sbs-row sbs-add">        pos_ = 0;</div>
<div class="sbs-row sbs-add">        find_next();</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    void nextTuple() override {</div>
<div class="sbs-row sbs-add">        if (!is_end()) {</div>
<div class="sbs-row sbs-add">            ++pos_;</div>
<div class="sbs-row sbs-add">            find_next();</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    bool is_end() const override { return cur_ == nullptr; }</div>
<div class="sbs-row sbs-add">    size_t tupleLen() const override { return len_; }</div>
<div class="sbs-row sbs-add">    const std::vector&lt;ColMeta&gt;&amp; cols() const override { return cols_; }</div>
<div class="sbs-row sbs-add">    std::unique_ptr&lt;RmRecord&gt; Next() override {</div>
<div class="sbs-row sbs-add">        return is_end() ? nullptr : std::make_unique&lt;RmRecord&gt;(*cur_);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    Rid&amp; rid() override { return _abstract_rid; }</div>
<div class="sbs-row sbs-add">};</div>
</div></div>
</div>
</div>

### `src/rmdb.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/rmdb.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -105,8 +105,19 @@</div>
<div class="sbs-row sbs-ctx">        return sm_manager-&gt;fhs_.at(name)-&gt;fd();</div>
<div class="sbs-row sbs-ctx">    };</div>
<div class="sbs-row sbs-ctx">    if (const auto* query = dynamic_cast&lt;const ast::SelectStmt*&gt;(&amp;statement)) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; table : query-&gt;tabs) {</div>
<div class="sbs-row sbs-del">            lock_manager-&gt;lock_shared_on_table(txn, table_fd(table));</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">    } else if (const auto* insert = dynamic_cast&lt;const ast::InsertStmt*&gt;(&amp;statement)) {</div>
<div class="sbs-row sbs-ctx">        lock_manager-&gt;lock_IX_on_table(txn, table_fd(insert-&gt;tab_name));</div>
<div class="sbs-hunk">@@ -211,6 +222,30 @@</div>
<div class="sbs-row sbs-ctx">            if (ast::parse_tree != nullptr) {</div>
<div class="sbs-row sbs-ctx">                try {</div>
<div class="sbs-row sbs-ctx">                    lock_statement(*ast::parse_tree, context);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">                    // analyze and rewrite</div>
<div class="sbs-row sbs-ctx">                    std::shared_ptr&lt;Query&gt; query = analyze-&gt;do_analyze(ast::parse_tree);</div>
<div class="sbs-row sbs-ctx">                    yy_delete_buffer(buf);</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/rmdb.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -105,8 +105,19 @@</div>
<div class="sbs-row sbs-ctx">        return sm_manager-&gt;fhs_.at(name)-&gt;fd();</div>
<div class="sbs-row sbs-ctx">    };</div>
<div class="sbs-row sbs-ctx">    if (const auto* query = dynamic_cast&lt;const ast::SelectStmt*&gt;(&amp;statement)) {</div>
<div class="sbs-row sbs-add">        std::unordered_set&lt;std::string&gt; cte_names;</div>
<div class="sbs-row sbs-add">        for (const auto&amp; cte : query-&gt;ctes) {</div>
<div class="sbs-row sbs-add">            for (const auto&amp; t : cte.query-&gt;tabs) {</div>
<div class="sbs-row sbs-add">                if (!cte_names.count(t)) {</div>
<div class="sbs-row sbs-add">                    lock_manager-&gt;lock_shared_on_table(txn, table_fd(t));</div>
<div class="sbs-row sbs-add">                }</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            cte_names.insert(cte.name);</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; table : query-&gt;tabs) {</div>
<div class="sbs-row sbs-add">            if (!cte_names.count(table)) {</div>
<div class="sbs-row sbs-add">                lock_manager-&gt;lock_shared_on_table(txn, table_fd(table));</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">    } else if (const auto* insert = dynamic_cast&lt;const ast::InsertStmt*&gt;(&amp;statement)) {</div>
<div class="sbs-row sbs-ctx">        lock_manager-&gt;lock_IX_on_table(txn, table_fd(insert-&gt;tab_name));</div>
<div class="sbs-hunk">@@ -211,6 +222,30 @@</div>
<div class="sbs-row sbs-ctx">            if (ast::parse_tree != nullptr) {</div>
<div class="sbs-row sbs-ctx">                try {</div>
<div class="sbs-row sbs-ctx">                    lock_statement(*ast::parse_tree, context);</div>
<div class="sbs-row sbs-add">                    struct CteGuard {</div>
<div class="sbs-row sbs-add">                        SmManager* sm;</div>
<div class="sbs-row sbs-add">                        ~CteGuard() { sm-&gt;cte_tables_.clear(); }</div>
<div class="sbs-row sbs-add">                    } cte_guard{sm_manager.get()};</div>
<div class="sbs-row sbs-add">                    if (auto* sel = dynamic_cast&lt;ast::SelectStmt*&gt;(ast::parse_tree.get())) {</div>
<div class="sbs-row sbs-add">                        for (const auto&amp; cte : sel-&gt;ctes) {</div>
<div class="sbs-row sbs-add">                            auto cq = analyze-&gt;do_analyze(cte.query);</div>
<div class="sbs-row sbs-add">                            auto cp = optimizer-&gt;plan_query(cq, context);</div>
<div class="sbs-row sbs-add">                            auto cdml = std::dynamic_pointer_cast&lt;DMLPlan&gt;(cp);</div>
<div class="sbs-row sbs-add">                            auto cexec = portal-&gt;convert_plan_executor(cdml-&gt;subplan_, context);</div>
<div class="sbs-row sbs-add">                            SmManager::CteTable mat;</div>
<div class="sbs-row sbs-add">                            int off = 0;</div>
<div class="sbs-row sbs-add">                            for (auto c : cexec-&gt;cols()) {</div>
<div class="sbs-row sbs-add">                                c.tab_name = cte.name;</div>
<div class="sbs-row sbs-add">                                c.offset = off;</div>
<div class="sbs-row sbs-add">                                off += c.len;</div>
<div class="sbs-row sbs-add">                                mat.cols.push_back(std::move(c));</div>
<div class="sbs-row sbs-add">                            }</div>
<div class="sbs-row sbs-add">                            for (cexec-&gt;beginTuple(); !cexec-&gt;is_end(); cexec-&gt;nextTuple()) {</div>
<div class="sbs-row sbs-add">                                mat.rows.push_back(*cexec-&gt;Next());</div>
<div class="sbs-row sbs-add">                            }</div>
<div class="sbs-row sbs-add">                            sm_manager-&gt;cte_tables_[cte.name] = std::move(mat);</div>
<div class="sbs-row sbs-add">                        }</div>
<div class="sbs-row sbs-add">                    }</div>
<div class="sbs-row sbs-ctx">                    // analyze and rewrite</div>
<div class="sbs-row sbs-ctx">                    std::shared_ptr&lt;Query&gt; query = analyze-&gt;do_analyze(ast::parse_tree);</div>
<div class="sbs-row sbs-ctx">                    yy_delete_buffer(buf);</div>
</div></div>
</div>
</div>

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table emp(id int, dept int, salary int);
create table dept(id int, name char(8));
insert into emp values(1, 10, 100);
insert into emp values(2, 10, 50);
insert into emp values(3, 20, 120);
insert into dept values(10, 'eng');
insert into dept values(20, 'sales');
with high as (select id, dept, salary from emp where salary >= 100) select id, salary from high order by id;
with high as (select id, dept, salary from emp where salary >= 100) select count(*) from high;
with a as (select id, dept, salary from emp where salary >= 100), b as (select id, dept from a where dept = 20) select id from b;
with high as (select id, dept, salary from emp where salary >= 100) select high.id, dept.name from high join dept where high.dept = dept.id order by high.id;
```

**结果核对（output.txt 增量）**

```text
--- 第 8 条 ---
| id | salary |
| 1 | 100 |
| 3 | 120 |
--- 第 9 条 ---
| COUNT(*) |
| 2 |
--- 第 10 条 ---
| id |
| 3 |
--- 第 11 条 ---
| id | name |
| 1 | eng |
| 3 | sales |
```

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：70 CREATE / DROP VIEW](./70_CREATE_DROP_VIEW.md) | [下一篇：72 CREATE / DROP INDEX IF [NOT] EXISTS →](./72_CREATE_DROP_INDEX_IF_NOT_EXISTS.md)
