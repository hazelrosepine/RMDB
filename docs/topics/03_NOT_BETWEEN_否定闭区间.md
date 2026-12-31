# 03 NOT BETWEEN 否定闭区间

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：02 BETWEEN 与闭区间](./02_BETWEEN_与闭区间.md) | [下一篇：04 LIKE 与 NOT LIKE →](./04_LIKE_与_NOT_LIKE.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 1 章 · 比较运算与 WHERE |
| 补丁编号与难度 | `46.patch` （高频 · 易） |
| SQL 写法 | `... NOT BETWEEN ... AND ...` |
| 同构变体 | BETWEEN |
| 验收记录 | 9 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：否定范围应排除上下界及其间的所有记录。
- **代码变更**：把闭区间内的两个比较放进同一条件组，再对整组取反。
- **实现范围**：支持 SELECT、UPDATE 和 DELETE 的 WHERE。

## 代码文件修改顺序

1. `src/parser/yacc.y`。为列增加 NOT BETWEEN 产生式，构造一个取反的闭区间条件组，使它可以和外层 AND、OR 继续组合。

## 完整代码 Diff

### `src/parser/lex.l`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -96,6 +96,8 @@</div>
<div class="sbs-row sbs-ctx">"SET" { return SET; /* 引出 UPDATE 的赋值项。 */ }</div>
<div class="sbs-row sbs-ctx">"SELECT" { return SELECT; /* 查询数据。 */ }</div>
<div class="sbs-row sbs-ctx">"COUNT" { return COUNT; /* 计数聚合函数。 */ }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">"MIN" { return MIN; /* 最小值聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"MAX" { return MAX; /* 最大值聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"SUM" { return SUM; /* 求和聚合函数。 */ }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -96,6 +96,8 @@</div>
<div class="sbs-row sbs-ctx">"SET" { return SET; /* 引出 UPDATE 的赋值项。 */ }</div>
<div class="sbs-row sbs-ctx">"SELECT" { return SELECT; /* 查询数据。 */ }</div>
<div class="sbs-row sbs-ctx">"COUNT" { return COUNT; /* 计数聚合函数。 */ }</div>
<div class="sbs-row sbs-add">"BETWEEN" { return BETWEEN; }</div>
<div class="sbs-row sbs-add">"NOT" { return NOT; }</div>
<div class="sbs-row sbs-ctx">"MIN" { return MIN; /* 最小值聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"MAX" { return MAX; /* 最大值聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"SUM" { return SUM; /* 求和聚合函数。 */ }</div>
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
<div class="sbs-hunk">@@ -331,6 +332,14 @@</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;BinaryExpr&gt;($1, $2, $3);</div>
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
<div class="sbs-row sbs-ctx">/* 允许省略 WHERE，也可返回 WHERE 后的条件列表。 */</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -32,6 +32,7 @@</div>
<div class="sbs-row sbs-ctx">// 声明关键字记号。Flex 的规则返回这里定义的编号。</div>
<div class="sbs-row sbs-ctx">%token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY</div>
<div class="sbs-row sbs-ctx">WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY</div>
<div class="sbs-row sbs-add">%token BETWEEN NOT</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-ctx">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -331,6 +332,14 @@</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;BinaryExpr&gt;($1, $2, $3);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    |   col NOT BETWEEN value AND value</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        $$ = std::make_shared&lt;BinaryExpr&gt;(</div>
<div class="sbs-row sbs-add">            std::vector&lt;std::vector&lt;std::shared_ptr&lt;BinaryExpr&gt;&gt;&gt;{</div>
<div class="sbs-row sbs-add">                {std::make_shared&lt;BinaryExpr&gt;($1, SV_OP_LT, $4)},</div>
<div class="sbs-row sbs-add">                {std::make_shared&lt;BinaryExpr&gt;($1, SV_OP_GT, $6)}},</div>
<div class="sbs-row sbs-add">            false);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 允许省略 WHERE，也可返回 WHERE 后的条件列表。 */</div>
</div></div>
</div>
</div>

