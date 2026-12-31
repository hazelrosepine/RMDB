# 69 ALTER TABLE ADD / DROP COLUMN 增删列

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：68 ALTER TABLE RENAME](./68_ALTER_TABLE_RENAME.md) | [下一篇：70 CREATE / DROP VIEW →](./70_CREATE_DROP_VIEW.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 6 章 · 表管理、数据写入和诊断 |
| 补丁编号与难度 | `63.patch` （中频 · 中） |
| SQL 写法 | `ALTER TABLE t ADD/DROP COLUMN c` |
| 同构变体 | ALTER TABLE RENAME |
| 验收记录 | 11 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：模式演进考题常要求动态增删表列并同步重写既有定长记录文件。
- **代码变更**：在 SmManager 实现 alter_add_column / alter_drop_column，重建记录文件、重算偏移、重建索引并刷新 db.meta。
- **实现范围**：已独立于基线实现并验收（禁止删除唯一列或索引列）。

## 代码文件修改顺序

1. `src/parser/lex.l`。在词法分析中识别新增关键字或操作符记号。
2. `src/parser/yacc.y`。在语法规则中接纳新语句或子句并构造 AST 节点。
3. `src/parser/ast.h`。扩充语法树节点、枚举或语义值字段。
4. `src/system/sm_manager.h`。声明新增的系统管理接口或内存状态。
5. `src/system/sm_manager.cpp`。实现建表、删表、索引、元数据或 DDL 管理逻辑。
6. `src/optimizer/plan.h`。新增计划节点标签与 Plan 子类。
7. `src/optimizer/planner.cpp`。将 Query 转化为对应的扫描、过滤、连接、排序或 DDL 计划。
8. `src/execution/execution_manager.cpp`。分派新增 DDL/工具命令或调整结果输出。
9. `src/rmdb.cpp`。调整表锁范围或请求级执行流程。

## 完整代码 Diff

### `src/parser/lex.l`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -83,7 +83,10 @@</div>
<div class="sbs-row sbs-ctx">"ROLLBACK" { return TXN_ROLLBACK; /* 回滚事务。 */ }</div>
<div class="sbs-row sbs-ctx">"TABLES" { return TABLES; /* 配合 SHOW 列出表。 */ }</div>
<div class="sbs-row sbs-ctx">"CREATE" { return CREATE; /* 创建表或索引。 */ }</div>
<div class="sbs-row sbs-del">"TABLE" { return TABLE; /* 指定操作对象是表。 */ }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">"DROP" { return DROP; /* 删除表或索引。 */ }</div>
<div class="sbs-row sbs-ctx">"DESC" { return DESC; /* 查看表结构，或在 ORDER BY 中表示降序。 */ }</div>
<div class="sbs-row sbs-ctx">"INSERT" { return INSERT; /* 插入记录。 */ }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -83,7 +83,10 @@</div>
<div class="sbs-row sbs-ctx">"ROLLBACK" { return TXN_ROLLBACK; /* 回滚事务。 */ }</div>
<div class="sbs-row sbs-ctx">"TABLES" { return TABLES; /* 配合 SHOW 列出表。 */ }</div>
<div class="sbs-row sbs-ctx">"CREATE" { return CREATE; /* 创建表或索引。 */ }</div>
<div class="sbs-row sbs-add">"TABLE" { return TABLE; }</div>
<div class="sbs-row sbs-add">"ALTER" { return ALTER; }</div>
<div class="sbs-row sbs-add">"ADD" { return ADD; }</div>
<div class="sbs-row sbs-add">"COLUMN" { return COLUMN; /* 指定操作对象是表。 */ }</div>
<div class="sbs-row sbs-ctx">"DROP" { return DROP; /* 删除表或索引。 */ }</div>
<div class="sbs-row sbs-ctx">"DESC" { return DESC; /* 查看表结构，或在 ORDER BY 中表示降序。 */ }</div>
<div class="sbs-row sbs-ctx">"INSERT" { return INSERT; /* 插入记录。 */ }</div>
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
<div class="sbs-hunk">@@ -155,6 +155,14 @@</div>
<div class="sbs-row sbs-ctx">        // 记录待删除的表。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;DropTable&gt;($3);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    |   DESC tbName</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 记录要查看结构的表。</div>
<div class="sbs-hunk">@@ -500,6 +508,7 @@</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;OrderBy&gt;($1, $2);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    ;   </div>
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
<div class="sbs-row sbs-add">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT ALTER ADD COLUMN</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。</div>
<div class="sbs-row sbs-ctx">%token &lt;sv_str&gt; IDENTIFIER VALUE_STRING</div>
<div class="sbs-hunk">@@ -155,6 +155,14 @@</div>
<div class="sbs-row sbs-ctx">        // 记录待删除的表。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;DropTable&gt;($3);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    |   ALTER TABLE tbName ADD opt_column colName type</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        $$ = std::make_shared&lt;AlterAddCol&gt;($3, std::make_shared&lt;ColDef&gt;($6, $7));</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    |   ALTER TABLE tbName DROP opt_column colName</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        $$ = std::make_shared&lt;AlterDropCol&gt;($3, $6);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">    |   DESC tbName</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 记录要查看结构的表。</div>
<div class="sbs-hunk">@@ -500,6 +508,7 @@</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;OrderBy&gt;($1, $2);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    ;   </div>
<div class="sbs-row sbs-add">opt_column: %empty | COLUMN ;</div>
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
<div class="sbs-hunk">@@ -121,6 +121,18 @@</div>
<div class="sbs-row sbs-ctx">            tab_name(std::move(tab_name_)), fields(std::move(fields_)) {}</div>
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
<div class="sbs-row sbs-ctx">// DROP TABLE 语句节点。</div>
<div class="sbs-row sbs-ctx">struct DropTable : public TreeNode {</div>
<div class="sbs-row sbs-ctx">    std::string tab_name;  // 要删除的表名。</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -121,6 +121,18 @@</div>
<div class="sbs-row sbs-ctx">            tab_name(std::move(tab_name_)), fields(std::move(fields_)) {}</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">struct AlterAddCol : public TreeNode {</div>
<div class="sbs-row sbs-add">    std::string tab_name;</div>
<div class="sbs-row sbs-add">    std::shared_ptr&lt;ColDef&gt; col;</div>
<div class="sbs-row sbs-add">    AlterAddCol(std::string t, std::shared_ptr&lt;ColDef&gt; c) : tab_name(std::move(t)), col(std::move(c)) {}</div>
<div class="sbs-row sbs-add">};</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">struct AlterDropCol : public TreeNode {</div>
<div class="sbs-row sbs-add">    std::string tab_name;</div>
<div class="sbs-row sbs-add">    std::string col_name;</div>
<div class="sbs-row sbs-add">    AlterDropCol(std::string t, std::string c) : tab_name(std::move(t)), col_name(std::move(c)) {}</div>
<div class="sbs-row sbs-add">};</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-ctx">// DROP TABLE 语句节点。</div>
<div class="sbs-row sbs-ctx">struct DropTable : public TreeNode {</div>
<div class="sbs-row sbs-ctx">    std::string tab_name;  // 要删除的表名。</div>
</div></div>
</div>
</div>

### `src/system/sm_manager.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/system/sm_manager.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -99,6 +99,8 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 删除指定表的记录文件和索引文件，并更新数据库元数据。</div>
<div class="sbs-row sbs-ctx">    void drop_table(const std::string&amp; tab_name, Context* context);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 按 col_names 给定的列顺序为指定表创建索引。当前实现待补充。</div>
<div class="sbs-row sbs-ctx">    void create_index(const std::string&amp; tab_name, const std::vector&lt;std::string&gt;&amp; col_names, Context* context);</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/system/sm_manager.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -99,6 +99,8 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 删除指定表的记录文件和索引文件，并更新数据库元数据。</div>
<div class="sbs-row sbs-ctx">    void drop_table(const std::string&amp; tab_name, Context* context);</div>
<div class="sbs-row sbs-add">    void alter_add_column(const std::string&amp; tab_name, const ColDef&amp; col_def, Context* context);</div>
<div class="sbs-row sbs-add">    void alter_drop_column(const std::string&amp; tab_name, const std::string&amp; col_name, Context* context);</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 按 col_names 给定的列顺序为指定表创建索引。当前实现待补充。</div>
<div class="sbs-row sbs-ctx">    void create_index(const std::string&amp; tab_name, const std::vector&lt;std::string&gt;&amp; col_names, Context* context);</div>
</div></div>
</div>
</div>

### `src/system/sm_manager.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/system/sm_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -304,6 +304,98 @@</div>
<div class="sbs-row sbs-ctx"> * @param {string&amp;} tab_name 表的名称</div>
<div class="sbs-row sbs-ctx"> * @param {Context*} context</div>
<div class="sbs-row sbs-ctx"> */</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">void SmManager::drop_table(const std::string&amp; tab_name, Context* /*context*/) {</div>
<div class="sbs-row sbs-ctx">    TabMeta &amp;tab = db_.get_table(tab_name);</div>
<div class="sbs-row sbs-ctx">    const std::string table_name = tab.name;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/system/sm_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -304,6 +304,98 @@</div>
<div class="sbs-row sbs-ctx"> * @param {string&amp;} tab_name 表的名称</div>
<div class="sbs-row sbs-ctx"> * @param {Context*} context</div>
<div class="sbs-row sbs-ctx"> */</div>
<div class="sbs-row sbs-add">void SmManager::alter_add_column(const std::string&amp; tab_name, const ColDef&amp; col_def, Context* context) {</div>
<div class="sbs-row sbs-add">    TabMeta&amp; tab = db_.get_table(tab_name);</div>
<div class="sbs-row sbs-add">    if (tab.is_col(col_def.name)) {</div>
<div class="sbs-row sbs-add">        throw InternalError("Column already exists: " + col_def.name);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    auto* old_fh = fhs_.at(tab_name).get();</div>
<div class="sbs-row sbs-add">    const int old_size = old_fh-&gt;get_file_hdr().record_size;</div>
<div class="sbs-row sbs-add">    std::vector&lt;std::unique_ptr&lt;RmRecord&gt;&gt; rows;</div>
<div class="sbs-row sbs-add">    for (RmScan scan(old_fh); !scan.is_end(); scan.next()) {</div>
<div class="sbs-row sbs-add">        rows.push_back(old_fh-&gt;get_record(scan.rid(), context));</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    if (!buffer_pool_manager_-&gt;delete_file_pages(old_fh-&gt;GetFd())) {</div>
<div class="sbs-row sbs-add">        throw InternalError("Cannot alter table with pinned pages: " + tab_name);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    rm_manager_-&gt;close_file(old_fh);</div>
<div class="sbs-row sbs-add">    fhs_.erase(tab_name);</div>
<div class="sbs-row sbs-add">    rm_manager_-&gt;destroy_file(tab_name);</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    const int new_size = old_size + col_def.len;</div>
<div class="sbs-row sbs-add">    ColMeta new_col{tab_name, col_def.name, col_def.type, col_def.len, old_size, false};</div>
<div class="sbs-row sbs-add">    tab.cols.push_back(new_col);</div>
<div class="sbs-row sbs-add">    rm_manager_-&gt;create_file(tab_name, new_size);</div>
<div class="sbs-row sbs-add">    auto new_fh = rm_manager_-&gt;open_file(tab_name);</div>
<div class="sbs-row sbs-add">    for (const auto&amp; r : rows) {</div>
<div class="sbs-row sbs-add">        RmRecord nr(new_size);</div>
<div class="sbs-row sbs-add">        std::memset(nr.data, 0, new_size);</div>
<div class="sbs-row sbs-add">        std::memcpy(nr.data, r-&gt;data, old_size);</div>
<div class="sbs-row sbs-add">        new_fh-&gt;insert_record(nr.data, nullptr);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    fhs_.emplace(tab_name, std::move(new_fh));</div>
<div class="sbs-row sbs-add">    rebuild_indexes(tab_name);</div>
<div class="sbs-row sbs-add">    flush_meta();</div>
<div class="sbs-row sbs-add">}</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">void SmManager::alter_drop_column(const std::string&amp; tab_name, const std::string&amp; col_name, Context* context) {</div>
<div class="sbs-row sbs-add">    TabMeta&amp; tab = db_.get_table(tab_name);</div>
<div class="sbs-row sbs-add">    if (!tab.is_col(col_name)) {</div>
<div class="sbs-row sbs-add">        throw ColumnNotFoundError(col_name);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    if (tab.cols.size() &lt;= 1) {</div>
<div class="sbs-row sbs-add">        throw InternalError("Cannot drop the only column in table: " + tab_name);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    for (const auto&amp; idx : tab.indexes) {</div>
<div class="sbs-row sbs-add">        for (const auto&amp; ic : idx.cols) {</div>
<div class="sbs-row sbs-add">            if (ic.name == col_name) {</div>
<div class="sbs-row sbs-add">                throw InternalError("Cannot drop indexed column: " + col_name);</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    auto drop_it = tab.get_col(col_name);</div>
<div class="sbs-row sbs-add">    const ColMeta dropped = *drop_it;</div>
<div class="sbs-row sbs-add">    auto* old_fh = fhs_.at(tab_name).get();</div>
<div class="sbs-row sbs-add">    std::vector&lt;std::unique_ptr&lt;RmRecord&gt;&gt; rows;</div>
<div class="sbs-row sbs-add">    for (RmScan scan(old_fh); !scan.is_end(); scan.next()) {</div>
<div class="sbs-row sbs-add">        rows.push_back(old_fh-&gt;get_record(scan.rid(), context));</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    if (!buffer_pool_manager_-&gt;delete_file_pages(old_fh-&gt;GetFd())) {</div>
<div class="sbs-row sbs-add">        throw InternalError("Cannot alter table with pinned pages: " + tab_name);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    rm_manager_-&gt;close_file(old_fh);</div>
<div class="sbs-row sbs-add">    fhs_.erase(tab_name);</div>
<div class="sbs-row sbs-add">    rm_manager_-&gt;destroy_file(tab_name);</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    std::vector&lt;ColMeta&gt; old_cols = tab.cols;</div>
<div class="sbs-row sbs-add">    tab.cols.erase(drop_it);</div>
<div class="sbs-row sbs-add">    int new_off = 0;</div>
<div class="sbs-row sbs-add">    for (auto&amp; c : tab.cols) {</div>
<div class="sbs-row sbs-add">        c.offset = new_off;</div>
<div class="sbs-row sbs-add">        new_off += c.len;</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    for (auto&amp; idx : tab.indexes) {</div>
<div class="sbs-row sbs-add">        for (auto&amp; ic : idx.cols) {</div>
<div class="sbs-row sbs-add">            ic.offset = tab.get_col(ic.name)-&gt;offset;</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    rm_manager_-&gt;create_file(tab_name, new_off);</div>
<div class="sbs-row sbs-add">    auto new_fh = rm_manager_-&gt;open_file(tab_name);</div>
<div class="sbs-row sbs-add">    for (const auto&amp; r : rows) {</div>
<div class="sbs-row sbs-add">        RmRecord nr(new_off);</div>
<div class="sbs-row sbs-add">        std::memset(nr.data, 0, new_off);</div>
<div class="sbs-row sbs-add">        for (const auto&amp; nc : tab.cols) {</div>
<div class="sbs-row sbs-add">            auto oit = std::find_if(old_cols.begin(), old_cols.end(),</div>
<div class="sbs-row sbs-add">                                    [&amp;](const ColMeta&amp; c) { return c.name == nc.name; });</div>
<div class="sbs-row sbs-add">            std::memcpy(nr.data + nc.offset, r-&gt;data + oit-&gt;offset, nc.len);</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        new_fh-&gt;insert_record(nr.data, nullptr);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    fhs_.emplace(tab_name, std::move(new_fh));</div>
<div class="sbs-row sbs-add">    rebuild_indexes(tab_name);</div>
<div class="sbs-row sbs-add">    flush_meta();</div>
<div class="sbs-row sbs-add">}</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-ctx">void SmManager::drop_table(const std::string&amp; tab_name, Context* /*context*/) {</div>
<div class="sbs-row sbs-ctx">    TabMeta &amp;tab = db_.get_table(tab_name);</div>
<div class="sbs-row sbs-ctx">    const std::string table_name = tab.name;</div>
</div></div>
</div>
</div>

### `src/optimizer/plan.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/optimizer/plan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -31,6 +31,8 @@</div>
<div class="sbs-row sbs-ctx">    T_DropTable,</div>
<div class="sbs-row sbs-ctx">    T_CreateIndex,</div>
<div class="sbs-row sbs-ctx">    T_DropIndex,</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    T_Insert,</div>
<div class="sbs-row sbs-ctx">    T_Update,</div>
<div class="sbs-row sbs-ctx">    T_Delete,</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/plan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -31,6 +31,8 @@</div>
<div class="sbs-row sbs-ctx">    T_DropTable,</div>
<div class="sbs-row sbs-ctx">    T_CreateIndex,</div>
<div class="sbs-row sbs-ctx">    T_DropIndex,</div>
<div class="sbs-row sbs-add">    T_AlterAddCol,</div>
<div class="sbs-row sbs-add">    T_AlterDropCol,</div>
<div class="sbs-row sbs-ctx">    T_Insert,</div>
<div class="sbs-row sbs-ctx">    T_Update,</div>
<div class="sbs-row sbs-ctx">    T_Delete,</div>
</div></div>
</div>
</div>

### `src/optimizer/planner.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/optimizer/planner.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -368,6 +368,11 @@</div>
<div class="sbs-row sbs-ctx">        // CREATE INDEX：打包成建索引计划（传入表名和索引列列表）</div>
<div class="sbs-row sbs-ctx">        plannerRoot = std::make_shared&lt;DDLPlan&gt;(T_CreateIndex, x-&gt;tab_name, x-&gt;col_names, std::vector&lt;ColDef&gt;());</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::DropIndex&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-ctx">        // DROP INDEX：打包成删索引计划</div>
<div class="sbs-row sbs-ctx">        plannerRoot = std::make_shared&lt;DDLPlan&gt;(T_DropIndex, x-&gt;tab_name, x-&gt;col_names, std::vector&lt;ColDef&gt;());</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/planner.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -368,6 +368,11 @@</div>
<div class="sbs-row sbs-ctx">        // CREATE INDEX：打包成建索引计划（传入表名和索引列列表）</div>
<div class="sbs-row sbs-ctx">        plannerRoot = std::make_shared&lt;DDLPlan&gt;(T_CreateIndex, x-&gt;tab_name, x-&gt;col_names, std::vector&lt;ColDef&gt;());</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::AlterAddCol&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-add">        ColDef cd{x-&gt;col-&gt;col_name, interp_sv_type(x-&gt;col-&gt;type_len-&gt;type), x-&gt;col-&gt;type_len-&gt;len};</div>
<div class="sbs-row sbs-add">        plannerRoot = std::make_shared&lt;DDLPlan&gt;(T_AlterAddCol, x-&gt;tab_name, std::vector&lt;std::string&gt;(), std::vector&lt;ColDef&gt;{cd});</div>
<div class="sbs-row sbs-add">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::AlterDropCol&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-add">        plannerRoot = std::make_shared&lt;DDLPlan&gt;(T_AlterDropCol, x-&gt;tab_name, std::vector&lt;std::string&gt;{x-&gt;col_name}, std::vector&lt;ColDef&gt;());</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::DropIndex&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-ctx">        // DROP INDEX：打包成删索引计划</div>
<div class="sbs-row sbs-ctx">        plannerRoot = std::make_shared&lt;DDLPlan&gt;(T_DropIndex, x-&gt;tab_name, x-&gt;col_names, std::vector&lt;ColDef&gt;());</div>
</div></div>
</div>
</div>

### `src/execution/execution_manager.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/execution_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -70,6 +70,16 @@</div>
<div class="sbs-row sbs-ctx">                sm_manager_-&gt;drop_index(x-&gt;tab_name_, x-&gt;tab_col_names_, context);</div>
<div class="sbs-row sbs-ctx">                break;</div>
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
<div class="sbs-row sbs-ctx">            default:</div>
<div class="sbs-row sbs-ctx">                throw InternalError("Unexpected field type");</div>
<div class="sbs-row sbs-ctx">                break;  </div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/execution_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -70,6 +70,16 @@</div>
<div class="sbs-row sbs-ctx">                sm_manager_-&gt;drop_index(x-&gt;tab_name_, x-&gt;tab_col_names_, context);</div>
<div class="sbs-row sbs-ctx">                break;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-add">            case T_AlterAddCol:</div>
<div class="sbs-row sbs-add">            {</div>
<div class="sbs-row sbs-add">                sm_manager_-&gt;alter_add_column(x-&gt;tab_name_, x-&gt;cols_.at(0), context);</div>
<div class="sbs-row sbs-add">                break;</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            case T_AlterDropCol:</div>
<div class="sbs-row sbs-add">            {</div>
<div class="sbs-row sbs-add">                sm_manager_-&gt;alter_drop_column(x-&gt;tab_name_, x-&gt;tab_col_names_.at(0), context);</div>
<div class="sbs-row sbs-add">                break;</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-ctx">            default:</div>
<div class="sbs-row sbs-ctx">                throw InternalError("Unexpected field type");</div>
<div class="sbs-row sbs-ctx">                break;  </div>
</div></div>
</div>
</div>

### `src/rmdb.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/rmdb.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -95,7 +95,8 @@</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    if (dynamic_cast&lt;const ast::CreateTable*&gt;(&amp;statement) || dynamic_cast&lt;const ast::DropTable*&gt;(&amp;statement) ||</div>
<div class="sbs-row sbs-del">        dynamic_cast&lt;const ast::CreateIndex*&gt;(&amp;statement) || dynamic_cast&lt;const ast::DropIndex*&gt;(&amp;statement)) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        lock_manager-&gt;lock_exclusive_on_table(txn, catalog_fd);</div>
<div class="sbs-row sbs-ctx">        return;</div>
<div class="sbs-row sbs-ctx">    }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/rmdb.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -95,7 +95,8 @@</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    if (dynamic_cast&lt;const ast::CreateTable*&gt;(&amp;statement) || dynamic_cast&lt;const ast::DropTable*&gt;(&amp;statement) ||</div>
<div class="sbs-row sbs-add">        dynamic_cast&lt;const ast::CreateIndex*&gt;(&amp;statement) || dynamic_cast&lt;const ast::DropIndex*&gt;(&amp;statement) ||</div>
<div class="sbs-row sbs-add">        dynamic_cast&lt;const ast::AlterAddCol*&gt;(&amp;statement) || dynamic_cast&lt;const ast::AlterDropCol*&gt;(&amp;statement)) {</div>
<div class="sbs-row sbs-ctx">        lock_manager-&gt;lock_exclusive_on_table(txn, catalog_fd);</div>
<div class="sbs-row sbs-ctx">        return;</div>
<div class="sbs-row sbs-ctx">    }</div>
</div></div>
</div>
</div>

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table t(id int, a int);
insert into t values(1, 10);
insert into t values(2, 20);
alter table t add column b int;
select id, a, b from t order by id;
update t set b = 99 where id = 2;
insert into t values(3, 30, 300);
alter table t add column a int;
alter table t drop column a;
select id, b from t order by id;
alter table t drop column missing;
```

**结果核对（output.txt 增量）**

```text
--- 第 5 条 ---
| id | a | b |
| 1 | 10 | 0 |
| 2 | 20 | 0 |
--- 第 8 条 ---
failure
--- 第 10 条 ---
| id | b |
| 1 | 0 |
| 2 | 99 |
| 3 | 300 |
--- 第 11 条 ---
failure
```

> **预期失败**：以上 `alter table t add column a int;`、`alter table t drop column missing;` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：68 ALTER TABLE RENAME](./68_ALTER_TABLE_RENAME.md) | [下一篇：70 CREATE / DROP VIEW →](./70_CREATE_DROP_VIEW.md)
