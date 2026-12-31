# 75 UPDATE / DELETE 支持 ORDER BY 与 LIMIT

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：74 SHOW COLUMNS 与 SHOW STATS](./74_SHOW_COLUMNS_与_SHOW_STATS.md) | [下一篇：76 LOAD DATA INFILE →](./76_LOAD_DATA_INFILE.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 6 章 · 表管理、数据写入和诊断 |
| 补丁编号与难度 | `66.patch` （中频 · 中） |
| SQL 写法 | `UPDATE/DELETE ... ORDER BY ... LIMIT n` |
| 同构变体 | SELECT ORDER BY / LIMIT |
| 验收记录 | 11 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：批量修改或清理最旧/前 N 条数据时需结合排序与限量。
- **代码变更**：让 SortExecutor 随记录（含磁盘归并段）保留 Rid，并在 Update/Delete 规划中挂接 SortPlan 收集目标 Rid。
- **实现范围**：已独立于基线实现并验收（支持有无 WHERE 组合）。

## 代码文件修改顺序

1. `src/parser/yacc.y`。在语法规则中接纳新语句或子句并构造 AST 节点。
2. `src/parser/ast.h`。扩充语法树节点、枚举或语义值字段。
3. `src/optimizer/planner.cpp`。将 Query 转化为对应的扫描、过滤、连接、排序或 DDL 计划。
4. `src/execution/execution_sort.h`。在排序算子中维护排序键、NULL 顺序与 Rid。

## 完整代码 Diff

### `src/parser/yacc.y`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -179,15 +179,15 @@</div>
<div class="sbs-row sbs-ctx">        // 保留待插入的表名及一行的值列表。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;InsertStmt&gt;($3, $6);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-del">    |   DELETE FROM tbName optWhereClause</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 保留目标表名和可选的筛选条件。</div>
<div class="sbs-row sbs-del">        $$ = std::make_shared&lt;DeleteStmt&gt;($3, $4);</div>
<div class="sbs-row sbs-del">    }</div>
<div class="sbs-row sbs-del">    |   UPDATE tbName SET setClauses optWhereClause</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 保留目标表、SET 赋值列表及可选的筛选条件。</div>
<div class="sbs-row sbs-del">        $$ = std::make_shared&lt;UpdateStmt&gt;($2, $4, $5);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    |   SELECT selector FROM tableList optWhereClause opt_order_clause opt_limit</div>
<div class="sbs-row sbs-ctx">    {</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -179,15 +179,15 @@</div>
<div class="sbs-row sbs-ctx">        // 保留待插入的表名及一行的值列表。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;InsertStmt&gt;($3, $6);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    |   DELETE FROM tbName optWhereClause opt_order_clause opt_limit</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 保留目标表名和可选的筛选条件。</div>
<div class="sbs-row sbs-add">        $$ = std::make_shared&lt;DeleteStmt&gt;($3, $4, $5, $6);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    |   UPDATE tbName SET setClauses optWhereClause opt_order_clause opt_limit</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 保留目标表、SET 赋值列表及可选的筛选条件。</div>
<div class="sbs-row sbs-add">        $$ = std::make_shared&lt;UpdateStmt&gt;($2, $4, $5, $6, $7);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    |   SELECT selector FROM tableList optWhereClause opt_order_clause opt_limit</div>
<div class="sbs-row sbs-ctx">    {</div>
</div></div>
</div>
</div>

### `src/parser/ast.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -252,10 +252,14 @@</div>
<div class="sbs-row sbs-ctx">struct DeleteStmt : public TreeNode {</div>
<div class="sbs-row sbs-ctx">    std::string tab_name;  // 要删除记录的表名。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;BinaryExpr&gt;&gt; conds;  // WHERE 的 AND 条件，无 WHERE 时为空。</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保存 DELETE 的目标表名和筛选条件。</div>
<div class="sbs-row sbs-del">    DeleteStmt(std::string tab_name_, std::vector&lt;std::shared_ptr&lt;BinaryExpr&gt;&gt; conds_) :</div>
<div class="sbs-row sbs-del">            tab_name(std::move(tab_name_)), conds(std::move(conds_)) {}</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// UPDATE 语句节点，同时记录如何修改和要筛选哪些行。</div>
<div class="sbs-hunk">@@ -263,12 +267,16 @@</div>
<div class="sbs-row sbs-ctx">    std::string tab_name;  // 要更新记录的表名。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;SetClause&gt;&gt; set_clauses;  // 按 SQL 顺序保存的 SET 赋值项。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;BinaryExpr&gt;&gt; conds;  // WHERE 的 AND 条件，无 WHERE 时为空。</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保存 UPDATE 的目标表名、SET 赋值列表和筛选条件。</div>
<div class="sbs-row sbs-ctx">    UpdateStmt(std::string tab_name_,</div>
<div class="sbs-row sbs-ctx">               std::vector&lt;std::shared_ptr&lt;SetClause&gt;&gt; set_clauses_,</div>
<div class="sbs-row sbs-del">               std::vector&lt;std::shared_ptr&lt;BinaryExpr&gt;&gt; conds_) :</div>
<div class="sbs-row sbs-del">            tab_name(std::move(tab_name_)), set_clauses(std::move(set_clauses_)), conds(std::move(conds_)) {}</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 描述两个表之间连接关系的节点。</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -252,10 +252,14 @@</div>
<div class="sbs-row sbs-ctx">struct DeleteStmt : public TreeNode {</div>
<div class="sbs-row sbs-ctx">    std::string tab_name;  // 要删除记录的表名。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;BinaryExpr&gt;&gt; conds;  // WHERE 的 AND 条件，无 WHERE 时为空。</div>
<div class="sbs-row sbs-add">    std::vector&lt;std::shared_ptr&lt;OrderBy&gt;&gt; order;</div>
<div class="sbs-row sbs-add">    std::optional&lt;size_t&gt; limit;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保存 DELETE 的目标表名和筛选条件。</div>
<div class="sbs-row sbs-add">    DeleteStmt(std::string tab_name_, std::vector&lt;std::shared_ptr&lt;BinaryExpr&gt;&gt; conds_,</div>
<div class="sbs-row sbs-add">               std::vector&lt;std::shared_ptr&lt;OrderBy&gt;&gt; order_ = {}, std::optional&lt;size_t&gt; limit_ = std::nullopt) :</div>
<div class="sbs-row sbs-add">            tab_name(std::move(tab_name_)), conds(std::move(conds_)),</div>
<div class="sbs-row sbs-add">            order(std::move(order_)), limit(limit_) {}</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// UPDATE 语句节点，同时记录如何修改和要筛选哪些行。</div>
<div class="sbs-hunk">@@ -263,12 +267,16 @@</div>
<div class="sbs-row sbs-ctx">    std::string tab_name;  // 要更新记录的表名。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;SetClause&gt;&gt; set_clauses;  // 按 SQL 顺序保存的 SET 赋值项。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;BinaryExpr&gt;&gt; conds;  // WHERE 的 AND 条件，无 WHERE 时为空。</div>
<div class="sbs-row sbs-add">    std::vector&lt;std::shared_ptr&lt;OrderBy&gt;&gt; order;</div>
<div class="sbs-row sbs-add">    std::optional&lt;size_t&gt; limit;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保存 UPDATE 的目标表名、SET 赋值列表和筛选条件。</div>
<div class="sbs-row sbs-ctx">    UpdateStmt(std::string tab_name_,</div>
<div class="sbs-row sbs-ctx">               std::vector&lt;std::shared_ptr&lt;SetClause&gt;&gt; set_clauses_,</div>
<div class="sbs-row sbs-add">               std::vector&lt;std::shared_ptr&lt;BinaryExpr&gt;&gt; conds_,</div>
<div class="sbs-row sbs-add">               std::vector&lt;std::shared_ptr&lt;OrderBy&gt;&gt; order_ = {}, std::optional&lt;size_t&gt; limit_ = std::nullopt) :</div>
<div class="sbs-row sbs-add">            tab_name(std::move(tab_name_)), set_clauses(std::move(set_clauses_)), conds(std::move(conds_)),</div>
<div class="sbs-row sbs-add">            order(std::move(order_)), limit(limit_) {}</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 描述两个表之间连接关系的节点。</div>
</div></div>
</div>
</div>

### `src/optimizer/planner.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/optimizer/planner.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -393,6 +393,14 @@</div>
<div class="sbs-row sbs-ctx">            table_scan_executors =</div>
<div class="sbs-row sbs-ctx">                std::make_shared&lt;ScanPlan&gt;(T_IndexScan, sm_manager_, x-&gt;tab_name, query-&gt;conds, index_col_names);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // 把扫描计划作为子节点，包进外层的 Delete 计划中</div>
<div class="sbs-row sbs-ctx">        plannerRoot = std::make_shared&lt;DMLPlan&gt;(T_Delete, table_scan_executors, x-&gt;tab_name,</div>
<div class="sbs-hunk">@@ -411,6 +419,14 @@</div>
<div class="sbs-row sbs-ctx">        } else {                     // 命中索引 -&gt; 索引扫描</div>
<div class="sbs-row sbs-ctx">            table_scan_executors =</div>
<div class="sbs-row sbs-ctx">                std::make_shared&lt;ScanPlan&gt;(T_IndexScan, sm_manager_, x-&gt;tab_name, query-&gt;conds, index_col_names);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // 把扫描计划和 SET 赋值列表（query-&gt;set_clauses）一起包进 Update 计划</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/planner.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -393,6 +393,14 @@</div>
<div class="sbs-row sbs-ctx">            table_scan_executors =</div>
<div class="sbs-row sbs-ctx">                std::make_shared&lt;ScanPlan&gt;(T_IndexScan, sm_manager_, x-&gt;tab_name, query-&gt;conds, index_col_names);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-add">        if (!x-&gt;order.empty() || x-&gt;limit) {</div>
<div class="sbs-row sbs-add">            std::vector&lt;SortKey&gt; keys;</div>
<div class="sbs-row sbs-add">            for (const auto&amp; ord : x-&gt;order) {</div>
<div class="sbs-row sbs-add">                auto col = sm_manager_-&gt;db_.get_table(x-&gt;tab_name).get_col(ord-&gt;cols-&gt;col_name);</div>
<div class="sbs-row sbs-add">                keys.emplace_back(TabCol{x-&gt;tab_name, col-&gt;name}, ord-&gt;orderby_dir == ast::OrderBy_DESC);</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            table_scan_executors = std::make_shared&lt;SortPlan&gt;(std::move(table_scan_executors), std::move(keys), x-&gt;limit);</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // 把扫描计划作为子节点，包进外层的 Delete 计划中</div>
<div class="sbs-row sbs-ctx">        plannerRoot = std::make_shared&lt;DMLPlan&gt;(T_Delete, table_scan_executors, x-&gt;tab_name,</div>
<div class="sbs-hunk">@@ -411,6 +419,14 @@</div>
<div class="sbs-row sbs-ctx">        } else {                     // 命中索引 -&gt; 索引扫描</div>
<div class="sbs-row sbs-ctx">            table_scan_executors =</div>
<div class="sbs-row sbs-ctx">                std::make_shared&lt;ScanPlan&gt;(T_IndexScan, sm_manager_, x-&gt;tab_name, query-&gt;conds, index_col_names);</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        if (!x-&gt;order.empty() || x-&gt;limit) {</div>
<div class="sbs-row sbs-add">            std::vector&lt;SortKey&gt; keys;</div>
<div class="sbs-row sbs-add">            for (const auto&amp; ord : x-&gt;order) {</div>
<div class="sbs-row sbs-add">                auto col = sm_manager_-&gt;db_.get_table(x-&gt;tab_name).get_col(ord-&gt;cols-&gt;col_name);</div>
<div class="sbs-row sbs-add">                keys.emplace_back(TabCol{x-&gt;tab_name, col-&gt;name}, ord-&gt;orderby_dir == ast::OrderBy_DESC);</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            table_scan_executors = std::make_shared&lt;SortPlan&gt;(std::move(table_scan_executors), std::move(keys), x-&gt;limit);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // 把扫描计划和 SET 赋值列表（query-&gt;set_clauses）一起包进 Update 计划</div>
</div></div>
</div>
</div>

### `src/execution/execution_sort.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/execution_sort.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -18,9 +18,15 @@</div>
<div class="sbs-row sbs-ctx">class SortExecutor : public AbstractExecutor {</div>
<div class="sbs-row sbs-ctx">    using File = std::unique_ptr&lt;std::FILE, decltype(&amp;std::fclose)&gt;;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    struct RunRow {</div>
<div class="sbs-row sbs-ctx">        size_t run;</div>
<div class="sbs-row sbs-ctx">        std::shared_ptr&lt;RmRecord&gt; row;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    };</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    struct MergeOrder {</div>
<div class="sbs-hunk">@@ -35,7 +41,7 @@</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::pair&lt;ColMeta, bool&gt;&gt; keys_;</div>
<div class="sbs-row sbs-ctx">    std::optional&lt;size_t&gt; limit_;</div>
<div class="sbs-row sbs-ctx">    size_t emitted_ = 0;</div>
<div class="sbs-row sbs-del">    std::vector&lt;std::unique_ptr&lt;RmRecord&gt;&gt; memory_;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;File&gt; runs_;</div>
<div class="sbs-row sbs-ctx">    std::priority_queue&lt;RunRow, std::vector&lt;RunRow&gt;, MergeOrder&gt; merge_{MergeOrder{this}};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -60,16 +66,20 @@</div>
<div class="sbs-row sbs-ctx">        return file;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-del">    void write_row(std::FILE* file, const RmRecord&amp; row) {</div>
<div class="sbs-row sbs-del">        if (std::fwrite(row.data, tupleLen(), 1, file) != 1) {</div>
<div class="sbs-row sbs-ctx">            throw UnixError();</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    void read_head(size_t i) {</div>
<div class="sbs-row sbs-ctx">        auto row = std::make_shared&lt;RmRecord&gt;(tupleLen());</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        if (std::fread(row-&gt;data, tupleLen(), 1, runs_[i].get()) == 1) {</div>
<div class="sbs-row sbs-del">            merge_.push({i, std::move(row)});</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        } else if (std::ferror(runs_[i].get())) {</div>
<div class="sbs-row sbs-ctx">            throw UnixError();</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-hunk">@@ -88,7 +98,7 @@</div>
<div class="sbs-row sbs-ctx">        while (!merge_.empty()) {</div>
<div class="sbs-row sbs-ctx">            const auto row = merge_.top();</div>
<div class="sbs-row sbs-ctx">            merge_.pop();</div>
<div class="sbs-row sbs-del">            write_row(output.get(), *row.row);</div>
<div class="sbs-row sbs-ctx">            read_head(row.run);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        runs_.clear();</div>
<div class="sbs-hunk">@@ -97,7 +107,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    void sort_memory() {</div>
<div class="sbs-row sbs-ctx">        std::stable_sort(memory_.begin(), memory_.end(), [this](const auto&amp; a, const auto&amp; b) {</div>
<div class="sbs-row sbs-del">            return compare(*a, *b) &lt; 0;</div>
<div class="sbs-row sbs-ctx">        });</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -105,7 +115,7 @@</div>
<div class="sbs-row sbs-ctx">        sort_memory();</div>
<div class="sbs-row sbs-ctx">        auto run = temp_run();</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; row : memory_) {</div>
<div class="sbs-row sbs-del">            write_row(run.get(), *row);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        memory_.clear();</div>
<div class="sbs-row sbs-ctx">        runs_.push_back(std::move(run));</div>
<div class="sbs-hunk">@@ -139,7 +149,7 @@</div>
<div class="sbs-row sbs-ctx">        // 结果超过内存预算时生成磁盘归并段，输出时每段只保留一行。</div>
<div class="sbs-row sbs-ctx">        const size_t max_rows = std::max&lt;size_t&gt;(1, 8 * 1024 * 1024 / (tupleLen() + sizeof(RmRecord) + sizeof(void*)));</div>
<div class="sbs-row sbs-ctx">        for (; !child_-&gt;is_end(); child_-&gt;nextTuple()) {</div>
<div class="sbs-row sbs-del">            memory_.push_back(child_-&gt;Next());</div>
<div class="sbs-row sbs-ctx">            if (memory_.size() == max_rows) {</div>
<div class="sbs-row sbs-ctx">                spill();</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-hunk">@@ -187,11 +197,16 @@</div>
<div class="sbs-row sbs-ctx">        if (keys_.empty()) {</div>
<div class="sbs-row sbs-ctx">            return child_-&gt;Next();</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-del">        return std::make_unique&lt;RmRecord&gt;(runs_.empty() ? *memory_[emitted_] : *merge_.top().row);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    bool is_null(size_t column) const override { return keys_.empty() &amp;&amp; child_-&gt;is_null(column); }</div>
<div class="sbs-row sbs-ctx">    size_t tupleLen() const override { return child_-&gt;tupleLen(); }</div>
<div class="sbs-row sbs-ctx">    const std::vector&lt;ColMeta&gt;&amp; cols() const override { return child_-&gt;cols(); }</div>
<div class="sbs-row sbs-del">    Rid &amp;rid() override { return _abstract_rid; }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">};</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/execution_sort.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -18,9 +18,15 @@</div>
<div class="sbs-row sbs-ctx">class SortExecutor : public AbstractExecutor {</div>
<div class="sbs-row sbs-ctx">    using File = std::unique_ptr&lt;std::FILE, decltype(&amp;std::fclose)&gt;;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">    struct MemRow {</div>
<div class="sbs-row sbs-add">        std::shared_ptr&lt;RmRecord&gt; row;</div>
<div class="sbs-row sbs-add">        Rid rid{};</div>
<div class="sbs-row sbs-add">    };</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-ctx">    struct RunRow {</div>
<div class="sbs-row sbs-ctx">        size_t run;</div>
<div class="sbs-row sbs-ctx">        std::shared_ptr&lt;RmRecord&gt; row;</div>
<div class="sbs-row sbs-add">        Rid rid{};</div>
<div class="sbs-row sbs-ctx">    };</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    struct MergeOrder {</div>
<div class="sbs-hunk">@@ -35,7 +41,7 @@</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::pair&lt;ColMeta, bool&gt;&gt; keys_;</div>
<div class="sbs-row sbs-ctx">    std::optional&lt;size_t&gt; limit_;</div>
<div class="sbs-row sbs-ctx">    size_t emitted_ = 0;</div>
<div class="sbs-row sbs-add">    std::vector&lt;MemRow&gt; memory_;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;File&gt; runs_;</div>
<div class="sbs-row sbs-ctx">    std::priority_queue&lt;RunRow, std::vector&lt;RunRow&gt;, MergeOrder&gt; merge_{MergeOrder{this}};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -60,16 +66,20 @@</div>
<div class="sbs-row sbs-ctx">        return file;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">    void write_row(std::FILE* file, const RmRecord&amp; row, const Rid&amp; rid) {</div>
<div class="sbs-row sbs-add">        if (std::fwrite(row.data, tupleLen(), 1, file) != 1 || std::fwrite(&amp;rid, sizeof(Rid), 1, file) != 1) {</div>
<div class="sbs-row sbs-ctx">            throw UnixError();</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    void read_head(size_t i) {</div>
<div class="sbs-row sbs-ctx">        auto row = std::make_shared&lt;RmRecord&gt;(tupleLen());</div>
<div class="sbs-row sbs-add">        Rid rid{};</div>
<div class="sbs-row sbs-ctx">        if (std::fread(row-&gt;data, tupleLen(), 1, runs_[i].get()) == 1) {</div>
<div class="sbs-row sbs-add">            if (std::fread(&amp;rid, sizeof(Rid), 1, runs_[i].get()) != 1) {</div>
<div class="sbs-row sbs-add">                throw UnixError();</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            merge_.push({i, std::move(row), rid});</div>
<div class="sbs-row sbs-ctx">        } else if (std::ferror(runs_[i].get())) {</div>
<div class="sbs-row sbs-ctx">            throw UnixError();</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-hunk">@@ -88,7 +98,7 @@</div>
<div class="sbs-row sbs-ctx">        while (!merge_.empty()) {</div>
<div class="sbs-row sbs-ctx">            const auto row = merge_.top();</div>
<div class="sbs-row sbs-ctx">            merge_.pop();</div>
<div class="sbs-row sbs-add">            write_row(output.get(), *row.row, row.rid);</div>
<div class="sbs-row sbs-ctx">            read_head(row.run);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        runs_.clear();</div>
<div class="sbs-hunk">@@ -97,7 +107,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    void sort_memory() {</div>
<div class="sbs-row sbs-ctx">        std::stable_sort(memory_.begin(), memory_.end(), [this](const auto&amp; a, const auto&amp; b) {</div>
<div class="sbs-row sbs-add">            return compare(*a.row, *b.row) &lt; 0;</div>
<div class="sbs-row sbs-ctx">        });</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -105,7 +115,7 @@</div>
<div class="sbs-row sbs-ctx">        sort_memory();</div>
<div class="sbs-row sbs-ctx">        auto run = temp_run();</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; row : memory_) {</div>
<div class="sbs-row sbs-add">            write_row(run.get(), *row.row, row.rid);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        memory_.clear();</div>
<div class="sbs-row sbs-ctx">        runs_.push_back(std::move(run));</div>
<div class="sbs-hunk">@@ -139,7 +149,7 @@</div>
<div class="sbs-row sbs-ctx">        // 结果超过内存预算时生成磁盘归并段，输出时每段只保留一行。</div>
<div class="sbs-row sbs-ctx">        const size_t max_rows = std::max&lt;size_t&gt;(1, 8 * 1024 * 1024 / (tupleLen() + sizeof(RmRecord) + sizeof(void*)));</div>
<div class="sbs-row sbs-ctx">        for (; !child_-&gt;is_end(); child_-&gt;nextTuple()) {</div>
<div class="sbs-row sbs-add">            memory_.push_back({std::shared_ptr&lt;RmRecord&gt;(child_-&gt;Next().release()), child_-&gt;rid()});</div>
<div class="sbs-row sbs-ctx">            if (memory_.size() == max_rows) {</div>
<div class="sbs-row sbs-ctx">                spill();</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-hunk">@@ -187,11 +197,16 @@</div>
<div class="sbs-row sbs-ctx">        if (keys_.empty()) {</div>
<div class="sbs-row sbs-ctx">            return child_-&gt;Next();</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-add">        return std::make_unique&lt;RmRecord&gt;(runs_.empty() ? *memory_[emitted_].row : *merge_.top().row);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    bool is_null(size_t column) const override { return keys_.empty() &amp;&amp; child_-&gt;is_null(column); }</div>
<div class="sbs-row sbs-ctx">    size_t tupleLen() const override { return child_-&gt;tupleLen(); }</div>
<div class="sbs-row sbs-ctx">    const std::vector&lt;ColMeta&gt;&amp; cols() const override { return child_-&gt;cols(); }</div>
<div class="sbs-row sbs-add">    Rid &amp;rid() override {</div>
<div class="sbs-row sbs-add">        if (keys_.empty()) return child_-&gt;rid();</div>
<div class="sbs-row sbs-add">        if (is_end()) return _abstract_rid;</div>
<div class="sbs-row sbs-add">        _abstract_rid = runs_.empty() ? memory_[emitted_].rid : merge_.top().rid;</div>
<div class="sbs-row sbs-add">        return _abstract_rid;</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">};</div>
</div></div>
</div>
</div>

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table t(id int, v int);
insert into t values(1, 30);
insert into t values(2, 10);
insert into t values(3, 20);
insert into t values(4, 40);
update t set v = 0 order by v asc limit 2;
select id, v from t order by id;
delete from t order by id desc limit 2;
select id, v from t order by id;
delete from t where v >= 0 limit 1;
select count(*) from t;
```

**结果核对（output.txt 增量）**

```text
--- 第 7 条 ---
| id | v |
| 1 | 30 |
| 2 | 0 |
| 3 | 0 |
| 4 | 40 |
--- 第 9 条 ---
| id | v |
| 1 | 30 |
| 2 | 0 |
--- 第 11 条 ---
| COUNT(*) |
| 1 |
```

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：74 SHOW COLUMNS 与 SHOW STATS](./74_SHOW_COLUMNS_与_SHOW_STATS.md) | [下一篇：76 LOAD DATA INFILE →](./76_LOAD_DATA_INFILE.md)
