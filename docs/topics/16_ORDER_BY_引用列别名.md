# 16 ORDER BY 引用列别名

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：15 普通列 AS 别名](./15_普通列_AS_别名.md) | [下一篇：17 ORDER BY 引用输出列序号 →](./17_ORDER_BY_引用输出列序号.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 2 章 · 聚合、排序和去重 |
| 补丁编号与难度 | `09.patch` （高频 · 易） |
| SQL 写法 | `SELECT col AS alias FROM ... ORDER BY alias` |
| 同构变体 | ORDER BY 2 DESC |
| 验收记录 | 6 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：排序可能发生在投影之前。
- **代码变更**：把排序别名映射回绑定后的源字段，并检查重复别名。

## 代码文件修改顺序

1. `src/optimizer/planner.cpp`。将未限定表名的排序项先匹配投影别名，检查重名，并以绑定后的源字段构造排序键。

## 完整代码 Diff

### `src/parser/yacc.y`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -52,8 +52,8 @@</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_vals&gt; valueList</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_str&gt; tbName colName</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_strs&gt; tableList colNameList</div>
<div class="sbs-row sbs-del">%type &lt;sv_col&gt; col</div>
<div class="sbs-row sbs-del">%type &lt;sv_cols&gt; colList selector</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_set_clause&gt; setClause</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_set_clauses&gt; setClauses</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_cond&gt; condition</div>
<div class="sbs-hunk">@@ -368,16 +368,6 @@</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 收集普通 SELECT 中逗号分隔的显式输出列。 */</div>
<div class="sbs-row sbs-del">colList:</div>
<div class="sbs-row sbs-del">        col</div>
<div class="sbs-row sbs-del">    {</div>
<div class="sbs-row sbs-del">        $$ = std::vector&lt;std::shared_ptr&lt;Col&gt;&gt;{$1};</div>
<div class="sbs-row sbs-del">    }</div>
<div class="sbs-row sbs-del">    |   colList ',' col</div>
<div class="sbs-row sbs-del">    {</div>
<div class="sbs-row sbs-del">        $$.push_back($3);</div>
<div class="sbs-row sbs-del">    }</div>
<div class="sbs-row sbs-del">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 把比较符号映射为 AST 中统一使用的 SvCompOp 枚举。 */</div>
<div class="sbs-row sbs-ctx">op:</div>
<div class="sbs-hunk">@@ -445,7 +435,16 @@</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = {};</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-del">    |   colList</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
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
<div class="sbs-row sbs-ctx">/* 收集 FROM 的来源表。逗号和 JOIN 两种写法都向同一个列表追加表名。 */</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -52,8 +52,8 @@</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_vals&gt; valueList</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_str&gt; tbName colName</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_strs&gt; tableList colNameList</div>
<div class="sbs-row sbs-add">%type &lt;sv_col&gt; col selectItem</div>
<div class="sbs-row sbs-add">%type &lt;sv_cols&gt;  selector selectItems</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_set_clause&gt; setClause</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_set_clauses&gt; setClauses</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_cond&gt; condition</div>
<div class="sbs-hunk">@@ -368,16 +368,6 @@</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 收集普通 SELECT 中逗号分隔的显式输出列。 */</div>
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
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 把比较符号映射为 AST 中统一使用的 SvCompOp 枚举。 */</div>
<div class="sbs-row sbs-ctx">op:</div>
<div class="sbs-hunk">@@ -445,7 +435,16 @@</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = {};</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    |   selectItems</div>
<div class="sbs-row sbs-add">    ;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">selectItems:</div>
<div class="sbs-row sbs-add">        selectItem { $$ = {$1}; }</div>
<div class="sbs-row sbs-add">    |   selectItems ',' selectItem { $$ = std::move($1); $$.push_back($3); }</div>
<div class="sbs-row sbs-add">    ;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">selectItem:</div>
<div class="sbs-row sbs-add">        col optAlias { $$ = std::move($1); $$-&gt;alias = std::move($2); }</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 收集 FROM 的来源表。逗号和 JOIN 两种写法都向同一个列表追加表名。 */</div>
</div></div>
</div>
</div>

### `src/parser/ast.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -199,6 +199,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 列引用，如 id 或 users.id，由语义分析补全省略的表名。</div>
<div class="sbs-row sbs-ctx">struct Col : public Expr {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::string tab_name;  // 限定列所属的表名。SQL 省略表名前缀时为空字符串。</div>
<div class="sbs-row sbs-ctx">    std::string col_name;  // 被引用的列名。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -199,6 +199,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 列引用，如 id 或 users.id，由语义分析补全省略的表名。</div>
<div class="sbs-row sbs-ctx">struct Col : public Expr {</div>
<div class="sbs-row sbs-add">    std::string alias;</div>
<div class="sbs-row sbs-ctx">    std::string tab_name;  // 限定列所属的表名。SQL 省略表名前缀时为空字符串。</div>
<div class="sbs-row sbs-ctx">    std::string col_name;  // 被引用的列名。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
</div></div>
</div>
</div>

### `src/optimizer/plan.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/optimizer/plan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -125,6 +125,7 @@</div>
<div class="sbs-row sbs-ctx">        ~ProjectionPlan(){}</div>
<div class="sbs-row sbs-ctx">        std::shared_ptr&lt;Plan&gt; subplan_;</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;TabCol&gt; sel_cols_;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        </div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/plan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -125,6 +125,7 @@</div>
<div class="sbs-row sbs-ctx">        ~ProjectionPlan(){}</div>
<div class="sbs-row sbs-ctx">        std::shared_ptr&lt;Plan&gt; subplan_;</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;TabCol&gt; sel_cols_;</div>
<div class="sbs-row sbs-add">        std::vector&lt;std::string&gt; aliases_;</div>
<div class="sbs-row sbs-ctx">        </div>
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
<div class="sbs-hunk">@@ -290,6 +290,22 @@</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;SortKey&gt; keys;</div>
<div class="sbs-row sbs-ctx">    for (const auto&amp; order : stmt-&gt;order) {</div>
<div class="sbs-row sbs-ctx">        std::optional&lt;TabCol&gt; match;</div>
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
<div class="sbs-row sbs-ctx">        for (const auto&amp; table : query-&gt;tables) {</div>
<div class="sbs-row sbs-ctx">            if (!order-&gt;cols-&gt;tab_name.empty() &amp;&amp; table != order-&gt;cols-&gt;tab_name) {</div>
<div class="sbs-row sbs-ctx">                continue;</div>
<div class="sbs-hunk">@@ -333,10 +349,12 @@</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        return aggregate;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-del">    plannerRoot = std::make_shared&lt;ProjectionPlan&gt;(T_Projection, std::move(plannerRoot), </div>
<div class="sbs-row sbs-ctx">                                                        std::move(sel_cols));</div>
<div class="sbs-row sbs-del">&nbsp;</div>
<div class="sbs-row sbs-del">    return plannerRoot;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">}</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 查询规划总入口：根据 AST 语句类型，将语义分析生成的 Query 转换成对应的执行计划（Plan）</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/planner.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -290,6 +290,22 @@</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;SortKey&gt; keys;</div>
<div class="sbs-row sbs-ctx">    for (const auto&amp; order : stmt-&gt;order) {</div>
<div class="sbs-row sbs-ctx">        std::optional&lt;TabCol&gt; match;</div>
<div class="sbs-row sbs-add">        if (order-&gt;cols-&gt;tab_name.empty()) {</div>
<div class="sbs-row sbs-add">            for (const auto&amp; col : stmt-&gt;cols) {</div>
<div class="sbs-row sbs-add">                if (!col-&gt;alias.empty() &amp;&amp; col-&gt;alias == order-&gt;cols-&gt;col_name) {</div>
<div class="sbs-row sbs-add">                    if (match) throw AmbiguousColumnError(order-&gt;cols-&gt;col_name);</div>
<div class="sbs-row sbs-add">                    for (size_t ci = 0; ci &lt; query-&gt;cols.size(); ++ci) {</div>
<div class="sbs-row sbs-add">                        if (stmt-&gt;cols[ci].get() == col.get()) {</div>
<div class="sbs-row sbs-add">                            match = query-&gt;cols[ci]; break;</div>
<div class="sbs-row sbs-add">                        }</div>
<div class="sbs-row sbs-add">                    }</div>
<div class="sbs-row sbs-add">                }</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            if (match) {</div>
<div class="sbs-row sbs-add">                keys.emplace_back(std::move(*match), order-&gt;orderby_dir == ast::OrderBy_DESC);</div>
<div class="sbs-row sbs-add">                continue;</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; table : query-&gt;tables) {</div>
<div class="sbs-row sbs-ctx">            if (!order-&gt;cols-&gt;tab_name.empty() &amp;&amp; table != order-&gt;cols-&gt;tab_name) {</div>
<div class="sbs-row sbs-ctx">                continue;</div>
<div class="sbs-hunk">@@ -333,10 +349,12 @@</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        return aggregate;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    auto projection = std::make_shared&lt;ProjectionPlan&gt;(T_Projection, std::move(plannerRoot), </div>
<div class="sbs-row sbs-ctx">                                                        std::move(sel_cols));</div>
<div class="sbs-row sbs-add">    const auto stmt = std::dynamic_pointer_cast&lt;ast::SelectStmt&gt;(query-&gt;parse);</div>
<div class="sbs-row sbs-add">    for (const auto&amp; col : stmt-&gt;cols) projection-&gt;aliases_.push_back(col-&gt;alias);</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    return projection;</div>
<div class="sbs-row sbs-ctx">}</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 查询规划总入口：根据 AST 语句类型，将语义分析生成的 Query 转换成对应的执行计划（Plan）</div>
</div></div>
</div>
</div>

### `src/portal.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/portal.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -170,7 +170,7 @@</div>
<div class="sbs-row sbs-ctx">            // 1. 投影计划 -&gt; 投影算子：先递归造出子算子，再套一层投影（只保留 sel_cols_ 指定的列）</div>
<div class="sbs-row sbs-ctx">            return std::make_unique&lt;ProjectionExecutor&gt;(</div>
<div class="sbs-row sbs-ctx">                convert_plan_executor(x-&gt;subplan_, context),</div>
<div class="sbs-row sbs-del">                x-&gt;sel_cols_);</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">        } else if (auto x = std::dynamic_pointer_cast&lt;AggregatePlan&gt;(plan)) {</div>
<div class="sbs-row sbs-ctx">            // 2. 聚合计划 -&gt; 聚合算子（COUNT / MIN / MAX / SUM / AVG 最终都落在这里）：</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/portal.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -170,7 +170,7 @@</div>
<div class="sbs-row sbs-ctx">            // 1. 投影计划 -&gt; 投影算子：先递归造出子算子，再套一层投影（只保留 sel_cols_ 指定的列）</div>
<div class="sbs-row sbs-ctx">            return std::make_unique&lt;ProjectionExecutor&gt;(</div>
<div class="sbs-row sbs-ctx">                convert_plan_executor(x-&gt;subplan_, context),</div>
<div class="sbs-row sbs-add">                x-&gt;sel_cols_, x-&gt;aliases_);</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">        } else if (auto x = std::dynamic_pointer_cast&lt;AggregatePlan&gt;(plan)) {</div>
<div class="sbs-row sbs-ctx">            // 2. 聚合计划 -&gt; 聚合算子（COUNT / MIN / MAX / SUM / AVG 最终都落在这里）：</div>
</div></div>
</div>
</div>

### `src/execution/executor_projection.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/executor_projection.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -27,7 +27,8 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">   public:</div>
<div class="sbs-row sbs-ctx">    // 接收子算子，解析所选列的输入下标并计算投影结果的偏移及长度。</div>
<div class="sbs-row sbs-del">    ProjectionExecutor(std::unique_ptr&lt;AbstractExecutor&gt; prev, const std::vector&lt;TabCol&gt; &amp;sel_cols) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        prev_ = std::move(prev);</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // 按 SELECT 列表保存子记录的列下标，并为输出记录重新计算字段偏移。</div>
<div class="sbs-hunk">@@ -39,6 +40,7 @@</div>
<div class="sbs-row sbs-ctx">            auto col = *pos;</div>
<div class="sbs-row sbs-ctx">            col.offset = curr_offset;</div>
<div class="sbs-row sbs-ctx">            curr_offset += col.len;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            cols_.push_back(col);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        len_ = curr_offset;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/executor_projection.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -27,7 +27,8 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">   public:</div>
<div class="sbs-row sbs-ctx">    // 接收子算子，解析所选列的输入下标并计算投影结果的偏移及长度。</div>
<div class="sbs-row sbs-add">    ProjectionExecutor(std::unique_ptr&lt;AbstractExecutor&gt; prev, const std::vector&lt;TabCol&gt; &amp;sel_cols,</div>
<div class="sbs-row sbs-add">                       const std::vector&lt;std::string&gt;&amp; aliases = {}) {</div>
<div class="sbs-row sbs-ctx">        prev_ = std::move(prev);</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // 按 SELECT 列表保存子记录的列下标，并为输出记录重新计算字段偏移。</div>
<div class="sbs-hunk">@@ -39,6 +40,7 @@</div>
<div class="sbs-row sbs-ctx">            auto col = *pos;</div>
<div class="sbs-row sbs-ctx">            col.offset = curr_offset;</div>
<div class="sbs-row sbs-ctx">            curr_offset += col.len;</div>
<div class="sbs-row sbs-add">            if (!aliases.empty() &amp;&amp; !aliases[cols_.size()].empty()) col.name = aliases[cols_.size()];</div>
<div class="sbs-row sbs-ctx">            cols_.push_back(col);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        len_ = curr_offset;</div>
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
select id as k, s from t order by k desc;
select s as label from t order by label asc;
```

**结果核对（output.txt 增量）**

```text
--- 第 5 条 ---
| k | s |
| 5 | zz |
| 3 | a_c |
| 1 | abc |
--- 第 6 条 ---
| label |
| a_c |
| abc |
| zz |
```

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：15 普通列 AS 别名](./15_普通列_AS_别名.md) | [下一篇：17 ORDER BY 引用输出列序号 →](./17_ORDER_BY_引用输出列序号.md)
