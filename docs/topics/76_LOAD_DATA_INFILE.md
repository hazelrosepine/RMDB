# 76 LOAD DATA INFILE

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：75 UPDATE / DELETE 支持 ORDER BY 与 LIMIT](./75_UPDATE_DELETE_支持_ORDER_BY_与_LIMIT.md) | [下一篇：77 SAVEPOINT 与局部回滚 →](./77_SAVEPOINT_与局部回滚.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 6 章 · 表管理、数据写入和诊断 |
| 补丁编号与难度 | `36.patch` （中频 · 难） |
| SQL 写法 | `LOAD DATA INFILE '...' INTO TABLE ...` |
| 验收记录 | 5 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：文件输入可以转换为一组待插入的记录。
- **代码变更**：解析文件字段并复用多行插入的类型和约束检查。
- **实现范围**：在数据库目录内使用带 .csv 后缀的文件。数据不含标题行，字段按列顺序排列。

## 代码文件修改顺序

1. `src/parser/lex.l`。识别 `LOAD`、`DATA` 和 `INFILE`，供导入语句使用。
2. `src/parser/yacc.y`。解析文件路径和目标表，并转化为带文件来源的插入节点。
3. `src/parser/ast.h`。在插入节点中保存文件名，使文件导入可沿用 INSERT 的入口。
4. `src/optimizer/plan.h`。让插入计划携带文件名，以便在执行时区分不同来源。
5. `src/optimizer/planner.cpp`。把源文件字段写入 DML 计划，保留目标表与文件的对应关系。
6. `src/portal.h`。检测文件来源后转交 CSV 装载入口，复用插入执行流程。
7. `src/execution/execution_manager.h`。声明 CSV 装载入口，让调用方可传入表名、文件名和事务上下文。
8. `src/execution/execution_manager.cpp`。校验并读取数据库目录中的 CSV，按目标列类型转换字段后交给批量插入。

## 完整代码 Diff

### `src/parser/lex.l`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -86,7 +86,10 @@</div>
<div class="sbs-row sbs-ctx">"TABLE" { return TABLE; /* 指定操作对象是表。 */ }</div>
<div class="sbs-row sbs-ctx">"DROP" { return DROP; /* 删除表或索引。 */ }</div>
<div class="sbs-row sbs-ctx">"DESC" { return DESC; /* 查看表结构，或在 ORDER BY 中表示降序。 */ }</div>
<div class="sbs-row sbs-del">"INSERT" { return INSERT; /* 插入记录。 */ }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">"INTO" { return INTO; /* 引出 INSERT 的目标表。 */ }</div>
<div class="sbs-row sbs-ctx">"VALUES" { return VALUES; /* 引出待插入的值列表。 */ }</div>
<div class="sbs-row sbs-ctx">"DELETE" { return DELETE; /* 删除记录。 */ }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -86,7 +86,10 @@</div>
<div class="sbs-row sbs-ctx">"TABLE" { return TABLE; /* 指定操作对象是表。 */ }</div>
<div class="sbs-row sbs-ctx">"DROP" { return DROP; /* 删除表或索引。 */ }</div>
<div class="sbs-row sbs-ctx">"DESC" { return DESC; /* 查看表结构，或在 ORDER BY 中表示降序。 */ }</div>
<div class="sbs-row sbs-add">"INSERT" { return INSERT; }</div>
<div class="sbs-row sbs-add">"LOAD" { return LOAD; }</div>
<div class="sbs-row sbs-add">"DATA" { return DATA; }</div>
<div class="sbs-row sbs-add">"INFILE" { return INFILE; /* 插入记录。 */ }</div>
<div class="sbs-row sbs-ctx">"INTO" { return INTO; /* 引出 INSERT 的目标表。 */ }</div>
<div class="sbs-row sbs-ctx">"VALUES" { return VALUES; /* 引出待插入的值列表。 */ }</div>
<div class="sbs-row sbs-ctx">"DELETE" { return DELETE; /* 删除记录。 */ }</div>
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
<div class="sbs-hunk">@@ -179,6 +180,11 @@</div>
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
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -32,6 +32,7 @@</div>
<div class="sbs-row sbs-ctx">// 声明关键字记号。Flex 的规则返回这里定义的编号。</div>
<div class="sbs-row sbs-ctx">%token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY</div>
<div class="sbs-row sbs-ctx">WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY</div>
<div class="sbs-row sbs-add">%token LOAD DATA INFILE</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-ctx">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -179,6 +180,11 @@</div>
<div class="sbs-row sbs-ctx">        // 保留待插入的表名及一行的值列表。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;InsertStmt&gt;($3, $6);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    |   LOAD DATA INFILE VALUE_STRING INTO TABLE tbName</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        auto s = std::make_shared&lt;InsertStmt&gt;($7, std::vector&lt;std::shared_ptr&lt;Value&gt;&gt;{});</div>
<div class="sbs-row sbs-add">        s-&gt;infile = std::move($4); $$ = std::move(s);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">    |   DELETE FROM tbName optWhereClause</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 保留目标表名和可选的筛选条件。</div>
</div></div>
</div>
</div>

### `src/parser/ast.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -241,6 +241,7 @@</div>
<div class="sbs-row sbs-ctx">// INSERT 语句节点。</div>
<div class="sbs-row sbs-ctx">struct InsertStmt : public TreeNode {</div>
<div class="sbs-row sbs-ctx">    std::string tab_name;  // 接收新行的表名。</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;Value&gt;&gt; vals;  // VALUES 括号内按输入顺序排列的字面量。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保存 INSERT 的目标表名及按顺序排列的待插入值。</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -241,6 +241,7 @@</div>
<div class="sbs-row sbs-ctx">// INSERT 语句节点。</div>
<div class="sbs-row sbs-ctx">struct InsertStmt : public TreeNode {</div>
<div class="sbs-row sbs-ctx">    std::string tab_name;  // 接收新行的表名。</div>
<div class="sbs-row sbs-add">    std::string infile;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;Value&gt;&gt; vals;  // VALUES 括号内按输入顺序排列的字面量。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保存 INSERT 的目标表名及按顺序排列的待插入值。</div>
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
<div class="sbs-row sbs-add">        if (!x-&gt;infile.empty()) { query-&gt;parse = std::move(parse); return query; }</div>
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
<div class="sbs-hunk">@@ -175,6 +175,8 @@</div>
<div class="sbs-row sbs-ctx">        std::shared_ptr&lt;Plan&gt; subplan_;</div>
<div class="sbs-row sbs-ctx">        std::string tab_name_;</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;Value&gt; values_;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;Condition&gt; conds_;</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;SetClause&gt; set_clauses_;</div>
<div class="sbs-row sbs-ctx">};</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/plan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -175,6 +175,8 @@</div>
<div class="sbs-row sbs-ctx">        std::shared_ptr&lt;Plan&gt; subplan_;</div>
<div class="sbs-row sbs-ctx">        std::string tab_name_;</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;Value&gt; values_;</div>
<div class="sbs-row sbs-add">        std::vector&lt;std::vector&lt;Value&gt;&gt; rows_;</div>
<div class="sbs-row sbs-add">        std::string infile_;</div>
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
<div class="sbs-row sbs-add">                                                query-&gt;values, std::vector&lt;Condition&gt;{}, std::vector&lt;SetClause&gt;{});</div>
<div class="sbs-row sbs-add">        ins-&gt;infile_ = x-&gt;infile; plannerRoot = std::move(ins);</div>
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
<div class="sbs-row sbs-add">                    if (!x-&gt;infile_.empty()) return std::make_shared&lt;PortalStmt&gt;(PORTAL_DML_WITHOUT_SELECT, std::vector&lt;TabCol&gt;(), nullptr, plan);</div>
<div class="sbs-row sbs-ctx">                    std::unique_ptr&lt;AbstractExecutor&gt; root =</div>
<div class="sbs-row sbs-ctx">                            std::make_unique&lt;InsertExecutor&gt;(sm_manager_, x-&gt;tab_name_, x-&gt;values_, context);</div>
<div class="sbs-row sbs-ctx">            </div>
<div class="sbs-hunk">@@ -137,7 +138,9 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">            case PORTAL_DML_WITHOUT_SELECT:</div>
<div class="sbs-row sbs-ctx">            {</div>
<div class="sbs-row sbs-add">                auto dml = std::dynamic_pointer_cast&lt;DMLPlan&gt;(portal-&gt;plan);</div>
<div class="sbs-row sbs-add">                if (dml &amp;&amp; dml-&gt;tag == T_Insert &amp;&amp; !dml-&gt;infile_.empty()) ql-&gt;load_csv(dml-&gt;tab_name_, dml-&gt;infile_, context);</div>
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
<div class="sbs-hunk">@@ -11,6 +11,13 @@</div>
<div class="sbs-row sbs-ctx">#include "execution_manager.h"</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">#include &lt;cstring&gt;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">#include "executor_delete.h"</div>
<div class="sbs-row sbs-ctx">#include "executor_index_scan.h"</div>
<div class="sbs-hunk">@@ -213,6 +220,73 @@</div>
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
<div class="sbs-head">修改后 <code>src/execution/execution_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -11,6 +11,13 @@</div>
<div class="sbs-row sbs-ctx">#include "execution_manager.h"</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">#include &lt;cstring&gt;</div>
<div class="sbs-row sbs-add">#include &lt;cctype&gt;</div>
<div class="sbs-row sbs-add">#include &lt;cmath&gt;</div>
<div class="sbs-row sbs-add">#include &lt;cstdlib&gt;</div>
<div class="sbs-row sbs-add">#include &lt;cerrno&gt;</div>
<div class="sbs-row sbs-add">#include &lt;cstdint&gt;</div>
<div class="sbs-row sbs-add">#include &lt;fcntl.h&gt;</div>
<div class="sbs-row sbs-add">#include &lt;unistd.h&gt;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">#include "executor_delete.h"</div>
<div class="sbs-row sbs-ctx">#include "executor_index_scan.h"</div>
<div class="sbs-hunk">@@ -213,6 +220,73 @@</div>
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
<div class="sbs-row sbs-add">void QlManager::load_csv(const std::string&amp; table, const std::string&amp; filename, Context* context) {</div>
<div class="sbs-row sbs-add">    if (filename.size() &lt; 5 || filename.substr(filename.size() - 4) != ".csv" || filename.front() == '.' ||</div>
<div class="sbs-row sbs-add">        filename.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-") != std::string::npos)</div>
<div class="sbs-row sbs-add">        throw RMDBError("LOAD requires a CSV filename in the database directory");</div>
<div class="sbs-row sbs-add">    int fd = ::open(filename.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);</div>
<div class="sbs-row sbs-add">    if (fd &lt; 0) throw RMDBError("Cannot open CSV file");</div>
<div class="sbs-row sbs-add">    auto file = std::unique_ptr&lt;FILE, decltype(&amp;std::fclose)&gt;(::fdopen(fd, "r"), &amp;std::fclose);</div>
<div class="sbs-row sbs-add">    if (!file) { ::close(fd); throw RMDBError("Cannot open CSV stream"); }</div>
<div class="sbs-row sbs-add">    const auto&amp; columns = sm_manager_-&gt;db_.get_table(table).cols;</div>
<div class="sbs-row sbs-add">    std::vector&lt;std::vector&lt;Value&gt;&gt; rows;</div>
<div class="sbs-row sbs-add">    std::vector&lt;std::string&gt; fields;</div>
<div class="sbs-row sbs-add">    std::string field;</div>
<div class="sbs-row sbs-add">    bool quoted = false, closed_quote = false, has_input = false;</div>
<div class="sbs-row sbs-add">    auto add_row = [&amp;] {</div>
<div class="sbs-row sbs-add">        fields.push_back(std::move(field)); field.clear();</div>
<div class="sbs-row sbs-add">        if (fields.size() != columns.size()) throw InvalidValueCountError();</div>
<div class="sbs-row sbs-add">        auto&amp; row = rows.emplace_back();</div>
<div class="sbs-row sbs-add">        for (size_t i = 0; i &lt; fields.size(); ++i) {</div>
<div class="sbs-row sbs-add">            auto&amp; v = row.emplace_back(); const auto&amp; txt = fields[i]; auto t = columns[i].type;</div>
<div class="sbs-row sbs-add">            if (t == TYPE_STRING || t == TYPE_DATETIME) v.set_str(txt);</div>
<div class="sbs-row sbs-add">            else if (t == TYPE_FLOAT) {</div>
<div class="sbs-row sbs-add">                char* end = nullptr; errno = 0; double d = std::strtod(txt.c_str(), &amp;end);</div>
<div class="sbs-row sbs-add">                if (end != txt.c_str() + txt.size() || errno == ERANGE || !std::isfinite(d)) throw RMDBError("Invalid CSV number");</div>
<div class="sbs-row sbs-add">                v.set_float(static_cast&lt;float&gt;(d));</div>
<div class="sbs-row sbs-add">            } else {</div>
<div class="sbs-row sbs-add">                if (txt.empty() || std::isspace(static_cast&lt;unsigned char&gt;(txt.front()))) throw RMDBError("Invalid CSV integer");</div>
<div class="sbs-row sbs-add">                char* end = nullptr; errno = 0; long long n = std::strtoll(txt.c_str(), &amp;end, 10);</div>
<div class="sbs-row sbs-add">                if (errno == ERANGE || end != txt.c_str() + txt.size()) throw RMDBError("Invalid CSV integer");</div>
<div class="sbs-row sbs-add">                if (n &gt;= INT32_MIN &amp;&amp; n &lt;= INT32_MAX) v.set_int(static_cast&lt;int&gt;(n)); else v.set_bigint(static_cast&lt;std::int64_t&gt;(n));</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        fields.clear(); closed_quote = false; has_input = false;</div>
<div class="sbs-row sbs-add">    };</div>
<div class="sbs-row sbs-add">    for (int ch; (ch = std::fgetc(file.get())) != EOF;) {</div>
<div class="sbs-row sbs-add">        has_input = true;</div>
<div class="sbs-row sbs-add">        if (quoted) {</div>
<div class="sbs-row sbs-add">            if (ch != '"') { field.push_back(ch); continue; }</div>
<div class="sbs-row sbs-add">            int nx = std::fgetc(file.get());</div>
<div class="sbs-row sbs-add">            if (nx == '"') { field.push_back('"'); continue; }</div>
<div class="sbs-row sbs-add">            if (nx != EOF) std::ungetc(nx, file.get());</div>
<div class="sbs-row sbs-add">            quoted = false; closed_quote = true;</div>
<div class="sbs-row sbs-add">        } else if (ch == '\r' || ch == '\n') {</div>
<div class="sbs-row sbs-add">            if (ch == '\r') { int nx = std::fgetc(file.get()); if (nx != '\n' &amp;&amp; nx != EOF) std::ungetc(nx, file.get()); }</div>
<div class="sbs-row sbs-add">            add_row();</div>
<div class="sbs-row sbs-add">        } else if (ch == ',') { fields.push_back(std::move(field)); field.clear(); closed_quote = false; }</div>
<div class="sbs-row sbs-add">        else if (!closed_quote &amp;&amp; ch == '"' &amp;&amp; field.empty()) quoted = true;</div>
<div class="sbs-row sbs-add">        else if (!closed_quote &amp;&amp; ch != '"') field.push_back(ch);</div>
<div class="sbs-row sbs-add">        else throw RMDBError("Invalid CSV quoting");</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    if (std::ferror(file.get()) || quoted) throw RMDBError("Incomplete CSV input");</div>
<div class="sbs-row sbs-add">    if (has_input) add_row();</div>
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
<div class="sbs-row sbs-add">    void load_csv(const std::string&amp; table, const std::string&amp; filename, Context* context);</div>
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
create table imp(id int, s char(8));
load data infile 'input.csv' into table imp;
select id, s from imp order by id;
load data infile 'bad.csv' into table imp;
select count(*) from imp;
```

**结果核对（output.txt 增量）**

```text
--- 第 3 条 ---
| id | s |
| 1 | a,b |
| 2 | x"y |
--- 第 4 条 ---
failure
--- 第 5 条 ---
| COUNT(*) |
| 2 |
```

> **预期失败**：以上 `load data infile 'bad.csv' into table imp;` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：75 UPDATE / DELETE 支持 ORDER BY 与 LIMIT](./75_UPDATE_DELETE_支持_ORDER_BY_与_LIMIT.md) | [下一篇：77 SAVEPOINT 与局部回滚 →](./77_SAVEPOINT_与局部回滚.md)
