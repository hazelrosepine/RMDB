# 54 UNION 与 UNION ALL

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：53 SEMI JOIN 半连接](./53_SEMI_JOIN_半连接.md) | [下一篇：55 LEFT JOIN 与 RIGHT JOIN 外连接 →](./55_LEFT_JOIN_与_RIGHT_JOIN_外连接.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 5 章 · 连接和集合 |
| 补丁编号与难度 | `30.patch` （高频 · 难） |
| SQL 写法 | `SELECT ... UNION SELECT .../UNION ALL` |
| 同构变体 | INTERSECT / EXCEPT |
| 验收记录 | 13 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：两侧查询可以独立执行，结果列按位置配对。
- **代码变更**：顺序读取两侧输出；普通 UNION 按行去重，UNION ALL 保留重复。
- **实现范围**：按输出位置配对，要求列数及对应类型一致。

## 代码文件修改顺序

1. `src/rmdb.cpp`。递归锁定两侧查询涉及的表，使两个输入共享当前事务的锁保护。
2. `src/parser/lex.l`。识别 `UNION` 和 `ALL`，以便语法层区分去重与保留重复行。
3. `src/parser/yacc.y`。从 SELECT 构造集合语句，按语句顺序记录两侧查询及 ALL 选项。
4. `src/parser/ast.h`。定义保存两个查询和 ALL 标记的语法树节点，供后续独立规划两侧。
5. `src/optimizer/plan.h`。定义集合计划，携带两侧子计划和是否保留重复行的标记。
6. `src/optimizer/planner.cpp`。分别分析和规划两侧查询，再把它们合成集合计划。
7. `src/portal.h`。构造两侧执行器并接入 UNION 算子，使其能够顺序消费两个输入。
8. `src/execution/executor_union.h`。按输出位置校验两侧字段，顺序读取记录并按 ALL 的取值决定是否去重。

## 完整代码 Diff

### `src/parser/lex.l`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -95,6 +95,8 @@</div>
<div class="sbs-row sbs-ctx">"UPDATE" { return UPDATE; /* 更新记录。 */ }</div>
<div class="sbs-row sbs-ctx">"SET" { return SET; /* 引出 UPDATE 的赋值项。 */ }</div>
<div class="sbs-row sbs-ctx">"SELECT" { return SELECT; /* 查询数据。 */ }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">"COUNT" { return COUNT; /* 计数聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"MIN" { return MIN; /* 最小值聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"MAX" { return MAX; /* 最大值聚合函数。 */ }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -95,6 +95,8 @@</div>
<div class="sbs-row sbs-ctx">"UPDATE" { return UPDATE; /* 更新记录。 */ }</div>
<div class="sbs-row sbs-ctx">"SET" { return SET; /* 引出 UPDATE 的赋值项。 */ }</div>
<div class="sbs-row sbs-ctx">"SELECT" { return SELECT; /* 查询数据。 */ }</div>
<div class="sbs-row sbs-add">"UNION" { return UNION; }</div>
<div class="sbs-row sbs-add">"ALL" { return ALL; }</div>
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
<div class="sbs-hunk">@@ -33,6 +33,7 @@</div>
<div class="sbs-row sbs-ctx">%token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY</div>
<div class="sbs-row sbs-ctx">WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。</div>
<div class="sbs-hunk">@@ -42,7 +43,7 @@</div>
<div class="sbs-row sbs-ctx">%token &lt;sv_float&gt; VALUE_FLOAT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 给各条语法规则的结果指定 ast::SemValue 字段，例如 value 的 $$ 对应 sv_val。</div>
<div class="sbs-row sbs-del">%type &lt;sv_node&gt; stmt dbStmt ddl dml txnStmt</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_field&gt; field</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_fields&gt; fieldList</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_type_len&gt; type</div>
<div class="sbs-hunk">@@ -189,7 +190,12 @@</div>
<div class="sbs-row sbs-ctx">        // 保留目标表、SET 赋值列表及可选的筛选条件。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;UpdateStmt&gt;($2, $4, $5);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-del">    |   SELECT selector FROM tableList optWhereClause opt_order_clause opt_limit</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 普通 SELECT 保存输出列、来源表、过滤、排序和行数上限。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;SelectStmt&gt;($2, $4, $5, $6, $7);</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -33,6 +33,7 @@</div>
<div class="sbs-row sbs-ctx">%token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY</div>
<div class="sbs-row sbs-ctx">WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-add">%token UNION ALL</div>
<div class="sbs-row sbs-ctx">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。</div>
<div class="sbs-hunk">@@ -42,7 +43,7 @@</div>
<div class="sbs-row sbs-ctx">%token &lt;sv_float&gt; VALUE_FLOAT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 给各条语法规则的结果指定 ast::SemValue 字段，例如 value 的 $$ 对应 sv_val。</div>
<div class="sbs-row sbs-add">%type &lt;sv_node&gt; stmt dbStmt ddl dml txnStmt selectStmt</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_field&gt; field</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_fields&gt; fieldList</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_type_len&gt; type</div>
<div class="sbs-hunk">@@ -189,7 +190,12 @@</div>
<div class="sbs-row sbs-ctx">        // 保留目标表、SET 赋值列表及可选的筛选条件。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;UpdateStmt&gt;($2, $4, $5);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    |   selectStmt</div>
<div class="sbs-row sbs-add">    |   selectStmt UNION selectStmt { $$ = std::make_shared&lt;SetOpStmt&gt;($1, $3, 0); }</div>
<div class="sbs-row sbs-add">    |   selectStmt UNION ALL selectStmt { $$ = std::make_shared&lt;SetOpStmt&gt;($1, $4, 1); }</div>
<div class="sbs-row sbs-add">    ;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">selectStmt:   SELECT selector FROM tableList optWhereClause opt_order_clause opt_limit</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 普通 SELECT 保存输出列、来源表、过滤、排序和行数上限。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;SelectStmt&gt;($2, $4, $5, $6, $7);</div>
</div></div>
</div>
</div>

### `src/parser/ast.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -300,6 +300,12 @@</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// SELECT 查询节点，供语义分析和查询计划器使用。</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">struct SelectStmt : public TreeNode {</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;AggregateExpr&gt; aggregates;  // 按输出顺序排列的聚合项。普通查询时为空。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;Col&gt;&gt; cols;  // 普通查询的显式输出列。SELECT * 时为空，由语义分析展开，聚合查询也留空。</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -300,6 +300,12 @@</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// SELECT 查询节点，供语义分析和查询计划器使用。</div>
<div class="sbs-row sbs-add">struct SetOpStmt : public TreeNode {</div>
<div class="sbs-row sbs-add">    std::shared_ptr&lt;TreeNode&gt; left, right; int op;</div>
<div class="sbs-row sbs-add">    SetOpStmt(std::shared_ptr&lt;TreeNode&gt; l, std::shared_ptr&lt;TreeNode&gt; r, int o)</div>
<div class="sbs-row sbs-add">        : left(std::move(l)), right(std::move(r)), op(o) {}</div>
<div class="sbs-row sbs-add">};</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-ctx">struct SelectStmt : public TreeNode {</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;AggregateExpr&gt; aggregates;  // 按输出顺序排列的聚合项。普通查询时为空。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;Col&gt;&gt; cols;  // 普通查询的显式输出列。SELECT * 时为空，由语义分析展开，聚合查询也留空。</div>
</div></div>
</div>
</div>

### `src/optimizer/plan.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/optimizer/plan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -128,6 +128,12 @@</div>
<div class="sbs-row sbs-ctx">        </div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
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
<div class="sbs-hunk">@@ -128,6 +128,12 @@</div>
<div class="sbs-row sbs-ctx">        </div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">class SetOpPlan : public Plan {</div>
<div class="sbs-row sbs-add">public:</div>
<div class="sbs-row sbs-add">    std::shared_ptr&lt;Plan&gt; left_, right_; int op_;</div>
<div class="sbs-row sbs-add">    SetOpPlan(std::shared_ptr&lt;Plan&gt; l, std::shared_ptr&lt;Plan&gt; r, int o) : left_(std::move(l)), right_(std::move(r)), op_(o) { tag = T_Invalid; }</div>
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
<div class="sbs-hunk">@@ -345,7 +345,14 @@</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Plan&gt; plannerRoot;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // ==================== 1. DDL 语句（表与索引结构操作） ====================</div>
<div class="sbs-row sbs-del">    if (auto x = std::dynamic_pointer_cast&lt;ast::CreateTable&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // CREATE TABLE：把语法树里的列定义逐个翻译成内部 ColDef（列名、类型、长度）</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;ColDef&gt; col_defs;</div>
<div class="sbs-row sbs-ctx">        for (auto &amp;field : x-&gt;fields) {</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/planner.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -345,7 +345,14 @@</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Plan&gt; plannerRoot;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // ==================== 1. DDL 语句（表与索引结构操作） ====================</div>
<div class="sbs-row sbs-add">    if (auto x = std::dynamic_pointer_cast&lt;ast::SetOpStmt&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-add">        Analyze binder(sm_manager_);</div>
<div class="sbs-row sbs-add">        auto l = std::dynamic_pointer_cast&lt;DMLPlan&gt;(do_planner(binder.do_analyze(x-&gt;left), context));</div>
<div class="sbs-row sbs-add">        auto r = std::dynamic_pointer_cast&lt;DMLPlan&gt;(do_planner(binder.do_analyze(x-&gt;right), context));</div>
<div class="sbs-row sbs-add">        auto root = std::make_shared&lt;SetOpPlan&gt;(l-&gt;subplan_, r-&gt;subplan_, x-&gt;op);</div>
<div class="sbs-row sbs-add">        plannerRoot = std::make_shared&lt;DMLPlan&gt;(T_select, std::move(root), "", std::vector&lt;Value&gt;{},</div>
<div class="sbs-row sbs-add">                                                std::vector&lt;Condition&gt;{}, std::vector&lt;SetClause&gt;{});</div>
<div class="sbs-row sbs-add">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::CreateTable&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-ctx">        // CREATE TABLE：把语法树里的列定义逐个翻译成内部 ColDef（列名、类型、长度）</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;ColDef&gt; col_defs;</div>
<div class="sbs-row sbs-ctx">        for (auto &amp;field : x-&gt;fields) {</div>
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
<div class="sbs-hunk">@@ -172,6 +173,9 @@</div>
<div class="sbs-row sbs-ctx">                convert_plan_executor(x-&gt;subplan_, context),</div>
<div class="sbs-row sbs-ctx">                x-&gt;sel_cols_);</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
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
<div class="sbs-row sbs-add">#include "execution/executor_setop.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_nestedloop_join.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_projection.h"</div>
<div class="sbs-row sbs-ctx">#include "execution/executor_seq_scan.h"</div>
<div class="sbs-hunk">@@ -172,6 +173,9 @@</div>
<div class="sbs-row sbs-ctx">                convert_plan_executor(x-&gt;subplan_, context),</div>
<div class="sbs-row sbs-ctx">                x-&gt;sel_cols_);</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">        } else if (auto x = std::dynamic_pointer_cast&lt;SetOpPlan&gt;(plan)) {</div>
<div class="sbs-row sbs-add">            return std::make_unique&lt;SetOpExecutor&gt;(convert_plan_executor(x-&gt;left_, context),</div>
<div class="sbs-row sbs-add">                                                   convert_plan_executor(x-&gt;right_, context), x-&gt;op_);</div>
<div class="sbs-row sbs-ctx">        } else if (auto x = std::dynamic_pointer_cast&lt;AggregatePlan&gt;(plan)) {</div>
<div class="sbs-row sbs-ctx">            // 2. 聚合计划 -&gt; 聚合算子（COUNT / MIN / MAX / SUM / AVG 最终都落在这里）：</div>
<div class="sbs-row sbs-ctx">            //    先递归造出子算子，再把聚合任务列表 aggregates_ 原样交给 AggregateExecutor</div>
</div></div>
</div>
</div>

### `src/execution/executor_setop.h` （新增文件）

<div class="sbs-diff sbs-single">
<div class="sbs-pane sbs-right">
<div class="sbs-head">新增文件 <code>src/execution/executor_setop.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -0,0 +1,94 @@</div>
<div class="sbs-row sbs-add">#pragma once</div>
<div class="sbs-row sbs-add">#include &lt;unordered_set&gt;</div>
<div class="sbs-row sbs-add">#include "executor_abstract.h"</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">class SetOpExecutor : public AbstractExecutor {</div>
<div class="sbs-row sbs-add">    std::unique_ptr&lt;AbstractExecutor&gt; left_, right_;</div>
<div class="sbs-row sbs-add">    AbstractExecutor* child_ = nullptr;</div>
<div class="sbs-row sbs-add">    std::vector&lt;ColMeta&gt; cols_;</div>
<div class="sbs-row sbs-add">    std::unordered_set&lt;std::string&gt; seen_;</div>
<div class="sbs-row sbs-add">    std::unordered_set&lt;std::string&gt; right_keys_;</div>
<div class="sbs-row sbs-add">    std::unique_ptr&lt;RmRecord&gt; row_;</div>
<div class="sbs-row sbs-add">    std::vector&lt;bool&gt; nulls_;</div>
<div class="sbs-row sbs-add">    size_t len_ = 0;</div>
<div class="sbs-row sbs-add">    int op_; // 0: UNION, 1: UNION ALL, 2: INTERSECT, 3: EXCEPT</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    bool uses_membership() const { return op_ == 2 || op_ == 3; }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    std::unique_ptr&lt;RmRecord&gt; read_row(AbstractExecutor&amp; child, std::string&amp; key) {</div>
<div class="sbs-row sbs-add">        auto source = child.Next();</div>
<div class="sbs-row sbs-add">        auto output = std::make_unique&lt;RmRecord&gt;(len_);</div>
<div class="sbs-row sbs-add">        std::memset(output-&gt;data, 0, len_);</div>
<div class="sbs-row sbs-add">        for (size_t i = 0; i &lt; cols_.size(); ++i) {</div>
<div class="sbs-row sbs-add">            const auto&amp; input = child.cols()[i];</div>
<div class="sbs-row sbs-add">            const auto&amp; out = cols_[i];</div>
<div class="sbs-row sbs-add">            auto* dest = output-&gt;data + out.offset;</div>
<div class="sbs-row sbs-add">            nulls_[i] = child.is_null(i);</div>
<div class="sbs-row sbs-add">            if (!nulls_[i]) std::memcpy(dest, source-&gt;data + input.offset, input.len);</div>
<div class="sbs-row sbs-add">            if (op_ == 1) continue;</div>
<div class="sbs-row sbs-add">            key.push_back(nulls_[i]);</div>
<div class="sbs-row sbs-add">            bool zero = false;</div>
<div class="sbs-row sbs-add">            if (!nulls_[i] &amp;&amp; out.type == TYPE_FLOAT) {</div>
<div class="sbs-row sbs-add">                float v; std::memcpy(&amp;v, dest, sizeof(v)); zero = (v == 0.0f);</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            if (zero) key.append(out.len, '\0');</div>
<div class="sbs-row sbs-add">            else key.append(dest, out.len);</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        return output;</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    void seek() {</div>
<div class="sbs-row sbs-add">        row_.reset();</div>
<div class="sbs-row sbs-add">        while (child_) {</div>
<div class="sbs-row sbs-add">            if (child_-&gt;is_end()) {</div>
<div class="sbs-row sbs-add">                if (uses_membership() || child_ == right_.get()) child_ = nullptr;</div>
<div class="sbs-row sbs-add">                else { child_ = right_.get(); child_-&gt;beginTuple(); }</div>
<div class="sbs-row sbs-add">                continue;</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            std::string key;</div>
<div class="sbs-row sbs-add">            auto output = read_row(*child_, key);</div>
<div class="sbs-row sbs-add">            const bool in_r = uses_membership() &amp;&amp; right_keys_.count(key) != 0;</div>
<div class="sbs-row sbs-add">            const bool ok = (op_ == 2) ? in_r : (op_ == 3) ? !in_r : true;</div>
<div class="sbs-row sbs-add">            if (ok &amp;&amp; (op_ == 1 || seen_.insert(std::move(key)).second)) {</div>
<div class="sbs-row sbs-add">                row_ = std::move(output);</div>
<div class="sbs-row sbs-add">                return;</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            child_-&gt;nextTuple();</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">public:</div>
<div class="sbs-row sbs-add">    SetOpExecutor(std::unique_ptr&lt;AbstractExecutor&gt; left, std::unique_ptr&lt;AbstractExecutor&gt; right, int op)</div>
<div class="sbs-row sbs-add">        : left_(std::move(left)), right_(std::move(right)), cols_(left_-&gt;cols()), nulls_(cols_.size()), op_(op) {</div>
<div class="sbs-row sbs-add">        if (cols_.size() != right_-&gt;cols().size()) throw InvalidValueCountError();</div>
<div class="sbs-row sbs-add">        for (size_t i = 0; i &lt; cols_.size(); ++i) {</div>
<div class="sbs-row sbs-add">            auto&amp; col = cols_[i];</div>
<div class="sbs-row sbs-add">            const auto&amp; other = right_-&gt;cols()[i];</div>
<div class="sbs-row sbs-add">            if (col.type != other.type) throw IncompatibleTypeError(coltype2str(col.type), coltype2str(other.type));</div>
<div class="sbs-row sbs-add">            col.len = std::max(col.len, other.len);</div>
<div class="sbs-row sbs-add">            col.offset = len_;</div>
<div class="sbs-row sbs-add">            len_ += col.len;</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    void beginTuple() override {</div>
<div class="sbs-row sbs-add">        seen_.clear();</div>
<div class="sbs-row sbs-add">        right_keys_.clear();</div>
<div class="sbs-row sbs-add">        if (uses_membership()) {</div>
<div class="sbs-row sbs-add">            for (right_-&gt;beginTuple(); !right_-&gt;is_end(); right_-&gt;nextTuple()) {</div>
<div class="sbs-row sbs-add">                std::string key;</div>
<div class="sbs-row sbs-add">                read_row(*right_, key);</div>
<div class="sbs-row sbs-add">                right_keys_.insert(std::move(key));</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        child_ = left_.get();</div>
<div class="sbs-row sbs-add">        child_-&gt;beginTuple();</div>
<div class="sbs-row sbs-add">        seek();</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    void nextTuple() override { if (row_) { child_-&gt;nextTuple(); seek(); } }</div>
<div class="sbs-row sbs-add">    bool is_end() const override { return !row_; }</div>
<div class="sbs-row sbs-add">    bool is_null(size_t c) const override { return nulls_.at(c); }</div>
<div class="sbs-row sbs-add">    size_t tupleLen() const override { return len_; }</div>
<div class="sbs-row sbs-add">    const std::vector&lt;ColMeta&gt;&amp; cols() const override { return cols_; }</div>
<div class="sbs-row sbs-add">    std::unique_ptr&lt;RmRecord&gt; Next() override { return row_ ? std::make_unique&lt;RmRecord&gt;(*row_) : nullptr; }</div>
<div class="sbs-row sbs-add">    Rid&amp; rid() override { return _abstract_rid; }</div>
<div class="sbs-row sbs-add">};</div>
</div></div>
</div>
</div>

### `src/rmdb.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/rmdb.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -104,6 +104,9 @@</div>
<div class="sbs-row sbs-ctx">        sm_manager-&gt;db_.get_table(name);</div>
<div class="sbs-row sbs-ctx">        return sm_manager-&gt;fhs_.at(name)-&gt;fd();</div>
<div class="sbs-row sbs-ctx">    };</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    if (const auto* query = dynamic_cast&lt;const ast::SelectStmt*&gt;(&amp;statement)) {</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; table : query-&gt;tabs) {</div>
<div class="sbs-row sbs-ctx">            lock_manager-&gt;lock_shared_on_table(txn, table_fd(table));</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/rmdb.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -104,6 +104,9 @@</div>
<div class="sbs-row sbs-ctx">        sm_manager-&gt;db_.get_table(name);</div>
<div class="sbs-row sbs-ctx">        return sm_manager-&gt;fhs_.at(name)-&gt;fd();</div>
<div class="sbs-row sbs-ctx">    };</div>
<div class="sbs-row sbs-add">    if (const auto* setop = dynamic_cast&lt;const ast::SetOpStmt*&gt;(&amp;statement)) {</div>
<div class="sbs-row sbs-add">        lock_statement(*setop-&gt;left, context); lock_statement(*setop-&gt;right, context); return;</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">    if (const auto* query = dynamic_cast&lt;const ast::SelectStmt*&gt;(&amp;statement)) {</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; table : query-&gt;tabs) {</div>
<div class="sbs-row sbs-ctx">            lock_manager-&gt;lock_shared_on_table(txn, table_fd(table));</div>
</div></div>
</div>
</div>

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table a(n int);
create table b(n int);
insert into a values(1);
insert into a values(2);
insert into a values(2);
insert into a values(3);
insert into b values(2);
insert into b values(3);
insert into b values(3);
insert into b values(4);
select n from a union select n from b;
select n from a union all select n from b;
select n from a union select n, n from b;
```

**结果核对（output.txt 增量）**

```text
--- 第 11 条 ---
| n |
| 1 |
| 2 |
| 3 |
| 4 |
--- 第 12 条 ---
| n |
| 1 |
| 2 |
| 2 |
| 3 |
| 2 |
| 3 |
| 3 |
| 4 |
--- 第 13 条 ---
failure
```

> **预期失败**：以上 `select n from a union select n, n from b;` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：53 SEMI JOIN 半连接](./53_SEMI_JOIN_半连接.md) | [下一篇：55 LEFT JOIN 与 RIGHT JOIN 外连接 →](./55_LEFT_JOIN_与_RIGHT_JOIN_外连接.md)
