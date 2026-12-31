# 28 BOOL 与 BOOLEAN

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：27 定长简化版 VARCHAR](./27_定长简化版_VARCHAR.md) | [下一篇：29 DOUBLE 类型 →](./29_DOUBLE_类型.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 3 章 · 数据类型和约束 |
| 补丁编号与难度 | `24.patch` （高频 · 易） |
| SQL 写法 | `col BOOL/col BOOLEAN` |
| 同构变体 | TINYINT / SMALLINT |
| 验收记录 | 6 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：真假值可用固定宽度编码。
- **代码变更**：接受 TRUE、FALSE、0 和 1，并为比较、索引及输出补齐类型处理。

## 代码文件修改顺序

1. `src/parser/lex.l`。识别两种类型拼写和 TRUE、FALSE 字面量。
2. `src/parser/yacc.y`。将两种声明解析为同一固定宽度类型，并把真假字面量解析为整数 1 和 0。
3. `src/parser/ast.h`。增加布尔类型枚举，以便建表语法树保留布尔列的类型身份。
4. `src/parser/ast_printer.h`。添加布尔类型的显示名称，使语法树输出能正确显示列类型。
5. `src/defs.h`。注册运行时布尔列类型及名称，供目录、类型检查和错误信息使用。
6. `src/common/common.h`。只接受 0 和 1 作为布尔赋值，并支持按整数宽度把布尔值写入记录。
7. `src/analyze/analyze.cpp`。在谓词绑定时将整数字面量转换为布尔列可比较的值，并沿用布尔赋值的值域检查。
8. `src/optimizer/planner.h`。将语法类型映射到运行时布尔列类型，使 DDL 建立正确的表结构。
9. `src/execution/execution_manager.cpp`。把布尔记录中的整数编码格式化为 `TRUE` 或 `FALSE`。
10. `src/execution/executor_abstract.h`。让布尔比较进入整数表示对应的比较路径，使扫描过滤能解释布尔字段。
11. `src/execution/executor_index_scan.h`。为布尔索引列生成整数边界，使它可参与索引扫描。
12. `src/index/ix_index_handle.h`。按整数编码比较布尔索引键，使索引顺序与谓词比较相符。

## 完整代码 Diff

### `src/parser/lex.l`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -102,6 +102,10 @@</div>
<div class="sbs-row sbs-ctx">"AS" { return AS; /* 引出聚合结果的别名。 */ }</div>
<div class="sbs-row sbs-ctx">"LIMIT" { return LIMIT; /* 引出查询返回行数的上限。 */ }</div>
<div class="sbs-row sbs-ctx">"INT" { return INT; /* 整数列类型。 */ }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">"BIGINT" { return BIGINT; /* 64 位整数列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"DATETIME" { return DATETIME; /* 日期时间列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"CHAR" { return CHAR; /* 指定长度的字符列类型。 */ }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -102,6 +102,10 @@</div>
<div class="sbs-row sbs-ctx">"AS" { return AS; /* 引出聚合结果的别名。 */ }</div>
<div class="sbs-row sbs-ctx">"LIMIT" { return LIMIT; /* 引出查询返回行数的上限。 */ }</div>
<div class="sbs-row sbs-ctx">"INT" { return INT; /* 整数列类型。 */ }</div>
<div class="sbs-row sbs-add">"BOOL" { return BOOL; }</div>
<div class="sbs-row sbs-add">"BOOLEAN" { return BOOLEAN; }</div>
<div class="sbs-row sbs-add">"TRUE" { return TRUE; }</div>
<div class="sbs-row sbs-add">"FALSE" { return FALSE; }</div>
<div class="sbs-row sbs-ctx">"BIGINT" { return BIGINT; /* 64 位整数列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"DATETIME" { return DATETIME; /* 日期时间列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"CHAR" { return CHAR; /* 指定长度的字符列类型。 */ }</div>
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
<div class="sbs-hunk">@@ -272,6 +273,8 @@</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;TypeLen&gt;(SV_TYPE_INT, sizeof(int));</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    |   BIGINT</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;TypeLen&gt;(SV_TYPE_BIGINT, sizeof(std::int64_t));</div>
<div class="sbs-hunk">@@ -322,6 +325,9 @@</div>
<div class="sbs-row sbs-ctx">    |   VALUE_STRING</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;StringLit&gt;($1);</div>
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
<div class="sbs-hunk">@@ -32,6 +32,7 @@</div>
<div class="sbs-row sbs-ctx">// 声明关键字记号。Flex 的规则返回这里定义的编号。</div>
<div class="sbs-row sbs-ctx">%token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY</div>
<div class="sbs-row sbs-ctx">WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY</div>
<div class="sbs-row sbs-add">%token BOOL BOOLEAN TRUE FALSE</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-ctx">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -272,6 +273,8 @@</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;TypeLen&gt;(SV_TYPE_INT, sizeof(int));</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    |   BOOL { $$ = std::make_shared&lt;TypeLen&gt;(SV_TYPE_BOOL, sizeof(int)); }</div>
<div class="sbs-row sbs-add">    |   BOOLEAN { $$ = std::make_shared&lt;TypeLen&gt;(SV_TYPE_BOOL, sizeof(int)); }</div>
<div class="sbs-row sbs-ctx">    |   BIGINT</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;TypeLen&gt;(SV_TYPE_BIGINT, sizeof(std::int64_t));</div>
<div class="sbs-hunk">@@ -322,6 +325,9 @@</div>
<div class="sbs-row sbs-ctx">    |   VALUE_STRING</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;StringLit&gt;($1);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    |   TRUE { $$ = std::make_shared&lt;IntLit&gt;(1); }</div>
<div class="sbs-row sbs-add">    |   FALSE { $$ = std::make_shared&lt;IntLit&gt;(0);</div>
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
<div class="sbs-hunk">@@ -30,7 +30,7 @@</div>
<div class="sbs-row sbs-ctx">    SV_TYPE_FLOAT,  // 浮点数 FLOAT。</div>
<div class="sbs-row sbs-ctx">    SV_TYPE_STRING,  // 定长字符类型 CHAR。</div>
<div class="sbs-row sbs-ctx">    SV_TYPE_BIGINT,  // 64 位整数 BIGINT。</div>
<div class="sbs-row sbs-del">    SV_TYPE_DATETIME  // 日期时间 DATETIME。</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// WHERE 比较条件使用的运算符。</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -30,7 +30,7 @@</div>
<div class="sbs-row sbs-ctx">    SV_TYPE_FLOAT,  // 浮点数 FLOAT。</div>
<div class="sbs-row sbs-ctx">    SV_TYPE_STRING,  // 定长字符类型 CHAR。</div>
<div class="sbs-row sbs-ctx">    SV_TYPE_BIGINT,  // 64 位整数 BIGINT。</div>
<div class="sbs-row sbs-add">    SV_TYPE_DATETIME, SV_TYPE_BOOL  // 日期时间 DATETIME。</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// WHERE 比较条件使用的运算符。</div>
</div></div>
</div>
</div>

### `src/defs.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/defs.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -46,7 +46,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">enum ColType {</div>
<div class="sbs-row sbs-ctx">    // 元数据保存枚举整数值，新增类型追加在末尾。</div>
<div class="sbs-row sbs-del">    TYPE_INT, TYPE_FLOAT, TYPE_STRING, TYPE_BIGINT, TYPE_DATETIME</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">inline bool is_integer_type(ColType type) {</div>
<div class="sbs-hunk">@@ -60,6 +60,7 @@</div>
<div class="sbs-row sbs-ctx">            {TYPE_FLOAT,  "FLOAT"},</div>
<div class="sbs-row sbs-ctx">            {TYPE_STRING, "STRING"},</div>
<div class="sbs-row sbs-ctx">            {TYPE_BIGINT, "BIGINT"},</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            {TYPE_DATETIME, "DATETIME"}</div>
<div class="sbs-row sbs-ctx">    };</div>
<div class="sbs-row sbs-ctx">    return m.at(type);</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/defs.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -46,7 +46,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">enum ColType {</div>
<div class="sbs-row sbs-ctx">    // 元数据保存枚举整数值，新增类型追加在末尾。</div>
<div class="sbs-row sbs-add">    TYPE_INT, TYPE_FLOAT, TYPE_STRING, TYPE_BIGINT, TYPE_DATETIME, TYPE_BOOL</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">inline bool is_integer_type(ColType type) {</div>
<div class="sbs-hunk">@@ -60,6 +60,7 @@</div>
<div class="sbs-row sbs-ctx">            {TYPE_FLOAT,  "FLOAT"},</div>
<div class="sbs-row sbs-ctx">            {TYPE_STRING, "STRING"},</div>
<div class="sbs-row sbs-ctx">            {TYPE_BIGINT, "BIGINT"},</div>
<div class="sbs-row sbs-add">            {TYPE_BOOL, "BOOL"},</div>
<div class="sbs-row sbs-ctx">            {TYPE_DATETIME, "DATETIME"}</div>
<div class="sbs-row sbs-ctx">    };</div>
<div class="sbs-row sbs-ctx">    return m.at(type);</div>
</div></div>
</div>
</div>

