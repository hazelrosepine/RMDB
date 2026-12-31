# 36 AUTO_INCREMENT 自增列

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：35 CHECK 约束](./35_CHECK_约束.md) | [下一篇：37 FOREIGN KEY 外键约束 →](./37_FOREIGN_KEY_外键约束.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 3 章 · 数据类型和约束 |
| 补丁编号与难度 | `35.patch` （高频 · 难） |
| SQL 写法 | `col INT AUTO_INCREMENT` |
| 验收记录 | 9 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：生成键需要在写入时协调并保留序列值。
- **代码变更**：在目录锁保护下更新持久化高水位。约定对未指定的整型列生成键。
- **实现范围**：省略指定的整型列时自动生成。序列允许留空号，自增列不参与 UPDATE。

## 代码文件修改顺序

1. `src/rmdb.cpp`。对自增表的插入取得目录排他锁，使并发写入按顺序推进高水位。
2. `src/parser/lex.l`。识别 `AUTO_INCREMENT`，供列定义语法使用。
3. `src/parser/yacc.y`。接受列声明中的自增修饰符，并在对应列定义上设置标记。
4. `src/parser/ast.h`。在列定义语法树中保留自增标记，便于建表规划校验。
5. `src/common/common.h`。为待写入的值增加生成标记，使执行器能区分显式值与待分配值。
6. `src/analyze/analyze.cpp`。标记插入时省略的自增列，并防止 UPDATE 直接修改自增列。
7. `src/optimizer/plan.h`。在建表计划中保存自增列名，供目录在建表时登记。
8. `src/optimizer/planner.cpp`。校验每张表只声明一个 INT 或 BIGINT 自增列，并记录该列名。
9. `src/execution/execution_manager.cpp`。执行建表时将自增列名与其他列约束一并交给目录。
10. `src/execution/executor_insert.h`。在写入时分配生成键，检查整数上限，并在高水位变化时更新持久化元数据。
11. `src/system/sm_meta.h`。记录自增列名及高水位，并提供序列化与恢复逻辑，供重启后继续分配。
12. `src/system/sm_manager.h`。让目录建表接口可接收自增列配置。
13. `src/system/sm_manager.cpp`。在新表元数据中登记自增列名，使插入路径能够取得序列配置。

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
<div class="sbs-row sbs-add">"AUTO_INCREMENT" { return AUTO_INCREMENT; /* 指定操作对象是表。 */ }</div>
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
<div class="sbs-row sbs-add">%token AUTO_INCREMENT</div>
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
<div class="sbs-row sbs-add">    |   colName type AUTO_INCREMENT</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        auto col = std::make_shared&lt;ColDef&gt;($1, $2);</div>
<div class="sbs-row sbs-add">        col-&gt;auto_increment = true;</div>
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
<div class="sbs-hunk">@@ -103,6 +103,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// CREATE TABLE 中的一项列定义。</div>
<div class="sbs-row sbs-ctx">struct ColDef : public Field {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::string col_name;  // 新列的名称。</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;TypeLen&gt; type_len;  // 列的数据类型及存储长度。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -241,11 +242,13 @@</div>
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
<div class="sbs-hunk">@@ -103,6 +103,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// CREATE TABLE 中的一项列定义。</div>
<div class="sbs-row sbs-ctx">struct ColDef : public Field {</div>
<div class="sbs-row sbs-add">    bool auto_increment = false;</div>
<div class="sbs-row sbs-ctx">    std::string col_name;  // 新列的名称。</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;TypeLen&gt; type_len;  // 列的数据类型及存储长度。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -241,11 +242,13 @@</div>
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

### `src/common/common.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/common/common.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -33,6 +33,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 在字面量的 C++ 值和记录里的定长字节之间传递数据。</div>
<div class="sbs-row sbs-ctx">struct Value {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    ColType type;  // type of value</div>
<div class="sbs-row sbs-ctx">    union {</div>
<div class="sbs-row sbs-ctx">        int int_val;      // int value</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/common/common.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -33,6 +33,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 在字面量的 C++ 值和记录里的定长字节之间传递数据。</div>
<div class="sbs-row sbs-ctx">struct Value {</div>
<div class="sbs-row sbs-add">    bool generate_auto = false;</div>
<div class="sbs-row sbs-ctx">    ColType type;  // type of value</div>
<div class="sbs-row sbs-ctx">    union {</div>
<div class="sbs-row sbs-ctx">        int int_val;      // int value</div>
</div></div>
</div>
</div>

### `src/system/sm_meta.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/system/sm_meta.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -82,6 +82,8 @@</div>
<div class="sbs-row sbs-ctx">    std::string name;                   // 表名称</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;ColMeta&gt; cols;          // 表包含的字段</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;IndexMeta&gt; indexes;     // 表上建立的索引</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 构造一个尚未填充表名和列定义的表元数据对象。</div>
<div class="sbs-row sbs-ctx">    TabMeta(){}</div>
<div class="sbs-hunk">@@ -147,6 +149,9 @@</div>
<div class="sbs-row sbs-ctx">        for (auto &amp;index : tab.indexes) {</div>
<div class="sbs-row sbs-ctx">            os &lt;&lt; index &lt;&lt; "\n";</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        return os;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -174,6 +179,11 @@</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            tab.indexes.push_back(index);</div>
<div class="sbs-row sbs-ctx">        }</div>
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
<div class="sbs-hunk">@@ -82,6 +82,8 @@</div>
<div class="sbs-row sbs-ctx">    std::string name;                   // 表名称</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;ColMeta&gt; cols;          // 表包含的字段</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;IndexMeta&gt; indexes;     // 表上建立的索引</div>
<div class="sbs-row sbs-add">    std::string auto_column;</div>
<div class="sbs-row sbs-add">    std::int64_t auto_high_water = 0;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 构造一个尚未填充表名和列定义的表元数据对象。</div>
<div class="sbs-row sbs-ctx">    TabMeta(){}</div>
<div class="sbs-hunk">@@ -147,6 +149,9 @@</div>
<div class="sbs-row sbs-ctx">        for (auto &amp;index : tab.indexes) {</div>
<div class="sbs-row sbs-ctx">            os &lt;&lt; index &lt;&lt; "\n";</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-add">        if (!tab.auto_column.empty()) {</div>
<div class="sbs-row sbs-add">            os &lt;&lt; "AUTOINC " &lt;&lt; tab.auto_column &lt;&lt; " " &lt;&lt; tab.auto_high_water &lt;&lt; "\n";</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-ctx">        return os;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -174,6 +179,11 @@</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            tab.indexes.push_back(index);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-add">        std::string marker;</div>
<div class="sbs-row sbs-add">        auto pos = is.tellg();</div>
<div class="sbs-row sbs-add">        if (is &gt;&gt; marker &amp;&amp; marker == "AUTOINC") {</div>
<div class="sbs-row sbs-add">            is &gt;&gt; tab.auto_column &gt;&gt; tab.auto_high_water;</div>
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
<div class="sbs-row sbs-add">                      const std::string&amp; auto_column = {});</div>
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
<div class="sbs-row sbs-add">                             const std::string&amp; auto_column) {</div>
<div class="sbs-row sbs-ctx">    if (db_.is_table(tab_name)) {</div>
<div class="sbs-row sbs-ctx">        throw TableExistsError(tab_name);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-hunk">@@ -276,6 +277,7 @@</div>
<div class="sbs-row sbs-ctx">    int curr_offset = 0;</div>
<div class="sbs-row sbs-ctx">    TabMeta tab;</div>
<div class="sbs-row sbs-ctx">    tab.name = tab_name;</div>
<div class="sbs-row sbs-add">    tab.auto_column = auto_column;</div>
<div class="sbs-row sbs-ctx">    for (auto &amp;col_def : col_defs) {</div>
<div class="sbs-row sbs-ctx">        ColMeta col = {.tab_name = tab_name,</div>
<div class="sbs-row sbs-ctx">                       .name = col_def.name,</div>
</div></div>
</div>
</div>

### `src/analyze/analyze.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/analyze/analyze.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -77,6 +77,7 @@</div>
<div class="sbs-row sbs-ctx">        // 根据表元数据解析每条 SET 赋值，把值编码成目标字段的定长字节。</div>
<div class="sbs-row sbs-ctx">        query-&gt;set_clauses.reserve(x-&gt;set_clauses.size());</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; assignment : x-&gt;set_clauses) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            const auto column = table.get_col(assignment-&gt;col_name);</div>
<div class="sbs-row sbs-ctx">            Value value = convert_sv_value(assignment-&gt;val);</div>
<div class="sbs-row sbs-ctx">            // 浮点列接受整数字面量，例如 SET score = 0。</div>
<div class="sbs-hunk">@@ -95,9 +96,26 @@</div>
<div class="sbs-row sbs-ctx">        get_clause(x-&gt;conds, query-&gt;conds);</div>
<div class="sbs-row sbs-ctx">        check_clause({x-&gt;tab_name}, query-&gt;conds);        </div>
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
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">    } else {</div>
<div class="sbs-row sbs-ctx">        // do nothing</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/analyze/analyze.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -77,6 +77,7 @@</div>
<div class="sbs-row sbs-ctx">        // 根据表元数据解析每条 SET 赋值，把值编码成目标字段的定长字节。</div>
<div class="sbs-row sbs-ctx">        query-&gt;set_clauses.reserve(x-&gt;set_clauses.size());</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; assignment : x-&gt;set_clauses) {</div>
<div class="sbs-row sbs-add">            if (assignment-&gt;col_name == table.auto_column) throw RMDBError("Cannot update AUTO_INCREMENT column");</div>
<div class="sbs-row sbs-ctx">            const auto column = table.get_col(assignment-&gt;col_name);</div>
<div class="sbs-row sbs-ctx">            Value value = convert_sv_value(assignment-&gt;val);</div>
<div class="sbs-row sbs-ctx">            // 浮点列接受整数字面量，例如 SET score = 0。</div>
<div class="sbs-hunk">@@ -95,9 +96,26 @@</div>
<div class="sbs-row sbs-ctx">        get_clause(x-&gt;conds, query-&gt;conds);</div>
<div class="sbs-row sbs-ctx">        check_clause({x-&gt;tab_name}, query-&gt;conds);        </div>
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
<div class="sbs-row sbs-add">                size_t idx = std::distance(tab.cols.begin(), tab.get_col(name));</div>
<div class="sbs-row sbs-add">                order.push_back(idx);</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">            query-&gt;values.resize(tab.cols.size());</div>
<div class="sbs-row sbs-add">        for (size_t i = 0; i &lt; order.size(); ++i) query-&gt;values[order[i]] = convert_sv_value(x-&gt;vals[i]);</div>
<div class="sbs-row sbs-add">        for (size_t i = 0; i &lt; tab.cols.size(); ++i) {</div>
<div class="sbs-row sbs-add">            if (std::find(order.begin(), order.end(), i) != order.end()) continue;</div>
<div class="sbs-row sbs-add">            if (tab.cols[i].name != tab.auto_column) throw InvalidValueCountError();</div>
<div class="sbs-row sbs-add">            query-&gt;values[i].type = tab.cols[i].type;</div>
<div class="sbs-row sbs-add">            query-&gt;values[i].generate_auto = true;</div>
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
<div class="sbs-row sbs-add">        std::string auto_column_;</div>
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
<div class="sbs-hunk">@@ -348,17 +348,25 @@</div>
<div class="sbs-row sbs-ctx">    if (auto x = std::dynamic_pointer_cast&lt;ast::CreateTable&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-ctx">        // CREATE TABLE：把语法树里的列定义逐个翻译成内部 ColDef（列名、类型、长度）</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;ColDef&gt; col_defs;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        for (auto &amp;field : x-&gt;fields) {</div>
<div class="sbs-row sbs-ctx">            if (auto sv_col_def = std::dynamic_pointer_cast&lt;ast::ColDef&gt;(field)) {</div>
<div class="sbs-row sbs-ctx">                ColDef col_def = {.name = sv_col_def-&gt;col_name,</div>
<div class="sbs-row sbs-ctx">                                  .type = interp_sv_type(sv_col_def-&gt;type_len-&gt;type),</div>
<div class="sbs-row sbs-ctx">                                  .len = sv_col_def-&gt;type_len-&gt;len};</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">                col_defs.push_back(col_def);</div>
<div class="sbs-row sbs-ctx">            } else {</div>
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
<div class="sbs-hunk">@@ -348,17 +348,25 @@</div>
<div class="sbs-row sbs-ctx">    if (auto x = std::dynamic_pointer_cast&lt;ast::CreateTable&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-ctx">        // CREATE TABLE：把语法树里的列定义逐个翻译成内部 ColDef（列名、类型、长度）</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;ColDef&gt; col_defs;</div>
<div class="sbs-row sbs-add">        std::string auto_column;</div>
<div class="sbs-row sbs-ctx">        for (auto &amp;field : x-&gt;fields) {</div>
<div class="sbs-row sbs-ctx">            if (auto sv_col_def = std::dynamic_pointer_cast&lt;ast::ColDef&gt;(field)) {</div>
<div class="sbs-row sbs-ctx">                ColDef col_def = {.name = sv_col_def-&gt;col_name,</div>
<div class="sbs-row sbs-ctx">                                  .type = interp_sv_type(sv_col_def-&gt;type_len-&gt;type),</div>
<div class="sbs-row sbs-ctx">                                  .len = sv_col_def-&gt;type_len-&gt;len};</div>
<div class="sbs-row sbs-add">                if (sv_col_def-&gt;auto_increment) {</div>
<div class="sbs-row sbs-add">                    if (!auto_column.empty() || !is_integer_type(col_def.type))</div>
<div class="sbs-row sbs-add">                        throw RMDBError("AUTO_INCREMENT requires one INT or BIGINT column");</div>
<div class="sbs-row sbs-add">                    auto_column = col_def.name;</div>
<div class="sbs-row sbs-add">                }</div>
<div class="sbs-row sbs-ctx">                col_defs.push_back(col_def);</div>
<div class="sbs-row sbs-ctx">            } else {</div>
<div class="sbs-row sbs-ctx">                throw InternalError("Unexpected field type");</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-add">        auto tp = std::make_shared&lt;DDLPlan&gt;(T_CreateTable, x-&gt;tab_name, std::vector&lt;std::string&gt;(), col_defs);</div>
<div class="sbs-row sbs-add">        tp-&gt;auto_column_ = std::move(auto_column);</div>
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
<div class="sbs-hunk">@@ -40,12 +40,26 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 检查并编码各列值，将记录写入数据文件并为已有索引插入键值。</div>
<div class="sbs-row sbs-ctx">    std::unique_ptr&lt;RmRecord&gt; Next() override {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        RmRecord rec(fh_-&gt;get_file_hdr().record_size);</div>
<div class="sbs-row sbs-ctx">        for (size_t i = 0; i &lt; values_.size(); i++) {</div>
<div class="sbs-row sbs-ctx">            auto &amp;col = tab_.cols[i];</div>
<div class="sbs-row sbs-ctx">            auto &amp;val = values_[i];</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            val.coerce_for_assignment(col.type);</div>
<div class="sbs-row sbs-ctx">            val.init_raw(col.len);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            memcpy(rec.data + col.offset, val.raw-&gt;data, col.len);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        Transaction* txn = context_ == nullptr ? nullptr : context_-&gt;txn_;</div>
<div class="sbs-hunk">@@ -53,6 +67,7 @@</div>
<div class="sbs-row sbs-ctx">        LogManager* log_mgr = context_ == nullptr ? nullptr : context_-&gt;log_mgr_;</div>
<div class="sbs-row sbs-ctx">        sm_manager_-&gt;check_index_keys(tab_, rec.data, nullptr, txn, lock_mgr);</div>
<div class="sbs-row sbs-ctx">        // insert_record 会获取行级 X 锁并在解除页固定前写入 WAL Insert 日志。</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        rid_ = fh_-&gt;insert_record(rec.data, context_);</div>
<div class="sbs-row sbs-ctx">        if (txn != nullptr) {</div>
<div class="sbs-row sbs-ctx">            auto write = std::make_unique&lt;WriteRecord&gt;(WType::INSERT_TUPLE, tab_name_, rid_);</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/executor_insert.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -40,12 +40,26 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 检查并编码各列值，将记录写入数据文件并为已有索引插入键值。</div>
<div class="sbs-row sbs-ctx">    std::unique_ptr&lt;RmRecord&gt; Next() override {</div>
<div class="sbs-row sbs-add">        auto&amp; live = sm_manager_-&gt;db_.get_table(tab_name_);</div>
<div class="sbs-row sbs-add">        auto high_water = live.auto_high_water;</div>
<div class="sbs-row sbs-ctx">        RmRecord rec(fh_-&gt;get_file_hdr().record_size);</div>
<div class="sbs-row sbs-ctx">        for (size_t i = 0; i &lt; values_.size(); i++) {</div>
<div class="sbs-row sbs-ctx">            auto &amp;col = tab_.cols[i];</div>
<div class="sbs-row sbs-ctx">            auto &amp;val = values_[i];</div>
<div class="sbs-row sbs-add">            if (val.generate_auto) {</div>
<div class="sbs-row sbs-add">                const std::int64_t limit = col.type == TYPE_INT ? INT32_MAX : INT64_MAX;</div>
<div class="sbs-row sbs-add">                if (high_water &gt;= limit) throw BigIntOverflowError();</div>
<div class="sbs-row sbs-add">                if (col.type == TYPE_INT) val.set_int(static_cast&lt;int&gt;(high_water + 1));</div>
<div class="sbs-row sbs-add">                else val.set_bigint(high_water + 1);</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-ctx">            val.coerce_for_assignment(col.type);</div>
<div class="sbs-row sbs-ctx">            val.init_raw(col.len);</div>
<div class="sbs-row sbs-add">            if (col.name == live.auto_column) {</div>
<div class="sbs-row sbs-add">                std::int64_t key = 0;</div>
<div class="sbs-row sbs-add">                if (col.type == TYPE_INT) { int v32; std::memcpy(&amp;v32, val.raw-&gt;data, sizeof(v32)); key = v32; }</div>
<div class="sbs-row sbs-add">                else std::memcpy(&amp;key, val.raw-&gt;data, sizeof(key));</div>
<div class="sbs-row sbs-add">                high_water = std::max(high_water, key);</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-ctx">            memcpy(rec.data + col.offset, val.raw-&gt;data, col.len);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        Transaction* txn = context_ == nullptr ? nullptr : context_-&gt;txn_;</div>
<div class="sbs-hunk">@@ -53,6 +67,7 @@</div>
<div class="sbs-row sbs-ctx">        LogManager* log_mgr = context_ == nullptr ? nullptr : context_-&gt;log_mgr_;</div>
<div class="sbs-row sbs-ctx">        sm_manager_-&gt;check_index_keys(tab_, rec.data, nullptr, txn, lock_mgr);</div>
<div class="sbs-row sbs-ctx">        // insert_record 会获取行级 X 锁并在解除页固定前写入 WAL Insert 日志。</div>
<div class="sbs-row sbs-add">        if (high_water != live.auto_high_water) { live.auto_high_water = high_water; sm_manager_-&gt;flush_meta(); }</div>
<div class="sbs-row sbs-ctx">        rid_ = fh_-&gt;insert_record(rec.data, context_);</div>
<div class="sbs-row sbs-ctx">        if (txn != nullptr) {</div>
<div class="sbs-row sbs-ctx">            auto write = std::make_unique&lt;WriteRecord&gt;(WType::INSERT_TUPLE, tab_name_, rid_);</div>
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
<div class="sbs-row sbs-add">                sm_manager_-&gt;create_table(x-&gt;tab_name_, x-&gt;cols_, context, x-&gt;auto_column_);</div>
<div class="sbs-row sbs-ctx">                break;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            case T_DropTable:</div>
</div></div>
</div>
</div>

## SQL 验证示例与输出

### 阶段 1：AUTO_INCREMENT 自动递增与显式值推进

```sql
create table newids(id int auto_increment, v int);
insert into newids(v) values(10);
insert into newids(v) values(20);
insert into newids values(8, 80);
insert into newids(v) values(90);
select id, v from newids order by id;
update newids set id = 3 where id = 8;
```

**结果核对（output.txt 增量）**

```text
--- 第 6 条 ---
| id | v |
| 1 | 10 |
| 2 | 20 |
| 8 | 80 |
| 9 | 90 |
--- 第 7 条 ---
failure
```

> **阶段说明**：正常停止（SIGINT）并刷盘退出，使用同一数据库目录重启 RMDB 后继续执行下一阶段。

### 阶段 2：重启后水位线持久化

```sql
insert into newids(v) values(100);
select id from newids where v = 100;
```

**结果核对（output.txt 增量）**

```text
--- 第 2 条 ---
| id |
| 10 |
```

> **预期失败**：以上 `update newids set id = 3 where id = 8;` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：35 CHECK 约束](./35_CHECK_约束.md) | [下一篇：37 FOREIGN KEY 外键约束 →](./37_FOREIGN_KEY_外键约束.md)