### `src/parser/ast.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -222,6 +222,12 @@</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Col&gt; lhs;  // 比较左侧的列引用。</div>
<div class="sbs-row sbs-ctx">    SvCompOp op;  // 两侧使用的比较运算符。</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Expr&gt; rhs;  // 比较右侧的表达式，可以是列或字面量。</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保存比较条件的左列、比较操作符和右侧表达式。</div>
<div class="sbs-row sbs-ctx">    BinaryExpr(std::shared_ptr&lt;Col&gt; lhs_, SvCompOp op_, std::shared_ptr&lt;Expr&gt; rhs_) :</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -222,6 +222,12 @@</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Col&gt; lhs;  // 比较左侧的列引用。</div>
<div class="sbs-row sbs-ctx">    SvCompOp op;  // 两侧使用的比较运算符。</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Expr&gt; rhs;  // 比较右侧的表达式，可以是列或字面量。</div>
<div class="sbs-row sbs-add">    std::vector&lt;std::vector&lt;std::shared_ptr&lt;BinaryExpr&gt;&gt;&gt; alternatives;</div>
<div class="sbs-row sbs-add">    bool negate = false;</div>
<div class="sbs-row sbs-add">    bool unknown = false;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    BinaryExpr(std::vector&lt;std::vector&lt;std::shared_ptr&lt;BinaryExpr&gt;&gt;&gt; groups, bool negate_)</div>
<div class="sbs-row sbs-add">        : op(SV_OP_EQ), alternatives(std::move(groups)), negate(negate_) {}</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保存比较条件的左列、比较操作符和右侧表达式。</div>
<div class="sbs-row sbs-ctx">    BinaryExpr(std::shared_ptr&lt;Col&gt; lhs_, SvCompOp op_, std::shared_ptr&lt;Expr&gt; rhs_) :</div>
</div></div>
</div>
</div>

### `src/common/common.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/common/common.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -115,6 +115,9 @@</div>
<div class="sbs-row sbs-ctx">    bool is_rhs_val;  // true if right-hand side is a value (not a column)</div>
<div class="sbs-row sbs-ctx">    TabCol rhs_col;   // right-hand side column</div>
<div class="sbs-row sbs-ctx">    Value rhs_val;    // right-hand side value</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 执行层通过绑定后的目标列和编码值来更新记录的指定字段。</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/common/common.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -115,6 +115,9 @@</div>
<div class="sbs-row sbs-ctx">    bool is_rhs_val;  // true if right-hand side is a value (not a column)</div>
<div class="sbs-row sbs-ctx">    TabCol rhs_col;   // right-hand side column</div>
<div class="sbs-row sbs-ctx">    Value rhs_val;    // right-hand side value</div>
<div class="sbs-row sbs-add">    std::vector&lt;std::vector&lt;Condition&gt;&gt; alternatives;</div>
<div class="sbs-row sbs-add">    bool negate = false;</div>
<div class="sbs-row sbs-add">    bool unknown = false;</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 执行层通过绑定后的目标列和编码值来更新记录的指定字段。</div>
</div></div>
</div>
</div>