### `src/common/common.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/common/common.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -69,7 +69,10 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // INSERT 和 UPDATE 共用写入检查。普通整数字面量可无损扩宽到 BIGINT。</div>
<div class="sbs-row sbs-ctx">    void coerce_for_assignment(ColType column_type) {</div>
<div class="sbs-row sbs-del">        if (column_type == TYPE_BIGINT &amp;&amp; type == TYPE_INT) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            set_bigint(int_val);</div>
<div class="sbs-row sbs-ctx">        } else if (column_type == TYPE_DATETIME &amp;&amp; type == TYPE_STRING) {</div>
<div class="sbs-row sbs-ctx">            datetime_val = parse_datetime(str_val);</div>
<div class="sbs-hunk">@@ -84,7 +87,7 @@</div>
<div class="sbs-row sbs-ctx">    void init_raw(int len) {</div>
<div class="sbs-row sbs-ctx">        assert(raw == nullptr);</div>
<div class="sbs-row sbs-ctx">        raw = std::make_shared&lt;RmRecord&gt;(len);</div>
<div class="sbs-row sbs-del">        if (type == TYPE_INT) {</div>
<div class="sbs-row sbs-ctx">            assert(len == sizeof(int));</div>
<div class="sbs-row sbs-ctx">            *(int *)(raw-&gt;data) = int_val;</div>
<div class="sbs-row sbs-ctx">        } else if (type == TYPE_BIGINT) {</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/common/common.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -69,7 +69,10 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // INSERT 和 UPDATE 共用写入检查。普通整数字面量可无损扩宽到 BIGINT。</div>
<div class="sbs-row sbs-ctx">    void coerce_for_assignment(ColType column_type) {</div>
<div class="sbs-row sbs-add">        if (column_type == TYPE_BOOL &amp;&amp; type == TYPE_INT) {</div>
<div class="sbs-row sbs-add">            if (int_val != 0 &amp;&amp; int_val != 1) throw RMDBError("BOOL requires TRUE, FALSE, 0 or 1");</div>
<div class="sbs-row sbs-add">            type = TYPE_BOOL;</div>
<div class="sbs-row sbs-add">        } else if (column_type == TYPE_BIGINT &amp;&amp; type == TYPE_INT) {</div>
<div class="sbs-row sbs-ctx">            set_bigint(int_val);</div>
<div class="sbs-row sbs-ctx">        } else if (column_type == TYPE_DATETIME &amp;&amp; type == TYPE_STRING) {</div>
<div class="sbs-row sbs-ctx">            datetime_val = parse_datetime(str_val);</div>
<div class="sbs-hunk">@@ -84,7 +87,7 @@</div>
<div class="sbs-row sbs-ctx">    void init_raw(int len) {</div>
<div class="sbs-row sbs-ctx">        assert(raw == nullptr);</div>
<div class="sbs-row sbs-ctx">        raw = std::make_shared&lt;RmRecord&gt;(len);</div>
<div class="sbs-row sbs-add">        if (type == TYPE_INT || type == TYPE_BOOL) {</div>
<div class="sbs-row sbs-ctx">            assert(len == sizeof(int));</div>
<div class="sbs-row sbs-ctx">            *(int *)(raw-&gt;data) = int_val;</div>
<div class="sbs-row sbs-ctx">        } else if (type == TYPE_BIGINT) {</div>
</div></div>
</div>
</div>

### `src/analyze/analyze.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/analyze/analyze.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -197,7 +197,8 @@</div>
<div class="sbs-row sbs-ctx">        ColType rhs_type;</div>
<div class="sbs-row sbs-ctx">        if (cond.is_rhs_val) {</div>
<div class="sbs-row sbs-ctx">            // 带引号的日期字面量保留字符串形式，直到知道目标列是 DATETIME。</div>
<div class="sbs-row sbs-del">            if ((lhs_type == TYPE_DATETIME &amp;&amp; cond.rhs_val.type == TYPE_STRING) ||</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">                (lhs_type == TYPE_BIGINT &amp;&amp; cond.rhs_val.type == TYPE_INT)) {</div>
<div class="sbs-row sbs-ctx">                cond.rhs_val.coerce_for_assignment(lhs_type);</div>
<div class="sbs-row sbs-ctx">            }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/analyze/analyze.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -197,7 +197,8 @@</div>
<div class="sbs-row sbs-ctx">        ColType rhs_type;</div>
<div class="sbs-row sbs-ctx">        if (cond.is_rhs_val) {</div>
<div class="sbs-row sbs-ctx">            // 带引号的日期字面量保留字符串形式，直到知道目标列是 DATETIME。</div>
<div class="sbs-row sbs-add">            if ((lhs_type == TYPE_BOOL &amp;&amp; cond.rhs_val.type == TYPE_INT) ||</div>
<div class="sbs-row sbs-add">                (lhs_type == TYPE_DATETIME &amp;&amp; cond.rhs_val.type == TYPE_STRING) ||</div>
<div class="sbs-row sbs-ctx">                (lhs_type == TYPE_BIGINT &amp;&amp; cond.rhs_val.type == TYPE_INT)) {</div>
<div class="sbs-row sbs-ctx">                cond.rhs_val.coerce_for_assignment(lhs_type);</div>
<div class="sbs-row sbs-ctx">            }</div>
</div></div>
</div>
</div>

### `src/optimizer/planner.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/optimizer/planner.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -63,7 +63,7 @@</div>
<div class="sbs-row sbs-ctx">        std::map&lt;ast::SvType, ColType&gt; m = {</div>
<div class="sbs-row sbs-ctx">            {ast::SV_TYPE_INT, TYPE_INT}, {ast::SV_TYPE_FLOAT, TYPE_FLOAT},</div>
<div class="sbs-row sbs-ctx">            {ast::SV_TYPE_STRING, TYPE_STRING}, {ast::SV_TYPE_BIGINT, TYPE_BIGINT},</div>
<div class="sbs-row sbs-del">            {ast::SV_TYPE_DATETIME, TYPE_DATETIME}};</div>
<div class="sbs-row sbs-ctx">        return m.at(sv_type);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">};</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/planner.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -63,7 +63,7 @@</div>
<div class="sbs-row sbs-ctx">        std::map&lt;ast::SvType, ColType&gt; m = {</div>
<div class="sbs-row sbs-ctx">            {ast::SV_TYPE_INT, TYPE_INT}, {ast::SV_TYPE_FLOAT, TYPE_FLOAT},</div>
<div class="sbs-row sbs-ctx">            {ast::SV_TYPE_STRING, TYPE_STRING}, {ast::SV_TYPE_BIGINT, TYPE_BIGINT},</div>
<div class="sbs-row sbs-add">            {ast::SV_TYPE_DATETIME, TYPE_DATETIME}, {ast::SV_TYPE_BOOL, TYPE_BOOL}};</div>
<div class="sbs-row sbs-ctx">        return m.at(sv_type);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">};</div>
</div></div>
</div>
</div>

### `src/execution/executor_abstract.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/executor_abstract.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -95,7 +95,7 @@</div>
<div class="sbs-row sbs-ctx">                if (!compare(string_at(lhs_data, lhs.len), string_at(rhs_data, rhs_len), condition.op)) {</div>
<div class="sbs-row sbs-ctx">                    return false;</div>
<div class="sbs-row sbs-ctx">                }</div>
<div class="sbs-row sbs-del">            } else if (lhs.type == TYPE_DATETIME ||</div>
<div class="sbs-row sbs-ctx">                       (is_integer_type(lhs.type) &amp;&amp; is_integer_type(rhs_type))) {</div>
<div class="sbs-row sbs-ctx">                // double 无法区分所有相邻的 64 位整数，整型条件统一用 int64_t 比较。</div>
<div class="sbs-row sbs-ctx">                if (!compare(integer_at(lhs_data, lhs.type), integer_at(rhs_data, rhs_type), condition.op)) {</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/executor_abstract.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -95,7 +95,7 @@</div>
<div class="sbs-row sbs-ctx">                if (!compare(string_at(lhs_data, lhs.len), string_at(rhs_data, rhs_len), condition.op)) {</div>
<div class="sbs-row sbs-ctx">                    return false;</div>
<div class="sbs-row sbs-ctx">                }</div>
<div class="sbs-row sbs-add">            } else if (lhs.type == TYPE_BOOL || lhs.type == TYPE_DATETIME ||</div>
<div class="sbs-row sbs-ctx">                       (is_integer_type(lhs.type) &amp;&amp; is_integer_type(rhs_type))) {</div>
<div class="sbs-row sbs-ctx">                // double 无法区分所有相邻的 64 位整数，整型条件统一用 int64_t 比较。</div>
<div class="sbs-row sbs-ctx">                if (!compare(integer_at(lhs_data, lhs.type), integer_at(rhs_data, rhs_type), condition.op)) {</div>
</div></div>
</div>
</div>

### `src/execution/executor_index_scan.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/executor_index_scan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -28,6 +28,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    static void fill_extreme(char* dest, const ColMeta&amp; column, bool maximum) {</div>
<div class="sbs-row sbs-ctx">        switch (column.type) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            case TYPE_INT: {</div>
<div class="sbs-row sbs-ctx">                const int value = maximum ? std::numeric_limits&lt;int&gt;::max() : std::numeric_limits&lt;int&gt;::min();</div>
<div class="sbs-row sbs-ctx">                std::memcpy(dest, &amp;value, sizeof(value));</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/executor_index_scan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -28,6 +28,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    static void fill_extreme(char* dest, const ColMeta&amp; column, bool maximum) {</div>
<div class="sbs-row sbs-ctx">        switch (column.type) {</div>
<div class="sbs-row sbs-add">            case TYPE_BOOL:</div>
<div class="sbs-row sbs-ctx">            case TYPE_INT: {</div>
<div class="sbs-row sbs-ctx">                const int value = maximum ? std::numeric_limits&lt;int&gt;::max() : std::numeric_limits&lt;int&gt;::min();</div>
<div class="sbs-row sbs-ctx">                std::memcpy(dest, &amp;value, sizeof(value));</div>
</div></div>
</div>
</div>

### `src/execution/execution_manager.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/execution_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -172,7 +172,10 @@</div>
<div class="sbs-row sbs-ctx">            std::string col_str;</div>
<div class="sbs-row sbs-ctx">            // 投影后的数值字段可能不在自然对齐的位置，使用 memcpy 安全读出数值。</div>
<div class="sbs-row sbs-ctx">            char *rec_buf = Tuple-&gt;data + col.offset;</div>
<div class="sbs-row sbs-del">            if (col.type == TYPE_INT) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">                int value;</div>
<div class="sbs-row sbs-ctx">                std::memcpy(&amp;value, rec_buf, sizeof(value));</div>
<div class="sbs-row sbs-ctx">                col_str = std::to_string(value);</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/execution_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -172,7 +172,10 @@</div>
<div class="sbs-row sbs-ctx">            std::string col_str;</div>
<div class="sbs-row sbs-ctx">            // 投影后的数值字段可能不在自然对齐的位置，使用 memcpy 安全读出数值。</div>
<div class="sbs-row sbs-ctx">            char *rec_buf = Tuple-&gt;data + col.offset;</div>
<div class="sbs-row sbs-add">            if (col.type == TYPE_BOOL) {</div>
<div class="sbs-row sbs-add">                int value; std::memcpy(&amp;value, rec_buf, sizeof(value));</div>
<div class="sbs-row sbs-add">                col_str = value == 0 ? "FALSE" : "TRUE";</div>
<div class="sbs-row sbs-add">            } else if (col.type == TYPE_INT) {</div>
<div class="sbs-row sbs-ctx">                int value;</div>
<div class="sbs-row sbs-ctx">                std::memcpy(&amp;value, rec_buf, sizeof(value));</div>
<div class="sbs-row sbs-ctx">                col_str = std::to_string(value);</div>
</div></div>
</div>
</div>

### `src/index/ix_index_handle.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/index/ix_index_handle.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -22,6 +22,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">inline int ix_compare(const char *a, const char *b, ColType type, int col_len) {</div>
<div class="sbs-row sbs-ctx">    switch (type) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        case TYPE_INT: {</div>
<div class="sbs-row sbs-ctx">            int ia = *(int *)a;</div>
<div class="sbs-row sbs-ctx">            int ib = *(int *)b;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/index/ix_index_handle.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -22,6 +22,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">inline int ix_compare(const char *a, const char *b, ColType type, int col_len) {</div>
<div class="sbs-row sbs-ctx">    switch (type) {</div>
<div class="sbs-row sbs-add">        case TYPE_BOOL:</div>
<div class="sbs-row sbs-ctx">        case TYPE_INT: {</div>
<div class="sbs-row sbs-ctx">            int ia = *(int *)a;</div>
<div class="sbs-row sbs-ctx">            int ib = *(int *)b;</div>
</div></div>
</div>
</div>

### `src/parser/ast_printer.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/ast_printer.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -44,6 +44,7 @@</div>
<div class="sbs-row sbs-ctx">    static std::string type2str(SvType type) {</div>
<div class="sbs-row sbs-ctx">        static std::map&lt;SvType, std::string&gt; m{</div>
<div class="sbs-row sbs-ctx">                {SV_TYPE_INT,    "INT"},</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">                {SV_TYPE_FLOAT,  "FLOAT"},</div>
<div class="sbs-row sbs-ctx">                {SV_TYPE_STRING, "STRING"},</div>
<div class="sbs-row sbs-ctx">                {SV_TYPE_BIGINT, "BIGINT"},</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/ast_printer.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -44,6 +44,7 @@</div>
<div class="sbs-row sbs-ctx">    static std::string type2str(SvType type) {</div>
<div class="sbs-row sbs-ctx">        static std::map&lt;SvType, std::string&gt; m{</div>
<div class="sbs-row sbs-ctx">                {SV_TYPE_INT,    "INT"},</div>
<div class="sbs-row sbs-add">                {SV_TYPE_BOOL, "BOOL"},</div>
<div class="sbs-row sbs-ctx">                {SV_TYPE_FLOAT,  "FLOAT"},</div>
<div class="sbs-row sbs-ctx">                {SV_TYPE_STRING, "STRING"},</div>
<div class="sbs-row sbs-ctx">                {SV_TYPE_BIGINT, "BIGINT"},</div>
</div></div>
</div>
</div>

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table flags(id int, ok bool, active boolean);
insert into flags values(1, true, false);
insert into flags values(2, 0, 1);
select id, ok, active from flags order by id;
select id from flags where ok = true;
insert into flags values(3, 2, 0);
```

**结果核对（output.txt 增量）**

```text
--- 第 4 条 ---
| id | ok | active |
| 1 | TRUE | FALSE |
| 2 | FALSE | TRUE |
--- 第 5 条 ---
| id |
| 1 |
--- 第 6 条 ---
failure
```

> **预期失败**：以上 `insert into flags values(3, 2, 0);` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：27 定长简化版 VARCHAR](./27_定长简化版_VARCHAR.md) | [下一篇：29 DOUBLE 类型 →](./29_DOUBLE_类型.md)
