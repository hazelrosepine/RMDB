# 32 PRIMARY KEY 主键

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：31 NOT NULL 非空约束](./31_NOT_NULL_非空约束.md) | [下一篇：33 列级及表级 UNIQUE 约束 →](./33_列级及表级_UNIQUE_约束.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 3 章 · 数据类型和约束 |
| 补丁编号与难度 | `19.patch` （高频 · 中） |
| SQL 写法 | `col INT PRIMARY KEY/PRIMARY KEY (col, ...)` |
| 同构变体 | 列级及表级 UNIQUE |
| 验收记录 | 7 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：系统已有唯一索引机制，基表没有 NULL 存储。
- **代码变更**：校验声明列后为单列或复合主键建唯一索引。
- **实现范围**：主键复用现有唯一索引。基础表沿用项目原有的定长非空记录。

## 代码文件修改顺序

1. `src/parser/lex.l`。识别 `PRIMARY` 和 `KEY`，供两种主键声明使用。
2. `src/parser/yacc.y`。识别列级主键及表级主键列清单，并分别记录到建表语法树。
3. `src/parser/ast.h`。保存列级主键标记和表级主键列名，供规划阶段组装。
4. `src/optimizer/planner.cpp`。归集主键列并检查重复的主键声明，把列名随建表计划传下去。
5. `src/execution/execution_manager.cpp`。校验每个主键列存在且只列出一次，在创建表后按声明顺序建立唯一索引。

## 完整代码 Diff

### `src/parser/lex.l`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -83,7 +83,9 @@</div>
<div class="sbs-row sbs-ctx">"ROLLBACK" { return TXN_ROLLBACK; /* 回滚事务。 */ }</div>
<div class="sbs-row sbs-ctx">"TABLES" { return TABLES; /* 配合 SHOW 列出表。 */ }</div>
<div class="sbs-row sbs-ctx">"CREATE" { return CREATE; /* 创建表或索引。 */ }</div>
<div class="sbs-row sbs-del">"TABLE" { return TABLE; /* 指定操作对象是表。 */ }</div>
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
<div class="sbs-hunk">@@ -83,7 +83,9 @@</div>
<div class="sbs-row sbs-ctx">"ROLLBACK" { return TXN_ROLLBACK; /* 回滚事务。 */ }</div>
<div class="sbs-row sbs-ctx">"TABLES" { return TABLES; /* 配合 SHOW 列出表。 */ }</div>
<div class="sbs-row sbs-ctx">"CREATE" { return CREATE; /* 创建表或索引。 */ }</div>
<div class="sbs-row sbs-add">"TABLE" { return TABLE; }</div>
<div class="sbs-row sbs-add">"PRIMARY" { return PRIMARY; }</div>
<div class="sbs-row sbs-add">"KEY" { return KEY; /* 指定操作对象是表。 */ }</div>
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
<div class="sbs-hunk">@@ -33,6 +33,7 @@</div>
<div class="sbs-row sbs-ctx">%token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY</div>
<div class="sbs-row sbs-ctx">WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。</div>
<div class="sbs-hunk">@@ -51,7 +52,7 @@</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_val&gt; value</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_vals&gt; valueList</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_str&gt; tbName colName</div>
<div class="sbs-row sbs-del">%type &lt;sv_strs&gt; tableList colNameList</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_col&gt; col</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_cols&gt; colList selector</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_set_clause&gt; setClause</div>
<div class="sbs-hunk">@@ -145,10 +146,12 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 解析创建、删除或查看表结构的语句，以及创建或删除索引的语句。 */</div>
<div class="sbs-row sbs-ctx">ddl:</div>
<div class="sbs-row sbs-del">        CREATE TABLE tbName '(' fieldList ')'</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // $3 是新表名，$5 是括号内的字段列表。</div>
<div class="sbs-row sbs-del">        $$ = std::make_shared&lt;CreateTable&gt;($3, $5);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    |   DROP TABLE tbName</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-hunk">@@ -233,6 +236,10 @@</div>
<div class="sbs-row sbs-ctx">        %empty { $$ = {}; }</div>
<div class="sbs-row sbs-ctx">    |   AS IDENTIFIER { $$ = $2; }</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 按声明顺序收集 CREATE TABLE 的字段定义。 */</div>
<div class="sbs-row sbs-ctx">fieldList:</div>
<div class="sbs-hunk">@@ -263,6 +270,12 @@</div>
<div class="sbs-row sbs-ctx">        colName type</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;ColDef&gt;($1, $2);</div>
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
<div class="sbs-hunk">@@ -33,6 +33,7 @@</div>
<div class="sbs-row sbs-ctx">%token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY</div>
<div class="sbs-row sbs-ctx">WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-add">%token PRIMARY KEY</div>
<div class="sbs-row sbs-ctx">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。</div>
<div class="sbs-hunk">@@ -51,7 +52,7 @@</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_val&gt; value</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_vals&gt; valueList</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_str&gt; tbName colName</div>
<div class="sbs-row sbs-add">%type &lt;sv_strs&gt; tableList colNameList opt_primary_key</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_col&gt; col</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_cols&gt; colList selector</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_set_clause&gt; setClause</div>
<div class="sbs-hunk">@@ -145,10 +146,12 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 解析创建、删除或查看表结构的语句，以及创建或删除索引的语句。 */</div>
<div class="sbs-row sbs-ctx">ddl:</div>
<div class="sbs-row sbs-add">        CREATE TABLE tbName '(' fieldList opt_primary_key ')'</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // $3 是新表名，$5 是括号内的字段列表。</div>
<div class="sbs-row sbs-add">        auto stmt = std::make_shared&lt;CreateTable&gt;($3, $5);</div>
<div class="sbs-row sbs-add">        stmt-&gt;primary_key = std::move($6);</div>
<div class="sbs-row sbs-add">        $$ = std::move(stmt);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    |   DROP TABLE tbName</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-hunk">@@ -233,6 +236,10 @@</div>
<div class="sbs-row sbs-ctx">        %empty { $$ = {}; }</div>
<div class="sbs-row sbs-ctx">    |   AS IDENTIFIER { $$ = $2; }</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-add">opt_primary_key:</div>
<div class="sbs-row sbs-add">        %empty { $$ = {}; }</div>
<div class="sbs-row sbs-add">    |   ',' PRIMARY KEY '(' colNameList ')' { $$ = std::move($5); }</div>
<div class="sbs-row sbs-add">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 按声明顺序收集 CREATE TABLE 的字段定义。 */</div>
<div class="sbs-row sbs-ctx">fieldList:</div>
<div class="sbs-hunk">@@ -263,6 +270,12 @@</div>
<div class="sbs-row sbs-ctx">        colName type</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;ColDef&gt;($1, $2);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    |   colName type PRIMARY KEY</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        auto col = std::make_shared&lt;ColDef&gt;($1, $2);</div>
<div class="sbs-row sbs-add">        col-&gt;primary = true;</div>
<div class="sbs-row sbs-add">        $$ = std::move(col);</div>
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
<div class="sbs-hunk">@@ -103,6 +103,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// CREATE TABLE 中的一项列定义。</div>
<div class="sbs-row sbs-ctx">struct ColDef : public Field {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::string col_name;  // 新列的名称。</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;TypeLen&gt; type_len;  // 列的数据类型及存储长度。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -113,6 +114,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// CREATE TABLE 语句节点。</div>
<div class="sbs-row sbs-ctx">struct CreateTable : public TreeNode {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::string tab_name;  // 要创建的表名。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;Field&gt;&gt; fields;  // 按 SQL 声明顺序保存的字段定义。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -103,6 +103,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// CREATE TABLE 中的一项列定义。</div>
<div class="sbs-row sbs-ctx">struct ColDef : public Field {</div>
<div class="sbs-row sbs-add">    bool primary = false;</div>
<div class="sbs-row sbs-ctx">    std::string col_name;  // 新列的名称。</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;TypeLen&gt; type_len;  // 列的数据类型及存储长度。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -113,6 +114,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// CREATE TABLE 语句节点。</div>
<div class="sbs-row sbs-ctx">struct CreateTable : public TreeNode {</div>
<div class="sbs-row sbs-add">    std::vector&lt;std::string&gt; primary_key;</div>
<div class="sbs-row sbs-ctx">    std::string tab_name;  // 要创建的表名。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;Field&gt;&gt; fields;  // 按 SQL 声明顺序保存的字段定义。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
</div></div>
</div>
</div>

### `src/optimizer/planner.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/optimizer/planner.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -348,17 +348,22 @@</div>
<div class="sbs-row sbs-ctx">    if (auto x = std::dynamic_pointer_cast&lt;ast::CreateTable&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-ctx">        // CREATE TABLE：把语法树里的列定义逐个翻译成内部 ColDef（列名、类型、长度）</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;ColDef&gt; col_defs;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        for (auto &amp;field : x-&gt;fields) {</div>
<div class="sbs-row sbs-ctx">            if (auto sv_col_def = std::dynamic_pointer_cast&lt;ast::ColDef&gt;(field)) {</div>
<div class="sbs-row sbs-ctx">                ColDef col_def = {.name = sv_col_def-&gt;col_name,</div>
<div class="sbs-row sbs-ctx">                                  .type = interp_sv_type(sv_col_def-&gt;type_len-&gt;type),</div>
<div class="sbs-row sbs-ctx">                                  .len = sv_col_def-&gt;type_len-&gt;len};</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">                col_defs.push_back(col_def);</div>
<div class="sbs-row sbs-ctx">            } else {</div>
<div class="sbs-row sbs-ctx">                throw InternalError("Unexpected field type");</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-del">        plannerRoot = std::make_shared&lt;DDLPlan&gt;(T_CreateTable, x-&gt;tab_name, std::vector&lt;std::string&gt;(), col_defs);</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::DropTable&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-ctx">        // DROP TABLE：直接打包成删表计划</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/planner.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -348,17 +348,22 @@</div>
<div class="sbs-row sbs-ctx">    if (auto x = std::dynamic_pointer_cast&lt;ast::CreateTable&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-ctx">        // CREATE TABLE：把语法树里的列定义逐个翻译成内部 ColDef（列名、类型、长度）</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;ColDef&gt; col_defs;</div>
<div class="sbs-row sbs-add">        auto primary = x-&gt;primary_key;</div>
<div class="sbs-row sbs-ctx">        for (auto &amp;field : x-&gt;fields) {</div>
<div class="sbs-row sbs-ctx">            if (auto sv_col_def = std::dynamic_pointer_cast&lt;ast::ColDef&gt;(field)) {</div>
<div class="sbs-row sbs-ctx">                ColDef col_def = {.name = sv_col_def-&gt;col_name,</div>
<div class="sbs-row sbs-ctx">                                  .type = interp_sv_type(sv_col_def-&gt;type_len-&gt;type),</div>
<div class="sbs-row sbs-ctx">                                  .len = sv_col_def-&gt;type_len-&gt;len};</div>
<div class="sbs-row sbs-add">                if (sv_col_def-&gt;primary) {</div>
<div class="sbs-row sbs-add">                    if (!primary.empty()) throw RMDBError("Multiple primary keys");</div>
<div class="sbs-row sbs-add">                    primary.push_back(col_def.name);</div>
<div class="sbs-row sbs-add">                }</div>
<div class="sbs-row sbs-ctx">                col_defs.push_back(col_def);</div>
<div class="sbs-row sbs-ctx">            } else {</div>
<div class="sbs-row sbs-ctx">                throw InternalError("Unexpected field type");</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-add">        plannerRoot = std::make_shared&lt;DDLPlan&gt;(T_CreateTable, x-&gt;tab_name, primary, col_defs);</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::DropTable&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-ctx">        // DROP TABLE：直接打包成删表计划</div>
</div></div>
</div>
</div>

### `src/execution/execution_manager.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/execution_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -52,7 +52,17 @@</div>
<div class="sbs-row sbs-ctx">        switch(x-&gt;tag) {</div>
<div class="sbs-row sbs-ctx">            case T_CreateTable:</div>
<div class="sbs-row sbs-ctx">            {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">                sm_manager_-&gt;create_table(x-&gt;tab_name_, x-&gt;cols_, context);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">                break;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            case T_DropTable:</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/execution_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -52,7 +52,17 @@</div>
<div class="sbs-row sbs-ctx">        switch(x-&gt;tag) {</div>
<div class="sbs-row sbs-ctx">            case T_CreateTable:</div>
<div class="sbs-row sbs-ctx">            {</div>
<div class="sbs-row sbs-add">                for (const auto&amp; name : x-&gt;tab_col_names_) {</div>
<div class="sbs-row sbs-add">                    const auto m = std::count_if(x-&gt;cols_.begin(), x-&gt;cols_.end(),</div>
<div class="sbs-row sbs-add">                        [&amp;](const auto&amp; col) { return col.name == name; });</div>
<div class="sbs-row sbs-add">                    if (m != 1 || std::count(x-&gt;tab_col_names_.begin(), x-&gt;tab_col_names_.end(), name) != 1)</div>
<div class="sbs-row sbs-add">                        throw RMDBError("Invalid primary key column: " + name);</div>
<div class="sbs-row sbs-add">                }</div>
<div class="sbs-row sbs-ctx">                sm_manager_-&gt;create_table(x-&gt;tab_name_, x-&gt;cols_, context);</div>
<div class="sbs-row sbs-add">                if (!x-&gt;tab_col_names_.empty()) {</div>
<div class="sbs-row sbs-add">                    try { sm_manager_-&gt;create_index(x-&gt;tab_name_, x-&gt;tab_col_names_, context); }</div>
<div class="sbs-row sbs-add">                    catch (...) { sm_manager_-&gt;drop_table(x-&gt;tab_name_, context); throw; }</div>
<div class="sbs-row sbs-add">                }</div>
<div class="sbs-row sbs-ctx">                break;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            case T_DropTable:</div>
</div></div>
</div>
</div>

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table pk1(id int primary key, name char(8));
insert into pk1 values(1, 'a');
insert into pk1 values(1, 'b');
create table pk2(a int, b int, name char(8), primary key(a, b));
insert into pk2 values(1, 1, 'x');
insert into pk2 values(1, 2, 'y');
insert into pk2 values(1, 1, 'z');
```

**结果核对（output.txt 增量）**

```text
--- 第 3 条 ---
failure
--- 第 7 条 ---
failure
```

> **预期失败**：以上 `insert into pk1 values(1, 'b');`、`insert into pk2 values(1, 1, 'z');` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：31 NOT NULL 非空约束](./31_NOT_NULL_非空约束.md) | [下一篇：33 列级及表级 UNIQUE 约束 →](./33_列级及表级_UNIQUE_约束.md)
