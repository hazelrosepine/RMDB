# 37 FOREIGN KEY 外键约束

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：36 AUTO_INCREMENT 自增列](./36_AUTO_INCREMENT_自增列.md) | [下一篇：38 TINYINT 与 SMALLINT 短整型 →](./38_TINYINT_与_SMALLINT_短整型.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 3 章 · 数据类型和约束 |
| 补丁编号与难度 | `60.patch` （中频 · 难） |
| SQL 写法 | `FOREIGN KEY (c) REFERENCES p(k)` |
| 同构变体 | PRIMARY KEY / CHECK |
| 验收记录 | 14 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：参照完整性要求子表写入时校验父键存在，父表删除/改键/删表时阻止破坏引用。
- **代码变更**：在 TabMeta 持久化 ForeignKeyMeta 列表，在 INSERT/UPDATE/DELETE 与 DROP TABLE 路径执行扫描校验。
- **实现范围**：已独立于基线实现并验收（支持列级与表级声明）。

## 代码文件修改顺序

1. `src/parser/lex.l`。在词法分析中识别新增关键字或操作符记号。
2. `src/parser/yacc.y`。在语法规则中接纳新语句或子句并构造 AST 节点。
3. `src/parser/ast.h`。扩充语法树节点、枚举或语义值字段。
4. `src/system/sm_meta.h`。扩充元数据字段及其 db.meta 序列化逻辑。
5. `src/system/sm_manager.h`。声明新增的系统管理接口或内存状态。
6. `src/system/sm_manager.cpp`。实现建表、删表、索引、元数据或 DDL 管理逻辑。
7. `src/optimizer/plan.h`。新增计划节点标签与 Plan 子类。
8. `src/optimizer/planner.cpp`。将 Query 转化为对应的扫描、过滤、连接、排序或 DDL 计划。
9. `src/execution/executor_insert.h`。在插入路径执行值编码、空值或约束检查。
10. `src/execution/executor_update.h`。在更新路径执行值写入、空值或约束检查。
11. `src/execution/executor_delete.h`。在删除路径执行级联/约束检查。
12. `src/execution/execution_manager.cpp`。分派新增 DDL/工具命令或调整结果输出。

## 完整代码 Diff

### `src/parser/lex.l`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -107,6 +107,9 @@</div>
<div class="sbs-row sbs-ctx">"CHAR" { return CHAR; /* 指定长度的字符列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"FLOAT" { return FLOAT; /* 浮点列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"INDEX" { return INDEX; /* 指定操作对象是索引。 */ }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">"AND" { return AND; /* 连接多个比较条件。 */ }</div>
<div class="sbs-row sbs-ctx">"JOIN" {return JOIN; /* 引入另一张参与查询的表。 */}</div>
<div class="sbs-row sbs-ctx">"EXIT" { return EXIT; /* 退出命令。 */ }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -107,6 +107,9 @@</div>
<div class="sbs-row sbs-ctx">"CHAR" { return CHAR; /* 指定长度的字符列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"FLOAT" { return FLOAT; /* 浮点列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"INDEX" { return INDEX; /* 指定操作对象是索引。 */ }</div>
<div class="sbs-row sbs-add">"FOREIGN" { return FOREIGN; }</div>
<div class="sbs-row sbs-add">"KEY" { return KEY; }</div>
<div class="sbs-row sbs-add">"REFERENCES" { return REFERENCES; }</div>
<div class="sbs-row sbs-ctx">"AND" { return AND; /* 连接多个比较条件。 */ }</div>
<div class="sbs-row sbs-ctx">"JOIN" {return JOIN; /* 引入另一张参与查询的表。 */}</div>
<div class="sbs-row sbs-ctx">"EXIT" { return EXIT; /* 退出命令。 */ }</div>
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
<div class="sbs-hunk">@@ -264,6 +264,14 @@</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;ColDef&gt;($1, $2);</div>
<div class="sbs-row sbs-ctx">    }</div>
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
<div class="sbs-row sbs-ctx">/* 把列类型和存储长度组装为 TypeLen。CHAR 使用用户给出的长度。 */</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -33,7 +33,7 @@</div>
<div class="sbs-row sbs-ctx">%token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY</div>
<div class="sbs-row sbs-ctx">WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-add">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT FOREIGN KEY REFERENCES</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。</div>
<div class="sbs-row sbs-ctx">%token &lt;sv_str&gt; IDENTIFIER VALUE_STRING</div>
<div class="sbs-hunk">@@ -264,6 +264,14 @@</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;ColDef&gt;($1, $2);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    |   colName type REFERENCES tbName '(' colName ')'</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        $$ = std::make_shared&lt;ColDef&gt;($1, $2, $4, $6);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    |   FOREIGN KEY '(' colName ')' REFERENCES tbName '(' colName ')'</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        $$ = std::make_shared&lt;ForeignKeyDef&gt;($4, $7, $9);</div>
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
<div class="sbs-hunk">@@ -105,10 +105,23 @@</div>
<div class="sbs-row sbs-ctx">struct ColDef : public Field {</div>
<div class="sbs-row sbs-ctx">    std::string col_name;  // 新列的名称。</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;TypeLen&gt; type_len;  // 列的数据类型及存储长度。</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保存列名及其类型定义，供建表节点使用。</div>
<div class="sbs-row sbs-del">    ColDef(std::string col_name_, std::shared_ptr&lt;TypeLen&gt; type_len_) :</div>
<div class="sbs-row sbs-del">            col_name(std::move(col_name_)), type_len(std::move(type_len_)) {}</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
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
<div class="sbs-row sbs-ctx">// CREATE TABLE 语句节点。</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -105,10 +105,23 @@</div>
<div class="sbs-row sbs-ctx">struct ColDef : public Field {</div>
<div class="sbs-row sbs-ctx">    std::string col_name;  // 新列的名称。</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;TypeLen&gt; type_len;  // 列的数据类型及存储长度。</div>
<div class="sbs-row sbs-add">    std::string ref_tab;</div>
<div class="sbs-row sbs-add">    std::string ref_col;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保存列名及其类型定义，供建表节点使用。</div>
<div class="sbs-row sbs-add">    ColDef(std::string col_name_, std::shared_ptr&lt;TypeLen&gt; type_len_,</div>
<div class="sbs-row sbs-add">           std::string ref_tab_ = {}, std::string ref_col_ = {}) :</div>
<div class="sbs-row sbs-add">            col_name(std::move(col_name_)), type_len(std::move(type_len_)),</div>
<div class="sbs-row sbs-add">            ref_tab(std::move(ref_tab_)), ref_col(std::move(ref_col_)) {}</div>
<div class="sbs-row sbs-add">};</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">struct ForeignKeyDef : public Field {</div>
<div class="sbs-row sbs-add">    std::string col_name;</div>
<div class="sbs-row sbs-add">    std::string ref_tab;</div>
<div class="sbs-row sbs-add">    std::string ref_col;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    ForeignKeyDef(std::string col_name_, std::string ref_tab_, std::string ref_col_) :</div>
<div class="sbs-row sbs-add">            col_name(std::move(col_name_)), ref_tab(std::move(ref_tab_)), ref_col(std::move(ref_col_)) {}</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// CREATE TABLE 语句节点。</div>
</div></div>
</div>
</div>

### `src/system/sm_meta.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/system/sm_meta.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -77,11 +77,26 @@</div>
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
<div class="sbs-row sbs-ctx">/* 表元数据 */</div>
<div class="sbs-row sbs-ctx">struct TabMeta {</div>
<div class="sbs-row sbs-ctx">    std::string name;                   // 表名称</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;ColMeta&gt; cols;          // 表包含的字段</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;IndexMeta&gt; indexes;     // 表上建立的索引</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 构造一个尚未填充表名和列定义的表元数据对象。</div>
<div class="sbs-row sbs-ctx">    TabMeta(){}</div>
<div class="sbs-hunk">@@ -147,6 +162,10 @@</div>
<div class="sbs-row sbs-ctx">        for (auto &amp;index : tab.indexes) {</div>
<div class="sbs-row sbs-ctx">            os &lt;&lt; index &lt;&lt; "\n";</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        return os;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -174,6 +193,15 @@</div>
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
<div class="sbs-row sbs-ctx">        return is;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-hunk">@@ -199,6 +227,8 @@</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    /* 获取指定名称表的元数据 */</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    TabMeta &amp;get_table(const std::string &amp;tab_name) {</div>
<div class="sbs-row sbs-ctx">        auto pos = tabs_.find(tab_name);</div>
<div class="sbs-row sbs-ctx">        if (pos == tabs_.end()) {</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/system/sm_meta.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -77,11 +77,26 @@</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">/* 外键元数据 */</div>
<div class="sbs-row sbs-add">struct ForeignKeyMeta {</div>
<div class="sbs-row sbs-add">    std::string col_name;</div>
<div class="sbs-row sbs-add">    std::string ref_tab;</div>
<div class="sbs-row sbs-add">    std::string ref_col;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    friend std::ostream &amp;operator&lt;&lt;(std::ostream &amp;os, const ForeignKeyMeta &amp;fk) {</div>
<div class="sbs-row sbs-add">        return os &lt;&lt; fk.col_name &lt;&lt; ' ' &lt;&lt; fk.ref_tab &lt;&lt; ' ' &lt;&lt; fk.ref_col;</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    friend std::istream &amp;operator&gt;&gt;(std::istream &amp;is, ForeignKeyMeta &amp;fk) {</div>
<div class="sbs-row sbs-add">        return is &gt;&gt; fk.col_name &gt;&gt; fk.ref_tab &gt;&gt; fk.ref_col;</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">};</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 表元数据 */</div>
<div class="sbs-row sbs-ctx">struct TabMeta {</div>
<div class="sbs-row sbs-ctx">    std::string name;                   // 表名称</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;ColMeta&gt; cols;          // 表包含的字段</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;IndexMeta&gt; indexes;     // 表上建立的索引</div>
<div class="sbs-row sbs-add">    std::vector&lt;ForeignKeyMeta&gt; foreign_keys;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 构造一个尚未填充表名和列定义的表元数据对象。</div>
<div class="sbs-row sbs-ctx">    TabMeta(){}</div>
<div class="sbs-hunk">@@ -147,6 +162,10 @@</div>
<div class="sbs-row sbs-ctx">        for (auto &amp;index : tab.indexes) {</div>
<div class="sbs-row sbs-ctx">            os &lt;&lt; index &lt;&lt; "\n";</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-add">        os &lt;&lt; tab.foreign_keys.size() &lt;&lt; "\n";</div>
<div class="sbs-row sbs-add">        for (auto &amp;fk : tab.foreign_keys) {</div>
<div class="sbs-row sbs-add">            os &lt;&lt; fk &lt;&lt; "\n";</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-ctx">        return os;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -174,6 +193,15 @@</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            tab.indexes.push_back(index);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-add">        if (is &gt;&gt; n) {</div>
<div class="sbs-row sbs-add">            for (size_t i = 0; i &lt; n; ++i) {</div>
<div class="sbs-row sbs-add">                ForeignKeyMeta fk;</div>
<div class="sbs-row sbs-add">                if (!(is &gt;&gt; fk)) {</div>
<div class="sbs-row sbs-add">                    return is;</div>
<div class="sbs-row sbs-add">                }</div>
<div class="sbs-row sbs-add">                tab.foreign_keys.push_back(fk);</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-ctx">        return is;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-hunk">@@ -199,6 +227,8 @@</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    /* 获取指定名称表的元数据 */</div>
<div class="sbs-row sbs-add">    const std::map&lt;std::string, TabMeta&gt; &amp;all_tables() const { return tabs_; }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-ctx">    TabMeta &amp;get_table(const std::string &amp;tab_name) {</div>
<div class="sbs-row sbs-ctx">        auto pos = tabs_.find(tab_name);</div>
<div class="sbs-row sbs-ctx">        if (pos == tabs_.end()) {</div>
</div></div>
</div>
</div>

### `src/system/sm_manager.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/system/sm_manager.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -94,8 +94,13 @@</div>
<div class="sbs-row sbs-ctx">    // 通过 context 输出指定表的字段名、类型和索引标记。</div>
<div class="sbs-row sbs-ctx">    void desc_table(const std::string&amp; tab_name, Context* context);</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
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
<div class="sbs-hunk">@@ -94,8 +94,13 @@</div>
<div class="sbs-row sbs-ctx">    // 通过 context 输出指定表的字段名、类型和索引标记。</div>
<div class="sbs-row sbs-ctx">    void desc_table(const std::string&amp; tab_name, Context* context);</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">    void check_foreign_keys_on_write(const TabMeta&amp; table, const char* record, Context* context);</div>
<div class="sbs-row sbs-add">    void check_foreign_keys_on_parent_change(const std::string&amp; parent_tab, const char* old_record,</div>
<div class="sbs-row sbs-add">                                             const char* new_record, Context* context);</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 根据列定义计算每列的偏移量，创建并打开记录文件，然后保存表元数据。</div>
<div class="sbs-row sbs-add">    void create_table(const std::string&amp; tab_name, const std::vector&lt;ColDef&gt;&amp; col_defs, Context* context,</div>
<div class="sbs-row sbs-add">                      const std::vector&lt;ForeignKeyMeta&gt;&amp; fks = {});</div>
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
<div class="sbs-hunk">@@ -286,6 +287,16 @@</div>
<div class="sbs-row sbs-ctx">        curr_offset += col_def.len;</div>
<div class="sbs-row sbs-ctx">        tab.cols.push_back(col);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // Create &amp; open record file</div>
<div class="sbs-row sbs-ctx">    int record_size = curr_offset;  // record_size就是col meta所占的大小（表的元数据也是以记录的形式进行存储的）</div>
<div class="sbs-row sbs-ctx">    if (context != nullptr &amp;&amp; context-&gt;log_mgr_ != nullptr) {</div>
<div class="sbs-hunk">@@ -304,8 +315,63 @@</div>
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
<div class="sbs-row sbs-ctx">void SmManager::drop_table(const std::string&amp; tab_name, Context* /*context*/) {</div>
<div class="sbs-row sbs-ctx">    TabMeta &amp;tab = db_.get_table(tab_name);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    const std::string table_name = tab.name;</div>
<div class="sbs-row sbs-ctx">    auto table_file = fhs_.find(table_name);</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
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
<div class="sbs-row sbs-add">                             const std::vector&lt;ForeignKeyMeta&gt;&amp; fks) {</div>
<div class="sbs-row sbs-ctx">    if (db_.is_table(tab_name)) {</div>
<div class="sbs-row sbs-ctx">        throw TableExistsError(tab_name);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-hunk">@@ -286,6 +287,16 @@</div>
<div class="sbs-row sbs-ctx">        curr_offset += col_def.len;</div>
<div class="sbs-row sbs-ctx">        tab.cols.push_back(col);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    // 校验外键引用的子列、父表、父列及类型匹配</div>
<div class="sbs-row sbs-add">    for (const auto&amp; fk : fks) {</div>
<div class="sbs-row sbs-add">        auto child_col = tab.get_col(fk.col_name);</div>
<div class="sbs-row sbs-add">        auto&amp; parent_tab = db_.get_table(fk.ref_tab);</div>
<div class="sbs-row sbs-add">        auto parent_col = parent_tab.get_col(fk.ref_col);</div>
<div class="sbs-row sbs-add">        if (child_col-&gt;type != parent_col-&gt;type || child_col-&gt;len != parent_col-&gt;len) {</div>
<div class="sbs-row sbs-add">            throw IncompatibleTypeError(coltype2str(child_col-&gt;type), coltype2str(parent_col-&gt;type));</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        tab.foreign_keys.push_back(fk);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">    // Create &amp; open record file</div>
<div class="sbs-row sbs-ctx">    int record_size = curr_offset;  // record_size就是col meta所占的大小（表的元数据也是以记录的形式进行存储的）</div>
<div class="sbs-row sbs-ctx">    if (context != nullptr &amp;&amp; context-&gt;log_mgr_ != nullptr) {</div>
<div class="sbs-hunk">@@ -304,8 +315,63 @@</div>
<div class="sbs-row sbs-ctx"> * @param {string&amp;} tab_name 表的名称</div>
<div class="sbs-row sbs-ctx"> * @param {Context*} context</div>
<div class="sbs-row sbs-ctx"> */</div>
<div class="sbs-row sbs-add">void SmManager::check_foreign_keys_on_write(const TabMeta&amp; table, const char* record, Context* context) {</div>
<div class="sbs-row sbs-add">    for (const auto&amp; fk : table.foreign_keys) {</div>
<div class="sbs-row sbs-add">        const auto child_col = std::find_if(table.cols.begin(), table.cols.end(),</div>
<div class="sbs-row sbs-add">                                            [&amp;](const ColMeta&amp; c) { return c.name == fk.col_name; });</div>
<div class="sbs-row sbs-add">        auto&amp; parent_tab = db_.get_table(fk.ref_tab);</div>
<div class="sbs-row sbs-add">        auto parent_col = parent_tab.get_col(fk.ref_col);</div>
<div class="sbs-row sbs-add">        auto* parent_fh = fhs_.at(fk.ref_tab).get();</div>
<div class="sbs-row sbs-add">        bool found = false;</div>
<div class="sbs-row sbs-add">        for (RmScan scan(parent_fh); !scan.is_end(); scan.next()) {</div>
<div class="sbs-row sbs-add">            auto prec = parent_fh-&gt;get_record(scan.rid(), context);</div>
<div class="sbs-row sbs-add">            if (ix_compare(record + child_col-&gt;offset, prec-&gt;data + parent_col-&gt;offset,</div>
<div class="sbs-row sbs-add">                           child_col-&gt;type, child_col-&gt;len) == 0) {</div>
<div class="sbs-row sbs-add">                found = true;</div>
<div class="sbs-row sbs-add">                break;</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        if (!found) {</div>
<div class="sbs-row sbs-add">            throw InternalError("Foreign key constraint violation: " + table.name + "." + fk.col_name);</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">}</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">void SmManager::check_foreign_keys_on_parent_change(const std::string&amp; parent_tab, const char* old_record,</div>
<div class="sbs-row sbs-add">                                                     const char* new_record, Context* context) {</div>
<div class="sbs-row sbs-add">    auto&amp; ptab = db_.get_table(parent_tab);</div>
<div class="sbs-row sbs-add">    for (const auto&amp; [child_name, child_tab] : db_.all_tables()) {</div>
<div class="sbs-row sbs-add">        if (child_name == parent_tab) continue;</div>
<div class="sbs-row sbs-add">        for (const auto&amp; fk : child_tab.foreign_keys) {</div>
<div class="sbs-row sbs-add">            if (fk.ref_tab != parent_tab) continue;</div>
<div class="sbs-row sbs-add">            auto pcol = ptab.get_col(fk.ref_col);</div>
<div class="sbs-row sbs-add">            if (new_record != nullptr &amp;&amp;</div>
<div class="sbs-row sbs-add">                ix_compare(old_record + pcol-&gt;offset, new_record + pcol-&gt;offset, pcol-&gt;type, pcol-&gt;len) == 0) {</div>
<div class="sbs-row sbs-add">                continue;</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            auto ccol = std::find_if(child_tab.cols.begin(), child_tab.cols.end(),</div>
<div class="sbs-row sbs-add">                                     [&amp;](const ColMeta&amp; c) { return c.name == fk.col_name; });</div>
<div class="sbs-row sbs-add">            auto* child_fh = fhs_.at(child_name).get();</div>
<div class="sbs-row sbs-add">            for (RmScan scan(child_fh); !scan.is_end(); scan.next()) {</div>
<div class="sbs-row sbs-add">                auto crec = child_fh-&gt;get_record(scan.rid(), context);</div>
<div class="sbs-row sbs-add">                if (ix_compare(crec-&gt;data + ccol-&gt;offset, old_record + pcol-&gt;offset, pcol-&gt;type, pcol-&gt;len) == 0) {</div>
<div class="sbs-row sbs-add">                    throw InternalError("Foreign key constraint violation: referenced by " + child_name + "." + fk.col_name);</div>
<div class="sbs-row sbs-add">                }</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">}</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-ctx">void SmManager::drop_table(const std::string&amp; tab_name, Context* /*context*/) {</div>
<div class="sbs-row sbs-ctx">    TabMeta &amp;tab = db_.get_table(tab_name);</div>
<div class="sbs-row sbs-add">    for (const auto&amp; [other_name, other_tab] : db_.all_tables()) {</div>
<div class="sbs-row sbs-add">        if (other_name == tab_name) continue;</div>
<div class="sbs-row sbs-add">        for (const auto&amp; fk : other_tab.foreign_keys) {</div>
<div class="sbs-row sbs-add">            if (fk.ref_tab == tab_name) {</div>
<div class="sbs-row sbs-add">                throw InternalError("Cannot drop table referenced by foreign key in " + other_name);</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">    const std::string table_name = tab.name;</div>
<div class="sbs-row sbs-ctx">    auto table_file = fhs_.find(table_name);</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
</div></div>
</div>
</div>

### `src/optimizer/plan.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/optimizer/plan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -197,6 +197,7 @@</div>
<div class="sbs-row sbs-ctx">        std::string tab_name_;</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;std::string&gt; tab_col_names_;</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;ColDef&gt; cols_;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// help; show tables; desc tables; begin; abort; commit; rollback语句对应的plan</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/plan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -197,6 +197,7 @@</div>
<div class="sbs-row sbs-ctx">        std::string tab_name_;</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;std::string&gt; tab_col_names_;</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;ColDef&gt; cols_;</div>
<div class="sbs-row sbs-add">        std::vector&lt;ForeignKeyMeta&gt; fks_;</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// help; show tables; desc tables; begin; abort; commit; rollback语句对应的plan</div>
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
<div class="sbs-row sbs-del">                ColDef col_def = {.name = sv_col_def-&gt;col_name,</div>
<div class="sbs-row sbs-del">                                  .type = interp_sv_type(sv_col_def-&gt;type_len-&gt;type),</div>
<div class="sbs-row sbs-del">                                  .len = sv_col_def-&gt;type_len-&gt;len};</div>
<div class="sbs-row sbs-ctx">                col_defs.push_back(col_def);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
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
<div class="sbs-row sbs-add">        std::vector&lt;ForeignKeyMeta&gt; fks;</div>
<div class="sbs-row sbs-ctx">        for (auto &amp;field : x-&gt;fields) {</div>
<div class="sbs-row sbs-ctx">            if (auto sv_col_def = std::dynamic_pointer_cast&lt;ast::ColDef&gt;(field)) {</div>
<div class="sbs-row sbs-add">                ColDef col_def = { sv_col_def-&gt;col_name,</div>
<div class="sbs-row sbs-add">                                   interp_sv_type(sv_col_def-&gt;type_len-&gt;type),</div>
<div class="sbs-row sbs-add">                                   sv_col_def-&gt;type_len-&gt;len};</div>
<div class="sbs-row sbs-ctx">                col_defs.push_back(col_def);</div>
<div class="sbs-row sbs-add">                if (!sv_col_def-&gt;ref_tab.empty()) {</div>
<div class="sbs-row sbs-add">                    fks.push_back({sv_col_def-&gt;col_name, sv_col_def-&gt;ref_tab, sv_col_def-&gt;ref_col});</div>
<div class="sbs-row sbs-add">                }</div>
<div class="sbs-row sbs-add">            } else if (auto sv_fk = std::dynamic_pointer_cast&lt;ast::ForeignKeyDef&gt;(field)) {</div>
<div class="sbs-row sbs-add">                fks.push_back({sv_fk-&gt;col_name, sv_fk-&gt;ref_tab, sv_fk-&gt;ref_col});</div>
<div class="sbs-row sbs-ctx">            } else {</div>
<div class="sbs-row sbs-ctx">                throw InternalError("Unexpected field type");</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-add">        auto ddl = std::make_shared&lt;DDLPlan&gt;(T_CreateTable, x-&gt;tab_name, std::vector&lt;std::string&gt;(), col_defs);</div>
<div class="sbs-row sbs-add">        ddl-&gt;fks_ = std::move(fks);</div>
<div class="sbs-row sbs-add">        plannerRoot = ddl;</div>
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
<div class="sbs-hunk">@@ -51,6 +51,7 @@</div>
<div class="sbs-row sbs-ctx">        Transaction* txn = context_ == nullptr ? nullptr : context_-&gt;txn_;</div>
<div class="sbs-row sbs-ctx">        LockManager* lock_mgr = context_ == nullptr ? nullptr : context_-&gt;lock_mgr_;</div>
<div class="sbs-row sbs-ctx">        LogManager* log_mgr = context_ == nullptr ? nullptr : context_-&gt;log_mgr_;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        sm_manager_-&gt;check_index_keys(tab_, rec.data, nullptr, txn, lock_mgr);</div>
<div class="sbs-row sbs-ctx">        // insert_record 会获取行级 X 锁并在解除页固定前写入 WAL Insert 日志。</div>
<div class="sbs-row sbs-ctx">        rid_ = fh_-&gt;insert_record(rec.data, context_);</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/executor_insert.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -51,6 +51,7 @@</div>
<div class="sbs-row sbs-ctx">        Transaction* txn = context_ == nullptr ? nullptr : context_-&gt;txn_;</div>
<div class="sbs-row sbs-ctx">        LockManager* lock_mgr = context_ == nullptr ? nullptr : context_-&gt;lock_mgr_;</div>
<div class="sbs-row sbs-ctx">        LogManager* log_mgr = context_ == nullptr ? nullptr : context_-&gt;log_mgr_;</div>
<div class="sbs-row sbs-add">        sm_manager_-&gt;check_foreign_keys_on_write(tab_, rec.data, context_);</div>
<div class="sbs-row sbs-ctx">        sm_manager_-&gt;check_index_keys(tab_, rec.data, nullptr, txn, lock_mgr);</div>
<div class="sbs-row sbs-ctx">        // insert_record 会获取行级 X 锁并在解除页固定前写入 WAL Insert 日志。</div>
<div class="sbs-row sbs-ctx">        rid_ = fh_-&gt;insert_record(rec.data, context_);</div>
</div></div>
</div>
</div>

### `src/execution/executor_update.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/executor_update.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -71,6 +71,8 @@</div>
<div class="sbs-row sbs-ctx">                const auto col = tab_.get_col(assignment.lhs.col_name);</div>
<div class="sbs-row sbs-ctx">                std::memcpy(after.data + col-&gt;offset, assignment.rhs.raw-&gt;data, col-&gt;len);</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            sm_manager_-&gt;check_index_keys(tab_, after.data, &amp;rid, txn, lock_mgr);</div>
<div class="sbs-row sbs-ctx">            for (size_t i = 0; i &lt; tab_.indexes.size(); ++i) {</div>
<div class="sbs-row sbs-ctx">                if (!statement_keys[i].insert(SmManager::index_key(tab_.indexes[i], after.data)).second) {</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/executor_update.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -71,6 +71,8 @@</div>
<div class="sbs-row sbs-ctx">                const auto col = tab_.get_col(assignment.lhs.col_name);</div>
<div class="sbs-row sbs-ctx">                std::memcpy(after.data + col-&gt;offset, assignment.rhs.raw-&gt;data, col-&gt;len);</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-add">            sm_manager_-&gt;check_foreign_keys_on_write(tab_, after.data, context_);</div>
<div class="sbs-row sbs-add">            sm_manager_-&gt;check_foreign_keys_on_parent_change(tab_name_, before-&gt;data, after.data, context_);</div>
<div class="sbs-row sbs-ctx">            sm_manager_-&gt;check_index_keys(tab_, after.data, &amp;rid, txn, lock_mgr);</div>
<div class="sbs-row sbs-ctx">            for (size_t i = 0; i &lt; tab_.indexes.size(); ++i) {</div>
<div class="sbs-row sbs-ctx">                if (!statement_keys[i].insert(SmManager::index_key(tab_.indexes[i], after.data)).second) {</div>
</div></div>
</div>
</div>

### `src/execution/executor_delete.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/executor_delete.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -48,6 +48,11 @@</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; rid : rids_) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            if (!fh_-&gt;is_record(rid)) {</div>
<div class="sbs-row sbs-ctx">                continue;</div>
<div class="sbs-row sbs-ctx">            }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/executor_delete.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -48,6 +48,11 @@</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; rid : rids_) {</div>
<div class="sbs-row sbs-add">            if (!fh_-&gt;is_record(rid)) continue;</div>
<div class="sbs-row sbs-add">            auto rec = fh_-&gt;get_record(rid, context_);</div>
<div class="sbs-row sbs-add">            sm_manager_-&gt;check_foreign_keys_on_parent_change(tab_name_, rec-&gt;data, nullptr, context_);</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        for (const auto&amp; rid : rids_) {</div>
<div class="sbs-row sbs-ctx">            if (!fh_-&gt;is_record(rid)) {</div>
<div class="sbs-row sbs-ctx">                continue;</div>
<div class="sbs-row sbs-ctx">            }</div>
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
<div class="sbs-row sbs-add">                sm_manager_-&gt;create_table(x-&gt;tab_name_, x-&gt;cols_, context, x-&gt;fks_);</div>
<div class="sbs-row sbs-ctx">                break;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            case T_DropTable:</div>
</div></div>
</div>
</div>

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table p(id int, name char(8));
create table c(id int, pid int, foreign key (pid) references p(id));
insert into p values(1, 'd1');
insert into p values(2, 'd2');
insert into c values(10, 1);
insert into c values(11, 99);
update c set pid = 99 where id = 10;
delete from p where id = 1;
delete from p where id = 2;
update p set id = 3 where id = 1;
drop table p;
delete from c where id = 10;
delete from p where id = 1;
select id from p;
```

**结果核对（output.txt 增量）**

```text
--- 第 6 条 ---
failure
--- 第 7 条 ---
failure
--- 第 8 条 ---
failure
--- 第 10 条 ---
failure
--- 第 11 条 ---
failure
--- 第 14 条 ---
| id |
```

> **预期失败**：以上 `insert into c values(11, 99);`、`update c set pid = 99 where id = 10;`、`delete from p where id = 1;`、`update p set id = 3 where id = 1;` 等 5 条 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：36 AUTO_INCREMENT 自增列](./36_AUTO_INCREMENT_自增列.md) | [下一篇：38 TINYINT 与 SMALLINT 短整型 →](./38_TINYINT_与_SMALLINT_短整型.md)
