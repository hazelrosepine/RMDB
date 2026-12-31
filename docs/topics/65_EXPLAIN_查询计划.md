# 65 EXPLAIN 查询计划

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：64 指定列 INSERT](./64_指定列_INSERT.md) | [下一篇：66 INSERT INTO SELECT →](./66_INSERT_INTO_SELECT.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 6 章 · 表管理、数据写入和诊断 |
| 补丁编号与难度 | `23.patch` （高频 · 中） |
| SQL 写法 | `EXPLAIN SELECT ... FROM ...` |
| 验收记录 | 8 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：执行计划在运行算子之前已经构造完成。
- **代码变更**：递归打印扫描、连接、聚合和投影节点，直接返回计划说明。

## 代码文件修改顺序

1. `src/parser/lex.l`。识别 `EXPLAIN`，使语法层能标记计划查看请求。
2. `src/parser/yacc.y`。只接受 EXPLAIN 包裹 SELECT，并在查询节点上设置标记。
3. `src/parser/ast.h`。保存 SELECT 的解释标记，使查询继续进入正常的分析与规划流程。
4. `src/optimizer/plan.h`。使查询的 DML 计划携带解释标记，供入口区分查看计划与执行。
5. `src/optimizer/planner.cpp`。照常构建查询计划并传递解释标记，提供可打印的计划树。
6. `src/portal.h`。递归格式化扫描、连接、投影和聚合节点，在启动数据算子前返回说明。

## 完整代码 Diff

### `src/parser/lex.l`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -95,6 +95,7 @@</div>
<div class="sbs-row sbs-ctx">"UPDATE" { return UPDATE; /* 更新记录。 */ }</div>
<div class="sbs-row sbs-ctx">"SET" { return SET; /* 引出 UPDATE 的赋值项。 */ }</div>
<div class="sbs-row sbs-ctx">"SELECT" { return SELECT; /* 查询数据。 */ }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">"COUNT" { return COUNT; /* 计数聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"MIN" { return MIN; /* 最小值聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"MAX" { return MAX; /* 最大值聚合函数。 */ }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -95,6 +95,7 @@</div>
<div class="sbs-row sbs-ctx">"UPDATE" { return UPDATE; /* 更新记录。 */ }</div>
<div class="sbs-row sbs-ctx">"SET" { return SET; /* 引出 UPDATE 的赋值项。 */ }</div>
<div class="sbs-row sbs-ctx">"SELECT" { return SELECT; /* 查询数据。 */ }</div>
<div class="sbs-row sbs-add">"EXPLAIN" { return EXPLAIN; }</div>
<div class="sbs-row sbs-ctx">"COUNT" { return COUNT; /* 计数聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"MIN" { return MIN; /* 最小值聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"MAX" { return MAX; /* 最大值聚合函数。 */ }</div>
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
<div class="sbs-hunk">@@ -102,6 +103,12 @@</div>
<div class="sbs-row sbs-ctx">        dbStmt</div>
<div class="sbs-row sbs-ctx">    |   ddl</div>
<div class="sbs-row sbs-ctx">    |   dml</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    |   txnStmt</div>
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
<div class="sbs-row sbs-add">%token EXPLAIN</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-ctx">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -102,6 +103,12 @@</div>
<div class="sbs-row sbs-ctx">        dbStmt</div>
<div class="sbs-row sbs-ctx">    |   ddl</div>
<div class="sbs-row sbs-ctx">    |   dml</div>
<div class="sbs-row sbs-add">    |   EXPLAIN dml</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        auto sel = std::dynamic_pointer_cast&lt;SelectStmt&gt;($2);</div>
<div class="sbs-row sbs-add">        if (!sel) { YYERROR; }</div>
<div class="sbs-row sbs-add">        sel-&gt;explain = true; $$ = std::move(sel);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">    |   txnStmt</div>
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
<div class="sbs-hunk">@@ -301,6 +301,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// SELECT 查询节点，供语义分析和查询计划器使用。</div>
<div class="sbs-row sbs-ctx">struct SelectStmt : public TreeNode {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;AggregateExpr&gt; aggregates;  // 按输出顺序排列的聚合项。普通查询时为空。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;Col&gt;&gt; cols;  // 普通查询的显式输出列。SELECT * 时为空，由语义分析展开，聚合查询也留空。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::string&gt; tabs;  // FROM 里的表名，包含逗号或 JOIN 引入的表。</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -301,6 +301,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// SELECT 查询节点，供语义分析和查询计划器使用。</div>
<div class="sbs-row sbs-ctx">struct SelectStmt : public TreeNode {</div>
<div class="sbs-row sbs-add">    bool explain = false;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;AggregateExpr&gt; aggregates;  // 按输出顺序排列的聚合项。普通查询时为空。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;Col&gt;&gt; cols;  // 普通查询的显式输出列。SELECT * 时为空，由语义分析展开，聚合查询也留空。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::string&gt; tabs;  // FROM 里的表名，包含逗号或 JOIN 引入的表。</div>
</div></div>
</div>
</div>

### `src/optimizer/plan.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/optimizer/plan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -175,6 +175,7 @@</div>
<div class="sbs-row sbs-ctx">        std::shared_ptr&lt;Plan&gt; subplan_;</div>
<div class="sbs-row sbs-ctx">        std::string tab_name_;</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;Value&gt; values_;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;Condition&gt; conds_;</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;SetClause&gt; set_clauses_;</div>
<div class="sbs-row sbs-ctx">};</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/plan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -175,6 +175,7 @@</div>
<div class="sbs-row sbs-ctx">        std::shared_ptr&lt;Plan&gt; subplan_;</div>
<div class="sbs-row sbs-ctx">        std::string tab_name_;</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;Value&gt; values_;</div>
<div class="sbs-row sbs-add">        bool explain_ = false;</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;Condition&gt; conds_;</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;SetClause&gt; set_clauses_;</div>
<div class="sbs-row sbs-ctx">};</div>
</div></div>
</div>
</div>

### `src/optimizer/planner.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/optimizer/planner.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -424,8 +424,9 @@</div>
<div class="sbs-row sbs-ctx">        // 1. 交给 generate_select_plan 拼装具体的查询计划树（扫描 -&gt; 连接 -&gt; 聚合/投影 -&gt; 排序）</div>
<div class="sbs-row sbs-ctx">        std::shared_ptr&lt;Plan&gt; projection = generate_select_plan(std::move(query), context);</div>
<div class="sbs-row sbs-ctx">        // 2. 在最外层统一套一个 T_select 的 DMLPlan 外壳，交给后续 portal 转换为执行算子</div>
<div class="sbs-row sbs-del">        plannerRoot = std::make_shared&lt;DMLPlan&gt;(T_select, projection, std::string(), std::vector&lt;Value&gt;(),</div>
<div class="sbs-row sbs-ctx">                                                std::vector&lt;Condition&gt;(), std::vector&lt;SetClause&gt;());</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    } else {</div>
<div class="sbs-row sbs-ctx">        // 兜底：遇到前面都不认识的未知语法树根节点，直接报错</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/planner.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -424,8 +424,9 @@</div>
<div class="sbs-row sbs-ctx">        // 1. 交给 generate_select_plan 拼装具体的查询计划树（扫描 -&gt; 连接 -&gt; 聚合/投影 -&gt; 排序）</div>
<div class="sbs-row sbs-ctx">        std::shared_ptr&lt;Plan&gt; projection = generate_select_plan(std::move(query), context);</div>
<div class="sbs-row sbs-ctx">        // 2. 在最外层统一套一个 T_select 的 DMLPlan 外壳，交给后续 portal 转换为执行算子</div>
<div class="sbs-row sbs-add">        auto sp = std::make_shared&lt;DMLPlan&gt;(T_select, projection, std::string(), std::vector&lt;Value&gt;(),</div>
<div class="sbs-row sbs-ctx">                                                std::vector&lt;Condition&gt;(), std::vector&lt;SetClause&gt;());</div>
<div class="sbs-row sbs-add">        sp-&gt;explain_ = x-&gt;explain; plannerRoot = std::move(sp);</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    } else {</div>
<div class="sbs-row sbs-ctx">        // 兜底：遇到前面都不认识的未知语法树根节点，直接报错</div>
</div></div>
</div>
</div>

### `src/portal.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/portal.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -15,6 +15,7 @@</div>
<div class="sbs-row sbs-ctx">#include &lt;string&gt;</div>
<div class="sbs-row sbs-ctx">#include "optimizer/plan.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_abstract.h"</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_aggregate.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_nestedloop_join.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_projection.h"</div>
<div class="sbs-hunk">@@ -71,6 +72,14 @@</div>
<div class="sbs-row sbs-ctx">            switch(x-&gt;tag) {</div>
<div class="sbs-row sbs-ctx">                case T_select:</div>
<div class="sbs-row sbs-ctx">                {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">                    auto root = convert_plan_executor(x-&gt;subplan_, context);</div>
<div class="sbs-row sbs-ctx">                    std::vector&lt;TabCol&gt; headers;</div>
<div class="sbs-row sbs-ctx">                    for (const auto&amp; column : root-&gt;cols()) {</div>
<div class="sbs-hunk">@@ -127,6 +136,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 遍历算子树并执行算子生成执行结果</div>
<div class="sbs-row sbs-ctx">    void run(std::shared_ptr&lt;PortalStmt&gt; portal, QlManager* ql, txn_id_t *txn_id, Context *context){</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        switch(portal-&gt;tag) {</div>
<div class="sbs-row sbs-ctx">            // SELECT 的执行器树交给 QlManager 逐行取结果并输出。</div>
<div class="sbs-row sbs-ctx">            case PORTAL_ONE_SELECT:</div>
<div class="sbs-hunk">@@ -160,6 +170,22 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 清空资源</div>
<div class="sbs-row sbs-ctx">    void drop(){}</div>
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
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 从计划树（Plan）递归构造算子树（Executor）。</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/portal.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -15,6 +15,7 @@</div>
<div class="sbs-row sbs-ctx">#include &lt;string&gt;</div>
<div class="sbs-row sbs-ctx">#include "optimizer/plan.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_abstract.h"</div>
<div class="sbs-row sbs-add">#include &lt;fstream&gt;</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_aggregate.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_nestedloop_join.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_projection.h"</div>
<div class="sbs-hunk">@@ -71,6 +72,14 @@</div>
<div class="sbs-row sbs-ctx">            switch(x-&gt;tag) {</div>
<div class="sbs-row sbs-ctx">                case T_select:</div>
<div class="sbs-row sbs-ctx">                {</div>
<div class="sbs-row sbs-add">                    if (x-&gt;explain_) {</div>
<div class="sbs-row sbs-add">                        const auto desc = describe_plan(x-&gt;subplan_);</div>
<div class="sbs-row sbs-add">                        std::ofstream("output.txt", std::ios::app) &lt;&lt; desc;</div>
<div class="sbs-row sbs-add">                        const auto len = std::min(desc.size(), static_cast&lt;size_t&gt;(BUFFER_LENGTH - 1));</div>
<div class="sbs-row sbs-add">                        std::memcpy(context-&gt;data_send_, desc.data(), len);</div>
<div class="sbs-row sbs-add">                        *context-&gt;offset_ = len;</div>
<div class="sbs-row sbs-add">                        return nullptr;</div>
<div class="sbs-row sbs-add">                    }</div>
<div class="sbs-row sbs-ctx">                    auto root = convert_plan_executor(x-&gt;subplan_, context);</div>
<div class="sbs-row sbs-ctx">                    std::vector&lt;TabCol&gt; headers;</div>
<div class="sbs-row sbs-ctx">                    for (const auto&amp; column : root-&gt;cols()) {</div>
<div class="sbs-hunk">@@ -127,6 +136,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 遍历算子树并执行算子生成执行结果</div>
<div class="sbs-row sbs-ctx">    void run(std::shared_ptr&lt;PortalStmt&gt; portal, QlManager* ql, txn_id_t *txn_id, Context *context){</div>
<div class="sbs-row sbs-add">        if (!portal) return;</div>
<div class="sbs-row sbs-ctx">        switch(portal-&gt;tag) {</div>
<div class="sbs-row sbs-ctx">            // SELECT 的执行器树交给 QlManager 逐行取结果并输出。</div>
<div class="sbs-row sbs-ctx">            case PORTAL_ONE_SELECT:</div>
<div class="sbs-hunk">@@ -160,6 +170,22 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 清空资源</div>
<div class="sbs-row sbs-ctx">    void drop(){}</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    // 从计划树递归构造算子树。每个父算子通过子算子的统一游标接口取数据。</div>
<div class="sbs-row sbs-add">    static std::string describe_plan(const std::shared_ptr&lt;Plan&gt;&amp; plan, std::string indent = {}) {</div>
<div class="sbs-row sbs-add">        const auto next = indent + "  ";</div>
<div class="sbs-row sbs-add">        if (auto n = std::dynamic_pointer_cast&lt;ScanPlan&gt;(plan))</div>
<div class="sbs-row sbs-add">            return indent + (n-&gt;tag == T_IndexScan ? "IndexScan " : "SeqScan ") + n-&gt;tab_name_ + "\n";</div>
<div class="sbs-row sbs-add">        if (auto n = std::dynamic_pointer_cast&lt;JoinPlan&gt;(plan))</div>
<div class="sbs-row sbs-add">            return indent + "NestedLoopJoin\n" + describe_plan(n-&gt;left_, next) + describe_plan(n-&gt;right_, next);</div>
<div class="sbs-row sbs-add">        if (auto n = std::dynamic_pointer_cast&lt;ProjectionPlan&gt;(plan))</div>
<div class="sbs-row sbs-add">            return indent + "Projection\n" + describe_plan(n-&gt;subplan_, next);</div>
<div class="sbs-row sbs-add">        if (auto n = std::dynamic_pointer_cast&lt;AggregatePlan&gt;(plan))</div>
<div class="sbs-row sbs-add">            return indent + "Aggregate\n" + describe_plan(n-&gt;subplan_, next);</div>
<div class="sbs-row sbs-add">        if (auto n = std::dynamic_pointer_cast&lt;SortPlan&gt;(plan))</div>
<div class="sbs-row sbs-add">            return indent + (n-&gt;keys_.empty() ? "Limit\n" : (n-&gt;limit_ ? "Sort Limit\n" : "Sort\n")) + describe_plan(n-&gt;subplan_, next);</div>
<div class="sbs-row sbs-add">        throw InternalError("Unknown EXPLAIN node");}</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 从计划树（Plan）递归构造算子树（Executor）。</div>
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
explain select id from t where id = 1;
create index t(id);
explain select id from t where id = 1;
explain select id from t order by id limit 2;
```

**结果核对（output.txt 增量）**

```text
--- 第 5 条 ---
Projection
  SeqScan t
--- 第 7 条 ---
Projection
  IndexScan t
--- 第 8 条 ---
Projection
  Sort Limit
    SeqScan t
```

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：64 指定列 INSERT](./64_指定列_INSERT.md) | [下一篇：66 INSERT INTO SELECT →](./66_INSERT_INTO_SELECT.md)
