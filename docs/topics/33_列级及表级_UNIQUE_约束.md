# 33 列级及表级 UNIQUE 约束

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：32 PRIMARY KEY 主键](./32_PRIMARY_KEY_主键.md) | [下一篇：34 DEFAULT 默认值 →](./34_DEFAULT_默认值.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 3 章 · 数据类型和约束 |
| 补丁编号与难度 | `51.patch` （高频 · 中） |
| SQL 写法 | `col INT UNIQUE/UNIQUE (col, ...)` |
| 同构变体 | PRIMARY KEY |
| 验收记录 | 6 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：已有唯一索引可以同时保护单列键和复合键。
- **代码变更**：解析列级和表级的 UNIQUE，校验键列后为每组约束建立唯一索引。
- **实现范围**：沿用基表原有的定长非空记录和唯一索引规则。

## 代码文件修改顺序

1. `src/parser/lex.l`。识别 UNIQUE 关键字，供两种约束声明使用。
2. `src/parser/yacc.y`。解析列上的 UNIQUE 标记及表级 UNIQUE 列列表。
3. `src/parser/ast.h`。保存列级标记和表级约束节点，使规划时能取得各组列。
4. `src/analyze/analyze.cpp`。分析字段和默认值时跳过独立的 UNIQUE 节点，因为它只定义键。
5. `src/optimizer/plan.h`。为建表计划增加唯一键列表，供执行阶段逐组建立索引。
6. `src/optimizer/planner.cpp`。汇总列级和表级声明，将每组键传给建表计划。
7. `src/execution/execution_manager.cpp`。先检查列引用，再创建表和唯一索引。当索引创建失败时清理刚建的表。

## 完整代码 Diff

### `src/parser/lex.l`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -83,7 +83,8 @@</div>
<div class="sbs-row sbs-ctx">"ROLLBACK" { return TXN_ROLLBACK; /* 回滚事务。 */ }</div>
<div class="sbs-row sbs-ctx">"TABLES" { return TABLES; /* 配合 SHOW 列出表。 */ }</div>
<div class="sbs-row sbs-ctx">"CREATE" { return CREATE; /* 创建表或索引。 */ }</div>
<div class="sbs-row sbs-del">"TABLE" { return TABLE; /* 指定操作对象是表。 */ }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">"DROP" { return DROP; /* 删除表或索引。 */ }</div>
<div class="sbs-row sbs-ctx">"DESC" { return DESC; /* 查看表结构，或在 ORDER BY 中表示降序。 */ }</div>
<div class="sbs-row sbs-ctx">"INSERT" { return INSERT; /* 插入记录。 */ }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -83,7 +83,8 @@</div>
<div class="sbs-row sbs-ctx">"ROLLBACK" { return TXN_ROLLBACK; /* 回滚事务。 */ }</div>
<div class="sbs-row sbs-ctx">"TABLES" { return TABLES; /* 配合 SHOW 列出表。 */ }</div>
<div class="sbs-row sbs-ctx">"CREATE" { return CREATE; /* 创建表或索引。 */ }</div>
<div class="sbs-row sbs-add">"TABLE" { return TABLE; }</div>
<div class="sbs-row sbs-add">"UNIQUE" { return UNIQUE; /* 指定操作对象是表。 */ }</div>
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
<div class="sbs-hunk">@@ -264,6 +265,16 @@</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;ColDef&gt;($1, $2);</div>
<div class="sbs-row sbs-ctx">    }</div>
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
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 把列类型和存储长度组装为 TypeLen。CHAR 使用用户给出的长度。 */</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -32,6 +32,7 @@</div>
<div class="sbs-row sbs-ctx">// 声明关键字记号。Flex 的规则返回这里定义的编号。</div>
<div class="sbs-row sbs-ctx">%token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY</div>
<div class="sbs-row sbs-ctx">WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY</div>
<div class="sbs-row sbs-add">%token UNIQUE</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-ctx">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -264,6 +265,16 @@</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;ColDef&gt;($1, $2);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    |   colName type UNIQUE</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        auto col = std::make_shared&lt;ColDef&gt;($1, $2);</div>
<div class="sbs-row sbs-add">        col-&gt;unique = true;</div>
<div class="sbs-row sbs-add">        $$ = std::move(col);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    |   UNIQUE '(' colNameList ')'</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        $$ = std::make_shared&lt;UniqueDef&gt;(std::move($3));</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 把列类型和存储长度组装为 TypeLen。CHAR 使用用户给出的长度。 */</div>
</div></div>
</div>
</div>

