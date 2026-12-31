# 66 INSERT INTO SELECT

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：65 EXPLAIN 查询计划](./65_EXPLAIN_查询计划.md) | [下一篇：67 CREATE UNIQUE INDEX 唯一索引 →](./67_CREATE_UNIQUE_INDEX_唯一索引.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 6 章 · 表管理、数据写入和诊断 |
| 补丁编号与难度 | `31.patch` （高频 · 中） |
| SQL 写法 | `INSERT INTO ... SELECT ... FROM ...` |
| 验收记录 | 8 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：读写同一张表时，直接边读边写可能重复读取本语句插入的行。
- **代码变更**：先物化 SELECT 结果、检查列类型，再使用多行插入路径完成写入。
- **实现范围**：示例按目标表列顺序插入，SELECT 结果需要对应相同的数据类型。

## 代码文件修改顺序

1. `src/rmdb.cpp`。递归锁定 SELECT 来源，使读侧和目标表写入同属当前事务。
2. `src/parser/yacc.y`。把 INSERT 后的集合查询保存为读取来源，用于替代字面量行列表。
3. `src/parser/ast.h`。给插入语法树增加可选查询来源，以便计划阶段独立规划它。
4. `src/analyze/analyze.cpp`。保留带查询来源的 INSERT，跳过只适用于 VALUES 的行值分析。
5. `src/optimizer/planner.cpp`。分析并规划来源查询，将其执行子计划挂到插入计划。
6. `src/portal.h`。为带来源计划的 INSERT 构造读侧算子，并交给物化写入入口。
7. `src/execution/execution_manager.h`。声明接收来源算子的写入接口，供启动入口分派。
8. `src/execution/execution_manager.cpp`。检查源列与目标列的数量和类型，读完并物化所有结果后再调用多行插入。

## 完整代码 Diff

### `src/parser/yacc.y`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -42,7 +42,7 @@</div>
<div class="sbs-row sbs-ctx">%token &lt;sv_float&gt; VALUE_FLOAT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 给各条语法规则的结果指定 ast::SemValue 字段，例如 value 的 $$ 对应 sv_val。</div>
<div class="sbs-row sbs-del">%type &lt;sv_node&gt; stmt dbStmt ddl dml txnStmt</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_field&gt; field</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_fields&gt; fieldList</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_type_len&gt; type</div>
<div class="sbs-hunk">@@ -179,6 +179,11 @@</div>
<div class="sbs-row sbs-ctx">        // 保留待插入的表名及一行的值列表。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;InsertStmt&gt;($3, $6);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    |   DELETE FROM tbName optWhereClause</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 保留目标表名和可选的筛选条件。</div>
<div class="sbs-hunk">@@ -189,7 +194,10 @@</div>
<div class="sbs-row sbs-ctx">        // 保留目标表、SET 赋值列表及可选的筛选条件。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;UpdateStmt&gt;($2, $4, $5);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-del">    |   SELECT selector FROM tableList optWhereClause opt_order_clause opt_limit</div>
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
<div class="sbs-hunk">@@ -42,7 +42,7 @@</div>
<div class="sbs-row sbs-ctx">%token &lt;sv_float&gt; VALUE_FLOAT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 给各条语法规则的结果指定 ast::SemValue 字段，例如 value 的 $$ 对应 sv_val。</div>
<div class="sbs-row sbs-add">%type &lt;sv_node&gt; stmt dbStmt ddl dml txnStmt selectStmt</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_field&gt; field</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_fields&gt; fieldList</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_type_len&gt; type</div>
<div class="sbs-hunk">@@ -179,6 +179,11 @@</div>
<div class="sbs-row sbs-ctx">        // 保留待插入的表名及一行的值列表。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;InsertStmt&gt;($3, $6);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    |   INSERT INTO tbName selectStmt</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        auto s = std::make_shared&lt;InsertStmt&gt;($3, std::vector&lt;std::shared_ptr&lt;Value&gt;&gt;{});</div>
<div class="sbs-row sbs-add">        s-&gt;source = std::move($4); $$ = std::move(s);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">    |   DELETE FROM tbName optWhereClause</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 保留目标表名和可选的筛选条件。</div>
<div class="sbs-hunk">@@ -189,7 +194,10 @@</div>
<div class="sbs-row sbs-ctx">        // 保留目标表、SET 赋值列表及可选的筛选条件。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;UpdateStmt&gt;($2, $4, $5);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    |   selectStmt</div>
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
<div class="sbs-hunk">@@ -242,6 +242,7 @@</div>
<div class="sbs-row sbs-ctx">struct InsertStmt : public TreeNode {</div>
<div class="sbs-row sbs-ctx">    std::string tab_name;  // 接收新行的表名。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;Value&gt;&gt; vals;  // VALUES 括号内按输入顺序排列的字面量。</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保存 INSERT 的目标表名及按顺序排列的待插入值。</div>
<div class="sbs-row sbs-ctx">    InsertStmt(std::string tab_name_, std::vector&lt;std::shared_ptr&lt;Value&gt;&gt; vals_) :</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -242,6 +242,7 @@</div>
<div class="sbs-row sbs-ctx">struct InsertStmt : public TreeNode {</div>
<div class="sbs-row sbs-ctx">    std::string tab_name;  // 接收新行的表名。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;Value&gt;&gt; vals;  // VALUES 括号内按输入顺序排列的字面量。</div>
<div class="sbs-row sbs-add">    std::shared_ptr&lt;TreeNode&gt; source;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保存 INSERT 的目标表名及按顺序排列的待插入值。</div>
<div class="sbs-row sbs-ctx">    InsertStmt(std::string tab_name_, std::vector&lt;std::shared_ptr&lt;Value&gt;&gt; vals_) :</div>
</div></div>
</div>
</div>

### `src/analyze/analyze.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/analyze/analyze.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -95,6 +95,7 @@</div>
<div class="sbs-row sbs-ctx">        get_clause(x-&gt;conds, query-&gt;conds);</div>
<div class="sbs-row sbs-ctx">        check_clause({x-&gt;tab_name}, query-&gt;conds);        </div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::InsertStmt&gt;(parse)) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // 处理insert 的values值</div>
<div class="sbs-row sbs-ctx">        for (auto &amp;sv_val : x-&gt;vals) {</div>
<div class="sbs-row sbs-ctx">            query-&gt;values.push_back(convert_sv_value(sv_val));</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/analyze/analyze.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -95,6 +95,7 @@</div>
<div class="sbs-row sbs-ctx">        get_clause(x-&gt;conds, query-&gt;conds);</div>
<div class="sbs-row sbs-ctx">        check_clause({x-&gt;tab_name}, query-&gt;conds);        </div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::InsertStmt&gt;(parse)) {</div>
<div class="sbs-row sbs-add">        if (x-&gt;source) { query-&gt;parse = std::move(parse); return query; }</div>
<div class="sbs-row sbs-ctx">        // 处理insert 的values值</div>
<div class="sbs-row sbs-ctx">        for (auto &amp;sv_val : x-&gt;vals) {</div>
<div class="sbs-row sbs-ctx">            query-&gt;values.push_back(convert_sv_value(sv_val));</div>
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
<div class="sbs-row sbs-add">        std::vector&lt;std::vector&lt;Value&gt;&gt; rows_;</div>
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
<div class="sbs-hunk">@@ -375,8 +375,13 @@</div>
<div class="sbs-row sbs-ctx">    // ==================== 2. DML 语句（数据的增删改查） ====================</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::InsertStmt&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-ctx">        // INSERT：不需要扫描子计划，直接把待插入的 query-&gt;values 交给 DMLPlan</div>
<div class="sbs-row sbs-del">        plannerRoot = std::make_shared&lt;DMLPlan&gt;(T_Insert, std::shared_ptr&lt;Plan&gt;(), x-&gt;tab_name,</div>
<div class="sbs-row sbs-del">                                                query-&gt;values, std::vector&lt;Condition&gt;(), std::vector&lt;SetClause&gt;());</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::DeleteStmt&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-ctx">        // DELETE：先决定底层怎么扫描出要删除的行，再套上删除计划</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/planner.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -375,8 +375,13 @@</div>
<div class="sbs-row sbs-ctx">    // ==================== 2. DML 语句（数据的增删改查） ====================</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::InsertStmt&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-ctx">        // INSERT：不需要扫描子计划，直接把待插入的 query-&gt;values 交给 DMLPlan</div>
<div class="sbs-row sbs-add">        auto ins = std::make_shared&lt;DMLPlan&gt;(T_Insert, nullptr, x-&gt;tab_name,</div>
<div class="sbs-row sbs-add">                                                query-&gt;values, std::vector&lt;Condition&gt;{}, std::vector&lt;SetClause&gt;{});</div>
<div class="sbs-row sbs-add">        if (x-&gt;source) {</div>
<div class="sbs-row sbs-add">            auto sq = Analyze(sm_manager_).do_analyze(x-&gt;source);</div>
<div class="sbs-row sbs-add">            ins-&gt;subplan_ = std::dynamic_pointer_cast&lt;DMLPlan&gt;(do_planner(std::move(sq), context))-&gt;subplan_;</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        plannerRoot = std::move(ins);</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::DeleteStmt&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-ctx">        // DELETE：先决定底层怎么扫描出要删除的行，再套上删除计划</div>
</div></div>
</div>
</div>

### `src/portal.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/portal.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -108,6 +108,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">                case T_Insert:</div>
<div class="sbs-row sbs-ctx">                {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">                    std::unique_ptr&lt;AbstractExecutor&gt; root =</div>
<div class="sbs-row sbs-ctx">                            std::make_unique&lt;InsertExecutor&gt;(sm_manager_, x-&gt;tab_name_, x-&gt;values_, context);</div>
<div class="sbs-row sbs-ctx">            </div>
<div class="sbs-hunk">@@ -137,7 +138,10 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">            case PORTAL_DML_WITHOUT_SELECT:</div>
<div class="sbs-row sbs-ctx">            {</div>
<div class="sbs-row sbs-del">                ql-&gt;run_dml(std::move(portal-&gt;root));</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">                break;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            // DDL 保留原计划，由 QlManager 分派建表、删表等系统管理操作。</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/portal.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -108,6 +108,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">                case T_Insert:</div>
<div class="sbs-row sbs-ctx">                {</div>
<div class="sbs-row sbs-add">                    if (x-&gt;subplan_) return std::make_shared&lt;PortalStmt&gt;(PORTAL_DML_WITHOUT_SELECT, std::vector&lt;TabCol&gt;(), nullptr, plan);</div>
<div class="sbs-row sbs-ctx">                    std::unique_ptr&lt;AbstractExecutor&gt; root =</div>
<div class="sbs-row sbs-ctx">                            std::make_unique&lt;InsertExecutor&gt;(sm_manager_, x-&gt;tab_name_, x-&gt;values_, context);</div>
<div class="sbs-row sbs-ctx">            </div>
<div class="sbs-hunk">@@ -137,7 +138,10 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">            case PORTAL_DML_WITHOUT_SELECT:</div>
<div class="sbs-row sbs-ctx">            {</div>
<div class="sbs-row sbs-add">                auto dml = std::dynamic_pointer_cast&lt;DMLPlan&gt;(portal-&gt;plan);</div>
<div class="sbs-row sbs-add">                if (dml &amp;&amp; dml-&gt;tag == T_Insert &amp;&amp; dml-&gt;subplan_)</div>
<div class="sbs-row sbs-add">                    ql-&gt;materialize_rows(dml-&gt;tab_name_, convert_plan_executor(dml-&gt;subplan_, context), context);</div>
<div class="sbs-row sbs-add">                else                 ql-&gt;run_dml(std::move(portal-&gt;root));</div>
<div class="sbs-row sbs-ctx">                break;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            // DDL 保留原计划，由 QlManager 分派建表、删表等系统管理操作。</div>
</div></div>
</div>
</div>

### `src/execution/executor_insert.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/executor_insert.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -44,8 +44,7 @@</div>
<div class="sbs-row sbs-ctx">        for (size_t i = 0; i &lt; values_.size(); i++) {</div>
<div class="sbs-row sbs-ctx">            auto &amp;col = tab_.cols[i];</div>
<div class="sbs-row sbs-ctx">            auto &amp;val = values_[i];</div>
<div class="sbs-row sbs-del">            val.coerce_for_assignment(col.type);</div>
<div class="sbs-row sbs-del">            val.init_raw(col.len);</div>
<div class="sbs-row sbs-ctx">            memcpy(rec.data + col.offset, val.raw-&gt;data, col.len);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        Transaction* txn = context_ == nullptr ? nullptr : context_-&gt;txn_;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/executor_insert.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -44,8 +44,7 @@</div>
<div class="sbs-row sbs-ctx">        for (size_t i = 0; i &lt; values_.size(); i++) {</div>
<div class="sbs-row sbs-ctx">            auto &amp;col = tab_.cols[i];</div>
<div class="sbs-row sbs-ctx">            auto &amp;val = values_[i];</div>
<div class="sbs-row sbs-add">            if (!val.raw) { val.coerce_for_assignment(col.type); val.init_raw(col.len); }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            memcpy(rec.data + col.offset, val.raw-&gt;data, col.len);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        Transaction* txn = context_ == nullptr ? nullptr : context_-&gt;txn_;</div>
</div></div>
</div>
</div>

### `src/execution/execution_manager.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/execution_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -213,6 +213,38 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 执行DML语句</div>
<div class="sbs-row sbs-ctx">void QlManager::run_dml(std::unique_ptr&lt;AbstractExecutor&gt; exec){</div>
<div class="sbs-row sbs-del">    // DML 算子的一次 Next 会处理整批目标记录，因此在这里调用一次。</div>
<div class="sbs-row sbs-ctx">    exec-&gt;Next();</div>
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
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/execution_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -213,6 +213,38 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 执行DML语句</div>
<div class="sbs-row sbs-ctx">void QlManager::run_dml(std::unique_ptr&lt;AbstractExecutor&gt; exec){</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    exec-&gt;Next();</div>
<div class="sbs-row sbs-ctx">}</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">void QlManager::insert_rows(const std::string&amp; table, std::vector&lt;std::vector&lt;Value&gt;&gt; rows, Context* context) {</div>
<div class="sbs-row sbs-add">    auto* txn = context-&gt;txn_;</div>
<div class="sbs-row sbs-add">    const auto before = txn-&gt;get_write_set()-&gt;size();</div>
<div class="sbs-row sbs-add">    try {</div>
<div class="sbs-row sbs-add">        for (auto&amp; row : rows) {</div>
<div class="sbs-row sbs-add">            InsertExecutor insert(sm_manager_, table, std::move(row), context);</div>
<div class="sbs-row sbs-add">            insert.Next();</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">    } catch (const RMDBError&amp;) {</div>
<div class="sbs-row sbs-add">        txn_mgr_-&gt;undo_to(txn, context-&gt;log_mgr_, before);</div>
<div class="sbs-row sbs-add">        throw;</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">}</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">void QlManager::materialize_rows(const std::string&amp; table, std::unique_ptr&lt;AbstractExecutor&gt; src, Context* context) {</div>
<div class="sbs-row sbs-add">    const auto&amp; target = sm_manager_-&gt;db_.get_table(table).cols;</div>
<div class="sbs-row sbs-add">    if (target.size() != src-&gt;cols().size()) throw InvalidValueCountError();</div>
<div class="sbs-row sbs-add">    std::vector&lt;std::vector&lt;Value&gt;&gt; rows;</div>
<div class="sbs-row sbs-add">    for (src-&gt;beginTuple(); !src-&gt;is_end(); src-&gt;nextTuple()) {</div>
<div class="sbs-row sbs-add">        auto in = src-&gt;Next(); auto&amp; row = rows.emplace_back();</div>
<div class="sbs-row sbs-add">        for (size_t i = 0; i &lt; target.size(); ++i) {</div>
<div class="sbs-row sbs-add">            const auto&amp; f = src-&gt;cols()[i]; const auto&amp; t = target[i];</div>
<div class="sbs-row sbs-add">            if (src-&gt;is_null(i)) throw RMDBError("INSERT SELECT cannot store NULL");</div>
<div class="sbs-row sbs-add">            if (f.type != t.type) throw IncompatibleTypeError(coltype2str(t.type), coltype2str(f.type));</div>
<div class="sbs-row sbs-add">            auto&amp; v = row.emplace_back(); v.type = t.type;</div>
<div class="sbs-row sbs-add">            const char* p = in-&gt;data + f.offset;</div>
<div class="sbs-row sbs-add">            if (f.type == TYPE_STRING) { std::string_view sv(p, f.len); v.set_str(std::string(sv.substr(0, sv.find('\0')))); v.init_raw(t.len); }</div>
<div class="sbs-row sbs-add">            else { v.raw = std::make_shared&lt;RmRecord&gt;(t.len); std::memcpy(v.raw-&gt;data, p, t.len); }</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    insert_rows(table, std::move(rows), context);</div>
<div class="sbs-row sbs-add">}</div>
</div></div>
</div>
</div>

### `src/execution/execution_manager.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/execution_manager.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -46,4 +46,6 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 调用写入算子执行 INSERT、UPDATE 或 DELETE。</div>
<div class="sbs-row sbs-ctx">    void run_dml(std::unique_ptr&lt;AbstractExecutor&gt; exec);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">};</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/execution_manager.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -46,4 +46,6 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 调用写入算子执行 INSERT、UPDATE 或 DELETE。</div>
<div class="sbs-row sbs-ctx">    void run_dml(std::unique_ptr&lt;AbstractExecutor&gt; exec);</div>
<div class="sbs-row sbs-add">    void insert_rows(const std::string&amp; table, std::vector&lt;std::vector&lt;Value&gt;&gt; rows, Context* context);</div>
<div class="sbs-row sbs-add">    void materialize_rows(const std::string&amp; table, std::unique_ptr&lt;AbstractExecutor&gt; src, Context* context);</div>
<div class="sbs-row sbs-ctx">};</div>
</div></div>
</div>
</div>

### `src/rmdb.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/rmdb.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -109,6 +109,7 @@</div>
<div class="sbs-row sbs-ctx">            lock_manager-&gt;lock_shared_on_table(txn, table_fd(table));</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">    } else if (const auto* insert = dynamic_cast&lt;const ast::InsertStmt*&gt;(&amp;statement)) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        lock_manager-&gt;lock_IX_on_table(txn, table_fd(insert-&gt;tab_name));</div>
<div class="sbs-row sbs-ctx">    } else if (const auto* update = dynamic_cast&lt;const ast::UpdateStmt*&gt;(&amp;statement)) {</div>
<div class="sbs-row sbs-ctx">        lock_manager-&gt;lock_IX_on_table(txn, table_fd(update-&gt;tab_name));</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/rmdb.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -109,6 +109,7 @@</div>
<div class="sbs-row sbs-ctx">            lock_manager-&gt;lock_shared_on_table(txn, table_fd(table));</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">    } else if (const auto* insert = dynamic_cast&lt;const ast::InsertStmt*&gt;(&amp;statement)) {</div>
<div class="sbs-row sbs-add">        if (insert-&gt;source) lock_statement(*insert-&gt;source, context);</div>
<div class="sbs-row sbs-ctx">        lock_manager-&gt;lock_IX_on_table(txn, table_fd(insert-&gt;tab_name));</div>
<div class="sbs-row sbs-ctx">    } else if (const auto* update = dynamic_cast&lt;const ast::UpdateStmt*&gt;(&amp;statement)) {</div>
<div class="sbs-row sbs-ctx">        lock_manager-&gt;lock_IX_on_table(txn, table_fd(update-&gt;tab_name));</div>
</div></div>
</div>
</div>

### `src/transaction/transaction_manager.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/transaction/transaction_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -80,10 +80,17 @@</div>
<div class="sbs-row sbs-ctx">        return;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    const txn_id_t txn_id = txn-&gt;get_transaction_id();</div>
<div class="sbs-row sbs-ctx">    auto write_set = txn-&gt;get_write_set();</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-del">    while (!write_set-&gt;empty()) {</div>
<div class="sbs-row sbs-ctx">        // 最后一次修改最先撤销，先写 CLR 再修改物理页。</div>
<div class="sbs-row sbs-ctx">        auto* write = write_set-&gt;back();</div>
<div class="sbs-row sbs-ctx">        const auto&amp; table_name = write-&gt;GetTableName();</div>
<div class="sbs-hunk">@@ -130,9 +137,4 @@</div>
<div class="sbs-row sbs-ctx">        delete write;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-del">    if (log_manager != nullptr) {</div>
<div class="sbs-row sbs-del">        log_manager-&gt;log_abort(txn_id);</div>
<div class="sbs-row sbs-del">    }</div>
<div class="sbs-row sbs-del">    unlock_transaction(txn, lock_manager_);</div>
<div class="sbs-row sbs-del">    txn-&gt;set_state(TransactionState::ABORTED);</div>
<div class="sbs-row sbs-ctx">}</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/transaction/transaction_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -80,10 +80,17 @@</div>
<div class="sbs-row sbs-ctx">        return;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">    undo_to(txn, log_manager, 0);</div>
<div class="sbs-row sbs-add">    if (log_manager != nullptr) log_manager-&gt;log_abort(txn-&gt;get_transaction_id());</div>
<div class="sbs-row sbs-add">    unlock_transaction(txn, lock_manager_);</div>
<div class="sbs-row sbs-add">    txn-&gt;set_state(TransactionState::ABORTED);</div>
<div class="sbs-row sbs-add">}</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">void TransactionManager::undo_to(Transaction* txn, LogManager* log_manager, size_t keep) {</div>
<div class="sbs-row sbs-ctx">    const txn_id_t txn_id = txn-&gt;get_transaction_id();</div>
<div class="sbs-row sbs-ctx">    auto write_set = txn-&gt;get_write_set();</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">    while (write_set-&gt;size() &gt; keep) {</div>
<div class="sbs-row sbs-ctx">        // 最后一次修改最先撤销，先写 CLR 再修改物理页。</div>
<div class="sbs-row sbs-ctx">        auto* write = write_set-&gt;back();</div>
<div class="sbs-row sbs-ctx">        const auto&amp; table_name = write-&gt;GetTableName();</div>
<div class="sbs-hunk">@@ -130,9 +137,4 @@</div>
<div class="sbs-row sbs-ctx">        delete write;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">}</div>
</div></div>
</div>
</div>

### `src/transaction/transaction_manager.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/transaction/transaction_manager.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -44,6 +44,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 逆序撤销事务写入，清理事务资源并更新状态。</div>
<div class="sbs-row sbs-ctx">    void abort(Transaction* txn, LogManager* log_manager);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 返回当前采用的并发控制模式。</div>
<div class="sbs-row sbs-ctx">    ConcurrencyMode get_concurrency_mode() { return concurrency_mode_; }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/transaction/transaction_manager.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -44,6 +44,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 逆序撤销事务写入，清理事务资源并更新状态。</div>
<div class="sbs-row sbs-ctx">    void abort(Transaction* txn, LogManager* log_manager);</div>
<div class="sbs-row sbs-add">    void undo_to(Transaction* txn, LogManager* log_manager, size_t keep);</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 返回当前采用的并发控制模式。</div>
<div class="sbs-row sbs-ctx">    ConcurrencyMode get_concurrency_mode() { return concurrency_mode_; }</div>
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
create table dst(id int, s char(8));
insert into dst select id, s from t where id >= 3;
select id, s from dst order by id;
insert into dst select id from t;
```

**结果核对（output.txt 增量）**

```text
--- 第 7 条 ---
| id | s |
| 3 | a_c |
| 5 | zz |
--- 第 8 条 ---
failure
```

> **预期失败**：以上 `insert into dst select id from t;` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：65 EXPLAIN 查询计划](./65_EXPLAIN_查询计划.md) | [下一篇：67 CREATE UNIQUE INDEX 唯一索引 →](./67_CREATE_UNIQUE_INDEX_唯一索引.md)
