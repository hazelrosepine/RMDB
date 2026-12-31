# 34 DEFAULT 默认值

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：33 列级及表级 UNIQUE 约束](./33_列级及表级_UNIQUE_约束.md) | [下一篇：35 CHECK 约束 →](./35_CHECK_约束.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 3 章 · 数据类型和约束 |
| 补丁编号与难度 | `28.patch` （高频 · 中） |
| SQL 写法 | `col INT DEFAULT ...` |
| 同构变体 | 列级及表级 UNIQUE |
| 验收记录 | 7 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：指定列插入时可能省略已有字段。
- **代码变更**：建表时校验并持久化默认值字节，插入时按目标字段顺序补齐。

## 代码文件修改顺序

1. `src/parser/lex.l`。识别 `DEFAULT`，使默认值可以出现在列定义中。
2. `src/parser/yacc.y`。在列定义后读取默认字面量，并把它挂在相应的列节点上。
3. `src/parser/ast.h`。在列定义中保存可选的默认值节点，供分析阶段读取。
4. `src/analyze/analyze.h`。提供按列名存放默认值编码的查询字段，供建表计划使用。
5. `src/analyze/analyze.cpp`。建表时校验默认值的类型和宽度，指定列插入时从表元数据补齐省略字段。
6. `src/optimizer/plan.h`。让 DDL 计划携带已经编码的默认值，便于建表时直接保存。
7. `src/optimizer/planner.cpp`。把分析产生的默认值映射移交给建表计划。
8. `src/execution/execution_manager.cpp`。执行建表时，将默认值映射传入系统管理层。
9. `src/execution/executor_insert.h`。允许插入算子直接写入已经编码的默认值，使补齐字段可复用正常写入逻辑。
10. `src/system/sm_meta.h`。在表元数据中保存默认值映射，并支持其读写，使表重开后能恢复相同默认值。
11. `src/system/sm_manager.h`。扩展建表接口，让目录能够接收按列编码的默认值。
12. `src/system/sm_manager.cpp`。将传入的默认值写入新表元数据，交给目录保存。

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
<div class="sbs-row sbs-add">"DEFAULT" { return DEFAULT; /* 指定操作对象是表。 */ }</div>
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
<div class="sbs-hunk">@@ -179,6 +180,10 @@</div>
<div class="sbs-row sbs-ctx">        // 保留待插入的表名及一行的值列表。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;InsertStmt&gt;($3, $6);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    |   DELETE FROM tbName optWhereClause</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 保留目标表名和可选的筛选条件。</div>
<div class="sbs-hunk">@@ -263,6 +268,12 @@</div>
<div class="sbs-row sbs-ctx">        colName type</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;ColDef&gt;($1, $2);</div>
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
<div class="sbs-hunk">@@ -32,6 +32,7 @@</div>
<div class="sbs-row sbs-ctx">// 声明关键字记号。Flex 的规则返回这里定义的编号。</div>
<div class="sbs-row sbs-ctx">%token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY</div>
<div class="sbs-row sbs-ctx">WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY</div>
<div class="sbs-row sbs-add">%token DEFAULT</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-ctx">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -179,6 +180,10 @@</div>
<div class="sbs-row sbs-ctx">        // 保留待插入的表名及一行的值列表。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;InsertStmt&gt;($3, $6);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    |   INSERT INTO tbName '(' colNameList ')' VALUES '(' valueList ')'</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        $$ = std::make_shared&lt;InsertStmt&gt;($3, $9, $5);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">    |   DELETE FROM tbName optWhereClause</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 保留目标表名和可选的筛选条件。</div>
<div class="sbs-hunk">@@ -263,6 +268,12 @@</div>
<div class="sbs-row sbs-ctx">        colName type</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;ColDef&gt;($1, $2);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    |   colName type DEFAULT value</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        auto col = std::make_shared&lt;ColDef&gt;($1, $2);</div>
<div class="sbs-row sbs-add">        col-&gt;default_value = std::move($4);</div>
<div class="sbs-row sbs-add">        $$ = std::move(col);</div>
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
<div class="sbs-hunk">@@ -98,11 +98,14 @@</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 表字段定义的基类。建表语句将各字段统一存为 Field 指针。</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">struct Field : public TreeNode {</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// CREATE TABLE 中的一项列定义。</div>
<div class="sbs-row sbs-ctx">struct ColDef : public Field {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::string col_name;  // 新列的名称。</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;TypeLen&gt; type_len;  // 列的数据类型及存储长度。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -241,11 +244,13 @@</div>
<div class="sbs-row sbs-ctx">// INSERT 语句节点。</div>
<div class="sbs-row sbs-ctx">struct InsertStmt : public TreeNode {</div>
<div class="sbs-row sbs-ctx">    std::string tab_name;  // 接收新行的表名。</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;Value&gt;&gt; vals;  // VALUES 括号内按输入顺序排列的字面量。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保存 INSERT 的目标表名及按顺序排列的待插入值。</div>
<div class="sbs-row sbs-del">    InsertStmt(std::string tab_name_, std::vector&lt;std::shared_ptr&lt;Value&gt;&gt; vals_) :</div>
<div class="sbs-row sbs-del">            tab_name(std::move(tab_name_)), vals(std::move(vals_)) {}</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// DELETE 语句节点。</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -98,11 +98,14 @@</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 表字段定义的基类。建表语句将各字段统一存为 Field 指针。</div>
<div class="sbs-row sbs-add">struct Value;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-ctx">struct Field : public TreeNode {</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// CREATE TABLE 中的一项列定义。</div>
<div class="sbs-row sbs-ctx">struct ColDef : public Field {</div>
<div class="sbs-row sbs-add">    std::shared_ptr&lt;Value&gt; default_value;</div>
<div class="sbs-row sbs-ctx">    std::string col_name;  // 新列的名称。</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;TypeLen&gt; type_len;  // 列的数据类型及存储长度。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -241,11 +244,13 @@</div>
<div class="sbs-row sbs-ctx">// INSERT 语句节点。</div>
<div class="sbs-row sbs-ctx">struct InsertStmt : public TreeNode {</div>
<div class="sbs-row sbs-ctx">    std::string tab_name;  // 接收新行的表名。</div>
<div class="sbs-row sbs-add">    std::vector&lt;std::string&gt; col_names;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;Value&gt;&gt; vals;  // VALUES 括号内按输入顺序排列的字面量。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保存 INSERT 的目标表名及按顺序排列的待插入值。</div>
<div class="sbs-row sbs-add">    InsertStmt(std::string tab_name_, std::vector&lt;std::shared_ptr&lt;Value&gt;&gt; vals_,</div>
<div class="sbs-row sbs-add">               std::vector&lt;std::string&gt; cols = {}) :</div>
<div class="sbs-row sbs-add">            tab_name(std::move(tab_name_)), col_names(std::move(cols)), vals(std::move(vals_)) {}</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// DELETE 语句节点。</div>
</div></div>
</div>
</div>

### `src/system/sm_meta.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/system/sm_meta.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -82,6 +82,7 @@</div>
<div class="sbs-row sbs-ctx">    std::string name;                   // 表名称</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;ColMeta&gt; cols;          // 表包含的字段</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;IndexMeta&gt; indexes;     // 表上建立的索引</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 构造一个尚未填充表名和列定义的表元数据对象。</div>
<div class="sbs-row sbs-ctx">    TabMeta(){}</div>
<div class="sbs-hunk">@@ -147,6 +148,12 @@</div>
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
<div class="sbs-hunk">@@ -174,6 +181,17 @@</div>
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
<div class="sbs-row sbs-ctx">        return is;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">};</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/system/sm_meta.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -82,6 +82,7 @@</div>
<div class="sbs-row sbs-ctx">    std::string name;                   // 表名称</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;ColMeta&gt; cols;          // 表包含的字段</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;IndexMeta&gt; indexes;     // 表上建立的索引</div>
<div class="sbs-row sbs-add">    std::map&lt;std::string, std::string&gt; defaults; // 列名 -&gt; 定长默认字节</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 构造一个尚未填充表名和列定义的表元数据对象。</div>
<div class="sbs-row sbs-ctx">    TabMeta(){}</div>
<div class="sbs-hunk">@@ -147,6 +148,12 @@</div>
<div class="sbs-row sbs-ctx">        for (auto &amp;index : tab.indexes) {</div>
<div class="sbs-row sbs-ctx">            os &lt;&lt; index &lt;&lt; "\n";</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-add">        os &lt;&lt; "DEFAULTS " &lt;&lt; tab.defaults.size() &lt;&lt; "\n";</div>
<div class="sbs-row sbs-add">        for (const auto&amp; [col, bytes] : tab.defaults) {</div>
<div class="sbs-row sbs-add">            os &lt;&lt; col &lt;&lt; " " &lt;&lt; bytes.size();</div>
<div class="sbs-row sbs-add">            for (unsigned char b : bytes) os &lt;&lt; " " &lt;&lt; static_cast&lt;int&gt;(b);</div>
<div class="sbs-row sbs-add">            os &lt;&lt; "\n";</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-ctx">        return os;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -174,6 +181,17 @@</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            tab.indexes.push_back(index);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-add">        std::string marker;</div>
<div class="sbs-row sbs-add">        auto pos = is.tellg();</div>
<div class="sbs-row sbs-add">        if (is &gt;&gt; marker &amp;&amp; marker == "DEFAULTS") {</div>
<div class="sbs-row sbs-add">            size_t dn = 0; is &gt;&gt; dn;</div>
<div class="sbs-row sbs-add">            for (size_t i = 0; i &lt; dn; ++i) {</div>
<div class="sbs-row sbs-add">                std::string cname; size_t sz = 0; is &gt;&gt; cname &gt;&gt; sz;</div>
<div class="sbs-row sbs-add">                std::string bytes(sz, '\0');</div>
<div class="sbs-row sbs-add">                for (size_t j = 0; j &lt; sz; ++j) { int v = 0; is &gt;&gt; v; bytes[j] = static_cast&lt;char&gt;(v); }</div>
<div class="sbs-row sbs-add">                tab.defaults.emplace(std::move(cname), std::move(bytes));</div>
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
<div class="sbs-row sbs-add">                      const std::map&lt;std::string, std::string&gt;&amp; defaults = {});</div>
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
<div class="sbs-row sbs-add">                             const std::map&lt;std::string, std::string&gt;&amp; defaults) {</div>
<div class="sbs-row sbs-ctx">    if (db_.is_table(tab_name)) {</div>
<div class="sbs-row sbs-ctx">        throw TableExistsError(tab_name);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-hunk">@@ -276,6 +277,7 @@</div>
<div class="sbs-row sbs-ctx">    int curr_offset = 0;</div>
<div class="sbs-row sbs-ctx">    TabMeta tab;</div>
<div class="sbs-row sbs-ctx">    tab.name = tab_name;</div>
<div class="sbs-row sbs-add">    tab.defaults = defaults;</div>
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
<div class="sbs-row sbs-add">    std::map&lt;std::string, std::string&gt; column_defaults;</div>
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
<div class="sbs-hunk">@@ -94,10 +94,45 @@</div>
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
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::InsertStmt&gt;(parse)) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // 处理insert 的values值</div>
<div class="sbs-row sbs-del">        for (auto &amp;sv_val : x-&gt;vals) {</div>
<div class="sbs-row sbs-del">            query-&gt;values.push_back(convert_sv_value(sv_val));</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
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
<div class="sbs-row sbs-ctx">    } else {</div>
<div class="sbs-row sbs-ctx">        // do nothing</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/analyze/analyze.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -94,10 +94,45 @@</div>
<div class="sbs-row sbs-ctx">        //处理where条件</div>
<div class="sbs-row sbs-ctx">        get_clause(x-&gt;conds, query-&gt;conds);</div>
<div class="sbs-row sbs-ctx">        check_clause({x-&gt;tab_name}, query-&gt;conds);        </div>
<div class="sbs-row sbs-add">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::CreateTable&gt;(parse)) {</div>
<div class="sbs-row sbs-add">        static const std::map&lt;ast::SvType, ColType&gt; types = {</div>
<div class="sbs-row sbs-add">            {ast::SV_TYPE_INT, TYPE_INT}, {ast::SV_TYPE_FLOAT, TYPE_FLOAT},</div>
<div class="sbs-row sbs-add">            {ast::SV_TYPE_STRING, TYPE_STRING}, {ast::SV_TYPE_BIGINT, TYPE_BIGINT},</div>
<div class="sbs-row sbs-add">            {ast::SV_TYPE_DATETIME, TYPE_DATETIME}};</div>
<div class="sbs-row sbs-add">        for (const auto&amp; field : x-&gt;fields) {</div>
<div class="sbs-row sbs-add">            auto col = std::dynamic_pointer_cast&lt;ast::ColDef&gt;(field);</div>
<div class="sbs-row sbs-add">            if (!col || !col-&gt;default_value) continue;</div>
<div class="sbs-row sbs-add">            auto val = convert_sv_value(col-&gt;default_value);</div>
<div class="sbs-row sbs-add">            val.coerce_for_assignment(types.at(col-&gt;type_len-&gt;type));</div>
<div class="sbs-row sbs-add">            val.init_raw(col-&gt;type_len-&gt;len);</div>
<div class="sbs-row sbs-add">            query-&gt;column_defaults.emplace(col-&gt;col_name, std::string(val.raw-&gt;data, val.raw-&gt;size));</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::InsertStmt&gt;(parse)) {</div>
<div class="sbs-row sbs-add">        auto&amp; tab = sm_manager_-&gt;db_.get_table(x-&gt;tab_name);</div>
<div class="sbs-row sbs-add">        std::vector&lt;size_t&gt; order;</div>
<div class="sbs-row sbs-add">        if (x-&gt;col_names.empty()) {</div>
<div class="sbs-row sbs-add">            if (x-&gt;vals.size() != tab.cols.size()) throw InvalidValueCountError();</div>
<div class="sbs-row sbs-ctx">        // 处理insert 的values值</div>
<div class="sbs-row sbs-add">        for (size_t i = 0; i &lt; tab.cols.size(); ++i) order.push_back(i);</div>
<div class="sbs-row sbs-add">        } else {</div>
<div class="sbs-row sbs-add">            if (x-&gt;col_names.size() != x-&gt;vals.size()) throw InvalidValueCountError();</div>
<div class="sbs-row sbs-add">            for (const auto &amp;name : x-&gt;col_names) {</div>
<div class="sbs-row sbs-add">                auto it = tab.get_col(name);</div>
<div class="sbs-row sbs-add">                size_t idx = std::distance(tab.cols.begin(), it);</div>
<div class="sbs-row sbs-add">                if (std::find(order.begin(), order.end(), idx) != order.end()) throw RMDBError("Duplicate column in INSERT");</div>
<div class="sbs-row sbs-add">                order.push_back(idx);</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">            query-&gt;values.resize(tab.cols.size());</div>
<div class="sbs-row sbs-add">        for (size_t i = 0; i &lt; order.size(); ++i) query-&gt;values[order[i]] = convert_sv_value(x-&gt;vals[i]);</div>
<div class="sbs-row sbs-add">        for (size_t i = 0; i &lt; tab.cols.size(); ++i) {</div>
<div class="sbs-row sbs-add">            if (std::find(order.begin(), order.end(), i) != order.end()) continue;</div>
<div class="sbs-row sbs-add">            const auto&amp; col = tab.cols[i];</div>
<div class="sbs-row sbs-add">            auto it = tab.defaults.find(col.name);</div>
<div class="sbs-row sbs-add">            if (it == tab.defaults.end()) throw InvalidValueCountError();</div>
<div class="sbs-row sbs-add">            query-&gt;values[i].type = col.type;</div>
<div class="sbs-row sbs-add">            query-&gt;values[i].raw = std::make_shared&lt;RmRecord&gt;(col.len);</div>
<div class="sbs-row sbs-add">            std::memcpy(query-&gt;values[i].raw-&gt;data, it-&gt;second.data(), col.len);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">    } else {</div>
<div class="sbs-row sbs-ctx">        // do nothing</div>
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
<div class="sbs-row sbs-add">        std::map&lt;std::string, std::string&gt; column_defaults_;</div>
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
<div class="sbs-hunk">@@ -358,7 +358,9 @@</div>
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
<div class="sbs-hunk">@@ -358,7 +358,9 @@</div>
<div class="sbs-row sbs-ctx">                throw InternalError("Unexpected field type");</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-add">        auto tp = std::make_shared&lt;DDLPlan&gt;(T_CreateTable, x-&gt;tab_name, std::vector&lt;std::string&gt;(), col_defs);</div>
<div class="sbs-row sbs-add">        tp-&gt;column_defaults_ = std::move(query-&gt;column_defaults);</div>
<div class="sbs-row sbs-add">        plannerRoot = std::move(tp);</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::DropTable&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-ctx">        // DROP TABLE：直接打包成删表计划</div>
</div></div>
</div>
</div>

### `src/execution/executor_insert.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/executor_insert.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -44,8 +44,7 @@</div>
<div class="sbs-row sbs-ctx">        for (size_t i = 0; i &lt; values_.size(); i++) {</div>
<div class="sbs-row sbs-ctx">            auto &amp;col = tab_.cols[i];</div>
<div class="sbs-row sbs-ctx">            auto &amp;val = values_[i];</div>
<div class="sbs-row sbs-del">            val.coerce_for_assignment(col.type);</div>
<div class="sbs-row sbs-del">            val.init_raw(col.len);</div>
<div class="sbs-row sbs-ctx">            memcpy(rec.data + col.offset, val.raw-&gt;data, col.len);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        Transaction* txn = context_ == nullptr ? nullptr : context_-&gt;txn_;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/executor_insert.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -44,8 +44,7 @@</div>
<div class="sbs-row sbs-ctx">        for (size_t i = 0; i &lt; values_.size(); i++) {</div>
<div class="sbs-row sbs-ctx">            auto &amp;col = tab_.cols[i];</div>
<div class="sbs-row sbs-ctx">            auto &amp;val = values_[i];</div>
<div class="sbs-row sbs-add">            if (!val.raw) { val.coerce_for_assignment(col.type); val.init_raw(col.len); }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            memcpy(rec.data + col.offset, val.raw-&gt;data, col.len);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        Transaction* txn = context_ == nullptr ? nullptr : context_-&gt;txn_;</div>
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
<div class="sbs-row sbs-add">                sm_manager_-&gt;create_table(x-&gt;tab_name_, x-&gt;cols_, context, x-&gt;column_defaults_);</div>
<div class="sbs-row sbs-ctx">                break;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            case T_DropTable:</div>
</div></div>
</div>
</div>

## SQL 验证示例与输出

### 阶段 1：建表与默认值插入

```sql
create table ins(id int, s char(8) default 'a b', v int default 5);
insert into ins(id) values(1);
insert into ins(id, v) values(2, 6);
select id, s, v from ins order by id;
insert into ins(v) values(9);
```

**结果核对（output.txt 增量）**

```text
--- 第 4 条 ---
| id | s | v |
| 1 | a b | 5 |
| 2 | a b | 6 |
--- 第 5 条 ---
failure
```

> **阶段说明**：正常停止（SIGINT）并刷盘退出，使用同一数据库目录重启 RMDB 后继续执行下一阶段。

### 阶段 2：重启后验证默认值元数据持久化

```sql
insert into ins(id) values(3);
select s, v from ins where id = 3;
```

**结果核对（output.txt 增量）**

```text
--- 第 2 条 ---
| s | v |
| a b | 5 |
```

> **预期失败**：以上 `insert into ins(v) values(9);` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：33 列级及表级 UNIQUE 约束](./33_列级及表级_UNIQUE_约束.md) | [下一篇：35 CHECK 约束 →](./35_CHECK_约束.md)