### `src/parser/ast.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -103,12 +103,18 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// CREATE TABLE 中的一项列定义。</div>
<div class="sbs-row sbs-ctx">struct ColDef : public Field {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::string col_name;  // 新列的名称。</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;TypeLen&gt; type_len;  // 列的数据类型及存储长度。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保存列名及其类型定义，供建表节点使用。</div>
<div class="sbs-row sbs-ctx">    ColDef(std::string col_name_, std::shared_ptr&lt;TypeLen&gt; type_len_) :</div>
<div class="sbs-row sbs-ctx">            col_name(std::move(col_name_)), type_len(std::move(type_len_)) {}</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// CREATE TABLE 语句节点。</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -103,12 +103,18 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// CREATE TABLE 中的一项列定义。</div>
<div class="sbs-row sbs-ctx">struct ColDef : public Field {</div>
<div class="sbs-row sbs-add">    bool unique = false;</div>
<div class="sbs-row sbs-ctx">    std::string col_name;  // 新列的名称。</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;TypeLen&gt; type_len;  // 列的数据类型及存储长度。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保存列名及其类型定义，供建表节点使用。</div>
<div class="sbs-row sbs-ctx">    ColDef(std::string col_name_, std::shared_ptr&lt;TypeLen&gt; type_len_) :</div>
<div class="sbs-row sbs-ctx">            col_name(std::move(col_name_)), type_len(std::move(type_len_)) {}</div>
<div class="sbs-row sbs-add">};</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">struct UniqueDef : public Field {</div>
<div class="sbs-row sbs-add">    std::vector&lt;std::string&gt; columns;</div>
<div class="sbs-row sbs-add">    explicit UniqueDef(std::vector&lt;std::string&gt; cols) : columns(std::move(cols)) {}</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// CREATE TABLE 语句节点。</div>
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
<div class="sbs-row sbs-add">        std::vector&lt;std::vector&lt;std::string&gt;&gt; unique_keys_;</div>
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
<div class="sbs-hunk">@@ -348,17 +348,23 @@</div>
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
<div class="sbs-row sbs-ctx">                col_defs.push_back(col_def);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            } else {</div>
<div class="sbs-row sbs-ctx">                throw InternalError("Unexpected field type");</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-del">        plannerRoot = std::make_shared&lt;DDLPlan&gt;(T_CreateTable, x-&gt;tab_name, std::vector&lt;std::string&gt;(), col_defs);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::DropTable&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-ctx">        // DROP TABLE：直接打包成删表计划</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/planner.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -348,17 +348,23 @@</div>
<div class="sbs-row sbs-ctx">    if (auto x = std::dynamic_pointer_cast&lt;ast::CreateTable&gt;(query-&gt;parse)) {</div>
<div class="sbs-row sbs-ctx">        // CREATE TABLE：把语法树里的列定义逐个翻译成内部 ColDef（列名、类型、长度）</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;ColDef&gt; col_defs;</div>
<div class="sbs-row sbs-add">        std::vector&lt;std::vector&lt;std::string&gt;&gt; unique_keys;</div>
<div class="sbs-row sbs-ctx">        for (auto &amp;field : x-&gt;fields) {</div>
<div class="sbs-row sbs-ctx">            if (auto sv_col_def = std::dynamic_pointer_cast&lt;ast::ColDef&gt;(field)) {</div>
<div class="sbs-row sbs-ctx">                ColDef col_def = {.name = sv_col_def-&gt;col_name,</div>
<div class="sbs-row sbs-ctx">                                  .type = interp_sv_type(sv_col_def-&gt;type_len-&gt;type),</div>
<div class="sbs-row sbs-ctx">                                  .len = sv_col_def-&gt;type_len-&gt;len};</div>
<div class="sbs-row sbs-add">                if (sv_col_def-&gt;unique) unique_keys.push_back({col_def.name});</div>
<div class="sbs-row sbs-ctx">                col_defs.push_back(col_def);</div>
<div class="sbs-row sbs-add">            } else if (auto u = std::dynamic_pointer_cast&lt;ast::UniqueDef&gt;(field)) {</div>
<div class="sbs-row sbs-add">                unique_keys.push_back(u-&gt;columns);</div>
<div class="sbs-row sbs-ctx">            } else {</div>
<div class="sbs-row sbs-ctx">                throw InternalError("Unexpected field type");</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-add">        auto ddl = std::make_shared&lt;DDLPlan&gt;(T_CreateTable, x-&gt;tab_name, std::vector&lt;std::string&gt;(), col_defs);</div>
<div class="sbs-row sbs-add">        ddl-&gt;unique_keys_ = std::move(unique_keys);</div>
<div class="sbs-row sbs-add">        plannerRoot = std::move(ddl);</div>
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
<div class="sbs-hunk">@@ -11,6 +11,7 @@</div>
<div class="sbs-row sbs-ctx">#include "execution_manager.h"</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">#include &lt;cstring&gt;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">#include "executor_delete.h"</div>
<div class="sbs-row sbs-ctx">#include "executor_index_scan.h"</div>
<div class="sbs-hunk">@@ -52,7 +53,20 @@</div>
<div class="sbs-row sbs-ctx">        switch(x-&gt;tag) {</div>
<div class="sbs-row sbs-ctx">            case T_CreateTable:</div>
<div class="sbs-row sbs-ctx">            {</div>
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
<div class="sbs-row sbs-ctx">                sm_manager_-&gt;create_table(x-&gt;tab_name_, x-&gt;cols_, context);</div>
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
<div class="sbs-hunk">@@ -11,6 +11,7 @@</div>
<div class="sbs-row sbs-ctx">#include "execution_manager.h"</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">#include &lt;cstring&gt;</div>
<div class="sbs-row sbs-add">#include &lt;set&gt;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">#include "executor_delete.h"</div>
<div class="sbs-row sbs-ctx">#include "executor_index_scan.h"</div>
<div class="sbs-hunk">@@ -52,7 +53,20 @@</div>
<div class="sbs-row sbs-ctx">        switch(x-&gt;tag) {</div>
<div class="sbs-row sbs-ctx">            case T_CreateTable:</div>
<div class="sbs-row sbs-ctx">            {</div>
<div class="sbs-row sbs-add">                std::set&lt;std::vector&lt;std::string&gt;&gt; keys;</div>
<div class="sbs-row sbs-add">                for (const auto&amp; k : x-&gt;unique_keys_) {</div>
<div class="sbs-row sbs-add">                    for (const auto&amp; name : k) {</div>
<div class="sbs-row sbs-add">                        const auto m = std::count_if(x-&gt;cols_.begin(), x-&gt;cols_.end(),</div>
<div class="sbs-row sbs-add">                            [&amp;](const auto&amp; col) { return col.name == name; });</div>
<div class="sbs-row sbs-add">                        if (m != 1 || std::count(k.begin(), k.end(), name) != 1)</div>
<div class="sbs-row sbs-add">                            throw RMDBError("Invalid unique key column: " + name);</div>
<div class="sbs-row sbs-add">                    }</div>
<div class="sbs-row sbs-add">                    keys.insert(k);</div>
<div class="sbs-row sbs-add">                }</div>
<div class="sbs-row sbs-ctx">                sm_manager_-&gt;create_table(x-&gt;tab_name_, x-&gt;cols_, context);</div>
<div class="sbs-row sbs-add">                try {</div>
<div class="sbs-row sbs-add">                    for (const auto&amp; k : keys) sm_manager_-&gt;create_index(x-&gt;tab_name_, k, context);</div>
<div class="sbs-row sbs-add">                } catch (...) { sm_manager_-&gt;drop_table(x-&gt;tab_name_, context); throw; }</div>
<div class="sbs-row sbs-ctx">                break;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            case T_DropTable:</div>
</div></div>
</div>
</div>

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table u(id int unique, a int, b int, unique(a, b));
insert into u values(1, 10, 20);
insert into u values(1, 11, 21);
insert into u values(2, 10, 20);
insert into u values(2, 10, 21);
select id from u order by id;
```

**结果核对（output.txt 增量）**

```text
--- 第 3 条 ---
failure
--- 第 4 条 ---
failure
--- 第 6 条 ---
| id |
| 1 |
| 2 |
```

> **预期失败**：以上 `insert into u values(1, 11, 21);`、`insert into u values(2, 10, 20);` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：32 PRIMARY KEY 主键](./32_PRIMARY_KEY_主键.md) | [下一篇：34 DEFAULT 默认值 →](./34_DEFAULT_默认值.md)
