# 35 CHECK 约束

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：34 DEFAULT 默认值](./34_DEFAULT_默认值.md) | [下一篇：36 AUTO_INCREMENT 自增列 →](./36_AUTO_INCREMENT_自增列.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 3 章 · 数据类型和约束 |
| 补丁编号与难度 | `34.patch` （高频 · 中） |
| SQL 写法 | `CHECK (col > ...)` |
| 同构变体 | 列级及表级 UNIQUE |
| 验收记录 | 7 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：行修改完成后可以复用已有的字段比较逻辑。
- **代码变更**：存储表级单列字面量比较，在 INSERT 和 UPDATE 写入之前验证。
- **实现范围**：用表级 CHECK 声明字段和字面量之间的单项比较。

## 代码文件修改顺序

1. `src/parser/lex.l`。识别 `CHECK`，供表级约束语法使用。
2. `src/parser/yacc.y`。将列、比较运算符和字面量规约为一条表级检查规则。
3. `src/parser/ast.h`。定义存放检查谓词的字段节点，使它可以随建表语法树传递。
4. `src/analyze/analyze.h`。在查询分析结果中保存已绑定的检查规则，供建表规划使用。
5. `src/analyze/analyze.cpp`。按建表列定义绑定检查谓词，校验引用列和右值类型并编码规则。
6. `src/optimizer/plan.h`。扩展 DDL 计划以携带已绑定的检查规则。
7. `src/optimizer/planner.cpp`。在组装建表计划时区分约束节点与物理列定义，并将规则附到计划。
8. `src/execution/execution_manager.cpp`。执行建表时把约束规则传给目录，使后续写入能取得它们。
9. `src/execution/executor_abstract.h`。从表元数据构造可执行条件，复用已有谓词比较来校验一整行。
10. `src/execution/executor_insert.h`。在写入记录前使用待插入的完整记录检查约束。
11. `src/execution/executor_update.h`。在写入更新结果前检查候选记录，使检查读取更新后的字段值。
12. `src/system/sm_meta.h`。定义可持久化的检查规则及其元数据读写格式，使约束在重启后仍有效。
13. `src/system/sm_manager.h`。扩展建表接口，以便接收语义分析生成的规则。
14. `src/system/sm_manager.cpp`。将规则存入新表的元数据，供持久化和后续写入检查。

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
<div class="sbs-row sbs-add">"CHECK" { return CHECK; /* 指定操作对象是表。 */ }</div>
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
<div class="sbs-hunk">@@ -32,6 +32,7 @@</div>
<div class="sbs-row sbs-ctx">// 声明关键字记号。Flex 的规则返回这里定义的编号。</div>
<div class="sbs-row sbs-ctx">%token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY</div>
<div class="sbs-row sbs-ctx">WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-ctx">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -264,6 +265,10 @@</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;ColDef&gt;($1, $2);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 把列类型和存储长度组装为 TypeLen。CHAR 使用用户给出的长度。 */</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -32,6 +32,7 @@</div>
<div class="sbs-row sbs-ctx">// 声明关键字记号。Flex 的规则返回这里定义的编号。</div>
<div class="sbs-row sbs-ctx">%token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY</div>
<div class="sbs-row sbs-ctx">WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY</div>
<div class="sbs-row sbs-add">%token CHECK</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-ctx">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -264,6 +265,10 @@</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;ColDef&gt;($1, $2);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    |   CHECK '(' col op value ')'</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        $$ = std::make_shared&lt;CheckDef&gt;(std::make_shared&lt;BinaryExpr&gt;($3, $4, $5));</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 把列类型和存储长度组装为 TypeLen。CHAR 使用用户给出的长度。 */</div>
</div></div>
</div>
</div>

### `src/parser/ast.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -111,6 +111,12 @@</div>
<div class="sbs-row sbs-ctx">            col_name(std::move(col_name_)), type_len(std::move(type_len_)) {}</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">// CREATE TABLE 语句节点。</div>
<div class="sbs-row sbs-ctx">struct CreateTable : public TreeNode {</div>
<div class="sbs-row sbs-ctx">    std::string tab_name;  // 要创建的表名。</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -111,6 +111,12 @@</div>
<div class="sbs-row sbs-ctx">            col_name(std::move(col_name_)), type_len(std::move(type_len_)) {}</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">struct BinaryExpr;</div>
<div class="sbs-row sbs-add">struct CheckDef : public Field {</div>
<div class="sbs-row sbs-add">    std::shared_ptr&lt;BinaryExpr&gt; predicate;</div>
<div class="sbs-row sbs-add">    explicit CheckDef(std::shared_ptr&lt;BinaryExpr&gt; p) : predicate(std::move(p)) {}</div>
<div class="sbs-row sbs-add">};</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-ctx">// CREATE TABLE 语句节点。</div>
<div class="sbs-row sbs-ctx">struct CreateTable : public TreeNode {</div>
<div class="sbs-row sbs-ctx">    std::string tab_name;  // 要创建的表名。</div>
</div></div>
</div>
</div>

### `src/system/sm_meta.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/system/sm_meta.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -19,6 +19,13 @@</div>
<div class="sbs-row sbs-ctx">#include "errors.h"</div>
<div class="sbs-row sbs-ctx">#include "sm_defs.h"</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 字段元数据 */</div>
<div class="sbs-row sbs-ctx">struct ColMeta {</div>
<div class="sbs-row sbs-ctx">    std::string tab_name;   // 字段所属表名称</div>
<div class="sbs-hunk">@@ -82,6 +89,7 @@</div>
<div class="sbs-row sbs-ctx">    std::string name;                   // 表名称</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;ColMeta&gt; cols;          // 表包含的字段</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;IndexMeta&gt; indexes;     // 表上建立的索引</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 构造一个尚未填充表名和列定义的表元数据对象。</div>
<div class="sbs-row sbs-ctx">    TabMeta(){}</div>
<div class="sbs-hunk">@@ -147,6 +155,12 @@</div>
<div class="sbs-row sbs-ctx">        for (auto &amp;index : tab.indexes) {</div>
<div class="sbs-row sbs-ctx">            os &lt;&lt; index &lt;&lt; "\n";</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        return os;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -174,6 +188,19 @@</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            tab.indexes.push_back(index);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        return is;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">};</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/system/sm_meta.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -19,6 +19,13 @@</div>
<div class="sbs-row sbs-ctx">#include "errors.h"</div>
<div class="sbs-row sbs-ctx">#include "sm_defs.h"</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">struct CheckRule {</div>
<div class="sbs-row sbs-add">    std::string column;</div>
<div class="sbs-row sbs-add">    int op;</div>
<div class="sbs-row sbs-add">    ColType right_type;</div>
<div class="sbs-row sbs-add">    std::string right;</div>
<div class="sbs-row sbs-add">};</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 字段元数据 */</div>
<div class="sbs-row sbs-ctx">struct ColMeta {</div>
<div class="sbs-row sbs-ctx">    std::string tab_name;   // 字段所属表名称</div>
<div class="sbs-hunk">@@ -82,6 +89,7 @@</div>
<div class="sbs-row sbs-ctx">    std::string name;                   // 表名称</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;ColMeta&gt; cols;          // 表包含的字段</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;IndexMeta&gt; indexes;     // 表上建立的索引</div>
<div class="sbs-row sbs-add">    std::vector&lt;CheckRule&gt; checks;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 构造一个尚未填充表名和列定义的表元数据对象。</div>
<div class="sbs-row sbs-ctx">    TabMeta(){}</div>
<div class="sbs-hunk">@@ -147,6 +155,12 @@</div>
<div class="sbs-row sbs-ctx">        for (auto &amp;index : tab.indexes) {</div>
<div class="sbs-row sbs-ctx">            os &lt;&lt; index &lt;&lt; "\n";</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-add">        os &lt;&lt; "CHECKS " &lt;&lt; tab.checks.size() &lt;&lt; "\n";</div>
<div class="sbs-row sbs-add">        for (const auto&amp; r : tab.checks) {</div>
<div class="sbs-row sbs-add">            os &lt;&lt; r.column &lt;&lt; " " &lt;&lt; r.op &lt;&lt; " " &lt;&lt; static_cast&lt;int&gt;(r.right_type) &lt;&lt; " " &lt;&lt; r.right.size();</div>
<div class="sbs-row sbs-add">            for (unsigned char b : r.right) os &lt;&lt; " " &lt;&lt; static_cast&lt;int&gt;(b);</div>
<div class="sbs-row sbs-add">            os &lt;&lt; "\n";</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-ctx">        return os;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -174,6 +188,19 @@</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            tab.indexes.push_back(index);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-add">        std::string marker;</div>
<div class="sbs-row sbs-add">        auto pos = is.tellg();</div>
<div class="sbs-row sbs-add">        if (is &gt;&gt; marker &amp;&amp; marker == "CHECKS") {</div>
<div class="sbs-row sbs-add">            size_t cn = 0; is &gt;&gt; cn;</div>
<div class="sbs-row sbs-add">            for (size_t i = 0; i &lt; cn; ++i) {</div>
<div class="sbs-row sbs-add">                CheckRule r; int rt = 0; size_t sz = 0;</div>
<div class="sbs-row sbs-add">                is &gt;&gt; r.column &gt;&gt; r.op &gt;&gt; rt &gt;&gt; sz;</div>
<div class="sbs-row sbs-add">                r.right_type = static_cast&lt;ColType&gt;(rt);</div>
<div class="sbs-row sbs-add">                r.right.resize(sz);</div>
<div class="sbs-row sbs-add">                for (size_t j = 0; j &lt; sz; ++j) { int v = 0; is &gt;&gt; v; r.right[j] = static_cast&lt;char&gt;(v); }</div>
<div class="sbs-row sbs-add">                tab.checks.push_back(std::move(r));</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">        } else if (pos != std::streampos(-1)) { is.clear(); is.seekg(pos); }</div>
<div class="sbs-row sbs-ctx">        return is;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">};</div>
</div></div>
</div>
</div>

### `src/system/sm_manager.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/system/sm_manager.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -95,7 +95,8 @@</div>
<div class="sbs-row sbs-ctx">    void desc_table(const std::string&amp; tab_name, Context* context);</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 根据列定义计算每列的偏移量，创建并打开记录文件，然后保存表元数据。</div>
<div class="sbs-row sbs-del">    void create_table(const std::string&amp; tab_name, const std::vector&lt;ColDef&gt;&amp; col_defs, Context* context);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 删除指定表的记录文件和索引文件，并更新数据库元数据。</div>
<div class="sbs-row sbs-ctx">    void drop_table(const std::string&amp; tab_name, Context* context);</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/system/sm_manager.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -95,7 +95,8 @@</div>
<div class="sbs-row sbs-ctx">    void desc_table(const std::string&amp; tab_name, Context* context);</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 根据列定义计算每列的偏移量，创建并打开记录文件，然后保存表元数据。</div>
<div class="sbs-row sbs-add">    void create_table(const std::string&amp; tab_name, const std::vector&lt;ColDef&gt;&amp; col_defs, Context* context,</div>
<div class="sbs-row sbs-add">                      const std::vector&lt;CheckRule&gt;&amp; checks = {});</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 删除指定表的记录文件和索引文件，并更新数据库元数据。</div>
<div class="sbs-row sbs-ctx">    void drop_table(const std::string&amp; tab_name, Context* context);</div>
</div></div>
</div>
</div>

### `src/system/sm_manager.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/system/sm_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -267,7 +267,8 @@</div>
<div class="sbs-row sbs-ctx"> * @param {vector&lt;ColDef&gt;&amp;} col_defs 表的字段</div>
<div class="sbs-row sbs-ctx"> * @param {Context*} context </div>
<div class="sbs-row sbs-ctx"> */</div>
<div class="sbs-row sbs-del">void SmManager::create_table(const std::string&amp; tab_name, const std::vector&lt;ColDef&gt;&amp; col_defs, Context* context) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    if (db_.is_table(tab_name)) {</div>
<div class="sbs-row sbs-ctx">        throw TableExistsError(tab_name);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-hunk">@@ -276,6 +277,7 @@</div>
<div class="sbs-row sbs-ctx">    int curr_offset = 0;</div>
<div class="sbs-row sbs-ctx">    TabMeta tab;</div>
<div class="sbs-row sbs-ctx">    tab.name = tab_name;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    for (auto &amp;col_def : col_defs) {</div>
<div class="sbs-row sbs-ctx">        ColMeta col = {.tab_name = tab_name,</div>
<div class="sbs-row sbs-ctx">                       .name = col_def.name,</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/system/sm_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -267,7 +267,8 @@</div>
<div class="sbs-row sbs-ctx"> * @param {vector&lt;ColDef&gt;&amp;} col_defs 表的字段</div>
<div class="sbs-row sbs-ctx"> * @param {Context*} context </div>
<div class="sbs-row sbs-ctx"> */</div>
<div class="sbs-row sbs-add">void SmManager::create_table(const std::string&amp; tab_name, const std::vector&lt;ColDef&gt;&amp; col_defs, Context* context,</div>
<div class="sbs-row sbs-add">                             const std::vector&lt;CheckRule&gt;&amp; checks) {</div>
<div class="sbs-row sbs-ctx">    if (db_.is_table(tab_name)) {</div>
<div class="sbs-row sbs-ctx">        throw TableExistsError(tab_name);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-hunk">@@ -276,6 +277,7 @@</div>
<div class="sbs-row sbs-ctx">    int curr_offset = 0;</div>
<div class="sbs-row sbs-ctx">    TabMeta tab;</div>
<div class="sbs-row sbs-ctx">    tab.name = tab_name;</div>
<div class="sbs-row sbs-add">    tab.checks = checks;</div>
<div class="sbs-row sbs-ctx">    for (auto &amp;col_def : col_defs) {</div>
<div class="sbs-row sbs-ctx">        ColMeta col = {.tab_name = tab_name,</div>
<div class="sbs-row sbs-ctx">                       .name = col_def.name,</div>
</div></div>
</div>
</div>

### `src/analyze/analyze.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/analyze/analyze.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -42,6 +42,7 @@</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;SetClause&gt; set_clauses;</div>
<div class="sbs-row sbs-ctx">    //insert 的values值</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;Value&gt; values;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 构造一个空的查询分析结果，供 Analyze 填充。</div>
<div class="sbs-row sbs-ctx">    Query(){}</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/analyze/analyze.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -42,6 +42,7 @@</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;SetClause&gt; set_clauses;</div>
<div class="sbs-row sbs-ctx">    //insert 的values值</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;Value&gt; values;</div>
<div class="sbs-row sbs-add">    std::vector&lt;CheckRule&gt; checks;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 构造一个空的查询分析结果，供 Analyze 填充。</div>
<div class="sbs-row sbs-ctx">    Query(){}</div>
</div></div>
</div>
</div>

### `src/analyze/analyze.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/analyze/analyze.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -94,6 +94,32 @@</div>
<div class="sbs-row sbs-ctx">        //处理where条件</div>
<div class="sbs-row sbs-ctx">        get_clause(x-&gt;conds, query-&gt;conds);</div>
<div class="sbs-row sbs-ctx">        check_clause({x-&gt;tab_name}, query-&gt;conds);        </div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::InsertStmt&gt;(parse)) {</div>
<div class="sbs-row sbs-ctx">        // 处理insert 的values值</div>
<div class="sbs-row sbs-ctx">        for (auto &amp;sv_val : x-&gt;vals) {</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/analyze/analyze.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -94,6 +94,32 @@</div>
<div class="sbs-row sbs-ctx">        //处理where条件</div>
<div class="sbs-row sbs-ctx">        get_clause(x-&gt;conds, query-&gt;conds);</div>
<div class="sbs-row sbs-ctx">        check_clause({x-&gt;tab_name}, query-&gt;conds);        </div>
<div class="sbs-row sbs-add">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::CreateTable&gt;(parse)) {</div>
<div class="sbs-row sbs-add">        static const std::map&lt;ast::SvType, ColType&gt; types = {</div>
<div class="sbs-row sbs-add">            {ast::SV_TYPE_INT, TYPE_INT}, {ast::SV_TYPE_FLOAT, TYPE_FLOAT},</div>
<div class="sbs-row sbs-add">            {ast::SV_TYPE_STRING, TYPE_STRING}, {ast::SV_TYPE_BIGINT, TYPE_BIGINT},</div>
<div class="sbs-row sbs-add">            {ast::SV_TYPE_DATETIME, TYPE_DATETIME}};</div>
<div class="sbs-row sbs-add">        std::vector&lt;ColMeta&gt; schema;</div>
<div class="sbs-row sbs-add">        for (const auto&amp; field : x-&gt;fields) {</div>
<div class="sbs-row sbs-add">            if (auto col = std::dynamic_pointer_cast&lt;ast::ColDef&gt;(field)) {</div>
<div class="sbs-row sbs-add">                schema.push_back({x-&gt;tab_name, col-&gt;col_name, types.at(col-&gt;type_len-&gt;type), col-&gt;type_len-&gt;len, 0, false});</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        for (const auto&amp; field : x-&gt;fields) {</div>
<div class="sbs-row sbs-add">            auto chk = std::dynamic_pointer_cast&lt;ast::CheckDef&gt;(field);</div>
<div class="sbs-row sbs-add">            if (!chk) continue;</div>
<div class="sbs-row sbs-add">            auto col = check_column(schema, {chk-&gt;predicate-&gt;lhs-&gt;tab_name, chk-&gt;predicate-&gt;lhs-&gt;col_name});</div>
<div class="sbs-row sbs-add">            auto meta = std::find_if(schema.begin(), schema.end(), [&amp;](const ColMeta&amp; c){ return c.name == col.col_name; });</div>
<div class="sbs-row sbs-add">            auto rhs = convert_sv_value(std::dynamic_pointer_cast&lt;ast::Value&gt;(chk-&gt;predicate-&gt;rhs));</div>
<div class="sbs-row sbs-add">            if ((meta-&gt;type == TYPE_DATETIME &amp;&amp; rhs.type == TYPE_STRING) || (meta-&gt;type == TYPE_BIGINT &amp;&amp; rhs.type == TYPE_INT))</div>
<div class="sbs-row sbs-add">                rhs.coerce_for_assignment(meta-&gt;type);</div>
<div class="sbs-row sbs-add">            if (meta-&gt;type != rhs.type &amp;&amp; !(is_integer_type(meta-&gt;type) &amp;&amp; is_integer_type(rhs.type)) &amp;&amp;</div>
<div class="sbs-row sbs-add">                !(meta-&gt;type == TYPE_INT &amp;&amp; rhs.type == TYPE_FLOAT) &amp;&amp; !(meta-&gt;type == TYPE_FLOAT &amp;&amp; rhs.type == TYPE_INT))</div>
<div class="sbs-row sbs-add">                throw IncompatibleTypeError(coltype2str(meta-&gt;type), coltype2str(rhs.type));</div>
<div class="sbs-row sbs-add">            int rlen = rhs.type == TYPE_INT ? sizeof(int) : rhs.type == TYPE_BIGINT ? sizeof(std::int64_t) : rhs.type == TYPE_FLOAT ? sizeof(float) : meta-&gt;len;</div>
<div class="sbs-row sbs-add">            rhs.init_raw(rlen);</div>
<div class="sbs-row sbs-add">            query-&gt;checks.push_back({col.col_name, static_cast&lt;int&gt;(convert_sv_comp_op(chk-&gt;predicate-&gt;op)), rhs.type, std::string(rhs.raw-&gt;data, rhs.raw-&gt;size)});</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::InsertStmt&gt;(parse)) {</div>
<div class="sbs-row sbs-ctx">        // 处理insert 的values值</div>
<div class="sbs-row sbs-ctx">        for (auto &amp;sv_val : x-&gt;vals) {</div>
</div></div>
</div>
</div>

### `src/optimizer/plan.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/optimizer/plan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -196,6 +196,7 @@</div>
<div class="sbs-row sbs-ctx">        ~DDLPlan(){}</div>
<div class="sbs-row sbs-ctx">        std::string tab_name_;</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;std::string&gt; tab_col_names_;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;ColDef&gt; cols_;</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/plan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -196,6 +196,7 @@</div>
<div class="sbs-row sbs-ctx">        ~DDLPlan(){}</div>
<div class="sbs-row sbs-ctx">        std::string tab_name_;</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;std::string&gt; tab_col_names_;</div>
<div class="sbs-row sbs-add">        std::vector&lt;CheckRule&gt; checks_;</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;ColDef&gt; cols_;</div>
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
<div class="sbs-hunk">@@ -354,11 +354,13 @@</div>
<div class="sbs-row sbs-ctx">                                  .type = interp_sv_type(sv_col_def-&gt;type_len-&gt;type),</div>
<div class="sbs-row sbs-ctx">                                  .len = sv_col_def-&gt;type_len-&gt;len};</div>
<div class="sbs-row sbs-ctx">                col_defs.push_back(col_def);</div>
<div class="sbs-row sbs-del">            } else {</div>
<div class="sbs-row sbs-ctx">                throw InternalError("Unexpected field type");</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-del">        plannerRoot = std::make_shared&lt;DDLPlan&gt;(T_CreateTable, x-&gt;tab_name, std::vector&lt;std::string&gt;(), col_defs);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::DropTable&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-ctx">        // DROP TABLE：直接打包成删表计划</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/planner.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -354,11 +354,13 @@</div>
<div class="sbs-row sbs-ctx">                                  .type = interp_sv_type(sv_col_def-&gt;type_len-&gt;type),</div>
<div class="sbs-row sbs-ctx">                                  .len = sv_col_def-&gt;type_len-&gt;len};</div>
<div class="sbs-row sbs-ctx">                col_defs.push_back(col_def);</div>
<div class="sbs-row sbs-add">            } else if (!std::dynamic_pointer_cast&lt;ast::CheckDef&gt;(field)) {</div>
<div class="sbs-row sbs-ctx">                throw InternalError("Unexpected field type");</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-add">        auto tp = std::make_shared&lt;DDLPlan&gt;(T_CreateTable, x-&gt;tab_name, std::vector&lt;std::string&gt;(), col_defs);</div>
<div class="sbs-row sbs-add">        tp-&gt;checks_ = std::move(query-&gt;checks);</div>
<div class="sbs-row sbs-add">        plannerRoot = std::move(tp);</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::DropTable&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-ctx">        // DROP TABLE：直接打包成删表计划</div>
</div></div>
</div>
</div>

### `src/execution/executor_abstract.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/executor_abstract.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -70,6 +70,15 @@</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">   protected:</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 顺序扫描和连接共用条件判断。记录必须满足所有与 AND 对应的条件。</div>
<div class="sbs-row sbs-ctx">    bool matches_conditions(const RmRecord&amp; record, const std::vector&lt;ColMeta&gt;&amp; columns,</div>
<div class="sbs-row sbs-ctx">                            const std::vector&lt;Condition&gt;&amp; conditions) {</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/executor_abstract.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -70,6 +70,15 @@</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">   protected:</div>
<div class="sbs-row sbs-add">    void enforce_checks(const TabMeta&amp; table, const RmRecord&amp; row) {</div>
<div class="sbs-row sbs-add">        for (const auto&amp; rule : table.checks) {</div>
<div class="sbs-row sbs-add">            Condition c{}; c.lhs_col = {table.name, rule.column}; c.op = static_cast&lt;CompOp&gt;(rule.op);</div>
<div class="sbs-row sbs-add">            c.is_rhs_val = true; c.rhs_val.type = rule.right_type;</div>
<div class="sbs-row sbs-add">            c.rhs_val.raw = std::make_shared&lt;RmRecord&gt;(rule.right.size());</div>
<div class="sbs-row sbs-add">            std::memcpy(c.rhs_val.raw-&gt;data, rule.right.data(), rule.right.size());</div>
<div class="sbs-row sbs-add">            if (!matches_conditions(row, table.cols, {c})) throw RMDBError("CHECK failed on " + rule.column);</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">    // 顺序扫描和连接共用条件判断。记录必须满足所有与 AND 对应的条件。</div>
<div class="sbs-row sbs-ctx">    bool matches_conditions(const RmRecord&amp; record, const std::vector&lt;ColMeta&gt;&amp; columns,</div>
<div class="sbs-row sbs-ctx">                            const std::vector&lt;Condition&gt;&amp; conditions) {</div>
</div></div>
</div>
</div>

### `src/execution/executor_insert.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/executor_insert.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -48,6 +48,7 @@</div>
<div class="sbs-row sbs-ctx">            val.init_raw(col.len);</div>
<div class="sbs-row sbs-ctx">            memcpy(rec.data + col.offset, val.raw-&gt;data, col.len);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        Transaction* txn = context_ == nullptr ? nullptr : context_-&gt;txn_;</div>
<div class="sbs-row sbs-ctx">        LockManager* lock_mgr = context_ == nullptr ? nullptr : context_-&gt;lock_mgr_;</div>
<div class="sbs-row sbs-ctx">        LogManager* log_mgr = context_ == nullptr ? nullptr : context_-&gt;log_mgr_;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/executor_insert.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -48,6 +48,7 @@</div>
<div class="sbs-row sbs-ctx">            val.init_raw(col.len);</div>
<div class="sbs-row sbs-ctx">            memcpy(rec.data + col.offset, val.raw-&gt;data, col.len);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-add">        enforce_checks(tab_, rec);</div>
<div class="sbs-row sbs-ctx">        Transaction* txn = context_ == nullptr ? nullptr : context_-&gt;txn_;</div>
<div class="sbs-row sbs-ctx">        LockManager* lock_mgr = context_ == nullptr ? nullptr : context_-&gt;lock_mgr_;</div>
<div class="sbs-row sbs-ctx">        LogManager* log_mgr = context_ == nullptr ? nullptr : context_-&gt;log_mgr_;</div>
</div></div>
</div>
</div>

### `src/execution/executor_update.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/executor_update.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -71,6 +71,7 @@</div>
<div class="sbs-row sbs-ctx">                const auto col = tab_.get_col(assignment.lhs.col_name);</div>
<div class="sbs-row sbs-ctx">                std::memcpy(after.data + col-&gt;offset, assignment.rhs.raw-&gt;data, col-&gt;len);</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            sm_manager_-&gt;check_index_keys(tab_, after.data, &amp;rid, txn, lock_mgr);</div>
<div class="sbs-row sbs-ctx">            for (size_t i = 0; i &lt; tab_.indexes.size(); ++i) {</div>
<div class="sbs-row sbs-ctx">                if (!statement_keys[i].insert(SmManager::index_key(tab_.indexes[i], after.data)).second) {</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/executor_update.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -71,6 +71,7 @@</div>
<div class="sbs-row sbs-ctx">                const auto col = tab_.get_col(assignment.lhs.col_name);</div>
<div class="sbs-row sbs-ctx">                std::memcpy(after.data + col-&gt;offset, assignment.rhs.raw-&gt;data, col-&gt;len);</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-add">            enforce_checks(tab_, after);</div>
<div class="sbs-row sbs-ctx">            sm_manager_-&gt;check_index_keys(tab_, after.data, &amp;rid, txn, lock_mgr);</div>
<div class="sbs-row sbs-ctx">            for (size_t i = 0; i &lt; tab_.indexes.size(); ++i) {</div>
<div class="sbs-row sbs-ctx">                if (!statement_keys[i].insert(SmManager::index_key(tab_.indexes[i], after.data)).second) {</div>
</div></div>
</div>
</div>

### `src/execution/execution_manager.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/execution_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -52,7 +52,7 @@</div>
<div class="sbs-row sbs-ctx">        switch(x-&gt;tag) {</div>
<div class="sbs-row sbs-ctx">            case T_CreateTable:</div>
<div class="sbs-row sbs-ctx">            {</div>
<div class="sbs-row sbs-del">                sm_manager_-&gt;create_table(x-&gt;tab_name_, x-&gt;cols_, context);</div>
<div class="sbs-row sbs-ctx">                break;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            case T_DropTable:</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/execution_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -52,7 +52,7 @@</div>
<div class="sbs-row sbs-ctx">        switch(x-&gt;tag) {</div>
<div class="sbs-row sbs-ctx">            case T_CreateTable:</div>
<div class="sbs-row sbs-ctx">            {</div>
<div class="sbs-row sbs-add">                sm_manager_-&gt;create_table(x-&gt;tab_name_, x-&gt;cols_, context, x-&gt;checks_);</div>
<div class="sbs-row sbs-ctx">                break;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            case T_DropTable:</div>
</div></div>
</div>
</div>

## SQL 验证示例与输出

### 阶段 1：建表与 CHECK 校验

```sql
create table guarded(id int, v int, check(v >= 0));
insert into guarded values(1, 5);
insert into guarded values(2, -1);
update guarded set v = -1;
select v from guarded;
```

**结果核对（output.txt 增量）**

```text
--- 第 3 条 ---
failure
--- 第 4 条 ---
failure
--- 第 5 条 ---
| v |
| 5 |
```

> **阶段说明**：正常停止（SIGINT）并刷盘退出，使用同一数据库目录重启 RMDB 后继续执行下一阶段。

### 阶段 2：重启后 CHECK 仍生效

```sql
insert into guarded values(2, -1);
select count(*) from guarded;
```

**结果核对（output.txt 增量）**

```text
--- 第 1 条 ---
failure
--- 第 2 条 ---
| COUNT(*) |
| 1 |
```

> **预期失败**：以上 `insert into guarded values(2, -1);`、`update guarded set v = -1;`、`insert into guarded values(2, -1);` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：34 DEFAULT 默认值](./34_DEFAULT_默认值.md) | [下一篇：36 AUTO_INCREMENT 自增列 →](./36_AUTO_INCREMENT_自增列.md)
