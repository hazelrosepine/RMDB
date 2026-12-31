# 63 多行 INSERT VALUES

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：62 TRUNCATE TABLE](./62_TRUNCATE_TABLE.md) | [下一篇：64 指定列 INSERT →](./64_指定列_INSERT.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 6 章 · 表管理、数据写入和诊断 |
| 补丁编号与难度 | `26.patch` （高频 · 易） |
| SQL 写法 | `INSERT INTO ... VALUES (...), (...)` |
| 验收记录 | 6 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：多行写入应保持一条语句的原子性。
- **代码变更**：依次复用插入算子，失败时撤销本条语句已追加到写集的修改。

## 代码文件修改顺序

1. `src/parser/yacc.y`。把逗号分隔的多组 VALUES 解析为行列表，保存一条语句的全部输入。
2. `src/parser/ast.h`。在插入节点与解析语义值中提供多行容器，并预留目标列列表。
3. `src/analyze/analyze.h`。在查询结果中保存多行已转换的值，供 DML 计划传递。
4. `src/analyze/analyze.cpp`。按目标表逐行校验字段数并转换字面量，提前发现不合规格的输入。
5. `src/optimizer/plan.h`。扩展插入计划以保存多行数据，使各行属于同一条执行请求。
6. `src/optimizer/planner.cpp`。将分析后的行列表移交给同一个插入计划。
7. `src/portal.h`。把插入请求交给批量插入入口，使一条多行语句可以整批处理。
8. `src/execution/execution_manager.h`。声明批量插入接口，供执行入口调用。
9. `src/execution/execution_manager.cpp`。逐行复用插入算子，并在某行失败时按本语句起始写集位置撤销已写入的行。

## 完整代码 Diff

### `src/parser/yacc.y`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -50,6 +50,7 @@</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_expr&gt; expr</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_val&gt; value</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_vals&gt; valueList</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_str&gt; tbName colName</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_strs&gt; tableList colNameList</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_col&gt; col</div>
<div class="sbs-hunk">@@ -174,10 +175,10 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 解析增删改查，收集各语句的表名、值、赋值、筛选及查询子句。 */</div>
<div class="sbs-row sbs-ctx">dml:</div>
<div class="sbs-row sbs-del">        INSERT INTO tbName VALUES '(' valueList ')'</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 保留待插入的表名及一行的值列表。</div>
<div class="sbs-row sbs-del">        $$ = std::make_shared&lt;InsertStmt&gt;($3, $6);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    |   DELETE FROM tbName optWhereClause</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-hunk">@@ -289,6 +290,12 @@</div>
<div class="sbs-row sbs-ctx">    |   FLOAT</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;TypeLen&gt;(SV_TYPE_FLOAT, sizeof(float));</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -50,6 +50,7 @@</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_expr&gt; expr</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_val&gt; value</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_vals&gt; valueList</div>
<div class="sbs-row sbs-add">%type &lt;sv_rows&gt; insertRows</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_str&gt; tbName colName</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_strs&gt; tableList colNameList</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_col&gt; col</div>
<div class="sbs-hunk">@@ -174,10 +175,10 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 解析增删改查，收集各语句的表名、值、赋值、筛选及查询子句。 */</div>
<div class="sbs-row sbs-ctx">dml:</div>
<div class="sbs-row sbs-add">        INSERT INTO tbName VALUES insertRows</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 保留待插入的表名及一行的值列表。</div>
<div class="sbs-row sbs-add">        auto s = std::make_shared&lt;InsertStmt&gt;($3, $5.front()); s-&gt;rows = std::move($5); $$ = std::move(s);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    |   DELETE FROM tbName optWhereClause</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-hunk">@@ -289,6 +290,12 @@</div>
<div class="sbs-row sbs-ctx">    |   FLOAT</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;TypeLen&gt;(SV_TYPE_FLOAT, sizeof(float));</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    ;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">insertRows:</div>
<div class="sbs-row sbs-add">        '(' valueList ')' { $$ = {$2}; }</div>
<div class="sbs-row sbs-add">    |   insertRows ',' '(' valueList ')' { $$ = std::move($1); $$.push_back(std::move($4));</div>
<div class="sbs-row sbs-ctx">    }</div>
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
<div class="sbs-hunk">@@ -242,6 +242,7 @@</div>
<div class="sbs-row sbs-ctx">struct InsertStmt : public TreeNode {</div>
<div class="sbs-row sbs-ctx">    std::string tab_name;  // 接收新行的表名。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;Value&gt;&gt; vals;  // VALUES 括号内按输入顺序排列的字面量。</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保存 INSERT 的目标表名及按顺序排列的待插入值。</div>
<div class="sbs-row sbs-ctx">    InsertStmt(std::string tab_name_, std::vector&lt;std::shared_ptr&lt;Value&gt;&gt; vals_) :</div>
<div class="sbs-hunk">@@ -344,6 +345,8 @@</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Value&gt; sv_val;  // 单个字面量节点。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;Value&gt;&gt; sv_vals;  // INSERT 语句的字面量列表。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Col&gt; sv_col;  // 单个列引用，也用于保存聚合参数。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;Col&gt;&gt; sv_cols;  // SELECT 的输出列列表。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -242,6 +242,7 @@</div>
<div class="sbs-row sbs-ctx">struct InsertStmt : public TreeNode {</div>
<div class="sbs-row sbs-ctx">    std::string tab_name;  // 接收新行的表名。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;Value&gt;&gt; vals;  // VALUES 括号内按输入顺序排列的字面量。</div>
<div class="sbs-row sbs-add">    std::vector&lt;std::vector&lt;std::shared_ptr&lt;Value&gt;&gt;&gt; rows;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保存 INSERT 的目标表名及按顺序排列的待插入值。</div>
<div class="sbs-row sbs-ctx">    InsertStmt(std::string tab_name_, std::vector&lt;std::shared_ptr&lt;Value&gt;&gt; vals_) :</div>
<div class="sbs-hunk">@@ -344,6 +345,8 @@</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Value&gt; sv_val;  // 单个字面量节点。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;Value&gt;&gt; sv_vals;  // INSERT 语句的字面量列表。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">    std::vector&lt;std::vector&lt;std::shared_ptr&lt;Value&gt;&gt;&gt; sv_rows;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Col&gt; sv_col;  // 单个列引用，也用于保存聚合参数。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;Col&gt;&gt; sv_cols;  // SELECT 的输出列列表。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
</div></div>
</div>
</div>

### `src/analyze/analyze.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/analyze/analyze.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -42,6 +42,7 @@</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;SetClause&gt; set_clauses;</div>
<div class="sbs-row sbs-ctx">    //insert 的values值</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;Value&gt; values;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 构造一个空的查询分析结果，供 Analyze 填充。</div>
<div class="sbs-row sbs-ctx">    Query(){}</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/analyze/analyze.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -42,6 +42,7 @@</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;SetClause&gt; set_clauses;</div>
<div class="sbs-row sbs-ctx">    //insert 的values值</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;Value&gt; values;</div>
<div class="sbs-row sbs-add">    std::vector&lt;std::vector&lt;Value&gt;&gt; rows;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 构造一个空的查询分析结果，供 Analyze 填充。</div>
<div class="sbs-row sbs-ctx">    Query(){}</div>
</div></div>
</div>
</div>

### `src/analyze/analyze.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/analyze/analyze.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -95,9 +95,12 @@</div>
<div class="sbs-row sbs-ctx">        get_clause(x-&gt;conds, query-&gt;conds);</div>
<div class="sbs-row sbs-ctx">        check_clause({x-&gt;tab_name}, query-&gt;conds);        </div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::InsertStmt&gt;(parse)) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // 处理insert 的values值</div>
<div class="sbs-row sbs-del">        for (auto &amp;sv_val : x-&gt;vals) {</div>
<div class="sbs-row sbs-del">            query-&gt;values.push_back(convert_sv_value(sv_val));</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">    } else {</div>
<div class="sbs-row sbs-ctx">        // do nothing</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/analyze/analyze.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -95,9 +95,12 @@</div>
<div class="sbs-row sbs-ctx">        get_clause(x-&gt;conds, query-&gt;conds);</div>
<div class="sbs-row sbs-ctx">        check_clause({x-&gt;tab_name}, query-&gt;conds);        </div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::InsertStmt&gt;(parse)) {</div>
<div class="sbs-row sbs-add">        const auto&amp; tab = sm_manager_-&gt;db_.get_table(x-&gt;tab_name);</div>
<div class="sbs-row sbs-ctx">        // 处理insert 的values值</div>
<div class="sbs-row sbs-add">        for (const auto &amp;r : x-&gt;rows) {</div>
<div class="sbs-row sbs-add">            if (r.size() != tab.cols.size()) throw InvalidValueCountError();</div>
<div class="sbs-row sbs-add">            auto&amp; out =             query-&gt;rows.emplace_back();</div>
<div class="sbs-row sbs-add">            for (const auto&amp; v : r) out.push_back(convert_sv_value(v));</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">    } else {</div>
<div class="sbs-row sbs-ctx">        // do nothing</div>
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
<div class="sbs-hunk">@@ -375,8 +375,9 @@</div>
<div class="sbs-row sbs-ctx">    // ==================== 2. DML 语句（数据的增删改查） ====================</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::InsertStmt&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-ctx">        // INSERT：不需要扫描子计划，直接把待插入的 query-&gt;values 交给 DMLPlan</div>
<div class="sbs-row sbs-del">        plannerRoot = std::make_shared&lt;DMLPlan&gt;(T_Insert, std::shared_ptr&lt;Plan&gt;(), x-&gt;tab_name,</div>
<div class="sbs-row sbs-del">                                                query-&gt;values, std::vector&lt;Condition&gt;(), std::vector&lt;SetClause&gt;());</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::DeleteStmt&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-ctx">        // DELETE：先决定底层怎么扫描出要删除的行，再套上删除计划</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/planner.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -375,8 +375,9 @@</div>
<div class="sbs-row sbs-ctx">    // ==================== 2. DML 语句（数据的增删改查） ====================</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::InsertStmt&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-ctx">        // INSERT：不需要扫描子计划，直接把待插入的 query-&gt;values 交给 DMLPlan</div>
<div class="sbs-row sbs-add">        auto ins = std::make_shared&lt;DMLPlan&gt;(T_Insert, nullptr, x-&gt;tab_name,</div>
<div class="sbs-row sbs-add">                                                std::vector&lt;Value&gt;{}, std::vector&lt;Condition&gt;{}, std::vector&lt;SetClause&gt;{});</div>
<div class="sbs-row sbs-add">        ins-&gt;rows_ = std::move(query-&gt;rows); plannerRoot = std::move(ins);</div>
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
<div class="sbs-hunk">@@ -137,7 +138,9 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">            case PORTAL_DML_WITHOUT_SELECT:</div>
<div class="sbs-row sbs-ctx">            {</div>
<div class="sbs-row sbs-del">                ql-&gt;run_dml(std::move(portal-&gt;root));</div>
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
<div class="sbs-row sbs-add">                    if (!x-&gt;rows_.empty()) return std::make_shared&lt;PortalStmt&gt;(PORTAL_DML_WITHOUT_SELECT, std::vector&lt;TabCol&gt;(), nullptr, plan);</div>
<div class="sbs-row sbs-ctx">                    std::unique_ptr&lt;AbstractExecutor&gt; root =</div>
<div class="sbs-row sbs-ctx">                            std::make_unique&lt;InsertExecutor&gt;(sm_manager_, x-&gt;tab_name_, x-&gt;values_, context);</div>
<div class="sbs-row sbs-ctx">            </div>
<div class="sbs-hunk">@@ -137,7 +138,9 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">            case PORTAL_DML_WITHOUT_SELECT:</div>
<div class="sbs-row sbs-ctx">            {</div>
<div class="sbs-row sbs-add">                auto dml = std::dynamic_pointer_cast&lt;DMLPlan&gt;(portal-&gt;plan);</div>
<div class="sbs-row sbs-add">                if (dml &amp;&amp; dml-&gt;tag == T_Insert) ql-&gt;insert_rows(dml-&gt;tab_name_, std::move(dml-&gt;rows_), context);</div>
<div class="sbs-row sbs-add">                else                 ql-&gt;run_dml(std::move(portal-&gt;root));</div>
<div class="sbs-row sbs-ctx">                break;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            // DDL 保留原计划，由 QlManager 分派建表、删表等系统管理操作。</div>
</div></div>
</div>
</div>

### `src/execution/execution_manager.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/execution_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -213,6 +213,19 @@</div>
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
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/execution_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -213,6 +213,19 @@</div>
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
</div></div>
</div>
</div>

### `src/execution/execution_manager.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/execution_manager.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -46,4 +46,5 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 调用写入算子执行 INSERT、UPDATE 或 DELETE。</div>
<div class="sbs-row sbs-ctx">    void run_dml(std::unique_ptr&lt;AbstractExecutor&gt; exec);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">};</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/execution_manager.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -46,4 +46,5 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 调用写入算子执行 INSERT、UPDATE 或 DELETE。</div>
<div class="sbs-row sbs-ctx">    void run_dml(std::unique_ptr&lt;AbstractExecutor&gt; exec);</div>
<div class="sbs-row sbs-add">    void insert_rows(const std::string&amp; table, std::vector&lt;std::vector&lt;Value&gt;&gt; rows, Context* context);</div>
<div class="sbs-row sbs-ctx">};</div>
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
create table m(id int, s char(8));
insert into m values(1, 'a'),(2, 'b'),(3, 'c');
select id, s from m order by id;
create index m(id);
insert into m values(4, 'd'),(1, 'dup');
select count(*) from m;
```

**结果核对（output.txt 增量）**

```text
--- 第 3 条 ---
| id | s |
| 1 | a |
| 2 | b |
| 3 | c |
--- 第 5 条 ---
failure
--- 第 6 条 ---
| COUNT(*) |
| 3 |
```

> **预期失败**：以上 `insert into m values(4, 'd'),(1, 'dup');` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：62 TRUNCATE TABLE](./62_TRUNCATE_TABLE.md) | [下一篇：64 指定列 INSERT →](./64_指定列_INSERT.md)
