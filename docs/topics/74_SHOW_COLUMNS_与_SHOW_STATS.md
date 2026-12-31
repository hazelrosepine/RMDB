# 74 SHOW COLUMNS 与 SHOW STATS

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：73 CREATE TABLE LIKE 复制表结构](./73_CREATE_TABLE_LIKE_复制表结构.md) | [下一篇：75 UPDATE / DELETE 支持 ORDER BY 与 LIMIT →](./75_UPDATE_DELETE_支持_ORDER_BY_与_LIMIT.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 6 章 · 表管理、数据写入和诊断 |
| 补丁编号与难度 | `52c.patch` （中频 · 中） |
| SQL 写法 | `SHOW COLUMNS / STATS FROM t` |
| 同构变体 | DESC / SHOW INDEX |
| 验收记录 | 7 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：诊断语句常用于查看列元数据与当前表的记录数统计。
- **代码变更**：新增 SHOW COLUMNS 和 SHOW STATS 命令，将结果格式化写入 output.txt 与响应缓冲。
- **实现范围**：已独立于基线实现并验收（由原 52 拆分）。

## 代码文件修改顺序

1. `src/parser/lex.l`。在词法分析中识别新增关键字或操作符记号。
2. `src/parser/yacc.y`。在语法规则中接纳新语句或子句并构造 AST 节点。
3. `src/parser/ast.h`。扩充语法树节点、枚举或语义值字段。
4. `src/system/sm_manager.h`。声明新增的系统管理接口或内存状态。
5. `src/system/sm_manager.cpp`。实现建表、删表、索引、元数据或 DDL 管理逻辑。
6. `src/optimizer/plan.h`。新增计划节点标签与 Plan 子类。
7. `src/execution/execution_manager.cpp`。分派新增 DDL/工具命令或调整结果输出。
8. `src/rmdb.cpp`。调整表锁范围或请求级执行流程。
9. `src/optimizer/optimizer.h`。配合本专题调整对应逻辑。

## 完整代码 Diff

### `src/parser/lex.l`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -76,7 +76,9 @@</div>
<div class="sbs-row sbs-ctx">{new_line} { /* 跳过换行。 */ }</div>
<div class="sbs-row sbs-ctx">    /* 关键字只返回类型。Flex 优先使用最长匹配，长度相同才按规则顺序选择，</div>
<div class="sbs-row sbs-ctx">       因此 SELECT 是关键字，SELECTOR 仍会匹配标识符。 */</div>
<div class="sbs-row sbs-del">"SHOW" { return SHOW; /* 查看数据库中的对象。 */ }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">"BEGIN" { return TXN_BEGIN; /* 开始事务。 */ }</div>
<div class="sbs-row sbs-ctx">"COMMIT" { return TXN_COMMIT; /* 提交事务。 */ }</div>
<div class="sbs-row sbs-ctx">"ABORT" { return TXN_ABORT; /* 中止事务。 */ }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -76,7 +76,9 @@</div>
<div class="sbs-row sbs-ctx">{new_line} { /* 跳过换行。 */ }</div>
<div class="sbs-row sbs-ctx">    /* 关键字只返回类型。Flex 优先使用最长匹配，长度相同才按规则顺序选择，</div>
<div class="sbs-row sbs-ctx">       因此 SELECT 是关键字，SELECTOR 仍会匹配标识符。 */</div>
<div class="sbs-row sbs-add">"SHOW" { return SHOW; }</div>
<div class="sbs-row sbs-add">"COLUMNS" { return COLUMNS; }</div>
<div class="sbs-row sbs-add">"STATS" { return STATS; /* 查看数据库中的对象。 */ }</div>
<div class="sbs-row sbs-ctx">"BEGIN" { return TXN_BEGIN; /* 开始事务。 */ }</div>
<div class="sbs-row sbs-ctx">"COMMIT" { return TXN_COMMIT; /* 提交事务。 */ }</div>
<div class="sbs-row sbs-ctx">"ABORT" { return TXN_ABORT; /* 中止事务。 */ }</div>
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
<div class="sbs-hunk">@@ -141,6 +142,9 @@</div>
<div class="sbs-row sbs-ctx">        // $4 是 FROM 后面的表名。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;ShowIndex&gt;($4);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 解析创建、删除或查看表结构的语句，以及创建或删除索引的语句。 */</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -32,6 +32,7 @@</div>
<div class="sbs-row sbs-ctx">// 声明关键字记号。Flex 的规则返回这里定义的编号。</div>
<div class="sbs-row sbs-ctx">%token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY</div>
<div class="sbs-row sbs-ctx">WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY</div>
<div class="sbs-row sbs-add">%token COLUMNS STATS</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-ctx">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -141,6 +142,9 @@</div>
<div class="sbs-row sbs-ctx">        // $4 是 FROM 后面的表名。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;ShowIndex&gt;($4);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    |   SHOW COLUMNS FROM tbName { $$ = std::make_shared&lt;ShowColumns&gt;($4); }</div>
<div class="sbs-row sbs-add">    |   SHOW STATS FROM tbName { $$ = std::make_shared&lt;ShowStats&gt;($4);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 解析创建、删除或查看表结构的语句，以及创建或删除索引的语句。 */</div>
</div></div>
</div>
</div>

### `src/parser/ast.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -64,6 +64,9 @@</div>
<div class="sbs-row sbs-ctx">struct ShowTables : public TreeNode {</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">// SHOW INDEX FROM 语句，用于查看指定表的索引。</div>
<div class="sbs-row sbs-ctx">struct ShowIndex : public TreeNode {</div>
<div class="sbs-row sbs-ctx">    std::string tab_name;  // 要查看索引的表名。</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -64,6 +64,9 @@</div>
<div class="sbs-row sbs-ctx">struct ShowTables : public TreeNode {</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">struct ShowColumns : public TreeNode { std::string table; explicit ShowColumns(std::string t) : table(std::move(t)) {} };</div>
<div class="sbs-row sbs-add">struct ShowStats : public TreeNode { std::string table; explicit ShowStats(std::string t) : table(std::move(t)) {} };</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-ctx">// SHOW INDEX FROM 语句，用于查看指定表的索引。</div>
<div class="sbs-row sbs-ctx">struct ShowIndex : public TreeNode {</div>
<div class="sbs-row sbs-ctx">    std::string tab_name;  // 要查看索引的表名。</div>
</div></div>
</div>
</div>

### `src/system/sm_manager.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/system/sm_manager.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -92,7 +92,8 @@</div>
<div class="sbs-row sbs-ctx">    void rebuild_indexes(const std::string&amp; tab_name);</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 通过 context 输出指定表的字段名、类型和索引标记。</div>
<div class="sbs-row sbs-del">    void desc_table(const std::string&amp; tab_name, Context* context);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 根据列定义计算每列的偏移量，创建并打开记录文件，然后保存表元数据。</div>
<div class="sbs-row sbs-ctx">    void create_table(const std::string&amp; tab_name, const std::vector&lt;ColDef&gt;&amp; col_defs, Context* context);</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/system/sm_manager.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -92,7 +92,8 @@</div>
<div class="sbs-row sbs-ctx">    void rebuild_indexes(const std::string&amp; tab_name);</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 通过 context 输出指定表的字段名、类型和索引标记。</div>
<div class="sbs-row sbs-add">    void desc_table(const std::string&amp; tab_name, Context* context, bool record_output = false);</div>
<div class="sbs-row sbs-add">    void show_stats(const std::string&amp; table, Context* context);</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 根据列定义计算每列的偏移量，创建并打开记录文件，然后保存表元数据。</div>
<div class="sbs-row sbs-ctx">    void create_table(const std::string&amp; tab_name, const std::vector&lt;ColDef&gt;&amp; col_defs, Context* context);</div>
</div></div>
</div>
</div>

### `src/system/sm_manager.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/system/sm_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -243,19 +243,19 @@</div>
<div class="sbs-row sbs-ctx"> * @param {string&amp;} tab_name 表名称</div>
<div class="sbs-row sbs-ctx"> * @param {Context*} context </div>
<div class="sbs-row sbs-ctx"> */</div>
<div class="sbs-row sbs-del">void SmManager::desc_table(const std::string&amp; tab_name, Context* context) {</div>
<div class="sbs-row sbs-ctx">    TabMeta &amp;tab = db_.get_table(tab_name);</div>
<div class="sbs-row sbs-del">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::string&gt; captions = {"Field", "Type", "Index"};</div>
<div class="sbs-row sbs-ctx">    RecordPrinter printer(captions.size());</div>
<div class="sbs-row sbs-del">    // Print header</div>
<div class="sbs-row sbs-ctx">    printer.print_separator(context);</div>
<div class="sbs-row sbs-ctx">    printer.print_record(captions, context);</div>
<div class="sbs-row sbs-ctx">    printer.print_separator(context);</div>
<div class="sbs-row sbs-del">    // Print fields</div>
<div class="sbs-row sbs-ctx">    for (auto &amp;col : tab.cols) {</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;std::string&gt; field_info = {col.name, coltype2str(col.type), col.index ? "YES" : "NO"};</div>
<div class="sbs-row sbs-ctx">        printer.print_record(field_info, context);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    // Print footer</div>
<div class="sbs-row sbs-ctx">    printer.print_separator(context);</div>
<div class="sbs-hunk">@@ -625,3 +625,16 @@</div>
<div class="sbs-row sbs-ctx">    // 2. 调用已经实现的删除索引函数</div>
<div class="sbs-row sbs-ctx">    drop_index(tab_name, col_names, context);</div>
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
<div class="sbs-row sbs-empty">&nbsp;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/system/sm_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -243,19 +243,19 @@</div>
<div class="sbs-row sbs-ctx"> * @param {string&amp;} tab_name 表名称</div>
<div class="sbs-row sbs-ctx"> * @param {Context*} context </div>
<div class="sbs-row sbs-ctx"> */</div>
<div class="sbs-row sbs-add">void SmManager::desc_table(const std::string&amp; tab_name, Context* context, bool record_output) {</div>
<div class="sbs-row sbs-ctx">    TabMeta &amp;tab = db_.get_table(tab_name);</div>
<div class="sbs-row sbs-add">    std::ofstream output;</div>
<div class="sbs-row sbs-add">    if (record_output) { output.open("output.txt", std::ios::app); output &lt;&lt; "| Field | Type | Index |\n"; }</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::string&gt; captions = {"Field", "Type", "Index"};</div>
<div class="sbs-row sbs-ctx">    RecordPrinter printer(captions.size());</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    printer.print_separator(context);</div>
<div class="sbs-row sbs-ctx">    printer.print_record(captions, context);</div>
<div class="sbs-row sbs-ctx">    printer.print_separator(context);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    for (auto &amp;col : tab.cols) {</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;std::string&gt; field_info = {col.name, coltype2str(col.type), col.index ? "YES" : "NO"};</div>
<div class="sbs-row sbs-ctx">        printer.print_record(field_info, context);</div>
<div class="sbs-row sbs-add">        if (record_output) output &lt;&lt; "| " &lt;&lt; field_info[0] &lt;&lt; " | " &lt;&lt; field_info[1] &lt;&lt; " | " &lt;&lt; field_info[2] &lt;&lt; " |\n";</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    // Print footer</div>
<div class="sbs-row sbs-ctx">    printer.print_separator(context);</div>
<div class="sbs-hunk">@@ -625,3 +625,16 @@</div>
<div class="sbs-row sbs-ctx">    // 2. 调用已经实现的删除索引函数</div>
<div class="sbs-row sbs-ctx">    drop_index(tab_name, col_names, context);</div>
<div class="sbs-row sbs-ctx">}</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">void SmManager::show_stats(const std::string&amp; table, Context* context) {</div>
<div class="sbs-row sbs-add">    const auto&amp; meta = db_.get_table(table); size_t rows = 0;</div>
<div class="sbs-row sbs-add">    for (RmScan scan(fhs_.at(table).get()); !scan.is_end(); scan.next()) ++rows;</div>
<div class="sbs-row sbs-add">    RecordPrinter printer(4);</div>
<div class="sbs-row sbs-add">    printer.print_separator(context);</div>
<div class="sbs-row sbs-add">    printer.print_record({"Table", "Rows", "Columns", "Indexes"}, context);</div>
<div class="sbs-row sbs-add">    printer.print_separator(context);</div>
<div class="sbs-row sbs-add">    printer.print_record({table, std::to_string(rows), std::to_string(meta.cols.size()), std::to_string(meta.indexes.size())}, context);</div>
<div class="sbs-row sbs-add">    printer.print_separator(context);</div>
<div class="sbs-row sbs-add">    std::ofstream("output.txt", std::ios::app) &lt;&lt; "| Table | Rows | Columns | Indexes |\n"</div>
<div class="sbs-row sbs-add">        &lt;&lt; "| " &lt;&lt; table &lt;&lt; " | " &lt;&lt; rows &lt;&lt; " | " &lt;&lt; meta.cols.size() &lt;&lt; " | " &lt;&lt; meta.indexes.size() &lt;&lt; " |\n";</div>
<div class="sbs-row sbs-add">}</div>
</div></div>
</div>
</div>

### `src/optimizer/plan.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/optimizer/plan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -25,6 +25,8 @@</div>
<div class="sbs-row sbs-ctx">    T_Help,</div>
<div class="sbs-row sbs-ctx">    T_ShowTable,</div>
<div class="sbs-row sbs-ctx">    T_ShowIndex,</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    T_Aggregate,</div>
<div class="sbs-row sbs-ctx">    T_DescTable,</div>
<div class="sbs-row sbs-ctx">    T_CreateTable,</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/plan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -25,6 +25,8 @@</div>
<div class="sbs-row sbs-ctx">    T_Help,</div>
<div class="sbs-row sbs-ctx">    T_ShowTable,</div>
<div class="sbs-row sbs-ctx">    T_ShowIndex,</div>
<div class="sbs-row sbs-add">    T_ShowColumns,</div>
<div class="sbs-row sbs-add">    T_ShowStats,</div>
<div class="sbs-row sbs-ctx">    T_Aggregate,</div>
<div class="sbs-row sbs-ctx">    T_DescTable,</div>
<div class="sbs-row sbs-ctx">    T_CreateTable,</div>
</div></div>
</div>
</div>

### `src/execution/execution_manager.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/execution_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -95,6 +95,8 @@</div>
<div class="sbs-row sbs-ctx">                sm_manager_-&gt;show_tables(context);</div>
<div class="sbs-row sbs-ctx">                break;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            case T_DescTable:</div>
<div class="sbs-row sbs-ctx">            {</div>
<div class="sbs-row sbs-ctx">                sm_manager_-&gt;desc_table(x-&gt;tab_name_, context);</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/execution_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -95,6 +95,8 @@</div>
<div class="sbs-row sbs-ctx">                sm_manager_-&gt;show_tables(context);</div>
<div class="sbs-row sbs-ctx">                break;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-add">            case T_ShowColumns: sm_manager_-&gt;desc_table(x-&gt;tab_name_, context, true); break;</div>
<div class="sbs-row sbs-add">            case T_ShowStats: sm_manager_-&gt;show_stats(x-&gt;tab_name_, context); break;</div>
<div class="sbs-row sbs-ctx">            case T_DescTable:</div>
<div class="sbs-row sbs-ctx">            {</div>
<div class="sbs-row sbs-ctx">                sm_manager_-&gt;desc_table(x-&gt;tab_name_, context);</div>
</div></div>
</div>
</div>

### `src/rmdb.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/rmdb.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -108,6 +108,8 @@</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; table : query-&gt;tabs) {</div>
<div class="sbs-row sbs-ctx">            lock_manager-&gt;lock_shared_on_table(txn, table_fd(table));</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    } else if (const auto* insert = dynamic_cast&lt;const ast::InsertStmt*&gt;(&amp;statement)) {</div>
<div class="sbs-row sbs-ctx">        lock_manager-&gt;lock_IX_on_table(txn, table_fd(insert-&gt;tab_name));</div>
<div class="sbs-row sbs-ctx">    } else if (const auto* update = dynamic_cast&lt;const ast::UpdateStmt*&gt;(&amp;statement)) {</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/rmdb.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -108,6 +108,8 @@</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; table : query-&gt;tabs) {</div>
<div class="sbs-row sbs-ctx">            lock_manager-&gt;lock_shared_on_table(txn, table_fd(table));</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-add">    } else if (const auto* stats = dynamic_cast&lt;const ast::ShowStats*&gt;(&amp;statement)) {</div>
<div class="sbs-row sbs-add">        lock_manager-&gt;lock_shared_on_table(txn, table_fd(stats-&gt;table));</div>
<div class="sbs-row sbs-ctx">    } else if (const auto* insert = dynamic_cast&lt;const ast::InsertStmt*&gt;(&amp;statement)) {</div>
<div class="sbs-row sbs-ctx">        lock_manager-&gt;lock_IX_on_table(txn, table_fd(insert-&gt;tab_name));</div>
<div class="sbs-row sbs-ctx">    } else if (const auto* update = dynamic_cast&lt;const ast::UpdateStmt*&gt;(&amp;statement)) {</div>
</div></div>
</div>
</div>

### `src/optimizer/optimizer.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/optimizer/optimizer.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -42,6 +42,10 @@</div>
<div class="sbs-row sbs-ctx">            return std::make_shared&lt;OtherPlan&gt;(T_ShowTable, std::string());</div>
<div class="sbs-row sbs-ctx">        } else if (auto x = std::dynamic_pointer_cast&lt;ast::ShowIndex&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-ctx">            return std::make_shared&lt;OtherPlan&gt;(T_ShowIndex, x-&gt;tab_name);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        } else if (auto x = std::dynamic_pointer_cast&lt;ast::DescTable&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-ctx">            // desc table;</div>
<div class="sbs-row sbs-ctx">            return std::make_shared&lt;OtherPlan&gt;(T_DescTable, x-&gt;tab_name);</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/optimizer.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -42,6 +42,10 @@</div>
<div class="sbs-row sbs-ctx">            return std::make_shared&lt;OtherPlan&gt;(T_ShowTable, std::string());</div>
<div class="sbs-row sbs-ctx">        } else if (auto x = std::dynamic_pointer_cast&lt;ast::ShowIndex&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-ctx">            return std::make_shared&lt;OtherPlan&gt;(T_ShowIndex, x-&gt;tab_name);</div>
<div class="sbs-row sbs-add">        } else if (auto x = std::dynamic_pointer_cast&lt;ast::ShowColumns&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-add">            return std::make_shared&lt;OtherPlan&gt;(T_ShowColumns, x-&gt;table);</div>
<div class="sbs-row sbs-add">        } else if (auto x = std::dynamic_pointer_cast&lt;ast::ShowStats&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-add">            return std::make_shared&lt;OtherPlan&gt;(T_ShowStats, x-&gt;table);</div>
<div class="sbs-row sbs-ctx">        } else if (auto x = std::dynamic_pointer_cast&lt;ast::DescTable&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-ctx">            // desc table;</div>
<div class="sbs-row sbs-ctx">            return std::make_shared&lt;OtherPlan&gt;(T_DescTable, x-&gt;tab_name);</div>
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
create index t(id);
show columns from t;
show stats from t;
```

**结果核对（output.txt 增量）**

```text
--- 第 6 条 ---
| Field | Type | Index |
| id | INT | YES |
| b | BIGINT | NO |
| x | FLOAT | NO |
| s | STRING | NO |
--- 第 7 条 ---
| Table | Rows | Columns | Indexes |
| t | 3 | 4 | 1 |
```

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：73 CREATE TABLE LIKE 复制表结构](./73_CREATE_TABLE_LIKE_复制表结构.md) | [下一篇：75 UPDATE / DELETE 支持 ORDER BY 与 LIMIT →](./75_UPDATE_DELETE_支持_ORDER_BY_与_LIMIT.md)
