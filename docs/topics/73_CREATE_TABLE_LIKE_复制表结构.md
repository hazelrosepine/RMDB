# 73 CREATE TABLE LIKE 复制表结构

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：72 CREATE / DROP INDEX IF [NOT] EXISTS](./72_CREATE_DROP_INDEX_IF_NOT_EXISTS.md) | [下一篇：74 SHOW COLUMNS 与 SHOW STATS →](./74_SHOW_COLUMNS_与_SHOW_STATS.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 6 章 · 表管理、数据写入和诊断 |
| 补丁编号与难度 | `52b.patch` （中频 · 中） |
| SQL 写法 | `CREATE TABLE t2 LIKE t1` |
| 同构变体 | CREATE TABLE |
| 验收记录 | 10 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：常需快速创建一个与已有表列定义完全相同的新空表。
- **代码变更**：在系统管理器中读取源表 ColMeta 并以相同列布局新建空表。
- **实现范围**：已独立于基线实现并验收（由原 52 拆分）。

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
<div class="sbs-row sbs-add">"LIKE" { return LIKE; /* 指定操作对象是表。 */ }</div>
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
<div class="sbs-row sbs-add">%token LIKE</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-ctx">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -150,6 +151,8 @@</div>
<div class="sbs-row sbs-ctx">        // $3 是新表名，$5 是括号内的字段列表。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;CreateTable&gt;($3, $5);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    |   CREATE TABLE tbName LIKE tbName { $$ = std::make_shared&lt;CreateTableLike&gt;($3, $5);</div>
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
<div class="sbs-hunk">@@ -111,6 +111,11 @@</div>
<div class="sbs-row sbs-ctx">            col_name(std::move(col_name_)), type_len(std::move(type_len_)) {}</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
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
<div class="sbs-hunk">@@ -111,6 +111,11 @@</div>
<div class="sbs-row sbs-ctx">            col_name(std::move(col_name_)), type_len(std::move(type_len_)) {}</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">struct CreateTableLike : public TreeNode {</div>
<div class="sbs-row sbs-add">    std::string target, source;</div>
<div class="sbs-row sbs-add">    CreateTableLike(std::string t, std::string s) : target(std::move(t)), source(std::move(s)) {}</div>
<div class="sbs-row sbs-add">};</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-ctx">// CREATE TABLE 语句节点。</div>
<div class="sbs-row sbs-ctx">struct CreateTable : public TreeNode {</div>
<div class="sbs-row sbs-ctx">    std::string tab_name;  // 要创建的表名。</div>
</div></div>
</div>
</div>

### `src/system/sm_manager.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/system/sm_manager.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -96,6 +96,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 根据列定义计算每列的偏移量，创建并打开记录文件，然后保存表元数据。</div>
<div class="sbs-row sbs-ctx">    void create_table(const std::string&amp; tab_name, const std::vector&lt;ColDef&gt;&amp; col_defs, Context* context);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 删除指定表的记录文件和索引文件，并更新数据库元数据。</div>
<div class="sbs-row sbs-ctx">    void drop_table(const std::string&amp; tab_name, Context* context);</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/system/sm_manager.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -96,6 +96,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 根据列定义计算每列的偏移量，创建并打开记录文件，然后保存表元数据。</div>
<div class="sbs-row sbs-ctx">    void create_table(const std::string&amp; tab_name, const std::vector&lt;ColDef&gt;&amp; col_defs, Context* context);</div>
<div class="sbs-row sbs-add">    void create_table_like(const std::string&amp; target, const std::string&amp; source, Context* context);</div>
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
<div class="sbs-hunk">@@ -625,3 +625,17 @@</div>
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
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/system/sm_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -625,3 +625,17 @@</div>
<div class="sbs-row sbs-ctx">    // 2. 调用已经实现的删除索引函数</div>
<div class="sbs-row sbs-ctx">    drop_index(tab_name, col_names, context);</div>
<div class="sbs-row sbs-ctx">}</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">void SmManager::create_table_like(const std::string&amp; target, const std::string&amp; source, Context* context) {</div>
<div class="sbs-row sbs-add">    const auto&amp; orig = db_.get_table(source);</div>
<div class="sbs-row sbs-add">    std::vector&lt;ColDef&gt; cols;</div>
<div class="sbs-row sbs-add">    for (const auto&amp; c : orig.cols) cols.push_back({c.name, c.type, c.len});</div>
<div class="sbs-row sbs-add">    create_table(target, cols, context);</div>
<div class="sbs-row sbs-add">    try {</div>
<div class="sbs-row sbs-add">        for (const auto&amp; idx : orig.indexes) {</div>
<div class="sbs-row sbs-add">            std::vector&lt;std::string&gt; names;</div>
<div class="sbs-row sbs-add">            for (const auto&amp; c : idx.cols) names.push_back(c.name);</div>
<div class="sbs-row sbs-add">            create_index(target, names, context);</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">    } catch (...) { drop_table(target, context); throw; }</div>
<div class="sbs-row sbs-add">}</div>
</div></div>
</div>
</div>

### `src/optimizer/plan.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/optimizer/plan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -28,6 +28,7 @@</div>
<div class="sbs-row sbs-ctx">    T_Aggregate,</div>
<div class="sbs-row sbs-ctx">    T_DescTable,</div>
<div class="sbs-row sbs-ctx">    T_CreateTable,</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    T_DropTable,</div>
<div class="sbs-row sbs-ctx">    T_CreateIndex,</div>
<div class="sbs-row sbs-ctx">    T_DropIndex,</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/plan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -28,6 +28,7 @@</div>
<div class="sbs-row sbs-ctx">    T_Aggregate,</div>
<div class="sbs-row sbs-ctx">    T_DescTable,</div>
<div class="sbs-row sbs-ctx">    T_CreateTable,</div>
<div class="sbs-row sbs-add">    T_CreateTableLike,</div>
<div class="sbs-row sbs-ctx">    T_DropTable,</div>
<div class="sbs-row sbs-ctx">    T_CreateIndex,</div>
<div class="sbs-row sbs-ctx">    T_DropIndex,</div>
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
<div class="sbs-row sbs-add">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::CreateTableLike&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-add">        plannerRoot = std::make_shared&lt;DDLPlan&gt;(T_CreateTableLike, x-&gt;target, std::vector&lt;std::string&gt;{x-&gt;source}, std::vector&lt;ColDef&gt;{});</div>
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
<div class="sbs-row sbs-add">            case T_CreateTableLike:</div>
<div class="sbs-row sbs-add">                sm_manager_-&gt;create_table_like(x-&gt;tab_name_, x-&gt;tab_col_names_.at(0), context); break;</div>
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
<div class="sbs-hunk">@@ -94,7 +94,7 @@</div>
<div class="sbs-row sbs-ctx">        return;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-del">    if (dynamic_cast&lt;const ast::CreateTable*&gt;(&amp;statement) || dynamic_cast&lt;const ast::DropTable*&gt;(&amp;statement) ||</div>
<div class="sbs-row sbs-ctx">        dynamic_cast&lt;const ast::CreateIndex*&gt;(&amp;statement) || dynamic_cast&lt;const ast::DropIndex*&gt;(&amp;statement)) {</div>
<div class="sbs-row sbs-ctx">        lock_manager-&gt;lock_exclusive_on_table(txn, catalog_fd);</div>
<div class="sbs-row sbs-ctx">        return;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/rmdb.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -94,7 +94,7 @@</div>
<div class="sbs-row sbs-ctx">        return;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">    if (dynamic_cast&lt;const ast::CreateTable*&gt;(&amp;statement) || dynamic_cast&lt;const ast::CreateTableLike*&gt;(&amp;statement) || dynamic_cast&lt;const ast::DropTable*&gt;(&amp;statement) ||</div>
<div class="sbs-row sbs-ctx">        dynamic_cast&lt;const ast::CreateIndex*&gt;(&amp;statement) || dynamic_cast&lt;const ast::DropIndex*&gt;(&amp;statement)) {</div>
<div class="sbs-row sbs-ctx">        lock_manager-&gt;lock_exclusive_on_table(txn, catalog_fd);</div>
<div class="sbs-row sbs-ctx">        return;</div>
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
create table t_copy like t;
insert into t_copy values(10, 0, 1.0, 'cp');
insert into t_copy values(10, 0, 2.0, 'dup');
select id, s from t_copy;
select count(*) from t_copy;
```

**结果核对（output.txt 增量）**

```text
--- 第 8 条 ---
failure
--- 第 9 条 ---
| id | s |
| 10 | cp |
--- 第 10 条 ---
| COUNT(*) |
| 1 |
```

> **预期失败**：以上 `insert into t_copy values(10, 0, 2.0, 'dup');` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：72 CREATE / DROP INDEX IF [NOT] EXISTS](./72_CREATE_DROP_INDEX_IF_NOT_EXISTS.md) | [下一篇：74 SHOW COLUMNS 与 SHOW STATS →](./74_SHOW_COLUMNS_与_SHOW_STATS.md)