### `src/analyze/analyze.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/analyze/analyze.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -155,7 +155,21 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 2. 遍历 WHERE 子句里的每一个二元比较表达式（如 id &gt; 10、a.id = b.id）</div>
<div class="sbs-row sbs-ctx">    for (auto &amp;expr : sv_conds) {</div>
<div class="sbs-row sbs-del">        Condition cond;</div>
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
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // 3. 提取左侧列（表名此时可能为空，留给后面的 check_clause 补全）</div>
<div class="sbs-row sbs-ctx">        cond.lhs_col = {.tab_name = expr-&gt;lhs-&gt;tab_name, .col_name = expr-&gt;lhs-&gt;col_name};</div>
<div class="sbs-hunk">@@ -186,6 +200,11 @@</div>
<div class="sbs-row sbs-ctx">    get_all_cols(tab_names, all_cols);</div>
<div class="sbs-row sbs-ctx">    // Get raw values in where clause</div>
<div class="sbs-row sbs-ctx">    for (auto &amp;cond : conds) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // Infer table name from column name</div>
<div class="sbs-row sbs-ctx">        cond.lhs_col = check_column(all_cols, cond.lhs_col);</div>
<div class="sbs-row sbs-ctx">        if (!cond.is_rhs_val) {</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/analyze/analyze.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -155,7 +155,21 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 2. 遍历 WHERE 子句里的每一个二元比较表达式（如 id &gt; 10、a.id = b.id）</div>
<div class="sbs-row sbs-ctx">    for (auto &amp;expr : sv_conds) {</div>
<div class="sbs-row sbs-add">        Condition cond{};</div>
<div class="sbs-row sbs-add">        if (expr-&gt;unknown) {</div>
<div class="sbs-row sbs-add">            cond.unknown = true;</div>
<div class="sbs-row sbs-add">            conds.push_back(std::move(cond));</div>
<div class="sbs-row sbs-add">            continue;</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        if (!expr-&gt;alternatives.empty()) {</div>
<div class="sbs-row sbs-add">            cond.negate = expr-&gt;negate;</div>
<div class="sbs-row sbs-add">            for (const auto&amp; alt : expr-&gt;alternatives) {</div>
<div class="sbs-row sbs-add">                auto&amp; group = cond.alternatives.emplace_back();</div>
<div class="sbs-row sbs-add">                get_clause(alt, group);</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            conds.push_back(std::move(cond));</div>
<div class="sbs-row sbs-add">            continue;</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // 3. 提取左侧列（表名此时可能为空，留给后面的 check_clause 补全）</div>
<div class="sbs-row sbs-ctx">        cond.lhs_col = {.tab_name = expr-&gt;lhs-&gt;tab_name, .col_name = expr-&gt;lhs-&gt;col_name};</div>
<div class="sbs-hunk">@@ -186,6 +200,11 @@</div>
<div class="sbs-row sbs-ctx">    get_all_cols(tab_names, all_cols);</div>
<div class="sbs-row sbs-ctx">    // Get raw values in where clause</div>
<div class="sbs-row sbs-ctx">    for (auto &amp;cond : conds) {</div>
<div class="sbs-row sbs-add">        if (cond.unknown) continue;</div>
<div class="sbs-row sbs-add">        if (!cond.alternatives.empty()) {</div>
<div class="sbs-row sbs-add">            for (auto&amp; group : cond.alternatives) check_clause(tab_names, group);</div>
<div class="sbs-row sbs-add">            continue;</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-ctx">        // Infer table name from column name</div>
<div class="sbs-row sbs-ctx">        cond.lhs_col = check_column(all_cols, cond.lhs_col);</div>
<div class="sbs-row sbs-ctx">        if (!cond.is_rhs_val) {</div>
</div></div>
</div>
</div>

### `src/optimizer/plan.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/optimizer/plan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -128,6 +128,15 @@</div>
<div class="sbs-row sbs-ctx">        </div>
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
<div class="sbs-row sbs-ctx">class AggregatePlan : public Plan {</div>
<div class="sbs-row sbs-ctx">public:</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Plan&gt; subplan_;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/plan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -128,6 +128,15 @@</div>
<div class="sbs-row sbs-ctx">        </div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">class FilterPlan : public Plan {</div>
<div class="sbs-row sbs-add">public:</div>
<div class="sbs-row sbs-add">    std::shared_ptr&lt;Plan&gt; child_;</div>
<div class="sbs-row sbs-add">    std::vector&lt;Condition&gt; predicates_;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    FilterPlan(std::shared_ptr&lt;Plan&gt; child, std::vector&lt;Condition&gt; predicates)</div>
<div class="sbs-row sbs-add">        : child_(std::move(child)), predicates_(std::move(predicates)) { tag = T_Invalid; }</div>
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
<div class="sbs-hunk">@@ -156,7 +156,19 @@</div>
<div class="sbs-row sbs-ctx">// 先生成扫描和连接计划，再按 ORDER BY 处理排序。</div>
<div class="sbs-row sbs-ctx">std::shared_ptr&lt;Plan&gt; Planner::physical_optimization(std::shared_ptr&lt;Query&gt; query, Context *context)</div>
<div class="sbs-row sbs-ctx">{</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Plan&gt; plan = make_one_rel(query);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    </div>
<div class="sbs-row sbs-ctx">    // 其他物理优化</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/planner.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -156,7 +156,19 @@</div>
<div class="sbs-row sbs-ctx">// 先生成扫描和连接计划，再按 ORDER BY 处理排序。</div>
<div class="sbs-row sbs-ctx">std::shared_ptr&lt;Plan&gt; Planner::physical_optimization(std::shared_ptr&lt;Query&gt; query, Context *context)</div>
<div class="sbs-row sbs-ctx">{</div>
<div class="sbs-row sbs-add">    std::vector&lt;Condition&gt; filters;</div>
<div class="sbs-row sbs-add">    for (auto it = query-&gt;conds.begin(); it != query-&gt;conds.end();) {</div>
<div class="sbs-row sbs-add">        if (it-&gt;alternatives.empty() &amp;&amp; !it-&gt;unknown) {</div>
<div class="sbs-row sbs-add">            ++it;</div>
<div class="sbs-row sbs-add">        } else {</div>
<div class="sbs-row sbs-add">            filters.push_back(std::move(*it));</div>
<div class="sbs-row sbs-add">            it = query-&gt;conds.erase(it);</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Plan&gt; plan = make_one_rel(query);</div>
<div class="sbs-row sbs-add">    if (!filters.empty()) {</div>
<div class="sbs-row sbs-add">        plan = std::make_shared&lt;FilterPlan&gt;(std::move(plan), std::move(filters));</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">    </div>
<div class="sbs-row sbs-ctx">    // 其他物理优化</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
</div></div>
</div>
</div>

### `src/portal.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/portal.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -16,6 +16,7 @@</div>
<div class="sbs-row sbs-ctx">#include "optimizer/plan.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_abstract.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_aggregate.h"</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_nestedloop_join.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_projection.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_seq_scan.h"</div>
<div class="sbs-hunk">@@ -172,6 +173,8 @@</div>
<div class="sbs-row sbs-ctx">                convert_plan_executor(x-&gt;subplan_, context),</div>
<div class="sbs-row sbs-ctx">                x-&gt;sel_cols_);</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        } else if (auto x = std::dynamic_pointer_cast&lt;AggregatePlan&gt;(plan)) {</div>
<div class="sbs-row sbs-ctx">            // 2. 聚合计划 -&gt; 聚合算子（COUNT / MIN / MAX / SUM / AVG 最终都落在这里）：</div>
<div class="sbs-row sbs-ctx">            //    先递归造出子算子，再把聚合任务列表 aggregates_ 原样交给 AggregateExecutor</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/portal.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -16,6 +16,7 @@</div>
<div class="sbs-row sbs-ctx">#include "optimizer/plan.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_abstract.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_aggregate.h"</div>
<div class="sbs-row sbs-add">#include "execution/executor_filter.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_nestedloop_join.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_projection.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_seq_scan.h"</div>
<div class="sbs-hunk">@@ -172,6 +173,8 @@</div>
<div class="sbs-row sbs-ctx">                convert_plan_executor(x-&gt;subplan_, context),</div>
<div class="sbs-row sbs-ctx">                x-&gt;sel_cols_);</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">        } else if (auto x = std::dynamic_pointer_cast&lt;FilterPlan&gt;(plan)) {</div>
<div class="sbs-row sbs-add">            return std::make_unique&lt;FilterExecutor&gt;(convert_plan_executor(x-&gt;child_, context), x-&gt;predicates_);</div>
<div class="sbs-row sbs-ctx">        } else if (auto x = std::dynamic_pointer_cast&lt;AggregatePlan&gt;(plan)) {</div>
<div class="sbs-row sbs-ctx">            // 2. 聚合计划 -&gt; 聚合算子（COUNT / MIN / MAX / SUM / AVG 最终都落在这里）：</div>
<div class="sbs-row sbs-ctx">            //    先递归造出子算子，再把聚合任务列表 aggregates_ 原样交给 AggregateExecutor</div>
</div></div>
</div>
</div>

### `src/execution/executor_abstract.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/executor_abstract.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -73,7 +73,29 @@</div>
<div class="sbs-row sbs-ctx">    // 顺序扫描和连接共用条件判断。记录必须满足所有与 AND 对应的条件。</div>
<div class="sbs-row sbs-ctx">    bool matches_conditions(const RmRecord&amp; record, const std::vector&lt;ColMeta&gt;&amp; columns,</div>
<div class="sbs-row sbs-ctx">                            const std::vector&lt;Condition&gt;&amp; conditions) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; condition : conditions) {</div>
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
<div class="sbs-row sbs-ctx">            const auto&amp; lhs = *get_col(columns, condition.lhs_col);</div>
<div class="sbs-row sbs-ctx">            const char* lhs_data = record.data + lhs.offset;</div>
<div class="sbs-row sbs-ctx">            const char* rhs_data;</div>
<div class="sbs-hunk">@@ -105,10 +127,10 @@</div>
<div class="sbs-row sbs-ctx">                return false;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        return true;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-del">   private:</div>
<div class="sbs-row sbs-ctx">    // 按 CompOp 对两个值执行相等、大小等比较，未知操作符会抛出异常。</div>
<div class="sbs-row sbs-ctx">    template &lt;typename T&gt;</div>
<div class="sbs-row sbs-ctx">    static bool compare(const T&amp; lhs, const T&amp; rhs, CompOp op) {</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/executor_abstract.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -73,7 +73,29 @@</div>
<div class="sbs-row sbs-ctx">    // 顺序扫描和连接共用条件判断。记录必须满足所有与 AND 对应的条件。</div>
<div class="sbs-row sbs-ctx">    bool matches_conditions(const RmRecord&amp; record, const std::vector&lt;ColMeta&gt;&amp; columns,</div>
<div class="sbs-row sbs-ctx">                            const std::vector&lt;Condition&gt;&amp; conditions) {</div>
<div class="sbs-row sbs-add">        return predicate_result(record, columns, conditions).value_or(false);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">   private:</div>
<div class="sbs-row sbs-add">    std::optional&lt;bool&gt; predicate_result(const RmRecord&amp; record, const std::vector&lt;ColMeta&gt;&amp; columns,</div>
<div class="sbs-row sbs-add">                                         const std::vector&lt;Condition&gt;&amp; conditions) {</div>
<div class="sbs-row sbs-add">        bool unknown = false;</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; condition : conditions) {</div>
<div class="sbs-row sbs-add">            if (condition.unknown) {</div>
<div class="sbs-row sbs-add">                unknown = true;</div>
<div class="sbs-row sbs-add">                continue;</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            if (!condition.alternatives.empty()) {</div>
<div class="sbs-row sbs-add">                std::optional&lt;bool&gt; match = false;</div>
<div class="sbs-row sbs-add">                for (const auto&amp; group : condition.alternatives) {</div>
<div class="sbs-row sbs-add">                    const auto res = predicate_result(record, columns, group);</div>
<div class="sbs-row sbs-add">                    if (res.value_or(false)) { match = true; break; }</div>
<div class="sbs-row sbs-add">                    if (!res) match.reset();</div>
<div class="sbs-row sbs-add">                }</div>
<div class="sbs-row sbs-add">                if (!match) unknown = true;</div>
<div class="sbs-row sbs-add">                else if (*match == condition.negate) return false;</div>
<div class="sbs-row sbs-add">                continue;</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-ctx">            const auto&amp; lhs = *get_col(columns, condition.lhs_col);</div>
<div class="sbs-row sbs-ctx">            const char* lhs_data = record.data + lhs.offset;</div>
<div class="sbs-row sbs-ctx">            const char* rhs_data;</div>
<div class="sbs-hunk">@@ -105,10 +127,10 @@</div>
<div class="sbs-row sbs-ctx">                return false;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-add">        if (unknown) return std::nullopt;</div>
<div class="sbs-row sbs-ctx">        return true;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 按 CompOp 对两个值执行相等、大小等比较，未知操作符会抛出异常。</div>
<div class="sbs-row sbs-ctx">    template &lt;typename T&gt;</div>
<div class="sbs-row sbs-ctx">    static bool compare(const T&amp; lhs, const T&amp; rhs, CompOp op) {</div>
</div></div>
</div>
</div>

### `src/execution/executor_filter.h` （新增文件）

<div class="sbs-diff sbs-single">
<div class="sbs-pane sbs-right">
<div class="sbs-head">新增文件 <code>src/execution/executor_filter.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -0,0 +1,35 @@</div>
<div class="sbs-row sbs-add">#pragma once</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">#include "executor_abstract.h"</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">class FilterExecutor : public AbstractExecutor {</div>
<div class="sbs-row sbs-add">    std::unique_ptr&lt;AbstractExecutor&gt; child_;</div>
<div class="sbs-row sbs-add">    std::vector&lt;Condition&gt; predicates_;</div>
<div class="sbs-row sbs-add">    std::unique_ptr&lt;RmRecord&gt; current_;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    void seek() {</div>
<div class="sbs-row sbs-add">        current_.reset();</div>
<div class="sbs-row sbs-add">        while (!child_-&gt;is_end()) {</div>
<div class="sbs-row sbs-add">            auto row = child_-&gt;Next();</div>
<div class="sbs-row sbs-add">            if (matches_conditions(*row, child_-&gt;cols(), predicates_)) {</div>
<div class="sbs-row sbs-add">                current_ = std::move(row);</div>
<div class="sbs-row sbs-add">                return;</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            child_-&gt;nextTuple();</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">public:</div>
<div class="sbs-row sbs-add">    FilterExecutor(std::unique_ptr&lt;AbstractExecutor&gt; child, std::vector&lt;Condition&gt; predicates)</div>
<div class="sbs-row sbs-add">        : child_(std::move(child)), predicates_(std::move(predicates)) {}</div>
<div class="sbs-row sbs-add">    void beginTuple() override { child_-&gt;beginTuple(); seek(); }</div>
<div class="sbs-row sbs-add">    void nextTuple() override { if (!is_end()) { child_-&gt;nextTuple(); seek(); } }</div>
<div class="sbs-row sbs-add">    bool is_end() const override { return !current_; }</div>
<div class="sbs-row sbs-add">    bool is_null(size_t index) const override { return child_-&gt;is_null(index); }</div>
<div class="sbs-row sbs-add">    size_t tupleLen() const override { return child_-&gt;tupleLen(); }</div>
<div class="sbs-row sbs-add">    const std::vector&lt;ColMeta&gt;&amp; cols() const override { return child_-&gt;cols(); }</div>
<div class="sbs-row sbs-add">    std::unique_ptr&lt;RmRecord&gt; Next() override {</div>
<div class="sbs-row sbs-add">        return current_ ? std::make_unique&lt;RmRecord&gt;(*current_) : nullptr;</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    Rid&amp; rid() override { return child_-&gt;rid(); }</div>
<div class="sbs-row sbs-add">};</div>
</div></div>
</div>
</div>

### `src/parser/ast_printer.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/ast_printer.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -135,6 +135,11 @@</div>
<div class="sbs-row sbs-ctx">            print_val(x-&gt;col_name, offset);</div>
<div class="sbs-row sbs-ctx">            print_node(x-&gt;val, offset);</div>
<div class="sbs-row sbs-ctx">        } else if (auto x = std::dynamic_pointer_cast&lt;BinaryExpr&gt;(node)) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            std::cout &lt;&lt; "BINARY_EXPR\n";</div>
<div class="sbs-row sbs-ctx">            print_node(x-&gt;lhs, offset);</div>
<div class="sbs-row sbs-ctx">            print_val(op2str(x-&gt;op), offset);</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/ast_printer.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -135,6 +135,11 @@</div>
<div class="sbs-row sbs-ctx">            print_val(x-&gt;col_name, offset);</div>
<div class="sbs-row sbs-ctx">            print_node(x-&gt;val, offset);</div>
<div class="sbs-row sbs-ctx">        } else if (auto x = std::dynamic_pointer_cast&lt;BinaryExpr&gt;(node)) {</div>
<div class="sbs-row sbs-add">            if (!x-&gt;alternatives.empty()) {</div>
<div class="sbs-row sbs-add">                print_val(x-&gt;negate ? "NOT" : "OR", offset);</div>
<div class="sbs-row sbs-add">                for (const auto&amp; alt : x-&gt;alternatives) print_node_list(alt, offset + 2);</div>
<div class="sbs-row sbs-add">                return;</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-ctx">            std::cout &lt;&lt; "BINARY_EXPR\n";</div>
<div class="sbs-row sbs-ctx">            print_node(x-&gt;lhs, offset);</div>
<div class="sbs-row sbs-ctx">            print_val(op2str(x-&gt;op), offset);</div>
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
select id from t where id not between 2 and 4 order by id;
select id from t where id not between 1 and 3 order by id;
select id from t where id not between 5 and 1 order by id;
update t set s = 'out' where id not between 3 and 3;
select id, s from t order by id;
```

**结果核对（output.txt 增量）**

```text
--- 第 5 条 ---
| id |
| 1 |
| 5 |
--- 第 6 条 ---
| id |
| 5 |
--- 第 7 条 ---
| id |
| 1 |
| 3 |
| 5 |
--- 第 9 条 ---
| id | s |
| 1 | out |
| 3 | a_c |
| 5 | out |
```

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：02 BETWEEN 与闭区间](./02_BETWEEN_与闭区间.md) | [下一篇：04 LIKE 与 NOT LIKE →](./04_LIKE_与_NOT_LIKE.md)
