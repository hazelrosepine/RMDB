# 72 CREATE / DROP INDEX IF [NOT] EXISTS

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：71 WITH 公共表表达式 CTE](./71_WITH_公共表表达式_CTE.md) | [下一篇：73 CREATE TABLE LIKE 复制表结构 →](./73_CREATE_TABLE_LIKE_复制表结构.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 6 章 · 表管理、数据写入和诊断 |
| 补丁编号与难度 | `52a.patch` （中频 · 易） |
| SQL 写法 | `DROP INDEX IF EXISTS ...` |
| 同构变体 | 建表/删表 IF EXISTS |
| 验收记录 | 10 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：幂等 DDL 脚本需在索引已存在或不存在时安全跳过。
- **代码变更**：给 CreateIndex / DropIndex 增加条件标记，跳过重复创建或不存在删除。
- **实现范围**：已独立于基线实现并验收（由原 52 拆分）。

## 代码文件修改顺序

1. `src/parser/lex.l`。在词法分析中识别新增关键字或操作符记号。
2. `src/parser/yacc.y`。在语法规则中接纳新语句或子句并构造 AST 节点。
3. `src/parser/ast.h`。扩充语法树节点、枚举或语义值字段。
4. `src/optimizer/plan.h`。新增计划节点标签与 Plan 子类。
5. `src/optimizer/planner.cpp`。将 Query 转化为对应的扫描、过滤、连接、排序或 DDL 计划。
6. `src/execution/execution_manager.cpp`。分派新增 DDL/工具命令或调整结果输出。

## 完整代码 Diff

### `src/parser/lex.l`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -107,6 +107,9 @@</div>
<div class="sbs-row sbs-ctx">"CHAR" { return CHAR; /* 指定长度的字符列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"FLOAT" { return FLOAT; /* 浮点列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"INDEX" { return INDEX; /* 指定操作对象是索引。 */ }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">"AND" { return AND; /* 连接多个比较条件。 */ }</div>
<div class="sbs-row sbs-ctx">"JOIN" {return JOIN; /* 引入另一张参与查询的表。 */}</div>
<div class="sbs-row sbs-ctx">"EXIT" { return EXIT; /* 退出命令。 */ }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -107,6 +107,9 @@</div>
<div class="sbs-row sbs-ctx">"CHAR" { return CHAR; /* 指定长度的字符列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"FLOAT" { return FLOAT; /* 浮点列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"INDEX" { return INDEX; /* 指定操作对象是索引。 */ }</div>
<div class="sbs-row sbs-add">"IF" { return IF; }</div>
<div class="sbs-row sbs-add">"NOT" { return NOT; }</div>
<div class="sbs-row sbs-add">"EXISTS" { return EXISTS; }</div>
<div class="sbs-row sbs-ctx">"AND" { return AND; /* 连接多个比较条件。 */ }</div>
<div class="sbs-row sbs-ctx">"JOIN" {return JOIN; /* 引入另一张参与查询的表。 */}</div>
<div class="sbs-row sbs-ctx">"EXIT" { return EXIT; /* 退出命令。 */ }</div>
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
<div class="sbs-hunk">@@ -170,6 +171,14 @@</div>
<div class="sbs-row sbs-ctx">        // 用表名和有序列名列表定位待删除的索引。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;DropIndex&gt;($3, $5);</div>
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
<div class="sbs-row sbs-ctx">/* 解析增删改查，收集各语句的表名、值、赋值、筛选及查询子句。 */</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -32,6 +32,7 @@</div>
<div class="sbs-row sbs-ctx">// 声明关键字记号。Flex 的规则返回这里定义的编号。</div>
<div class="sbs-row sbs-ctx">%token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY</div>
<div class="sbs-row sbs-ctx">WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY</div>
<div class="sbs-row sbs-add">%token IF NOT EXISTS</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-ctx">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -170,6 +171,14 @@</div>
<div class="sbs-row sbs-ctx">        // 用表名和有序列名列表定位待删除的索引。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;DropIndex&gt;($3, $5);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    |   CREATE INDEX IF NOT EXISTS tbName '(' colNameList ')'</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        auto s = std::make_shared&lt;CreateIndex&gt;($6, $8); s-&gt;if_not_exists = true; $$ = std::move(s);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    |   DROP INDEX IF EXISTS tbName '(' colNameList ')'</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        auto s = std::make_shared&lt;DropIndex&gt;($5, $7); s-&gt;if_exists = true; $$ = std::move(s);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 解析增删改查，收集各语句的表名、值、赋值、筛选及查询子句。 */</div>
</div></div>
</div>
</div>

### `src/parser/ast.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -139,6 +139,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// CREATE INDEX 语句节点。</div>
<div class="sbs-row sbs-ctx">struct CreateIndex : public TreeNode {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::string tab_name;  // 索引所在的表名。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::string&gt; col_names;  // 按 SQL 声明顺序组成索引键的列名。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -149,6 +150,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// DROP INDEX 语句节点。</div>
<div class="sbs-row sbs-ctx">struct DropIndex : public TreeNode {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::string tab_name;  // 索引所在的表名。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::string&gt; col_names;  // 按索引键顺序排列的列名，用于定位索引。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -139,6 +139,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// CREATE INDEX 语句节点。</div>
<div class="sbs-row sbs-ctx">struct CreateIndex : public TreeNode {</div>
<div class="sbs-row sbs-add">    bool if_not_exists = false;</div>
<div class="sbs-row sbs-ctx">    std::string tab_name;  // 索引所在的表名。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::string&gt; col_names;  // 按 SQL 声明顺序组成索引键的列名。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -149,6 +150,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// DROP INDEX 语句节点。</div>
<div class="sbs-row sbs-ctx">struct DropIndex : public TreeNode {</div>
<div class="sbs-row sbs-add">    bool if_exists = false;</div>
<div class="sbs-row sbs-ctx">    std::string tab_name;  // 索引所在的表名。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::string&gt; col_names;  // 按索引键顺序排列的列名，用于定位索引。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
</div></div>
</div>
</div>

### `src/optimizer/plan.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/optimizer/plan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -196,6 +196,7 @@</div>
<div class="sbs-row sbs-ctx">        ~DDLPlan(){}</div>
<div class="sbs-row sbs-ctx">        std::string tab_name_;</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;std::string&gt; tab_col_names_;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;ColDef&gt; cols_;</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/plan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -196,6 +196,7 @@</div>
<div class="sbs-row sbs-ctx">        ~DDLPlan(){}</div>
<div class="sbs-row sbs-ctx">        std::string tab_name_;</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;std::string&gt; tab_col_names_;</div>
<div class="sbs-row sbs-add">        bool ignore_exists_error_ = false;</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;ColDef&gt; cols_;</div>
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
<div class="sbs-hunk">@@ -366,11 +366,13 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::CreateIndex&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-ctx">        // CREATE INDEX：打包成建索引计划（传入表名和索引列列表）</div>
<div class="sbs-row sbs-del">        plannerRoot = std::make_shared&lt;DDLPlan&gt;(T_CreateIndex, x-&gt;tab_name, x-&gt;col_names, std::vector&lt;ColDef&gt;());</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::DropIndex&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-ctx">        // DROP INDEX：打包成删索引计划</div>
<div class="sbs-row sbs-del">        plannerRoot = std::make_shared&lt;DDLPlan&gt;(T_DropIndex, x-&gt;tab_name, x-&gt;col_names, std::vector&lt;ColDef&gt;());</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // ==================== 2. DML 语句（数据的增删改查） ====================</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::InsertStmt&gt;(query-&gt;parse)) {</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/planner.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -366,11 +366,13 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::CreateIndex&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-ctx">        // CREATE INDEX：打包成建索引计划（传入表名和索引列列表）</div>
<div class="sbs-row sbs-add">        auto ip = std::make_shared&lt;DDLPlan&gt;(T_CreateIndex, x-&gt;tab_name, x-&gt;col_names, std::vector&lt;ColDef&gt;());</div>
<div class="sbs-row sbs-add">        ip-&gt;ignore_exists_error_ = x-&gt;if_not_exists; plannerRoot = std::move(ip);</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::DropIndex&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-ctx">        // DROP INDEX：打包成删索引计划</div>
<div class="sbs-row sbs-add">        auto ip = std::make_shared&lt;DDLPlan&gt;(T_DropIndex, x-&gt;tab_name, x-&gt;col_names, std::vector&lt;ColDef&gt;());</div>
<div class="sbs-row sbs-add">        ip-&gt;ignore_exists_error_ = x-&gt;if_exists; plannerRoot = std::move(ip);</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // ==================== 2. DML 语句（数据的增删改查） ====================</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::InsertStmt&gt;(query-&gt;parse)) {</div>
</div></div>
</div>
</div>

### `src/execution/execution_manager.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/execution_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -62,12 +62,15 @@</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            case T_CreateIndex:</div>
<div class="sbs-row sbs-ctx">            {</div>
<div class="sbs-row sbs-del">                sm_manager_-&gt;create_index(x-&gt;tab_name_, x-&gt;tab_col_names_, context);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">                break;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            case T_DropIndex:</div>
<div class="sbs-row sbs-ctx">            {</div>
<div class="sbs-row sbs-del">                sm_manager_-&gt;drop_index(x-&gt;tab_name_, x-&gt;tab_col_names_, context);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">                break;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            default:</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/execution_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -62,12 +62,15 @@</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            case T_CreateIndex:</div>
<div class="sbs-row sbs-ctx">            {</div>
<div class="sbs-row sbs-add">                if (!x-&gt;ignore_exists_error_ || !sm_manager_-&gt;db_.get_table(x-&gt;tab_name_).is_index(x-&gt;tab_col_names_))</div>
<div class="sbs-row sbs-add">                    sm_manager_-&gt;create_index(x-&gt;tab_name_, x-&gt;tab_col_names_, context);</div>
<div class="sbs-row sbs-ctx">                break;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            case T_DropIndex:</div>
<div class="sbs-row sbs-ctx">            {</div>
<div class="sbs-row sbs-add">                if (!x-&gt;ignore_exists_error_ || (sm_manager_-&gt;db_.is_table(x-&gt;tab_name_) &amp;&amp;</div>
<div class="sbs-row sbs-add">                    sm_manager_-&gt;db_.get_table(x-&gt;tab_name_).is_index(x-&gt;tab_col_names_)))</div>
<div class="sbs-row sbs-add">                    sm_manager_-&gt;drop_index(x-&gt;tab_name_, x-&gt;tab_col_names_, context);</div>
<div class="sbs-row sbs-ctx">                break;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            default:</div>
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
create index if not exists t(id);
create index if not exists t(id);
drop index if exists t(id);
drop index if exists t(id);
drop index if exists missing(id);
select id from t where id = 3;
```

**结果核对（output.txt 增量）**

```text
--- 第 10 条 ---
| id |
| 3 |
```

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：71 WITH 公共表表达式 CTE](./71_WITH_公共表表达式_CTE.md) | [下一篇：73 CREATE TABLE LIKE 复制表结构 →](./73_CREATE_TABLE_LIKE_复制表结构.md)
