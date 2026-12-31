# 61 建表和删表的 IF EXISTS 条件

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：60 EXCEPT 集合差集](./60_EXCEPT_集合差集.md) | [下一篇：62 TRUNCATE TABLE →](./62_TRUNCATE_TABLE.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 6 章 · 表管理、数据写入和诊断 |
| 补丁编号与难度 | `07.patch` （高频 · 易） |
| SQL 写法 | `CREATE TABLE IF NOT EXISTS .../DROP TABLE IF EXISTS ...` |
| 同构变体 | 条件式索引 / CREATE LIKE / SHOW 列与统计 |
| 验收记录 | 7 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：现有目录可以直接判断目标表是否存在。
- **代码变更**：在目录锁覆盖范围内检查存在性，并按语法选择跳过或执行 DDL。

## 代码文件修改顺序

1. `src/parser/lex.l`。识别 `IF` 和 `EXISTS`，与已有 NOT 记号组成条件式 DDL。
2. `src/parser/yacc.y`。解析 CREATE TABLE 的 IF NOT EXISTS 和 DROP TABLE 的 IF EXISTS。
3. `src/parser/ast.h`。为建表和删表语法树分别增加条件标记，使可选子句能传给计划器。
4. `src/optimizer/plan.h`。在 DDL 计划中保留存在性处理标记，供执行阶段决定是否跳过。
5. `src/optimizer/planner.cpp`。把建表及删表节点各自的存在性标记写入对应计划。
6. `src/execution/execution_manager.cpp`。在目录保护下检查目标表，按条件跳过重复创建或删除不存在的表。

## 完整代码 Diff

### `src/parser/lex.l`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -83,7 +83,10 @@</div>
<div class="sbs-row sbs-ctx">"ROLLBACK" { return TXN_ROLLBACK; /* 回滚事务。 */ }</div>
<div class="sbs-row sbs-ctx">"TABLES" { return TABLES; /* 配合 SHOW 列出表。 */ }</div>
<div class="sbs-row sbs-ctx">"CREATE" { return CREATE; /* 创建表或索引。 */ }</div>
<div class="sbs-row sbs-del">"TABLE" { return TABLE; /* 指定操作对象是表。 */ }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">"DROP" { return DROP; /* 删除表或索引。 */ }</div>
<div class="sbs-row sbs-ctx">"DESC" { return DESC; /* 查看表结构，或在 ORDER BY 中表示降序。 */ }</div>
<div class="sbs-row sbs-ctx">"INSERT" { return INSERT; /* 插入记录。 */ }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -83,7 +83,10 @@</div>
<div class="sbs-row sbs-ctx">"ROLLBACK" { return TXN_ROLLBACK; /* 回滚事务。 */ }</div>
<div class="sbs-row sbs-ctx">"TABLES" { return TABLES; /* 配合 SHOW 列出表。 */ }</div>
<div class="sbs-row sbs-ctx">"CREATE" { return CREATE; /* 创建表或索引。 */ }</div>
<div class="sbs-row sbs-add">"TABLE" { return TABLE; }</div>
<div class="sbs-row sbs-add">"IF" { return IF; }</div>
<div class="sbs-row sbs-add">"NOT" { return NOT; }</div>
<div class="sbs-row sbs-add">"EXISTS" { return EXISTS; /* 指定操作对象是表。 */ }</div>
<div class="sbs-row sbs-ctx">"DROP" { return DROP; /* 删除表或索引。 */ }</div>
<div class="sbs-row sbs-ctx">"DESC" { return DESC; /* 查看表结构，或在 ORDER BY 中表示降序。 */ }</div>
<div class="sbs-row sbs-ctx">"INSERT" { return INSERT; /* 插入记录。 */ }</div>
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
<div class="sbs-hunk">@@ -150,6 +151,14 @@</div>
<div class="sbs-row sbs-ctx">        // $3 是新表名，$5 是括号内的字段列表。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;CreateTable&gt;($3, $5);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    |   DROP TABLE tbName</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 记录待删除的表。</div>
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
<div class="sbs-hunk">@@ -150,6 +151,14 @@</div>
<div class="sbs-row sbs-ctx">        // $3 是新表名，$5 是括号内的字段列表。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;CreateTable&gt;($3, $5);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    |   CREATE TABLE IF NOT EXISTS tbName '(' fieldList ')'</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        auto s = std::make_shared&lt;CreateTable&gt;($6, $8); s-&gt;if_not_exists = true; $$ = std::move(s);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    |   DROP TABLE IF EXISTS tbName</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        auto s = std::make_shared&lt;DropTable&gt;($5); s-&gt;if_exists = true; $$ = std::move(s);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">    |   DROP TABLE tbName</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 记录待删除的表。</div>
</div></div>
</div>
</div>

### `src/parser/ast.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -113,6 +113,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// CREATE TABLE 语句节点。</div>
<div class="sbs-row sbs-ctx">struct CreateTable : public TreeNode {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::string tab_name;  // 要创建的表名。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;Field&gt;&gt; fields;  // 按 SQL 声明顺序保存的字段定义。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -123,6 +124,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// DROP TABLE 语句节点。</div>
<div class="sbs-row sbs-ctx">struct DropTable : public TreeNode {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::string tab_name;  // 要删除的表名。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保存 DROP TABLE 的目标表名。</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -113,6 +113,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// CREATE TABLE 语句节点。</div>
<div class="sbs-row sbs-ctx">struct CreateTable : public TreeNode {</div>
<div class="sbs-row sbs-add">    bool if_not_exists = false;</div>
<div class="sbs-row sbs-ctx">    std::string tab_name;  // 要创建的表名。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;Field&gt;&gt; fields;  // 按 SQL 声明顺序保存的字段定义。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -123,6 +124,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// DROP TABLE 语句节点。</div>
<div class="sbs-row sbs-ctx">struct DropTable : public TreeNode {</div>
<div class="sbs-row sbs-add">    bool if_exists = false;</div>
<div class="sbs-row sbs-ctx">    std::string tab_name;  // 要删除的表名。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保存 DROP TABLE 的目标表名。</div>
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
<div class="sbs-hunk">@@ -358,11 +358,13 @@</div>
<div class="sbs-row sbs-ctx">                throw InternalError("Unexpected field type");</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-del">        plannerRoot = std::make_shared&lt;DDLPlan&gt;(T_CreateTable, x-&gt;tab_name, std::vector&lt;std::string&gt;(), col_defs);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::DropTable&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-ctx">        // DROP TABLE：直接打包成删表计划</div>
<div class="sbs-row sbs-del">        plannerRoot = std::make_shared&lt;DDLPlan&gt;(T_DropTable, x-&gt;tab_name, std::vector&lt;std::string&gt;(), std::vector&lt;ColDef&gt;());</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::CreateIndex&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-ctx">        // CREATE INDEX：打包成建索引计划（传入表名和索引列列表）</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/planner.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -358,11 +358,13 @@</div>
<div class="sbs-row sbs-ctx">                throw InternalError("Unexpected field type");</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-add">        auto tp = std::make_shared&lt;DDLPlan&gt;(T_CreateTable, x-&gt;tab_name, std::vector&lt;std::string&gt;(), col_defs);</div>
<div class="sbs-row sbs-add">        tp-&gt;ignore_exists_error_ = x-&gt;if_not_exists; plannerRoot = std::move(tp);</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::DropTable&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-ctx">        // DROP TABLE：直接打包成删表计划</div>
<div class="sbs-row sbs-add">        auto tp = std::make_shared&lt;DDLPlan&gt;(T_DropTable, x-&gt;tab_name, std::vector&lt;std::string&gt;(), std::vector&lt;ColDef&gt;());</div>
<div class="sbs-row sbs-add">        tp-&gt;ignore_exists_error_ = x-&gt;if_exists; plannerRoot = std::move(tp);</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::CreateIndex&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-ctx">        // CREATE INDEX：打包成建索引计划（传入表名和索引列列表）</div>
</div></div>
</div>
</div>

### `src/execution/execution_manager.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/execution_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -52,12 +52,14 @@</div>
<div class="sbs-row sbs-ctx">        switch(x-&gt;tag) {</div>
<div class="sbs-row sbs-ctx">            case T_CreateTable:</div>
<div class="sbs-row sbs-ctx">            {</div>
<div class="sbs-row sbs-del">                sm_manager_-&gt;create_table(x-&gt;tab_name_, x-&gt;cols_, context);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">                break;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            case T_DropTable:</div>
<div class="sbs-row sbs-ctx">            {</div>
<div class="sbs-row sbs-del">                sm_manager_-&gt;drop_table(x-&gt;tab_name_, context);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">                break;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            case T_CreateIndex:</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/execution_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -52,12 +52,14 @@</div>
<div class="sbs-row sbs-ctx">        switch(x-&gt;tag) {</div>
<div class="sbs-row sbs-ctx">            case T_CreateTable:</div>
<div class="sbs-row sbs-ctx">            {</div>
<div class="sbs-row sbs-add">                if (!x-&gt;ignore_exists_error_ || !sm_manager_-&gt;db_.is_table(x-&gt;tab_name_))</div>
<div class="sbs-row sbs-add">                    sm_manager_-&gt;create_table(x-&gt;tab_name_, x-&gt;cols_, context);</div>
<div class="sbs-row sbs-ctx">                break;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            case T_DropTable:</div>
<div class="sbs-row sbs-ctx">            {</div>
<div class="sbs-row sbs-add">                if (!x-&gt;ignore_exists_error_ || sm_manager_-&gt;db_.is_table(x-&gt;tab_name_))</div>
<div class="sbs-row sbs-add">                    sm_manager_-&gt;drop_table(x-&gt;tab_name_, context);</div>
<div class="sbs-row sbs-ctx">                break;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            case T_CreateIndex:</div>
</div></div>
</div>
</div>

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table if not exists t(id int);
create table if not exists t(id int, s char(8));
insert into t values(1);
select id from t;
drop table if exists t;
drop table if exists t;
select * from t;
```

**结果核对（output.txt 增量）**

```text
--- 第 4 条 ---
| id |
| 1 |
--- 第 7 条 ---
failure
```

> **预期失败**：以上 `select * from t;` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：60 EXCEPT 集合差集](./60_EXCEPT_集合差集.md) | [下一篇：62 TRUNCATE TABLE →](./62_TRUNCATE_TABLE.md)
