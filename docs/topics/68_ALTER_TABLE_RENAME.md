# 68 ALTER TABLE RENAME

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：67 CREATE UNIQUE INDEX 唯一索引](./67_CREATE_UNIQUE_INDEX_唯一索引.md) | [下一篇：69 ALTER TABLE ADD / DROP COLUMN 增删列 →](./69_ALTER_TABLE_ADD_DROP_COLUMN_增删列.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 6 章 · 表管理、数据写入和诊断 |
| 补丁编号与难度 | `42.patch` （中频 · 中） |
| SQL 写法 | `ALTER TABLE ... RENAME TO ...` |
| 验收记录 | 9 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：物理文件名、目录名及日志中的表名要一致。
- **代码变更**：在目录锁内处理表名变更，保持记录和索引可访问。
- **实现范围**：命令在独立事务中执行。专项验证覆盖执行完成后的重启。

## 代码文件修改顺序

1. `src/rmdb.cpp`。将改名限制在隐式事务，并获取目录排他锁以协调其他表操作。
2. `src/parser/lex.l`。识别 `ALTER` 和 `RENAME`，供表改名语法使用。
3. `src/parser/yacc.y`。解析旧表名和新表名，并生成独立的改名语法树节点。
4. `src/parser/ast.h`。定义改名节点，成对保存源名称与目标名称。
5. `src/optimizer/plan.h`。新增表改名的计划标记，以便 DDL 执行入口分派。
6. `src/optimizer/planner.cpp`。把旧名和新名装入改名 DDL 计划。
7. `src/execution/execution_manager.cpp`。处理改名计划标记，调用系统管理层更新表。
8. `src/system/sm_manager.h`。声明表改名接口，提供旧名、新名和事务上下文。
9. `src/system/sm_manager.cpp`。校验名称冲突并更新记录文件、索引文件和表目录，保持改名后的访问与恢复信息一致。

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
<div class="sbs-row sbs-add">"RENAME" { return RENAME; }</div>
<div class="sbs-row sbs-add">"TO" { return TO; /* 指定操作对象是表。 */ }</div>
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
<div class="sbs-hunk">@@ -150,6 +151,8 @@</div>
<div class="sbs-row sbs-ctx">        // $3 是新表名，$5 是括号内的字段列表。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;CreateTable&gt;($3, $5);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    |   DROP TABLE tbName</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 记录待删除的表。</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -32,6 +32,7 @@</div>
<div class="sbs-row sbs-ctx">// 声明关键字记号。Flex 的规则返回这里定义的编号。</div>
<div class="sbs-row sbs-ctx">%token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY</div>
<div class="sbs-row sbs-ctx">WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY</div>
<div class="sbs-row sbs-add">%token ALTER RENAME TO</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-ctx">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -150,6 +151,8 @@</div>
<div class="sbs-row sbs-ctx">        // $3 是新表名，$5 是括号内的字段列表。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;CreateTable&gt;($3, $5);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    |   ALTER TABLE tbName RENAME TO tbName { $$ = std::make_shared&lt;RenameTable&gt;($3, $6);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">    |   DROP TABLE tbName</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 记录待删除的表。</div>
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
<div class="sbs-row sbs-add">struct RenameTable : public TreeNode {</div>
<div class="sbs-row sbs-add">    std::string from, to;</div>
<div class="sbs-row sbs-add">    RenameTable(std::string f, std::string t) : from(std::move(f)), to(std::move(t)) {}</div>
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
<div class="sbs-hunk">@@ -99,6 +99,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 删除指定表的记录文件和索引文件，并更新数据库元数据。</div>
<div class="sbs-row sbs-ctx">    void drop_table(const std::string&amp; tab_name, Context* context);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 按 col_names 给定的列顺序为指定表创建索引。当前实现待补充。</div>
<div class="sbs-row sbs-ctx">    void create_index(const std::string&amp; tab_name, const std::vector&lt;std::string&gt;&amp; col_names, Context* context);</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/system/sm_manager.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -99,6 +99,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 删除指定表的记录文件和索引文件，并更新数据库元数据。</div>
<div class="sbs-row sbs-ctx">    void drop_table(const std::string&amp; tab_name, Context* context);</div>
<div class="sbs-row sbs-add">    void rename_table(const std::string&amp; from, const std::string&amp; to, Context* context);</div>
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
<div class="sbs-hunk">@@ -625,3 +625,38 @@</div>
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
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/system/sm_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -625,3 +625,38 @@</div>
<div class="sbs-row sbs-ctx">    // 2. 调用已经实现的删除索引函数</div>
<div class="sbs-row sbs-ctx">    drop_index(tab_name, col_names, context);</div>
<div class="sbs-row sbs-ctx">}</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">void SmManager::rename_table(const std::string&amp; from, const std::string&amp; to, Context* context) {</div>
<div class="sbs-row sbs-add">    if (db_.is_table(to)) throw TableExistsError(to);</div>
<div class="sbs-row sbs-add">    auto table = db_.get_table(from);</div>
<div class="sbs-row sbs-add">    std::vector&lt;std::pair&lt;std::string, std::string&gt;&gt; paths&#123;&#123;from, to}};</div>
<div class="sbs-row sbs-add">    for (const auto&amp; idx : table.indexes)</div>
<div class="sbs-row sbs-add">        paths.emplace_back(ix_manager_-&gt;get_index_name(from, idx.cols), ix_manager_-&gt;get_index_name(to, idx.cols));</div>
<div class="sbs-row sbs-add">    for (const auto&amp; [o, n] : paths) if (disk_manager_-&gt;is_file(n)) throw FileExistsError(n);</div>
<div class="sbs-row sbs-add">    context-&gt;log_mgr_-&gt;flush_log_to_disk();</div>
<div class="sbs-row sbs-add">    fhs_.at(from)-&gt;rebuild_free_list();</div>
<div class="sbs-row sbs-add">    if (::fdatasync(fhs_.at(from)-&gt;fd()) != 0) throw UnixError();</div>
<div class="sbs-row sbs-add">    for (size_t i = 1; i &lt; paths.size(); ++i) {</div>
<div class="sbs-row sbs-add">        auto&amp; h = ihs_.at(paths[i].first);</div>
<div class="sbs-row sbs-add">        ix_manager_-&gt;flush_index(h.get());</div>
<div class="sbs-row sbs-add">        if (::fdatasync(h-&gt;fd()) != 0) throw UnixError();</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    context-&gt;log_mgr_-&gt;log_reset_table(to);</div>
<div class="sbs-row sbs-add">    rm_manager_-&gt;close_file(fhs_.at(from).get()); fhs_.erase(from);</div>
<div class="sbs-row sbs-add">    for (size_t i = 1; i &lt; paths.size(); ++i) { ix_manager_-&gt;close_index(ihs_.at(paths[i].first).get()); ihs_.erase(paths[i].first); }</div>
<div class="sbs-row sbs-add">    auto reopen = [&amp;](const std::string&amp; name, const TabMeta&amp; m) {</div>
<div class="sbs-row sbs-add">        fhs_.emplace(name, rm_manager_-&gt;open_file(name));</div>
<div class="sbs-row sbs-add">        for (const auto&amp; idx : m.indexes) ihs_.emplace(ix_manager_-&gt;get_index_name(name, idx.cols), ix_manager_-&gt;open_index(name, idx.cols));</div>
<div class="sbs-row sbs-add">    };</div>
<div class="sbs-row sbs-add">    for (size_t moved = 0; moved &lt; paths.size(); ++moved) {</div>
<div class="sbs-row sbs-add">        if (::rename(paths[moved].first.c_str(), paths[moved].second.c_str()) != 0) {</div>
<div class="sbs-row sbs-add">            while (moved &gt; 0) { --moved; ::rename(paths[moved].second.c_str(), paths[moved].first.c_str()); }</div>
<div class="sbs-row sbs-add">            reopen(from, table); throw RMDBError("Cannot rename table files");</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    table.name = to;</div>
<div class="sbs-row sbs-add">    for (auto&amp; c : table.cols) c.tab_name = to;</div>
<div class="sbs-row sbs-add">    for (auto&amp; idx : table.indexes) { idx.tab_name = to; for (auto&amp; c : idx.cols) c.tab_name = to; }</div>
<div class="sbs-row sbs-add">    reopen(to, table); db_.tabs_.erase(from); db_.tabs_.emplace(to, std::move(table));</div>
<div class="sbs-row sbs-add">    flush_meta();</div>
<div class="sbs-row sbs-add">}</div>
</div></div>
</div>
</div>

### `src/optimizer/plan.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/optimizer/plan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -29,6 +29,7 @@</div>
<div class="sbs-row sbs-ctx">    T_DescTable,</div>
<div class="sbs-row sbs-ctx">    T_CreateTable,</div>
<div class="sbs-row sbs-ctx">    T_DropTable,</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    T_CreateIndex,</div>
<div class="sbs-row sbs-ctx">    T_DropIndex,</div>
<div class="sbs-row sbs-ctx">    T_Insert,</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/plan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -29,6 +29,7 @@</div>
<div class="sbs-row sbs-ctx">    T_DescTable,</div>
<div class="sbs-row sbs-ctx">    T_CreateTable,</div>
<div class="sbs-row sbs-ctx">    T_DropTable,</div>
<div class="sbs-row sbs-add">    T_RenameTable,</div>
<div class="sbs-row sbs-ctx">    T_CreateIndex,</div>
<div class="sbs-row sbs-ctx">    T_DropIndex,</div>
<div class="sbs-row sbs-ctx">    T_Insert,</div>
</div></div>
</div>
</div>

### `src/optimizer/planner.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/optimizer/planner.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -360,6 +360,8 @@</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        plannerRoot = std::make_shared&lt;DDLPlan&gt;(T_CreateTable, x-&gt;tab_name, std::vector&lt;std::string&gt;(), col_defs);</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::DropTable&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-ctx">        // DROP TABLE：直接打包成删表计划</div>
<div class="sbs-row sbs-ctx">        plannerRoot = std::make_shared&lt;DDLPlan&gt;(T_DropTable, x-&gt;tab_name, std::vector&lt;std::string&gt;(), std::vector&lt;ColDef&gt;());</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/planner.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -360,6 +360,8 @@</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        plannerRoot = std::make_shared&lt;DDLPlan&gt;(T_CreateTable, x-&gt;tab_name, std::vector&lt;std::string&gt;(), col_defs);</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::RenameTable&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-add">        plannerRoot = std::make_shared&lt;DDLPlan&gt;(T_RenameTable, x-&gt;from, std::vector&lt;std::string&gt;{x-&gt;to}, std::vector&lt;ColDef&gt;{});</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::DropTable&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-ctx">        // DROP TABLE：直接打包成删表计划</div>
<div class="sbs-row sbs-ctx">        plannerRoot = std::make_shared&lt;DDLPlan&gt;(T_DropTable, x-&gt;tab_name, std::vector&lt;std::string&gt;(), std::vector&lt;ColDef&gt;());</div>
</div></div>
</div>
</div>

### `src/execution/execution_manager.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/execution_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -55,6 +55,8 @@</div>
<div class="sbs-row sbs-ctx">                sm_manager_-&gt;create_table(x-&gt;tab_name_, x-&gt;cols_, context);</div>
<div class="sbs-row sbs-ctx">                break;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            case T_DropTable:</div>
<div class="sbs-row sbs-ctx">            {</div>
<div class="sbs-row sbs-ctx">                sm_manager_-&gt;drop_table(x-&gt;tab_name_, context);</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/execution_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -55,6 +55,8 @@</div>
<div class="sbs-row sbs-ctx">                sm_manager_-&gt;create_table(x-&gt;tab_name_, x-&gt;cols_, context);</div>
<div class="sbs-row sbs-ctx">                break;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-add">            case T_RenameTable:</div>
<div class="sbs-row sbs-add">                sm_manager_-&gt;rename_table(x-&gt;tab_name_, x-&gt;tab_col_names_.at(0), context); break;</div>
<div class="sbs-row sbs-ctx">            case T_DropTable:</div>
<div class="sbs-row sbs-ctx">            {</div>
<div class="sbs-row sbs-ctx">                sm_manager_-&gt;drop_table(x-&gt;tab_name_, context);</div>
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
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/rmdb.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -94,6 +94,10 @@</div>
<div class="sbs-row sbs-ctx">        return;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">    if (dynamic_cast&lt;const ast::RenameTable*&gt;(&amp;statement)) {</div>
<div class="sbs-row sbs-add">        if (txn-&gt;get_txn_mode()) throw RMDBError("RENAME requires an implicit transaction");</div>
<div class="sbs-row sbs-add">        lock_manager-&gt;lock_exclusive_on_table(txn, catalog_fd); return;</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">    if (dynamic_cast&lt;const ast::CreateTable*&gt;(&amp;statement) || dynamic_cast&lt;const ast::DropTable*&gt;(&amp;statement) ||</div>
<div class="sbs-row sbs-ctx">        dynamic_cast&lt;const ast::CreateIndex*&gt;(&amp;statement) || dynamic_cast&lt;const ast::DropIndex*&gt;(&amp;statement)) {</div>
<div class="sbs-row sbs-ctx">        lock_manager-&gt;lock_exclusive_on_table(txn, catalog_fd);</div>
</div></div>
</div>
</div>

## SQL 验证示例与输出

### 阶段 1：重命名表及索引

```sql
create table t(id int, b bigint, x float, s char(8));
insert into t values(1, 3000000000, 1.0, 'abc');
insert into t values(3, -3000000001, 3.0, 'a_c');
insert into t values(5, 0, 3.0, 'zz');
create index t(id);
alter table t rename to renamed;
select s from renamed where id = 3;
select * from t;
```

**结果核对（output.txt 增量）**

```text
--- 第 7 条 ---
| s |
| a_c |
--- 第 8 条 ---
failure
```

> **阶段说明**：正常停止（SIGINT）并刷盘退出，使用同一数据库目录重启 RMDB 后继续执行下一阶段。

### 阶段 2：重启后验证元数据与索引

```sql
select id from renamed where id >= 3 order by id;
```

**结果核对（output.txt 增量）**

```text
--- 第 1 条 ---
| id |
| 3 |
| 5 |
```

> **预期失败**：以上 `select * from t;` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：67 CREATE UNIQUE INDEX 唯一索引](./67_CREATE_UNIQUE_INDEX_唯一索引.md) | [下一篇：69 ALTER TABLE ADD / DROP COLUMN 增删列 →](./69_ALTER_TABLE_ADD_DROP_COLUMN_增删列.md)
