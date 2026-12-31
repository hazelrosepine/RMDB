# 70 CREATE / DROP VIEW

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：69 ALTER TABLE ADD / DROP COLUMN 增删列](./69_ALTER_TABLE_ADD_DROP_COLUMN_增删列.md) | [下一篇：71 WITH 公共表表达式 CTE →](./71_WITH_公共表表达式_CTE.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 6 章 · 表管理、数据写入和诊断 |
| 补丁编号与难度 | `43.patch` （中频 · 难） |
| SQL 写法 | `CREATE VIEW ... AS SELECT .../DROP VIEW ...` |
| 验收记录 | 10 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：视图读取可以复用已有的查询分析和规划。
- **代码变更**：保存查询定义，引用视图时展开对应的输入。
- **实现范围**：只读视图复用相应的 SELECT。专项验收覆盖普通列投影、别名、过滤及重启。

## 代码文件修改顺序

1. `src/rmdb.cpp`。为视图 DDL 获取目录锁，递归锁定视图的底层表，并接入定义 SQL 的保存与重载。
2. `src/parser/lex.l`。识别 `VIEW`，供创建和删除视图语法使用。
3. `src/parser/yacc.y`。解析视图名与创建时的 SELECT，以同类节点区分创建和删除。
4. `src/parser/ast.h`。定义视图语法树节点，保留视图名、查询和原始定义文本。
5. `src/analyze/analyze.cpp`。从视图定义取得输出列元数据，使外层查询可以按视图名或别名绑定列。
6. `src/optimizer/plan.h`。扩展扫描计划，使它可携带视图查询计划及输出列定义。
7. `src/optimizer/planner.cpp`。展开视图的 SELECT 并构建扫描子计划，为视图 DDL 选择对应的处理计划。
8. `src/portal.h`。分派视图 DDL，并将视图子计划转换为重命名输出列和按需过滤的执行路径。
9. `src/execution/executor_view.h`。转发视图子算子的记录与空值信息，并对外提供视图的列限定名。
10. `src/system/sm_manager.h`。声明视图定义、目录读写和依赖查询接口，供启动及 DDL 使用。
11. `src/system/sm_manager.cpp`。保存、加载、删除视图定义，并维护与基表或其他视图的依赖关系。

## 完整代码 Diff

### `src/parser/lex.l`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -83,7 +83,8 @@</div>
<div class="sbs-row sbs-ctx">"ROLLBACK" { return TXN_ROLLBACK; /* 回滚事务。 */ }</div>
<div class="sbs-row sbs-ctx">"TABLES" { return TABLES; /* 配合 SHOW 列出表。 */ }</div>
<div class="sbs-row sbs-ctx">"CREATE" { return CREATE; /* 创建表或索引。 */ }</div>
<div class="sbs-row sbs-del">"TABLE" { return TABLE; /* 指定操作对象是表。 */ }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">"DROP" { return DROP; /* 删除表或索引。 */ }</div>
<div class="sbs-row sbs-ctx">"DESC" { return DESC; /* 查看表结构，或在 ORDER BY 中表示降序。 */ }</div>
<div class="sbs-row sbs-ctx">"INSERT" { return INSERT; /* 插入记录。 */ }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -83,7 +83,8 @@</div>
<div class="sbs-row sbs-ctx">"ROLLBACK" { return TXN_ROLLBACK; /* 回滚事务。 */ }</div>
<div class="sbs-row sbs-ctx">"TABLES" { return TABLES; /* 配合 SHOW 列出表。 */ }</div>
<div class="sbs-row sbs-ctx">"CREATE" { return CREATE; /* 创建表或索引。 */ }</div>
<div class="sbs-row sbs-add">"TABLE" { return TABLE; }</div>
<div class="sbs-row sbs-add">"VIEW" { return VIEW; /* 指定操作对象是表。 */ }</div>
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
<div class="sbs-hunk">@@ -150,6 +151,8 @@</div>
<div class="sbs-row sbs-ctx">        // $3 是新表名，$5 是括号内的字段列表。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;CreateTable&gt;($3, $5);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    |   DROP TABLE tbName</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 记录待删除的表。</div>
<div class="sbs-hunk">@@ -189,7 +192,10 @@</div>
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
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -33,6 +33,7 @@</div>
<div class="sbs-row sbs-ctx">%token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY</div>
<div class="sbs-row sbs-ctx">WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-add">%token VIEW</div>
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
<div class="sbs-hunk">@@ -150,6 +151,8 @@</div>
<div class="sbs-row sbs-ctx">        // $3 是新表名，$5 是括号内的字段列表。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;CreateTable&gt;($3, $5);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    |   CREATE VIEW tbName AS selectStmt { $$ = std::make_shared&lt;ViewStmt&gt;($3, $5); }</div>
<div class="sbs-row sbs-add">    |   DROP VIEW tbName { $$ = std::make_shared&lt;ViewStmt&gt;($3, nullptr); }</div>
<div class="sbs-row sbs-ctx">    |   DROP TABLE tbName</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 记录待删除的表。</div>
<div class="sbs-hunk">@@ -189,7 +192,10 @@</div>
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
</div></div>
</div>
</div>

### `src/parser/ast.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -121,6 +121,11 @@</div>
<div class="sbs-row sbs-ctx">            tab_name(std::move(tab_name_)), fields(std::move(fields_)) {}</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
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
<div class="sbs-hunk">@@ -121,6 +121,11 @@</div>
<div class="sbs-row sbs-ctx">            tab_name(std::move(tab_name_)), fields(std::move(fields_)) {}</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">struct ViewStmt : public TreeNode {</div>
<div class="sbs-row sbs-add">    std::string name; std::shared_ptr&lt;TreeNode&gt; source; std::string sql;</div>
<div class="sbs-row sbs-add">    ViewStmt(std::string n, std::shared_ptr&lt;TreeNode&gt; s) : name(std::move(n)), source(std::move(s)) {}</div>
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
<div class="sbs-hunk">@@ -17,6 +17,8 @@</div>
<div class="sbs-row sbs-ctx">#include "common/context.h"</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">class Context;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 建表时传入的列定义。创建表时根据各列长度计算记录布局。</div>
<div class="sbs-row sbs-ctx">struct ColDef {</div>
<div class="sbs-hunk">@@ -78,6 +80,10 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 将内存中的 db_ 写入当前数据库的元数据文件。</div>
<div class="sbs-row sbs-ctx">    void flush_meta();</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 输出当前数据库的表名列表，并将结果追加到 output.txt。</div>
<div class="sbs-row sbs-ctx">    void show_tables(Context* context);</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/system/sm_manager.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -17,6 +17,8 @@</div>
<div class="sbs-row sbs-ctx">#include "common/context.h"</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">class Context;</div>
<div class="sbs-row sbs-add">namespace ast { struct TreeNode; }</div>
<div class="sbs-row sbs-add">struct ViewDefinition { std::string sql; std::vector&lt;ColMeta&gt; cols; std::shared_ptr&lt;ast::TreeNode&gt; select; };</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 建表时传入的列定义。创建表时根据各列长度计算记录布局。</div>
<div class="sbs-row sbs-ctx">struct ColDef {</div>
<div class="sbs-hunk">@@ -78,6 +80,10 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 将内存中的 db_ 写入当前数据库的元数据文件。</div>
<div class="sbs-row sbs-ctx">    void flush_meta();</div>
<div class="sbs-row sbs-add">    std::map&lt;std::string, ViewDefinition&gt; views;</div>
<div class="sbs-row sbs-add">    void load_views();</div>
<div class="sbs-row sbs-add">    void flush_views();</div>
<div class="sbs-row sbs-add">    bool view_depends_on(const std::string&amp; name) const;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 输出当前数据库的表名列表，并将结果追加到 output.txt。</div>
<div class="sbs-row sbs-ctx">    void show_tables(Context* context);</div>
</div></div>
</div>
</div>

### `src/system/sm_manager.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/system/sm_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -9,6 +9,8 @@</div>
<div class="sbs-row sbs-ctx">See the Mulan PSL v2 for more details. */</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">#include "sm_manager.h"</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">#include &lt;fcntl.h&gt;</div>
<div class="sbs-row sbs-ctx">#include &lt;sys/stat.h&gt;</div>
<div class="sbs-hunk">@@ -268,7 +270,7 @@</div>
<div class="sbs-row sbs-ctx"> * @param {Context*} context </div>
<div class="sbs-row sbs-ctx"> */</div>
<div class="sbs-row sbs-ctx">void SmManager::create_table(const std::string&amp; tab_name, const std::vector&lt;ColDef&gt;&amp; col_defs, Context* context) {</div>
<div class="sbs-row sbs-del">    if (db_.is_table(tab_name)) {</div>
<div class="sbs-row sbs-ctx">        throw TableExistsError(tab_name);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    // Create table meta</div>
<div class="sbs-hunk">@@ -305,6 +307,7 @@</div>
<div class="sbs-row sbs-ctx"> * @param {Context*} context</div>
<div class="sbs-row sbs-ctx"> */</div>
<div class="sbs-row sbs-ctx">void SmManager::drop_table(const std::string&amp; tab_name, Context* /*context*/) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    TabMeta &amp;tab = db_.get_table(tab_name);</div>
<div class="sbs-row sbs-ctx">    const std::string table_name = tab.name;</div>
<div class="sbs-row sbs-ctx">    auto table_file = fhs_.find(table_name);</div>
<div class="sbs-hunk">@@ -625,3 +628,34 @@</div>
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
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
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
<div class="sbs-hunk">@@ -9,6 +9,8 @@</div>
<div class="sbs-row sbs-ctx">See the Mulan PSL v2 for more details. */</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">#include "sm_manager.h"</div>
<div class="sbs-row sbs-add">#include "parser/ast.h"</div>
<div class="sbs-row sbs-add">#include &lt;iomanip&gt;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">#include &lt;fcntl.h&gt;</div>
<div class="sbs-row sbs-ctx">#include &lt;sys/stat.h&gt;</div>
<div class="sbs-hunk">@@ -268,7 +270,7 @@</div>
<div class="sbs-row sbs-ctx"> * @param {Context*} context </div>
<div class="sbs-row sbs-ctx"> */</div>
<div class="sbs-row sbs-ctx">void SmManager::create_table(const std::string&amp; tab_name, const std::vector&lt;ColDef&gt;&amp; col_defs, Context* context) {</div>
<div class="sbs-row sbs-add">    if (db_.is_table(tab_name) || views.count(tab_name)) {</div>
<div class="sbs-row sbs-ctx">        throw TableExistsError(tab_name);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    // Create table meta</div>
<div class="sbs-hunk">@@ -305,6 +307,7 @@</div>
<div class="sbs-row sbs-ctx"> * @param {Context*} context</div>
<div class="sbs-row sbs-ctx"> */</div>
<div class="sbs-row sbs-ctx">void SmManager::drop_table(const std::string&amp; tab_name, Context* /*context*/) {</div>
<div class="sbs-row sbs-add">    if (view_depends_on(tab_name)) throw RMDBError("A view depends on this table");</div>
<div class="sbs-row sbs-ctx">    TabMeta &amp;tab = db_.get_table(tab_name);</div>
<div class="sbs-row sbs-ctx">    const std::string table_name = tab.name;</div>
<div class="sbs-row sbs-ctx">    auto table_file = fhs_.find(table_name);</div>
<div class="sbs-hunk">@@ -625,3 +628,34 @@</div>
<div class="sbs-row sbs-ctx">    // 2. 调用已经实现的删除索引函数</div>
<div class="sbs-row sbs-ctx">    drop_index(tab_name, col_names, context);</div>
<div class="sbs-row sbs-ctx">}</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">bool SmManager::view_depends_on(const std::string&amp; name) const {</div>
<div class="sbs-row sbs-add">    for (const auto&amp; [vn, def] : views) {</div>
<div class="sbs-row sbs-add">        if (auto sel = std::dynamic_pointer_cast&lt;ast::SelectStmt&gt;(def.select))</div>
<div class="sbs-row sbs-add">            if (std::find(sel-&gt;tabs.begin(), sel-&gt;tabs.end(), name) != sel-&gt;tabs.end()) return true;</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    return false;</div>
<div class="sbs-row sbs-add">}</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">void SmManager::flush_views() {</div>
<div class="sbs-row sbs-add">    std::ofstream out(".views.meta.tmp");</div>
<div class="sbs-row sbs-add">    out &lt;&lt; views.size() &lt;&lt; '\n';</div>
<div class="sbs-row sbs-add">    for (const auto&amp; [n, d] : views) {</div>
<div class="sbs-row sbs-add">        out &lt;&lt; n &lt;&lt; '\n' &lt;&lt; std::quoted(d.sql) &lt;&lt; '\n' &lt;&lt; d.cols.size() &lt;&lt; '\n';</div>
<div class="sbs-row sbs-add">        for (const auto&amp; c : d.cols) out &lt;&lt; c &lt;&lt; '\n';</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    out.close();</div>
<div class="sbs-row sbs-add">    if (!out || ::rename(".views.meta.tmp", ".views.meta") != 0) throw RMDBError("Cannot publish view catalog");</div>
<div class="sbs-row sbs-add">}</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">void SmManager::load_views() {</div>
<div class="sbs-row sbs-add">    std::ifstream in(".views.meta"); if (!in) return;</div>
<div class="sbs-row sbs-add">    size_t count = 0, nc = 0;</div>
<div class="sbs-row sbs-add">    if (!(in &gt;&gt; count)) throw RMDBError("Invalid view catalog");</div>
<div class="sbs-row sbs-add">    for (size_t i = 0; i &lt; count; ++i) {</div>
<div class="sbs-row sbs-add">        std::string n; ViewDefinition d;</div>
<div class="sbs-row sbs-add">        if (!(in &gt;&gt; n &gt;&gt; std::quoted(d.sql) &gt;&gt; nc)) throw RMDBError("Invalid view catalog");</div>
<div class="sbs-row sbs-add">        for (size_t j = 0; j &lt; nc; ++j) { ColMeta c; if (!(in &gt;&gt; c)) throw RMDBError("Invalid view col"); d.cols.push_back(std::move(c)); }</div>
<div class="sbs-row sbs-add">        views.emplace(std::move(n), std::move(d));</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">}</div>
</div></div>
</div>
</div>

### `src/analyze/analyze.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/analyze/analyze.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -23,7 +23,7 @@</div>
<div class="sbs-row sbs-ctx">    if (auto x = std::dynamic_pointer_cast&lt;ast::SelectStmt&gt;(parse))</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 处理表名</div>
<div class="sbs-row sbs-del">        query-&gt;tables = std::move(x-&gt;tabs);</div>
<div class="sbs-row sbs-ctx">        /** TODO: 检查表是否存在 */</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // 处理target list，再target list中添加上表名，例如 a.id</div>
<div class="sbs-hunk">@@ -141,9 +141,10 @@</div>
<div class="sbs-row sbs-ctx">// 按给定表名收集各表的列元数据，供列引用解析使用。</div>
<div class="sbs-row sbs-ctx">void Analyze::get_all_cols(const std::vector&lt;std::string&gt; &amp;tab_names, std::vector&lt;ColMeta&gt; &amp;all_cols) {</div>
<div class="sbs-row sbs-ctx">    for (auto &amp;sel_tab_name : tab_names) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // 这里db_不能写成get_db(), 注意要传指针</div>
<div class="sbs-row sbs-del">        const auto &amp;sel_tab_cols = sm_manager_-&gt;db_.get_table(sel_tab_name).cols;</div>
<div class="sbs-row sbs-del">        all_cols.insert(all_cols.end(), sel_tab_cols.begin(), sel_tab_cols.end());</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">}</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -191,8 +192,8 @@</div>
<div class="sbs-row sbs-ctx">        if (!cond.is_rhs_val) {</div>
<div class="sbs-row sbs-ctx">            cond.rhs_col = check_column(all_cols, cond.rhs_col);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-del">        TabMeta &amp;lhs_tab = sm_manager_-&gt;db_.get_table(cond.lhs_col.tab_name);</div>
<div class="sbs-row sbs-del">        auto lhs_col = lhs_tab.get_col(cond.lhs_col.col_name);</div>
<div class="sbs-row sbs-ctx">        ColType lhs_type = lhs_col-&gt;type;</div>
<div class="sbs-row sbs-ctx">        ColType rhs_type;</div>
<div class="sbs-row sbs-ctx">        if (cond.is_rhs_val) {</div>
<div class="sbs-hunk">@@ -203,8 +204,8 @@</div>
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
<div class="sbs-hunk">@@ -23,7 +23,7 @@</div>
<div class="sbs-row sbs-ctx">    if (auto x = std::dynamic_pointer_cast&lt;ast::SelectStmt&gt;(parse))</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 处理表名</div>
<div class="sbs-row sbs-add">        query-&gt;tables = x-&gt;tabs;</div>
<div class="sbs-row sbs-ctx">        /** TODO: 检查表是否存在 */</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // 处理target list，再target list中添加上表名，例如 a.id</div>
<div class="sbs-hunk">@@ -141,9 +141,10 @@</div>
<div class="sbs-row sbs-ctx">// 按给定表名收集各表的列元数据，供列引用解析使用。</div>
<div class="sbs-row sbs-ctx">void Analyze::get_all_cols(const std::vector&lt;std::string&gt; &amp;tab_names, std::vector&lt;ColMeta&gt; &amp;all_cols) {</div>
<div class="sbs-row sbs-ctx">    for (auto &amp;sel_tab_name : tab_names) {</div>
<div class="sbs-row sbs-add">        auto vit = sm_manager_-&gt;views.find(sel_tab_name);</div>
<div class="sbs-row sbs-ctx">        // 这里db_不能写成get_db(), 注意要传指针</div>
<div class="sbs-row sbs-add">        const auto &amp;cols = vit == sm_manager_-&gt;views.end() ? sm_manager_-&gt;db_.get_table(sel_tab_name).cols : vit-&gt;second.cols;</div>
<div class="sbs-row sbs-add">        all_cols.insert(all_cols.end(), cols.begin(), cols.end());</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">}</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -191,8 +192,8 @@</div>
<div class="sbs-row sbs-ctx">        if (!cond.is_rhs_val) {</div>
<div class="sbs-row sbs-ctx">            cond.rhs_col = check_column(all_cols, cond.rhs_col);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-add">        auto lhs_col = std::find_if(all_cols.begin(), all_cols.end(), [ &amp;](const ColMeta&amp; c){</div>
<div class="sbs-row sbs-add">            return c.tab_name ==cond.lhs_col.tab_name&amp;&amp; c.name ==cond.lhs_col.col_name; });</div>
<div class="sbs-row sbs-ctx">        ColType lhs_type = lhs_col-&gt;type;</div>
<div class="sbs-row sbs-ctx">        ColType rhs_type;</div>
<div class="sbs-row sbs-ctx">        if (cond.is_rhs_val) {</div>
<div class="sbs-hunk">@@ -203,8 +204,8 @@</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            rhs_type = cond.rhs_val.type;</div>
<div class="sbs-row sbs-ctx">        } else {</div>
<div class="sbs-row sbs-add">            auto rhs_col = std::find_if(all_cols.begin(), all_cols.end(), [ &amp;](const ColMeta&amp; c){</div>
<div class="sbs-row sbs-add">                return c.tab_name ==cond.rhs_col.tab_name&amp;&amp; c.name ==cond.rhs_col.col_name; });</div>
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
<div class="sbs-hunk">@@ -73,7 +73,11 @@</div>
<div class="sbs-row sbs-ctx">        </div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        // 析构扫描节点并销毁保存的列、条件与索引列列表。</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        ~ScanPlan(){}</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // 以下变量同ScanExecutor中的变量</div>
<div class="sbs-row sbs-ctx">        std::string tab_name_;                     </div>
<div class="sbs-row sbs-ctx">        std::vector&lt;ColMeta&gt; cols_;                </div>
<div class="sbs-hunk">@@ -128,6 +132,12 @@</div>
<div class="sbs-row sbs-ctx">        </div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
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
<div class="sbs-hunk">@@ -73,7 +73,11 @@</div>
<div class="sbs-row sbs-ctx">        </div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        // 析构扫描节点并销毁保存的列、条件与索引列列表。</div>
<div class="sbs-row sbs-add">        ScanPlan(std::string view, std::vector&lt;ColMeta&gt; cols, std::shared_ptr&lt;Plan&gt; src, std::vector&lt;Condition&gt; preds) {</div>
<div class="sbs-row sbs-add">            tag = T_SeqScan; tab_name_ = std::move(view); cols_ = std::move(cols); source_ = std::move(src); conds_ = std::move(preds);</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-ctx">        ~ScanPlan(){}</div>
<div class="sbs-row sbs-add">        std::shared_ptr&lt;Plan&gt; source_;</div>
<div class="sbs-row sbs-ctx">        // 以下变量同ScanExecutor中的变量</div>
<div class="sbs-row sbs-ctx">        std::string tab_name_;                     </div>
<div class="sbs-row sbs-ctx">        std::vector&lt;ColMeta&gt; cols_;                </div>
<div class="sbs-hunk">@@ -128,6 +132,12 @@</div>
<div class="sbs-row sbs-ctx">        </div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">class ViewDDLPlan : public Plan {</div>
<div class="sbs-row sbs-add">public:</div>
<div class="sbs-row sbs-add">    std::shared_ptr&lt;ast::ViewStmt&gt; stmt_; std::shared_ptr&lt;Plan&gt; source_;</div>
<div class="sbs-row sbs-add">    explicit ViewDDLPlan(std::shared_ptr&lt;ast::ViewStmt&gt; s) : stmt_(std::move(s)) { tag = T_Invalid; }</div>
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
<div class="sbs-hunk">@@ -179,6 +179,12 @@</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;Plan&gt;&gt; table_scan_executors(tables.size());</div>
<div class="sbs-row sbs-ctx">    for (size_t i = 0; i &lt; tables.size(); i++) {</div>
<div class="sbs-row sbs-ctx">        auto curr_conds = pop_conds(query-&gt;conds, tables[i]);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // int index_no = get_indexNo(tables[i], curr_conds);</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;std::string&gt; index_col_names;</div>
<div class="sbs-row sbs-ctx">        bool index_exist = get_index_cols(tables[i], curr_conds, index_col_names);</div>
<div class="sbs-hunk">@@ -294,7 +300,10 @@</div>
<div class="sbs-row sbs-ctx">            if (!order-&gt;cols-&gt;tab_name.empty() &amp;&amp; table != order-&gt;cols-&gt;tab_name) {</div>
<div class="sbs-row sbs-ctx">                continue;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-del">            if (!sm_manager_-&gt;db_.get_table(table).is_col(order-&gt;cols-&gt;col_name)) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">                continue;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            if (match) {</div>
<div class="sbs-hunk">@@ -345,7 +354,15 @@</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Plan&gt; plannerRoot;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // ==================== 1. DDL 语句（表与索引结构操作） ====================</div>
<div class="sbs-row sbs-del">    if (auto x = std::dynamic_pointer_cast&lt;ast::CreateTable&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // CREATE TABLE：把语法树里的列定义逐个翻译成内部 ColDef（列名、类型、长度）</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;ColDef&gt; col_defs;</div>
<div class="sbs-row sbs-ctx">        for (auto &amp;field : x-&gt;fields) {</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/planner.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -179,6 +179,12 @@</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;Plan&gt;&gt; table_scan_executors(tables.size());</div>
<div class="sbs-row sbs-ctx">    for (size_t i = 0; i &lt; tables.size(); i++) {</div>
<div class="sbs-row sbs-ctx">        auto curr_conds = pop_conds(query-&gt;conds, tables[i]);</div>
<div class="sbs-row sbs-add">        if (auto vit = sm_manager_-&gt;views.find(tables[i]); vit != sm_manager_-&gt;views.end()) {</div>
<div class="sbs-row sbs-add">            auto sq = Analyze(sm_manager_).do_analyze(vit-&gt;second.select);</div>
<div class="sbs-row sbs-add">            auto src = std::dynamic_pointer_cast&lt;DMLPlan&gt;(do_planner(std::move(sq), nullptr));</div>
<div class="sbs-row sbs-add">            table_scan_executors[i] = std::make_shared&lt;ScanPlan&gt;(tables[i], vit-&gt;second.cols, src-&gt;subplan_, std::move(curr_conds));</div>
<div class="sbs-row sbs-add">            continue;</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-ctx">        // int index_no = get_indexNo(tables[i], curr_conds);</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;std::string&gt; index_col_names;</div>
<div class="sbs-row sbs-ctx">        bool index_exist = get_index_cols(tables[i], curr_conds, index_col_names);</div>
<div class="sbs-hunk">@@ -294,7 +300,10 @@</div>
<div class="sbs-row sbs-ctx">            if (!order-&gt;cols-&gt;tab_name.empty() &amp;&amp; table != order-&gt;cols-&gt;tab_name) {</div>
<div class="sbs-row sbs-ctx">                continue;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-add">            auto vit = sm_manager_-&gt;views.find (table);</div>
<div class="sbs-row sbs-add">            bool found = vit == sm_manager_-&gt;views.end() ?sm_manager_-&gt;db_.get_table(table).is_col(order-&gt;cols-&gt;col_name) :</div>
<div class="sbs-row sbs-add">                std::any_of(vit-&gt;second.cols.begin(), vit-&gt;second.cols.end(), [&amp;](const ColMeta&amp; c){ return c.name == order-&gt;cols-&gt;col_name; });</div>
<div class="sbs-row sbs-add">            if (!found) {</div>
<div class="sbs-row sbs-ctx">                continue;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            if (match) {</div>
<div class="sbs-hunk">@@ -345,7 +354,15 @@</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Plan&gt; plannerRoot;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // ==================== 1. DDL 语句（表与索引结构操作） ====================</div>
<div class="sbs-row sbs-add">    if (auto x = std::dynamic_pointer_cast&lt;ast::ViewStmt&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-add">        auto ddl = std::make_shared&lt;ViewDDLPlan&gt;(x);</div>
<div class="sbs-row sbs-add">        if (x-&gt;source) {</div>
<div class="sbs-row sbs-add">            if (sm_manager_-&gt;db_.is_table(x-&gt;name) || sm_manager_-&gt;views.count(x-&gt;name)) throw TableExistsError(x-&gt;name);</div>
<div class="sbs-row sbs-add">            auto sq = Analyze(sm_manager_).do_analyze(x-&gt;source);</div>
<div class="sbs-row sbs-add">            ddl-&gt;source_ = std::dynamic_pointer_cast&lt;DMLPlan&gt;(do_planner(std::move(sq), context))-&gt;subplan_;</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        plannerRoot = std::move(ddl);</div>
<div class="sbs-row sbs-add">    } else     if (auto x = std::dynamic_pointer_cast&lt;ast::CreateTable&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-ctx">        // CREATE TABLE：把语法树里的列定义逐个翻译成内部 ColDef（列名、类型、长度）</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;ColDef&gt; col_defs;</div>
<div class="sbs-row sbs-ctx">        for (auto &amp;field : x-&gt;fields) {</div>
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
<div class="sbs-hunk">@@ -62,6 +64,20 @@</div>
<div class="sbs-row sbs-ctx">    // 将查询执行计划转换成对应的算子树</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;PortalStmt&gt; start(std::shared_ptr&lt;Plan&gt; plan, Context *context)</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // 这里可以将select进行拆分，例如：一个select，带有return的select等</div>
<div class="sbs-row sbs-ctx">        if (auto x = std::dynamic_pointer_cast&lt;OtherPlan&gt;(plan)) {</div>
<div class="sbs-row sbs-ctx">            return std::make_shared&lt;PortalStmt&gt;(PORTAL_CMD_UTILITY, std::vector&lt;TabCol&gt;(), std::unique_ptr&lt;AbstractExecutor&gt;(),plan);</div>
<div class="sbs-hunk">@@ -127,6 +143,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 遍历算子树并执行算子生成执行结果</div>
<div class="sbs-row sbs-ctx">    void run(std::shared_ptr&lt;PortalStmt&gt; portal, QlManager* ql, txn_id_t *txn_id, Context *context){</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        switch(portal-&gt;tag) {</div>
<div class="sbs-row sbs-ctx">            // SELECT 的执行器树交给 QlManager 逐行取结果并输出。</div>
<div class="sbs-row sbs-ctx">            case PORTAL_ONE_SELECT:</div>
<div class="sbs-hunk">@@ -181,7 +198,12 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">        } else if (auto x = std::dynamic_pointer_cast&lt;ScanPlan&gt;(plan)) {</div>
<div class="sbs-row sbs-ctx">            // 3. 扫描计划 -&gt; 扫描算子（递归终点 / 叶子节点，直接负责从表或索引读数据）</div>
<div class="sbs-row sbs-del">            if (x-&gt;tag == T_SeqScan) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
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
<div class="sbs-hunk">@@ -16,6 +16,8 @@</div>
<div class="sbs-row sbs-ctx">#include "optimizer/plan.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_abstract.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_aggregate.h"</div>
<div class="sbs-row sbs-add">#include "execution/executor_filter.h"</div>
<div class="sbs-row sbs-add">#include "execution/executor_view.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_nestedloop_join.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_projection.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_seq_scan.h"</div>
<div class="sbs-hunk">@@ -62,6 +64,20 @@</div>
<div class="sbs-row sbs-ctx">    // 将查询执行计划转换成对应的算子树</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;PortalStmt&gt; start(std::shared_ptr&lt;Plan&gt; plan, Context *context)</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-add">        if (auto v = std::dynamic_pointer_cast&lt;ViewDDLPlan&gt;(plan)) {</div>
<div class="sbs-row sbs-add">            auto&amp; cat = sm_manager_-&gt;views; const auto&amp; name = v-&gt;stmt_-&gt;name;</div>
<div class="sbs-row sbs-add">            if (v-&gt;source_) {</div>
<div class="sbs-row sbs-add">                auto src = convert_plan_executor(v-&gt;source_, context); auto cols = src-&gt;cols();</div>
<div class="sbs-row sbs-add">                for (auto&amp; c : cols) c.tab_name = name;</div>
<div class="sbs-row sbs-add">                cat.emplace(name, ViewDefinition{v-&gt;stmt_-&gt;sql, std::move(cols), v-&gt;stmt_-&gt;source});</div>
<div class="sbs-row sbs-add">                sm_manager_-&gt;flush_views();</div>
<div class="sbs-row sbs-add">            } else {</div>
<div class="sbs-row sbs-add">                if (sm_manager_-&gt;view_depends_on(name)) throw RMDBError("Another view depends on this view");</div>
<div class="sbs-row sbs-add">                if (!cat.erase(name)) throw TableNotFoundError(name);</div>
<div class="sbs-row sbs-add">                sm_manager_-&gt;flush_views();</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            return nullptr;</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-ctx">        // 这里可以将select进行拆分，例如：一个select，带有return的select等</div>
<div class="sbs-row sbs-ctx">        if (auto x = std::dynamic_pointer_cast&lt;OtherPlan&gt;(plan)) {</div>
<div class="sbs-row sbs-ctx">            return std::make_shared&lt;PortalStmt&gt;(PORTAL_CMD_UTILITY, std::vector&lt;TabCol&gt;(), std::unique_ptr&lt;AbstractExecutor&gt;(),plan);</div>
<div class="sbs-hunk">@@ -127,6 +143,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 遍历算子树并执行算子生成执行结果</div>
<div class="sbs-row sbs-ctx">    void run(std::shared_ptr&lt;PortalStmt&gt; portal, QlManager* ql, txn_id_t *txn_id, Context *context){</div>
<div class="sbs-row sbs-add">        if (!portal) return;</div>
<div class="sbs-row sbs-ctx">        switch(portal-&gt;tag) {</div>
<div class="sbs-row sbs-ctx">            // SELECT 的执行器树交给 QlManager 逐行取结果并输出。</div>
<div class="sbs-row sbs-ctx">            case PORTAL_ONE_SELECT:</div>
<div class="sbs-hunk">@@ -181,7 +198,12 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">        } else if (auto x = std::dynamic_pointer_cast&lt;ScanPlan&gt;(plan)) {</div>
<div class="sbs-row sbs-ctx">            // 3. 扫描计划 -&gt; 扫描算子（递归终点 / 叶子节点，直接负责从表或索引读数据）</div>
<div class="sbs-row sbs-add">            if (x-&gt;source_) {</div>
<div class="sbs-row sbs-add">                auto v = std::make_unique&lt;ViewExecutor&gt;(convert_plan_executor(x-&gt;source_, context), x-&gt;tab_name_);</div>
<div class="sbs-row sbs-add">                if (x-&gt;conds_.empty()) return v;</div>
<div class="sbs-row sbs-add">                return std::make_unique&lt;FilterExecutor&gt;(std::move(v), x-&gt;conds_);</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            if(x-&gt;tag == T_SeqScan) {</div>
<div class="sbs-row sbs-ctx">                // 全表顺序扫描</div>
<div class="sbs-row sbs-ctx">                return std::make_unique&lt;SeqScanExecutor&gt;(</div>
<div class="sbs-row sbs-ctx">                    sm_manager_, x-&gt;tab_name_, x-&gt;conds_, context);</div>
</div></div>
</div>
</div>

### `src/execution/executor_filter.h` （新增文件）

<div class="sbs-diff sbs-single">
<div class="sbs-pane sbs-right">
<div class="sbs-head">新增文件 <code>src/execution/executor_filter.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -0,0 +1,29 @@</div>
<div class="sbs-row sbs-add">#pragma once</div>
<div class="sbs-row sbs-add">#include "executor_abstract.h"</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">class FilterExecutor : public AbstractExecutor {</div>
<div class="sbs-row sbs-add">    std::unique_ptr&lt;AbstractExecutor&gt; child_;</div>
<div class="sbs-row sbs-add">    std::vector&lt;Condition&gt; predicates_;</div>
<div class="sbs-row sbs-add">    std::unique_ptr&lt;RmRecord&gt; current_;</div>
<div class="sbs-row sbs-add">    void seek() {</div>
<div class="sbs-row sbs-add">        current_.reset();</div>
<div class="sbs-row sbs-add">        while (!child_-&gt;is_end()) {</div>
<div class="sbs-row sbs-add">            auto row = child_-&gt;Next();</div>
<div class="sbs-row sbs-add">            if (matches_conditions(*row, child_-&gt;cols(), predicates_)) {</div>
<div class="sbs-row sbs-add">                current_ = std::move(row); return;</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            child_-&gt;nextTuple();</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">public:</div>
<div class="sbs-row sbs-add">    FilterExecutor(std::unique_ptr&lt;AbstractExecutor&gt; c, std::vector&lt;Condition&gt; p)</div>
<div class="sbs-row sbs-add">        : child_(std::move(c)), predicates_(std::move(p)) {}</div>
<div class="sbs-row sbs-add">    void beginTuple() override { child_-&gt;beginTuple(); seek(); }</div>
<div class="sbs-row sbs-add">    void nextTuple() override { if (!is_end()) { child_-&gt;nextTuple(); seek(); } }</div>
<div class="sbs-row sbs-add">    bool is_end() const override { return !current_; }</div>
<div class="sbs-row sbs-add">    bool is_null(size_t i) const override { return child_-&gt;is_null(i); }</div>
<div class="sbs-row sbs-add">    size_t tupleLen() const override { return child_-&gt;tupleLen(); }</div>
<div class="sbs-row sbs-add">    const std::vector&lt;ColMeta&gt;&amp; cols() const override { return child_-&gt;cols(); }</div>
<div class="sbs-row sbs-add">    std::unique_ptr&lt;RmRecord&gt; Next() override { return current_ ? std::make_unique&lt;RmRecord&gt;(*current_) : nullptr; }</div>
<div class="sbs-row sbs-add">    Rid&amp; rid() override { return child_-&gt;rid(); }</div>
<div class="sbs-row sbs-add">};</div>
</div></div>
</div>
</div>

### `src/execution/executor_view.h` （新增文件）

<div class="sbs-diff sbs-single">
<div class="sbs-pane sbs-right">
<div class="sbs-head">新增文件 <code>src/execution/executor_view.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -0,0 +1,20 @@</div>
<div class="sbs-row sbs-add">#pragma once</div>
<div class="sbs-row sbs-add">#include "executor_abstract.h"</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">class ViewExecutor : public AbstractExecutor {</div>
<div class="sbs-row sbs-add">    std::unique_ptr&lt;AbstractExecutor&gt; child_;</div>
<div class="sbs-row sbs-add">    std::vector&lt;ColMeta&gt; cols_;</div>
<div class="sbs-row sbs-add">public:</div>
<div class="sbs-row sbs-add">    ViewExecutor(std::unique_ptr&lt;AbstractExecutor&gt; child, const std::string&amp; alias)</div>
<div class="sbs-row sbs-add">        : child_(std::move(child)), cols_(child_-&gt;cols()) {</div>
<div class="sbs-row sbs-add">        for (auto&amp; col : cols_) col.tab_name = alias;</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    void beginTuple() override { child_-&gt;beginTuple(); }</div>
<div class="sbs-row sbs-add">    void nextTuple() override { child_-&gt;nextTuple(); }</div>
<div class="sbs-row sbs-add">    bool is_end() const override { return child_-&gt;is_end(); }</div>
<div class="sbs-row sbs-add">    bool is_null(size_t i) const override { return child_-&gt;is_null(i); }</div>
<div class="sbs-row sbs-add">    size_t tupleLen() const override { return child_-&gt;tupleLen(); }</div>
<div class="sbs-row sbs-add">    const std::vector&lt;ColMeta&gt;&amp; cols() const override { return cols_; }</div>
<div class="sbs-row sbs-add">    std::unique_ptr&lt;RmRecord&gt; Next() override { return child_-&gt;Next(); }</div>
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
<div class="sbs-hunk">@@ -94,6 +94,10 @@</div>
<div class="sbs-row sbs-ctx">        return;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    if (dynamic_cast&lt;const ast::CreateTable*&gt;(&amp;statement) || dynamic_cast&lt;const ast::DropTable*&gt;(&amp;statement) ||</div>
<div class="sbs-row sbs-ctx">        dynamic_cast&lt;const ast::CreateIndex*&gt;(&amp;statement) || dynamic_cast&lt;const ast::DropIndex*&gt;(&amp;statement)) {</div>
<div class="sbs-row sbs-ctx">        lock_manager-&gt;lock_exclusive_on_table(txn, catalog_fd);</div>
<div class="sbs-hunk">@@ -106,7 +110,8 @@</div>
<div class="sbs-row sbs-ctx">    };</div>
<div class="sbs-row sbs-ctx">    if (const auto* query = dynamic_cast&lt;const ast::SelectStmt*&gt;(&amp;statement)) {</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; table : query-&gt;tabs) {</div>
<div class="sbs-row sbs-del">            lock_manager-&gt;lock_shared_on_table(txn, table_fd(table));</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">    } else if (const auto* insert = dynamic_cast&lt;const ast::InsertStmt*&gt;(&amp;statement)) {</div>
<div class="sbs-row sbs-ctx">        lock_manager-&gt;lock_IX_on_table(txn, table_fd(insert-&gt;tab_name));</div>
<div class="sbs-hunk">@@ -210,6 +215,7 @@</div>
<div class="sbs-row sbs-ctx">        if (parse_status == 0) {</div>
<div class="sbs-row sbs-ctx">            if (ast::parse_tree != nullptr) {</div>
<div class="sbs-row sbs-ctx">                try {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">                    lock_statement(*ast::parse_tree, context);</div>
<div class="sbs-row sbs-ctx">                    // analyze and rewrite</div>
<div class="sbs-row sbs-ctx">                    std::shared_ptr&lt;Query&gt; query = analyze-&gt;do_analyze(ast::parse_tree);</div>
<div class="sbs-hunk">@@ -406,6 +412,13 @@</div>
<div class="sbs-row sbs-ctx">        // 先打开数据库并加载元数据与文件句柄，再执行逻辑 WAL 恢复与索引重建。</div>
<div class="sbs-row sbs-ctx">        sm_manager-&gt;open_db(db_name);</div>
<div class="sbs-row sbs-ctx">        txn_manager-&gt;set_recovered_next_id(recovery-&gt;recover());</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        buffer_pool_manager-&gt;set_before_write_dirty([]() {</div>
<div class="sbs-row sbs-ctx">            log_manager-&gt;flush_log_to_disk();</div>
<div class="sbs-row sbs-ctx">        });</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/rmdb.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -94,6 +94,10 @@</div>
<div class="sbs-row sbs-ctx">        return;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">    if (dynamic_cast&lt;const ast::ViewStmt*&gt;(&amp;statement)) {</div>
<div class="sbs-row sbs-add">        if (txn-&gt;get_txn_mode()) throw RMDBError("View DDL requires an implicit transaction");</div>
<div class="sbs-row sbs-add">        lock_manager-&gt;lock_exclusive_on_table(txn, catalog_fd); return;</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">    if (dynamic_cast&lt;const ast::CreateTable*&gt;(&amp;statement) || dynamic_cast&lt;const ast::DropTable*&gt;(&amp;statement) ||</div>
<div class="sbs-row sbs-ctx">        dynamic_cast&lt;const ast::CreateIndex*&gt;(&amp;statement) || dynamic_cast&lt;const ast::DropIndex*&gt;(&amp;statement)) {</div>
<div class="sbs-row sbs-ctx">        lock_manager-&gt;lock_exclusive_on_table(txn, catalog_fd);</div>
<div class="sbs-hunk">@@ -106,7 +110,8 @@</div>
<div class="sbs-row sbs-ctx">    };</div>
<div class="sbs-row sbs-ctx">    if (const auto* query = dynamic_cast&lt;const ast::SelectStmt*&gt;(&amp;statement)) {</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; table : query-&gt;tabs) {</div>
<div class="sbs-row sbs-add">            if (auto v = sm_manager-&gt;views.find(table); v != sm_manager-&gt;views.end()) lock_statement(*v-&gt;second.select, context);</div>
<div class="sbs-row sbs-add">            else lock_manager-&gt;lock_shared_on_table(txn, table_fd(table));</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">    } else if (const auto* insert = dynamic_cast&lt;const ast::InsertStmt*&gt;(&amp;statement)) {</div>
<div class="sbs-row sbs-ctx">        lock_manager-&gt;lock_IX_on_table(txn, table_fd(insert-&gt;tab_name));</div>
<div class="sbs-hunk">@@ -210,6 +215,7 @@</div>
<div class="sbs-row sbs-ctx">        if (parse_status == 0) {</div>
<div class="sbs-row sbs-ctx">            if (ast::parse_tree != nullptr) {</div>
<div class="sbs-row sbs-ctx">                try {</div>
<div class="sbs-row sbs-add">                    if (auto v = std::dynamic_pointer_cast&lt;ast::ViewStmt&gt;(ast::parse_tree)) v-&gt;sql = data_recv;</div>
<div class="sbs-row sbs-ctx">                    lock_statement(*ast::parse_tree, context);</div>
<div class="sbs-row sbs-ctx">                    // analyze and rewrite</div>
<div class="sbs-row sbs-ctx">                    std::shared_ptr&lt;Query&gt; query = analyze-&gt;do_analyze(ast::parse_tree);</div>
<div class="sbs-hunk">@@ -406,6 +412,13 @@</div>
<div class="sbs-row sbs-ctx">        // 先打开数据库并加载元数据与文件句柄，再执行逻辑 WAL 恢复与索引重建。</div>
<div class="sbs-row sbs-ctx">        sm_manager-&gt;open_db(db_name);</div>
<div class="sbs-row sbs-ctx">        txn_manager-&gt;set_recovered_next_id(recovery-&gt;recover());</div>
<div class="sbs-row sbs-add">        sm_manager-&gt;load_views();</div>
<div class="sbs-row sbs-add">        for (auto&amp; [n, def] : sm_manager-&gt;views) {</div>
<div class="sbs-row sbs-add">            auto b = yy_scan_string(def.sql.c_str()); int rc = yyparse(); yy_delete_buffer(b);</div>
<div class="sbs-row sbs-add">            auto ddl = std::dynamic_pointer_cast&lt;ast::ViewStmt&gt;(ast::parse_tree);</div>
<div class="sbs-row sbs-add">            if (rc != 0 || !ddl || ddl-&gt;name != n || !ddl-&gt;source) throw RMDBError("Invalid stored view SQL");</div>
<div class="sbs-row sbs-add">            def.select = ddl-&gt;source;</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-ctx">        buffer_pool_manager-&gt;set_before_write_dirty([]() {</div>
<div class="sbs-row sbs-ctx">            log_manager-&gt;flush_log_to_disk();</div>
<div class="sbs-row sbs-ctx">        });</div>
</div></div>
</div>
</div>

## SQL 验证示例与输出

### 阶段 1：创建并查询视图

```sql
create table t(id int, b bigint, x float, s char(8));
insert into t values(1, 3000000000, 1.0, 'abc');
insert into t values(3, -3000000001, 3.0, 'a_c');
insert into t values(5, 0, 3.0, 'zz');
create view high as select id, s from t where id >= 3;
select id, s from high order by id;
insert into t values(7, 0, 0.0, 'new');
```

**结果核对（output.txt 增量）**

```text
--- 第 6 条 ---
| id | s |
| 3 | a_c |
| 5 | zz |
```

> **阶段说明**：正常停止（SIGINT）并刷盘退出，使用同一数据库目录重启 RMDB 后继续执行下一阶段。

### 阶段 2：重启后验证视图持久化与删除

```sql
select id, s from high order by id;
drop view high;
select * from high;
```

**结果核对（output.txt 增量）**

```text
--- 第 1 条 ---
| id | s |
| 3 | a_c |
| 5 | zz |
| 7 | new |
--- 第 3 条 ---
failure
```

> **预期失败**：以上 `select * from high;` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：69 ALTER TABLE ADD / DROP COLUMN 增删列](./69_ALTER_TABLE_ADD_DROP_COLUMN_增删列.md) | [下一篇：71 WITH 公共表表达式 CTE →](./71_WITH_公共表表达式_CTE.md)
