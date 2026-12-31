# 67 CREATE UNIQUE INDEX 唯一索引

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：66 INSERT INTO SELECT](./66_INSERT_INTO_SELECT.md) | [下一篇：68 ALTER TABLE RENAME →](./68_ALTER_TABLE_RENAME.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 6 章 · 表管理、数据写入和诊断 |
| 补丁编号与难度 | `64.patch` （高频 · 易） |
| SQL 写法 | `CREATE UNIQUE INDEX ...` |
| 同构变体 | UNIQUE 约束 / CREATE INDEX |
| 验收记录 | 12 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：基线已支持无名 CREATE INDEX，但考题常用 CREATE UNIQUE INDEX [name] ON t(c)。
- **代码变更**：扩展语法与 IndexMeta::unique 元数据，并在建索引遇到重复键时先 delete_file_pages 再关闭销毁，防止脏页残留。
- **实现范围**：已独立于基线实现并验收（含重复数据回滚测试）。

## 代码文件修改顺序

1. `src/parser/lex.l`。在词法分析中识别新增关键字或操作符记号。
2. `src/parser/yacc.y`。在语法规则中接纳新语句或子句并构造 AST 节点。
3. `src/parser/ast.h`。扩充语法树节点、枚举或语义值字段。
4. `src/system/sm_meta.h`。扩充元数据字段及其 db.meta 序列化逻辑。
5. `src/system/sm_manager.cpp`。实现建表、删表、索引、元数据或 DDL 管理逻辑。

## 完整代码 Diff

### `src/parser/lex.l`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -107,6 +107,8 @@</div>
<div class="sbs-row sbs-ctx">"CHAR" { return CHAR; /* 指定长度的字符列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"FLOAT" { return FLOAT; /* 浮点列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"INDEX" { return INDEX; /* 指定操作对象是索引。 */ }</div>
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
<div class="sbs-hunk">@@ -107,6 +107,8 @@</div>
<div class="sbs-row sbs-ctx">"CHAR" { return CHAR; /* 指定长度的字符列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"FLOAT" { return FLOAT; /* 浮点列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"INDEX" { return INDEX; /* 指定操作对象是索引。 */ }</div>
<div class="sbs-row sbs-add">"UNIQUE" { return UNIQUE; }</div>
<div class="sbs-row sbs-add">"ON" { return ON; }</div>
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
<div class="sbs-hunk">@@ -163,7 +163,19 @@</div>
<div class="sbs-row sbs-ctx">    |   CREATE INDEX tbName '(' colNameList ')'</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 用表名和有序列名列表定义索引。</div>
<div class="sbs-row sbs-del">        $$ = std::make_shared&lt;CreateIndex&gt;($3, $5);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    |   DROP INDEX tbName '(' colNameList ')'</div>
<div class="sbs-row sbs-ctx">    {</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -33,7 +33,7 @@</div>
<div class="sbs-row sbs-ctx">%token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY</div>
<div class="sbs-row sbs-ctx">WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-add">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT UNIQUE ON</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。</div>
<div class="sbs-row sbs-ctx">%token &lt;sv_str&gt; IDENTIFIER VALUE_STRING</div>
<div class="sbs-hunk">@@ -163,7 +163,19 @@</div>
<div class="sbs-row sbs-ctx">    |   CREATE INDEX tbName '(' colNameList ')'</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 用表名和有序列名列表定义索引。</div>
<div class="sbs-row sbs-add">        $$ = std::make_shared&lt;CreateIndex&gt;($3, $5, true);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    |   CREATE UNIQUE INDEX tbName '(' colNameList ')'</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        $$ = std::make_shared&lt;CreateIndex&gt;($4, $6, true);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    |   CREATE INDEX IDENTIFIER ON tbName '(' colNameList ')'</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        $$ = std::make_shared&lt;CreateIndex&gt;($5, $7, true);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    |   CREATE UNIQUE INDEX IDENTIFIER ON tbName '(' colNameList ')'</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        $$ = std::make_shared&lt;CreateIndex&gt;($6, $8, true);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    |   DROP INDEX tbName '(' colNameList ')'</div>
<div class="sbs-row sbs-ctx">    {</div>
</div></div>
</div>
</div>

### `src/parser/ast.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -141,10 +141,11 @@</div>
<div class="sbs-row sbs-ctx">struct CreateIndex : public TreeNode {</div>
<div class="sbs-row sbs-ctx">    std::string tab_name;  // 索引所在的表名。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::string&gt; col_names;  // 按 SQL 声明顺序组成索引键的列名。</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保存 CREATE INDEX 的目标表名和按声明顺序排列的索引列。</div>
<div class="sbs-row sbs-del">    CreateIndex(std::string tab_name_, std::vector&lt;std::string&gt; col_names_) :</div>
<div class="sbs-row sbs-del">            tab_name(std::move(tab_name_)), col_names(std::move(col_names_)) {}</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// DROP INDEX 语句节点。</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -141,10 +141,11 @@</div>
<div class="sbs-row sbs-ctx">struct CreateIndex : public TreeNode {</div>
<div class="sbs-row sbs-ctx">    std::string tab_name;  // 索引所在的表名。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::string&gt; col_names;  // 按 SQL 声明顺序组成索引键的列名。</div>
<div class="sbs-row sbs-add">    bool is_unique = true;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保存 CREATE INDEX 的目标表名和按声明顺序排列的索引列。</div>
<div class="sbs-row sbs-add">    CreateIndex(std::string tab_name_, std::vector&lt;std::string&gt; col_names_, bool is_unique_ = true) :</div>
<div class="sbs-row sbs-add">            tab_name(std::move(tab_name_)), col_names(std::move(col_names_)), is_unique(is_unique_) {}</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// DROP INDEX 语句节点。</div>
</div></div>
</div>
</div>

### `src/system/sm_meta.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/system/sm_meta.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -46,6 +46,7 @@</div>
<div class="sbs-row sbs-ctx">    int col_tot_len;                // 索引字段长度总和</div>
<div class="sbs-row sbs-ctx">    int col_num;                    // 索引字段数量</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;ColMeta&gt; cols;      // 索引包含的字段</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 将索引所属表、键总长度、列数及各索引列的定义写入流。</div>
<div class="sbs-row sbs-ctx">    friend std::ostream &amp;operator&lt;&lt;(std::ostream &amp;os, const IndexMeta &amp;index) {</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/system/sm_meta.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -46,6 +46,7 @@</div>
<div class="sbs-row sbs-ctx">    int col_tot_len;                // 索引字段长度总和</div>
<div class="sbs-row sbs-ctx">    int col_num;                    // 索引字段数量</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;ColMeta&gt; cols;      // 索引包含的字段</div>
<div class="sbs-row sbs-add">    bool unique = true;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 将索引所属表、键总长度、列数及各索引列的定义写入流。</div>
<div class="sbs-row sbs-ctx">    friend std::ostream &amp;operator&lt;&lt;(std::ostream &amp;os, const IndexMeta &amp;index) {</div>
</div></div>
</div>
</div>

### `src/system/sm_manager.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/system/sm_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -494,6 +494,7 @@</div>
<div class="sbs-row sbs-ctx">    index.tab_name = tab_name;</div>
<div class="sbs-row sbs-ctx">    index.col_num = static_cast&lt;int&gt;(col_names.size());</div>
<div class="sbs-row sbs-ctx">    index.col_tot_len = 0;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    for (const auto &amp;col_name : col_names) {</div>
<div class="sbs-row sbs-ctx">        auto col = tab.get_col(col_name);</div>
<div class="sbs-hunk">@@ -516,6 +517,7 @@</div>
<div class="sbs-row sbs-ctx">            ih-&gt;insert_entry(index_key(index, record-&gt;data).data(), rid, context ? context-&gt;txn_ : nullptr);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">    } catch (...) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        ix_manager_-&gt;close_index(ih.get());</div>
<div class="sbs-row sbs-ctx">        ix_manager_-&gt;destroy_index(tab_name, index.cols);</div>
<div class="sbs-row sbs-ctx">        throw;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/system/sm_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -494,6 +494,7 @@</div>
<div class="sbs-row sbs-ctx">    index.tab_name = tab_name;</div>
<div class="sbs-row sbs-ctx">    index.col_num = static_cast&lt;int&gt;(col_names.size());</div>
<div class="sbs-row sbs-ctx">    index.col_tot_len = 0;</div>
<div class="sbs-row sbs-add">    index.unique = true;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    for (const auto &amp;col_name : col_names) {</div>
<div class="sbs-row sbs-ctx">        auto col = tab.get_col(col_name);</div>
<div class="sbs-hunk">@@ -516,6 +517,7 @@</div>
<div class="sbs-row sbs-ctx">            ih-&gt;insert_entry(index_key(index, record-&gt;data).data(), rid, context ? context-&gt;txn_ : nullptr);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">    } catch (...) {</div>
<div class="sbs-row sbs-add">        buffer_pool_manager_-&gt;delete_file_pages(ih-&gt;fd());</div>
<div class="sbs-row sbs-ctx">        ix_manager_-&gt;close_index(ih.get());</div>
<div class="sbs-row sbs-ctx">        ix_manager_-&gt;destroy_index(tab_name, index.cols);</div>
<div class="sbs-row sbs-ctx">        throw;</div>
</div></div>
</div>
</div>

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table t(id int, v int);
insert into t values(1, 10);
create unique index t(v);
show index from t;
insert into t values(2, 10);
insert into t values(2, 20);
update t set v = 10 where id = 2;
create table t2(id int, v int);
insert into t2 values(1, 5);
insert into t2 values(2, 5);
create unique index idx_v on t2(v);
show index from t2;
```

**结果核对（output.txt 增量）**

```text
--- 第 4 条 ---
| t | unique | (v) |
--- 第 5 条 ---
failure
--- 第 7 条 ---
failure
--- 第 11 条 ---
failure
```

> **预期失败**：以上 `insert into t values(2, 10);`、`update t set v = 10 where id = 2;`、`create unique index idx_v on t2(v);` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：66 INSERT INTO SELECT](./66_INSERT_INTO_SELECT.md) | [下一篇：68 ALTER TABLE RENAME →](./68_ALTER_TABLE_RENAME.md)
