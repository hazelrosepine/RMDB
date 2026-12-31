# 77 SAVEPOINT 与局部回滚

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：76 LOAD DATA INFILE](./76_LOAD_DATA_INFILE.md) | [下一篇：78 静态检查点 →](./78_静态检查点.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 7 章 · 事务与恢复 |
| 补丁编号与难度 | `18.patch` （高频 · 难） |
| SQL 写法 | `SAVEPOINT s/ROLLBACK TO SAVEPOINT s/RELEASE SAVEPOINT s` |
| 验收记录 | 21 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：事务写集已经支持从尾部逆序撤销。
- **代码变更**：保存写集位置，回滚到保存点时只撤销其后的写入并继续持有事务锁。

## 代码文件修改顺序

1. `src/parser/lex.l`。在词法分析中识别新增关键字或操作符记号。
2. `src/parser/yacc.y`。在语法规则中接纳新语句或子句并构造 AST 节点。
3. `src/parser/ast.h`。扩充语法树节点、枚举或语义值字段。
4. `src/optimizer/plan.h`。新增计划节点标签与 Plan 子类。
5. `src/execution/execution_manager.cpp`。分派新增 DDL/工具命令或调整结果输出。
6. `src/rmdb.cpp`。调整表锁范围或请求级执行流程。
7. `src/optimizer/optimizer.h`。配合本专题调整对应逻辑。
8. `src/recovery/log_recovery.cpp`。配合本专题调整对应逻辑。
9. `src/transaction/transaction.h`。配合本专题调整对应逻辑。
10. `src/transaction/transaction_manager.cpp`。配合本专题调整对应逻辑。
11. `src/transaction/transaction_manager.h`。配合本专题调整对应逻辑。

## 完整代码 Diff

### `src/parser/lex.l`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -80,7 +80,10 @@</div>
<div class="sbs-row sbs-ctx">"BEGIN" { return TXN_BEGIN; /* 开始事务。 */ }</div>
<div class="sbs-row sbs-ctx">"COMMIT" { return TXN_COMMIT; /* 提交事务。 */ }</div>
<div class="sbs-row sbs-ctx">"ABORT" { return TXN_ABORT; /* 中止事务。 */ }</div>
<div class="sbs-row sbs-del">"ROLLBACK" { return TXN_ROLLBACK; /* 回滚事务。 */ }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">"TABLES" { return TABLES; /* 配合 SHOW 列出表。 */ }</div>
<div class="sbs-row sbs-ctx">"CREATE" { return CREATE; /* 创建表或索引。 */ }</div>
<div class="sbs-row sbs-ctx">"TABLE" { return TABLE; /* 指定操作对象是表。 */ }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -80,7 +80,10 @@</div>
<div class="sbs-row sbs-ctx">"BEGIN" { return TXN_BEGIN; /* 开始事务。 */ }</div>
<div class="sbs-row sbs-ctx">"COMMIT" { return TXN_COMMIT; /* 提交事务。 */ }</div>
<div class="sbs-row sbs-ctx">"ABORT" { return TXN_ABORT; /* 中止事务。 */ }</div>
<div class="sbs-row sbs-add">"ROLLBACK" { return TXN_ROLLBACK; }</div>
<div class="sbs-row sbs-add">"SAVEPOINT" { return SAVEPOINT; }</div>
<div class="sbs-row sbs-add">"RELEASE" { return RELEASE; }</div>
<div class="sbs-row sbs-add">"TO" { return TO; /* 回滚事务。 */ }</div>
<div class="sbs-row sbs-ctx">"TABLES" { return TABLES; /* 配合 SHOW 列出表。 */ }</div>
<div class="sbs-row sbs-ctx">"CREATE" { return CREATE; /* 创建表或索引。 */ }</div>
<div class="sbs-row sbs-ctx">"TABLE" { return TABLE; /* 指定操作对象是表。 */ }</div>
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
<div class="sbs-hunk">@@ -122,6 +123,10 @@</div>
<div class="sbs-row sbs-ctx">        // 生成中止事务的节点。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;TxnAbort&gt;();</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    | TXN_ROLLBACK</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 生成回滚事务的节点。</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -32,6 +32,7 @@</div>
<div class="sbs-row sbs-ctx">// 声明关键字记号。Flex 的规则返回这里定义的编号。</div>
<div class="sbs-row sbs-ctx">%token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY</div>
<div class="sbs-row sbs-ctx">WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY</div>
<div class="sbs-row sbs-add">%token SAVEPOINT RELEASE TO</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-ctx">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -122,6 +123,10 @@</div>
<div class="sbs-row sbs-ctx">        // 生成中止事务的节点。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;TxnAbort&gt;();</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    | SAVEPOINT IDENTIFIER { $$ = std::make_shared&lt;SavepointStmt&gt;(SavepointAction::Create, $2); }</div>
<div class="sbs-row sbs-add">    | TXN_ROLLBACK TO SAVEPOINT IDENTIFIER { $$ = std::make_shared&lt;SavepointStmt&gt;(SavepointAction::Rollback, $4); }</div>
<div class="sbs-row sbs-add">    | RELEASE SAVEPOINT IDENTIFIER { $$ = std::make_shared&lt;SavepointStmt&gt;(SavepointAction::Release, $3);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">    | TXN_ROLLBACK</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 生成回滚事务的节点。</div>
</div></div>
</div>
</div>

### `src/parser/ast.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -84,6 +84,12 @@</div>
<div class="sbs-row sbs-ctx">struct TxnAbort : public TreeNode {</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">// ROLLBACK 事务语句节点。</div>
<div class="sbs-row sbs-ctx">struct TxnRollback : public TreeNode {</div>
<div class="sbs-row sbs-ctx">};</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -84,6 +84,12 @@</div>
<div class="sbs-row sbs-ctx">struct TxnAbort : public TreeNode {</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">enum class SavepointAction { Create, Rollback, Release };</div>
<div class="sbs-row sbs-add">struct SavepointStmt : public TreeNode {</div>
<div class="sbs-row sbs-add">    SavepointAction action; std::string name;</div>
<div class="sbs-row sbs-add">    SavepointStmt(SavepointAction a, std::string n) : action(a), name(std::move(n)) {}</div>
<div class="sbs-row sbs-add">};</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-ctx">// ROLLBACK 事务语句节点。</div>
<div class="sbs-row sbs-ctx">struct TxnRollback : public TreeNode {</div>
<div class="sbs-row sbs-ctx">};</div>
</div></div>
</div>
</div>

### `src/optimizer/plan.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/optimizer/plan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -39,6 +39,7 @@</div>
<div class="sbs-row sbs-ctx">    T_Transaction_commit,</div>
<div class="sbs-row sbs-ctx">    T_Transaction_abort,</div>
<div class="sbs-row sbs-ctx">    T_Transaction_rollback,</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    T_SeqScan,</div>
<div class="sbs-row sbs-ctx">    T_IndexScan,</div>
<div class="sbs-row sbs-ctx">    T_NestLoop,</div>
<div class="sbs-hunk">@@ -212,6 +213,7 @@</div>
<div class="sbs-row sbs-ctx">        // 析构管理命令计划并销毁它持有的表名。</div>
<div class="sbs-row sbs-ctx">        ~OtherPlan(){}</div>
<div class="sbs-row sbs-ctx">        std::string tab_name_;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">class plannerInfo{</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/plan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -39,6 +39,7 @@</div>
<div class="sbs-row sbs-ctx">    T_Transaction_commit,</div>
<div class="sbs-row sbs-ctx">    T_Transaction_abort,</div>
<div class="sbs-row sbs-ctx">    T_Transaction_rollback,</div>
<div class="sbs-row sbs-add">    T_Savepoint,</div>
<div class="sbs-row sbs-ctx">    T_SeqScan,</div>
<div class="sbs-row sbs-ctx">    T_IndexScan,</div>
<div class="sbs-row sbs-ctx">    T_NestLoop,</div>
<div class="sbs-hunk">@@ -212,6 +213,7 @@</div>
<div class="sbs-row sbs-ctx">        // 析构管理命令计划并销毁它持有的表名。</div>
<div class="sbs-row sbs-ctx">        ~OtherPlan(){}</div>
<div class="sbs-row sbs-ctx">        std::string tab_name_;</div>
<div class="sbs-row sbs-add">        ast::SavepointAction savepoint_action_ = ast::SavepointAction::Create;</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">class plannerInfo{</div>
</div></div>
</div>
</div>

### `src/execution/execution_manager.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/execution_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -112,6 +112,18 @@</div>
<div class="sbs-row sbs-ctx">                txn_mgr_-&gt;commit(context-&gt;txn_, context-&gt;log_mgr_);</div>
<div class="sbs-row sbs-ctx">                break;</div>
<div class="sbs-row sbs-ctx">            }    </div>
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
<div class="sbs-row sbs-ctx">            case T_Transaction_rollback:</div>
<div class="sbs-row sbs-ctx">            {</div>
<div class="sbs-row sbs-ctx">                context-&gt;txn_ = txn_mgr_-&gt;get_transaction(*txn_id);</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/execution_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -112,6 +112,18 @@</div>
<div class="sbs-row sbs-ctx">                txn_mgr_-&gt;commit(context-&gt;txn_, context-&gt;log_mgr_);</div>
<div class="sbs-row sbs-ctx">                break;</div>
<div class="sbs-row sbs-ctx">            }    </div>
<div class="sbs-row sbs-add">            case T_Savepoint: {</div>
<div class="sbs-row sbs-add">                auto* txn = context-&gt;txn_;</div>
<div class="sbs-row sbs-add">                if (!txn-&gt;get_txn_mode()) throw RMDBError("SAVEPOINT requires an explicit transaction");</div>
<div class="sbs-row sbs-add">                auto&amp; pts = txn-&gt;savepoints;</div>
<div class="sbs-row sbs-add">                if (x-&gt;savepoint_action_ == ast::SavepointAction::Create) { pts.emplace_back(x-&gt;tab_name_, txn-&gt;get_write_set()-&gt;size()); break; }</div>
<div class="sbs-row sbs-add">                auto it = std::find_if(pts.rbegin(), pts.rend(), [&amp;](const auto&amp; pt){ return pt.first == x-&gt;tab_name_; });</div>
<div class="sbs-row sbs-add">                if (it == pts.rend()) throw RMDBError("Unknown savepoint: " + x-&gt;tab_name_);</div>
<div class="sbs-row sbs-add">                if (x-&gt;savepoint_action_ == ast::SavepointAction::Rollback) {</div>
<div class="sbs-row sbs-add">                    txn_mgr_-&gt;undo_to(txn, context-&gt;log_mgr_, it-&gt;second); pts.erase(it.base(), pts.end());</div>
<div class="sbs-row sbs-add">                } else { pts.erase(std::prev(it.base()), pts.end()); }</div>
<div class="sbs-row sbs-add">                break;</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-ctx">            case T_Transaction_rollback:</div>
<div class="sbs-row sbs-ctx">            {</div>
<div class="sbs-row sbs-ctx">                context-&gt;txn_ = txn_mgr_-&gt;get_transaction(*txn_id);</div>
</div></div>
</div>
</div>

### `src/rmdb.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/rmdb.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -89,7 +89,7 @@</div>
<div class="sbs-row sbs-ctx">void lock_statement(const ast::TreeNode&amp; statement, Context* context) {</div>
<div class="sbs-row sbs-ctx">    constexpr int catalog_fd = -1;</div>
<div class="sbs-row sbs-ctx">    auto* txn = context-&gt;txn_;</div>
<div class="sbs-row sbs-del">    if (dynamic_cast&lt;const ast::TxnBegin*&gt;(&amp;statement) || dynamic_cast&lt;const ast::TxnCommit*&gt;(&amp;statement) ||</div>
<div class="sbs-row sbs-ctx">        dynamic_cast&lt;const ast::TxnAbort*&gt;(&amp;statement) || dynamic_cast&lt;const ast::TxnRollback*&gt;(&amp;statement)) {</div>
<div class="sbs-row sbs-ctx">        return;</div>
<div class="sbs-row sbs-ctx">    }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/rmdb.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -89,7 +89,7 @@</div>
<div class="sbs-row sbs-ctx">void lock_statement(const ast::TreeNode&amp; statement, Context* context) {</div>
<div class="sbs-row sbs-ctx">    constexpr int catalog_fd = -1;</div>
<div class="sbs-row sbs-ctx">    auto* txn = context-&gt;txn_;</div>
<div class="sbs-row sbs-add">    if (dynamic_cast&lt;const ast::SavepointStmt*&gt;(&amp;statement) || dynamic_cast&lt;const ast::TxnBegin*&gt;(&amp;statement) || dynamic_cast&lt;const ast::TxnCommit*&gt;(&amp;statement) ||</div>
<div class="sbs-row sbs-ctx">        dynamic_cast&lt;const ast::TxnAbort*&gt;(&amp;statement) || dynamic_cast&lt;const ast::TxnRollback*&gt;(&amp;statement)) {</div>
<div class="sbs-row sbs-ctx">        return;</div>
<div class="sbs-row sbs-ctx">    }</div>
</div></div>
</div>
</div>

### `src/optimizer/optimizer.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/optimizer/optimizer.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -54,6 +54,8 @@</div>
<div class="sbs-row sbs-ctx">        } else if (auto x = std::dynamic_pointer_cast&lt;ast::TxnCommit&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-ctx">            // commit;</div>
<div class="sbs-row sbs-ctx">            return std::make_shared&lt;OtherPlan&gt;(T_Transaction_commit, std::string());</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        } else if (auto x = std::dynamic_pointer_cast&lt;ast::TxnRollback&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-ctx">            // rollback;</div>
<div class="sbs-row sbs-ctx">            return std::make_shared&lt;OtherPlan&gt;(T_Transaction_rollback, std::string());</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/optimizer.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -54,6 +54,8 @@</div>
<div class="sbs-row sbs-ctx">        } else if (auto x = std::dynamic_pointer_cast&lt;ast::TxnCommit&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-ctx">            // commit;</div>
<div class="sbs-row sbs-ctx">            return std::make_shared&lt;OtherPlan&gt;(T_Transaction_commit, std::string());</div>
<div class="sbs-row sbs-add">        } else if (auto x = std::dynamic_pointer_cast&lt;ast::SavepointStmt&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-add">            auto p = std::make_shared&lt;OtherPlan&gt;(T_Savepoint, x-&gt;name); p-&gt;savepoint_action_ = x-&gt;action; return p;</div>
<div class="sbs-row sbs-ctx">        } else if (auto x = std::dynamic_pointer_cast&lt;ast::TxnRollback&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-ctx">            // rollback;</div>
<div class="sbs-row sbs-ctx">            return std::make_shared&lt;OtherPlan&gt;(T_Transaction_rollback, std::string());</div>
</div></div>
</div>
</div>

### `src/recovery/log_recovery.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/recovery/log_recovery.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -12,6 +12,8 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">#include &lt;algorithm&gt;</div>
<div class="sbs-row sbs-ctx">#include &lt;limits&gt;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">#include &lt;unordered_map&gt;</div>
<div class="sbs-row sbs-ctx">#include &lt;unordered_set&gt;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -79,12 +81,18 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // UNDO 阶段：逆序撤销崩溃时仍未提交事务的原始操作，并追加 CLR。</div>
<div class="sbs-row sbs-ctx">    std::unordered_set&lt;txn_id_t&gt; rolled_back;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    for (size_t i = entries.size(); i &gt; 0; --i) {</div>
<div class="sbs-row sbs-ctx">        const auto&amp; entry = entries[i - 1];</div>
<div class="sbs-row sbs-del">        if (!entry.is_data() || entry.is_clr() || finished.count(entry.txn) != 0 ||</div>
<div class="sbs-row sbs-del">            !current_generation(entry.table, i - 1)) {</div>
<div class="sbs-row sbs-del">            continue;</div>
<div class="sbs-row sbs-del">        }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        auto fh_it = sm_manager_-&gt;fhs_.find(entry.table);</div>
<div class="sbs-row sbs-ctx">        if (fh_it == sm_manager_-&gt;fhs_.end()) {</div>
<div class="sbs-row sbs-ctx">            continue;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/recovery/log_recovery.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -12,6 +12,8 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">#include &lt;algorithm&gt;</div>
<div class="sbs-row sbs-ctx">#include &lt;limits&gt;</div>
<div class="sbs-row sbs-add">#include &lt;map&gt;</div>
<div class="sbs-row sbs-add">#include &lt;tuple&gt;</div>
<div class="sbs-row sbs-ctx">#include &lt;unordered_map&gt;</div>
<div class="sbs-row sbs-ctx">#include &lt;unordered_set&gt;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -79,12 +81,18 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // UNDO 阶段：逆序撤销崩溃时仍未提交事务的原始操作，并追加 CLR。</div>
<div class="sbs-row sbs-ctx">    std::unordered_set&lt;txn_id_t&gt; rolled_back;</div>
<div class="sbs-row sbs-add">    using UndoKey = std::tuple&lt;txn_id_t, std::string, page_id_t, int, Kind&gt;;</div>
<div class="sbs-row sbs-add">    std::map&lt;UndoKey, size_t&gt; compensated;</div>
<div class="sbs-row sbs-ctx">    for (size_t i = entries.size(); i &gt; 0; --i) {</div>
<div class="sbs-row sbs-ctx">        const auto&amp; entry = entries[i - 1];</div>
<div class="sbs-row sbs-add">        if (!entry.is_data() || finished.count(entry.txn) != 0 || !current_generation(entry.table, i - 1)) continue;</div>
<div class="sbs-row sbs-add">        const auto orig = entry.kind == Kind::ClrInsert ? Kind::Delete :</div>
<div class="sbs-row sbs-add">            entry.kind == Kind::ClrDelete ? Kind::Insert :</div>
<div class="sbs-row sbs-add">            entry.kind == Kind::ClrUpdate ? Kind::Update : entry.kind;</div>
<div class="sbs-row sbs-add">        const UndoKey key{entry.txn, entry.table, entry.rid.page_no, entry.rid.slot_no, orig};</div>
<div class="sbs-row sbs-add">        if (entry.is_clr()) { ++compensated[key]; rolled_back.insert(entry.txn); continue; }</div>
<div class="sbs-row sbs-add">        auto cit = compensated.find(key);</div>
<div class="sbs-row sbs-add">        if (cit != compensated.end() &amp;&amp; cit-&gt;second &gt; 0) { --cit-&gt;second; continue; }</div>
<div class="sbs-row sbs-ctx">        auto fh_it = sm_manager_-&gt;fhs_.find(entry.table);</div>
<div class="sbs-row sbs-ctx">        if (fh_it == sm_manager_-&gt;fhs_.end()) {</div>
<div class="sbs-row sbs-ctx">            continue;</div>
</div></div>
</div>
</div>

### `src/transaction/transaction.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/transaction/transaction.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -16,6 +16,7 @@</div>
<div class="sbs-row sbs-ctx">#include &lt;string&gt;</div>
<div class="sbs-row sbs-ctx">#include &lt;thread&gt;</div>
<div class="sbs-row sbs-ctx">#include &lt;unordered_set&gt;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">#include "txn_defs.h"</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -65,6 +66,7 @@</div>
<div class="sbs-row sbs-ctx">    inline void set_prev_lsn(lsn_t prev_lsn) { prev_lsn_ = prev_lsn; }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 返回事务写集，供提交时清理或回滚时撤销写入。</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    inline std::shared_ptr&lt;std::deque&lt;WriteRecord *&gt;&gt; get_write_set() { return write_set_; }  </div>
<div class="sbs-row sbs-ctx">    // 写入按执行顺序进入队尾，abort 从队尾开始撤销。</div>
<div class="sbs-row sbs-ctx">    inline void append_write_record(WriteRecord* write_record) { write_set_-&gt;push_back(write_record); }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/transaction/transaction.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -16,6 +16,7 @@</div>
<div class="sbs-row sbs-ctx">#include &lt;string&gt;</div>
<div class="sbs-row sbs-ctx">#include &lt;thread&gt;</div>
<div class="sbs-row sbs-ctx">#include &lt;unordered_set&gt;</div>
<div class="sbs-row sbs-add">#include &lt;vector&gt;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">#include "txn_defs.h"</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -65,6 +66,7 @@</div>
<div class="sbs-row sbs-ctx">    inline void set_prev_lsn(lsn_t prev_lsn) { prev_lsn_ = prev_lsn; }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 返回事务写集，供提交时清理或回滚时撤销写入。</div>
<div class="sbs-row sbs-add">    std::vector&lt;std::pair&lt;std::string, size_t&gt;&gt; savepoints;</div>
<div class="sbs-row sbs-ctx">    inline std::shared_ptr&lt;std::deque&lt;WriteRecord *&gt;&gt; get_write_set() { return write_set_; }  </div>
<div class="sbs-row sbs-ctx">    // 写入按执行顺序进入队尾，abort 从队尾开始撤销。</div>
<div class="sbs-row sbs-ctx">    inline void append_write_record(WriteRecord* write_record) { write_set_-&gt;push_back(write_record); }</div>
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

### 阶段 1：SAVEPOINT 局部回滚并触发崩溃

```sql
create table t(id int, b bigint, x float, s char(8));
insert into t values(1, 3000000000, 1.0, 'abc');
insert into t values(3, -3000000001, 3.0, 'a_c');
insert into t values(5, 0, 3.0, 'zz');
savepoint absent;
create index t(id);
begin;
savepoint mark;
update t set s = 'changed' where id = 3;
delete from t where id = 1;
rollback to savepoint mark;
select id, s from t order by id;
release savepoint mark;
rollback to savepoint mark;
commit;
begin;
savepoint s;
update t set s = 'temp' where id = 3;
rollback to savepoint s;
insert into t values(99, 0, 0.0, 'lost');
```

**结果核对（output.txt 增量）**

```text
--- 第 5 条 ---
failure
--- 第 12 条 ---
| id | s |
| 1 | abc |
| 3 | a_c |
| 5 | zz |
--- 第 14 条 ---
failure
```

> **阶段说明**：在执行上一阶段 SQL 的同一客户端连接中发送 `crash`，等待 RMDB 立即退出。使用同一数据库目录重启 RMDB，再执行下一阶段以验证崩溃恢复。

### 阶段 2：崩溃重启后校验恢复一致性

```sql
select id, s from t order by id;
```

**结果核对（output.txt 增量）**

```text
--- 第 1 条 ---
| id | s |
| 1 | abc |
| 3 | a_c |
| 5 | zz |
```

> **预期失败**：以上 `savepoint absent;`、`rollback to savepoint mark;` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：76 LOAD DATA INFILE](./76_LOAD_DATA_INFILE.md) | [下一篇：78 静态检查点 →](./78_静态检查点.md)
