# 38 TINYINT 与 SMALLINT 短整型

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：37 FOREIGN KEY 外键约束](./37_FOREIGN_KEY_外键约束.md) | [下一篇：39 YEAR 与 TIMESTAMP 时间类型 →](./39_YEAR_与_TIMESTAMP_时间类型.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 3 章 · 数据类型和约束 |
| 补丁编号与难度 | `49a.patch` （中频 · 易） |
| SQL 写法 | `col TINYINT/col SMALLINT` |
| 同构变体 | INT / BIGINT |
| 验收记录 | 6 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：建表常出现年份与时间戳类型，基线仅有 DATETIME。
- **代码变更**：扩充词法、语法、类型检查与序列化，存储并格式化 YEAR 与 TIMESTAMP。
- **实现范围**：已独立于基线实现并验收（与 49b 拆分）。

## 代码文件修改顺序

1. `src/parser/lex.l`。在词法分析中识别新增关键字或操作符记号。
2. `src/parser/yacc.y`。在语法规则中接纳新语句或子句并构造 AST 节点。
3. `src/parser/ast.h`。扩充语法树节点、枚举或语义值字段。
4. `src/defs.h`。扩充类型枚举与基础显示/转换工具。
5. `src/common/common.h`。扩充 Value / CompOp / Condition 等内部数据结构。
6. `src/analyze/analyze.cpp`。完成语义校验、列解析、类型检查与 AST 转换。
7. `src/optimizer/planner.h`。声明规划器辅助接口。
8. `src/execution/executor_abstract.h`。调整公共谓词求值或空值接口。
9. `src/execution/executor_index_scan.h`。在索引扫描中保持空值位图与残余谓词一致。
10. `src/execution/executor_aggregate.h`。扩充聚合计算状态与输出格式化。
11. `src/execution/execution_manager.cpp`。分派新增 DDL/工具命令或调整结果输出。
12. `src/index/ix_index_handle.h`。配合本专题调整对应逻辑。
13. `src/parser/ast_printer.h`。配合本专题调整对应逻辑。

## 完整代码 Diff

### `src/parser/lex.l`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -102,6 +102,8 @@</div>
<div class="sbs-row sbs-ctx">"AS" { return AS; /* 引出聚合结果的别名。 */ }</div>
<div class="sbs-row sbs-ctx">"LIMIT" { return LIMIT; /* 引出查询返回行数的上限。 */ }</div>
<div class="sbs-row sbs-ctx">"INT" { return INT; /* 整数列类型。 */ }</div>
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
<div class="sbs-hunk">@@ -102,6 +102,8 @@</div>
<div class="sbs-row sbs-ctx">"AS" { return AS; /* 引出聚合结果的别名。 */ }</div>
<div class="sbs-row sbs-ctx">"LIMIT" { return LIMIT; /* 引出查询返回行数的上限。 */ }</div>
<div class="sbs-row sbs-ctx">"INT" { return INT; /* 整数列类型。 */ }</div>
<div class="sbs-row sbs-add">"TINYINT" { return TINYINT; }</div>
<div class="sbs-row sbs-add">"SMALLINT" { return SMALLINT; }</div>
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
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -32,6 +32,7 @@</div>
<div class="sbs-row sbs-ctx">// 声明关键字记号。Flex 的规则返回这里定义的编号。</div>
<div class="sbs-row sbs-ctx">%token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY</div>
<div class="sbs-row sbs-ctx">WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY</div>
<div class="sbs-row sbs-add">%token TINYINT SMALLINT</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-ctx">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -272,6 +273,8 @@</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;TypeLen&gt;(SV_TYPE_INT, sizeof(int));</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    |   TINYINT { $$ = std::make_shared&lt;TypeLen&gt;(SV_TYPE_TINYINT, sizeof(int)); }</div>
<div class="sbs-row sbs-add">    |   SMALLINT { $$ = std::make_shared&lt;TypeLen&gt;(SV_TYPE_SMALLINT, sizeof(int)); }</div>
<div class="sbs-row sbs-ctx">    |   BIGINT</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;TypeLen&gt;(SV_TYPE_BIGINT, sizeof(std::int64_t));</div>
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
<div class="sbs-row sbs-add">    SV_TYPE_DATETIME, SV_TYPE_TINYINT, SV_TYPE_SMALLINT  // 日期时间 DATETIME。</div>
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
<div class="sbs-hunk">@@ -46,17 +46,22 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">enum ColType {</div>
<div class="sbs-row sbs-ctx">    // 元数据保存枚举整数值，新增类型追加在末尾。</div>
<div class="sbs-row sbs-del">    TYPE_INT, TYPE_FLOAT, TYPE_STRING, TYPE_BIGINT, TYPE_DATETIME</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">inline bool is_integer_type(ColType type) {</div>
<div class="sbs-row sbs-del">    return type == TYPE_INT || type == TYPE_BIGINT;</div>
<div class="sbs-row sbs-ctx">}</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 将内部列类型转换成供命令输出和错误提示使用的名称。</div>
<div class="sbs-row sbs-ctx">inline std::string coltype2str(ColType type) {</div>
<div class="sbs-row sbs-ctx">    std::map&lt;ColType, std::string&gt; m = {</div>
<div class="sbs-row sbs-ctx">            {TYPE_INT,    "INT"},</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            {TYPE_FLOAT,  "FLOAT"},</div>
<div class="sbs-row sbs-ctx">            {TYPE_STRING, "STRING"},</div>
<div class="sbs-row sbs-ctx">            {TYPE_BIGINT, "BIGINT"},</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/defs.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -46,17 +46,22 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">enum ColType {</div>
<div class="sbs-row sbs-ctx">    // 元数据保存枚举整数值，新增类型追加在末尾。</div>
<div class="sbs-row sbs-add">    TYPE_INT, TYPE_FLOAT, TYPE_STRING, TYPE_BIGINT, TYPE_DATETIME, TYPE_TINYINT, TYPE_SMALLINT</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">inline bool is_int32_type(ColType type) {</div>
<div class="sbs-row sbs-add">    return type == TYPE_INT || type == TYPE_TINYINT || type == TYPE_SMALLINT;</div>
<div class="sbs-row sbs-add">}</div>
<div class="sbs-row sbs-ctx">inline bool is_integer_type(ColType type) {</div>
<div class="sbs-row sbs-add">    return is_int32_type(type) || type == TYPE_BIGINT;</div>
<div class="sbs-row sbs-ctx">}</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 将内部列类型转换成供命令输出和错误提示使用的名称。</div>
<div class="sbs-row sbs-ctx">inline std::string coltype2str(ColType type) {</div>
<div class="sbs-row sbs-ctx">    std::map&lt;ColType, std::string&gt; m = {</div>
<div class="sbs-row sbs-ctx">            {TYPE_INT,    "INT"},</div>
<div class="sbs-row sbs-add">            {TYPE_TINYINT, "TINYINT"},</div>
<div class="sbs-row sbs-add">            {TYPE_SMALLINT, "SMALLINT"},</div>
<div class="sbs-row sbs-ctx">            {TYPE_FLOAT,  "FLOAT"},</div>
<div class="sbs-row sbs-ctx">            {TYPE_STRING, "STRING"},</div>
<div class="sbs-row sbs-ctx">            {TYPE_BIGINT, "BIGINT"},</div>
</div></div>
</div>
</div>

### `src/common/common.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/common/common.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -69,7 +69,18 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // INSERT 和 UPDATE 共用写入检查。普通整数字面量可无损扩宽到 BIGINT。</div>
<div class="sbs-row sbs-ctx">    void coerce_for_assignment(ColType column_type) {</div>
<div class="sbs-row sbs-del">        if (column_type == TYPE_BIGINT &amp;&amp; type == TYPE_INT) {</div>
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
<div class="sbs-row sbs-ctx">            set_bigint(int_val);</div>
<div class="sbs-row sbs-ctx">        } else if (column_type == TYPE_DATETIME &amp;&amp; type == TYPE_STRING) {</div>
<div class="sbs-row sbs-ctx">            datetime_val = parse_datetime(str_val);</div>
<div class="sbs-hunk">@@ -84,7 +95,7 @@</div>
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
<div class="sbs-hunk">@@ -69,7 +69,18 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // INSERT 和 UPDATE 共用写入检查。普通整数字面量可无损扩宽到 BIGINT。</div>
<div class="sbs-row sbs-ctx">    void coerce_for_assignment(ColType column_type) {</div>
<div class="sbs-row sbs-add">        if (column_type == TYPE_BIGINT &amp;&amp; is_int32_type(type)) {</div>
<div class="sbs-row sbs-add">            set_bigint(int_val);</div>
<div class="sbs-row sbs-add">        } else if (is_int32_type(column_type) &amp;&amp; (is_int32_type(type) || (column_type != TYPE_INT &amp;&amp; type == TYPE_BIGINT))) {</div>
<div class="sbs-row sbs-add">            const auto n = type == TYPE_BIGINT ? bigint_val : int_val;</div>
<div class="sbs-row sbs-add">            if (n &lt; INT32_MIN || n &gt; INT32_MAX ||</div>
<div class="sbs-row sbs-add">                (column_type == TYPE_TINYINT &amp;&amp; (n &lt; INT8_MIN || n &gt; INT8_MAX)) ||</div>
<div class="sbs-row sbs-add">                (column_type == TYPE_SMALLINT &amp;&amp; (n &lt; INT16_MIN || n &gt; INT16_MAX))) {</div>
<div class="sbs-row sbs-add">                throw RMDBError(coltype2str(column_type) + " value out of range");</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            int_val = static_cast&lt;int&gt;(n);</div>
<div class="sbs-row sbs-add">            type = column_type;</div>
<div class="sbs-row sbs-add">        } else if (false) {</div>
<div class="sbs-row sbs-ctx">            set_bigint(int_val);</div>
<div class="sbs-row sbs-ctx">        } else if (column_type == TYPE_DATETIME &amp;&amp; type == TYPE_STRING) {</div>
<div class="sbs-row sbs-ctx">            datetime_val = parse_datetime(str_val);</div>
<div class="sbs-hunk">@@ -84,7 +95,7 @@</div>
<div class="sbs-row sbs-ctx">    void init_raw(int len) {</div>
<div class="sbs-row sbs-ctx">        assert(raw == nullptr);</div>
<div class="sbs-row sbs-ctx">        raw = std::make_shared&lt;RmRecord&gt;(len);</div>
<div class="sbs-row sbs-add">        if (is_int32_type(type)) {</div>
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
<div class="sbs-hunk">@@ -210,14 +210,14 @@</div>
<div class="sbs-row sbs-ctx">        // 允许 INT 与 BIGINT 比较。右侧常量保留自己的类型和字节宽度。</div>
<div class="sbs-row sbs-ctx">        const bool mixed_numeric =</div>
<div class="sbs-row sbs-ctx">            (is_integer_type(lhs_type) &amp;&amp; is_integer_type(rhs_type)) ||</div>
<div class="sbs-row sbs-del">            (lhs_type == TYPE_INT &amp;&amp; rhs_type == TYPE_FLOAT) ||</div>
<div class="sbs-row sbs-del">            (lhs_type == TYPE_FLOAT &amp;&amp; rhs_type == TYPE_INT);</div>
<div class="sbs-row sbs-ctx">        if (lhs_type != rhs_type &amp;&amp; !mixed_numeric) {</div>
<div class="sbs-row sbs-ctx">            throw IncompatibleTypeError(coltype2str(lhs_type), coltype2str(rhs_type));</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        if (cond.is_rhs_val) {</div>
<div class="sbs-row sbs-ctx">            int raw_len = lhs_col-&gt;len;</div>
<div class="sbs-row sbs-del">            if (rhs_type == TYPE_INT) {</div>
<div class="sbs-row sbs-ctx">                raw_len = sizeof(int);</div>
<div class="sbs-row sbs-ctx">            } else if (rhs_type == TYPE_BIGINT) {</div>
<div class="sbs-row sbs-ctx">                raw_len = sizeof(std::int64_t);</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/analyze/analyze.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -210,14 +210,14 @@</div>
<div class="sbs-row sbs-ctx">        // 允许 INT 与 BIGINT 比较。右侧常量保留自己的类型和字节宽度。</div>
<div class="sbs-row sbs-ctx">        const bool mixed_numeric =</div>
<div class="sbs-row sbs-ctx">            (is_integer_type(lhs_type) &amp;&amp; is_integer_type(rhs_type)) ||</div>
<div class="sbs-row sbs-add">            (is_int32_type(lhs_type ) &amp;&amp; rhs_type == TYPE_FLOAT) ||</div>
<div class="sbs-row sbs-add">            (lhs_type == TYPE_FLOAT &amp;&amp; is_int32_type( rhs_type ));</div>
<div class="sbs-row sbs-ctx">        if (lhs_type != rhs_type &amp;&amp; !mixed_numeric) {</div>
<div class="sbs-row sbs-ctx">            throw IncompatibleTypeError(coltype2str(lhs_type), coltype2str(rhs_type));</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        if (cond.is_rhs_val) {</div>
<div class="sbs-row sbs-ctx">            int raw_len = lhs_col-&gt;len;</div>
<div class="sbs-row sbs-add">            if (is_int32_type(rhs_type )) {</div>
<div class="sbs-row sbs-ctx">                raw_len = sizeof(int);</div>
<div class="sbs-row sbs-ctx">            } else if (rhs_type == TYPE_BIGINT) {</div>
<div class="sbs-row sbs-ctx">                raw_len = sizeof(std::int64_t);</div>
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
<div class="sbs-row sbs-add">            {ast::SV_TYPE_DATETIME, TYPE_DATETIME}, {ast::SV_TYPE_TINYINT, TYPE_TINYINT}, {ast::SV_TYPE_SMALLINT, TYPE_SMALLINT}};</div>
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
<div class="sbs-hunk">@@ -137,7 +137,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保留原有 INT 与 FLOAT 的比较规则。</div>
<div class="sbs-row sbs-ctx">    static double number_at(const char* data, ColType type) {</div>
<div class="sbs-row sbs-del">        if (type == TYPE_INT) {</div>
<div class="sbs-row sbs-ctx">            return static_cast&lt;double&gt;(integer_at(data, type));</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        float value;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/executor_abstract.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -137,7 +137,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保留原有 INT 与 FLOAT 的比较规则。</div>
<div class="sbs-row sbs-ctx">    static double number_at(const char* data, ColType type) {</div>
<div class="sbs-row sbs-add">        if (is_int32_type(type)) {</div>
<div class="sbs-row sbs-ctx">            return static_cast&lt;double&gt;(integer_at(data, type));</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        float value;</div>
</div></div>
</div>
</div>

### `src/execution/executor_index_scan.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/executor_index_scan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -28,6 +28,8 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    static void fill_extreme(char* dest, const ColMeta&amp; column, bool maximum) {</div>
<div class="sbs-row sbs-ctx">        switch (column.type) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            case TYPE_INT: {</div>
<div class="sbs-row sbs-ctx">                const int value = maximum ? std::numeric_limits&lt;int&gt;::max() : std::numeric_limits&lt;int&gt;::min();</div>
<div class="sbs-row sbs-ctx">                std::memcpy(dest, &amp;value, sizeof(value));</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/executor_index_scan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -28,6 +28,8 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    static void fill_extreme(char* dest, const ColMeta&amp; column, bool maximum) {</div>
<div class="sbs-row sbs-ctx">        switch (column.type) {</div>
<div class="sbs-row sbs-add">            case TYPE_TINYINT:</div>
<div class="sbs-row sbs-add">            case TYPE_SMALLINT:</div>
<div class="sbs-row sbs-ctx">            case TYPE_INT: {</div>
<div class="sbs-row sbs-ctx">                const int value = maximum ? std::numeric_limits&lt;int&gt;::max() : std::numeric_limits&lt;int&gt;::min();</div>
<div class="sbs-row sbs-ctx">                std::memcpy(dest, &amp;value, sizeof(value));</div>
</div></div>
</div>
</div>

### `src/execution/executor_aggregate.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/executor_aggregate.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -61,7 +61,7 @@</div>
<div class="sbs-row sbs-ctx">                const auto&amp; input = inputs_.back().value();</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">                // 3a. 类型合法性校验：SUM 只能作用于 INT 或 FLOAT，遇到字符串等类型直接报错</div>
<div class="sbs-row sbs-del">                if (spec.kind == AggregateKind::Sum &amp;&amp; input.type != TYPE_INT &amp;&amp; input.type != TYPE_FLOAT) {</div>
<div class="sbs-row sbs-ctx">                    throw IncompatibleTypeError("SUM", coltype2str(input.type));</div>
<div class="sbs-row sbs-ctx">                }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -118,10 +118,11 @@</div>
<div class="sbs-row sbs-ctx">                const char* data = row-&gt;data + input.offset;</div>
<div class="sbs-row sbs-ctx">                char* dest = result_-&gt;data + outputs_[i].offset;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-del">                if (kind == AggregateKind::Sum &amp;&amp; input.type == TYPE_INT) {</div>
<div class="sbs-row sbs-del">                    // 2b. SUM(INT)：从原始字节安全拷贝出 4 字节 int，累加到 64 位整数 state.integer 中</div>
<div class="sbs-row sbs-del">                    int value;</div>
<div class="sbs-row sbs-ctx">                    std::memcpy(&amp;value, data, sizeof(value));</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">                    // 溢出检查：防止加上 value 后超出 int64_t 的正负范围</div>
<div class="sbs-row sbs-ctx">                    if ((value &gt; 0 &amp;&amp; state.integer &gt; INT64_MAX - value) ||</div>
<div class="sbs-row sbs-ctx">                        (value &lt; 0 &amp;&amp; state.integer &lt; INT64_MIN - value)) {</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/executor_aggregate.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -61,7 +61,7 @@</div>
<div class="sbs-row sbs-ctx">                const auto&amp; input = inputs_.back().value();</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">                // 3a. 类型合法性校验：SUM 只能作用于 INT 或 FLOAT，遇到字符串等类型直接报错</div>
<div class="sbs-row sbs-add">                if (spec.kind == AggregateKind::Sum &amp;&amp; !is_integer_type( input.type ) &amp;&amp; input.type != TYPE_FLOAT) {</div>
<div class="sbs-row sbs-ctx">                    throw IncompatibleTypeError("SUM", coltype2str(input.type));</div>
<div class="sbs-row sbs-ctx">                }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -118,10 +118,11 @@</div>
<div class="sbs-row sbs-ctx">                const char* data = row-&gt;data + input.offset;</div>
<div class="sbs-row sbs-ctx">                char* dest = result_-&gt;data + outputs_[i].offset;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">                if (kind == AggregateKind::Sum &amp;&amp; is_integer_type(input.type)) {</div>
<div class="sbs-row sbs-add">                    std::int64_t value = 0;</div>
<div class="sbs-row sbs-add">                    if ( input.type == TYPE_BIGINT) </div>
<div class="sbs-row sbs-ctx">                    std::memcpy(&amp;value, data, sizeof(value));</div>
<div class="sbs-row sbs-add">                    else { int v32; std::memcpy(&amp;v32, data, sizeof(v32)); value = v32; }</div>
<div class="sbs-row sbs-ctx">                    // 溢出检查：防止加上 value 后超出 int64_t 的正负范围</div>
<div class="sbs-row sbs-ctx">                    if ((value &gt; 0 &amp;&amp; state.integer &gt; INT64_MAX - value) ||</div>
<div class="sbs-row sbs-ctx">                        (value &lt; 0 &amp;&amp; state.integer &lt; INT64_MIN - value)) {</div>
</div></div>
</div>
</div>

### `src/execution/execution_manager.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/execution_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -172,7 +172,7 @@</div>
<div class="sbs-row sbs-ctx">            std::string col_str;</div>
<div class="sbs-row sbs-ctx">            // 投影后的数值字段可能不在自然对齐的位置，使用 memcpy 安全读出数值。</div>
<div class="sbs-row sbs-ctx">            char *rec_buf = Tuple-&gt;data + col.offset;</div>
<div class="sbs-row sbs-del">            if (col.type == TYPE_INT) {</div>
<div class="sbs-row sbs-ctx">                int value;</div>
<div class="sbs-row sbs-ctx">                std::memcpy(&amp;value, rec_buf, sizeof(value));</div>
<div class="sbs-row sbs-ctx">                col_str = std::to_string(value);</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/execution_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -172,7 +172,7 @@</div>
<div class="sbs-row sbs-ctx">            std::string col_str;</div>
<div class="sbs-row sbs-ctx">            // 投影后的数值字段可能不在自然对齐的位置，使用 memcpy 安全读出数值。</div>
<div class="sbs-row sbs-ctx">            char *rec_buf = Tuple-&gt;data + col.offset;</div>
<div class="sbs-row sbs-add">            if (is_int32_type(col.type)) {</div>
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
<div class="sbs-hunk">@@ -22,6 +22,8 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">inline int ix_compare(const char *a, const char *b, ColType type, int col_len) {</div>
<div class="sbs-row sbs-ctx">    switch (type) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        case TYPE_INT: {</div>
<div class="sbs-row sbs-ctx">            int ia = *(int *)a;</div>
<div class="sbs-row sbs-ctx">            int ib = *(int *)b;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/index/ix_index_handle.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -22,6 +22,8 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">inline int ix_compare(const char *a, const char *b, ColType type, int col_len) {</div>
<div class="sbs-row sbs-ctx">    switch (type) {</div>
<div class="sbs-row sbs-add">        case TYPE_TINYINT:</div>
<div class="sbs-row sbs-add">        case TYPE_SMALLINT:</div>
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
<div class="sbs-hunk">@@ -44,6 +44,8 @@</div>
<div class="sbs-row sbs-ctx">    static std::string type2str(SvType type) {</div>
<div class="sbs-row sbs-ctx">        static std::map&lt;SvType, std::string&gt; m{</div>
<div class="sbs-row sbs-ctx">                {SV_TYPE_INT,    "INT"},</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">                {SV_TYPE_FLOAT,  "FLOAT"},</div>
<div class="sbs-row sbs-ctx">                {SV_TYPE_STRING, "STRING"},</div>
<div class="sbs-row sbs-ctx">                {SV_TYPE_BIGINT, "BIGINT"},</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/ast_printer.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -44,6 +44,8 @@</div>
<div class="sbs-row sbs-ctx">    static std::string type2str(SvType type) {</div>
<div class="sbs-row sbs-ctx">        static std::map&lt;SvType, std::string&gt; m{</div>
<div class="sbs-row sbs-ctx">                {SV_TYPE_INT,    "INT"},</div>
<div class="sbs-row sbs-add">                {SV_TYPE_TINYINT, "TINYINT"},</div>
<div class="sbs-row sbs-add">                {SV_TYPE_SMALLINT, "SMALLINT"},</div>
<div class="sbs-row sbs-ctx">                {SV_TYPE_FLOAT,  "FLOAT"},</div>
<div class="sbs-row sbs-ctx">                {SV_TYPE_STRING, "STRING"},</div>
<div class="sbs-row sbs-ctx">                {SV_TYPE_BIGINT, "BIGINT"},</div>
</div></div>
</div>
</div>

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table nums(id int, ti tinyint, si smallint);
insert into nums values(1, -128, -32768);
insert into nums values(2, 127, 32767);
select min(ti), max(si), sum(ti) from nums;
insert into nums values(3, 128, 0);
insert into nums values(3, 0, 32768);
```

**结果核对（output.txt 增量）**

```text
--- 第 4 条 ---
| MIN(ti) | MAX(si) | SUM(ti) |
| -128 | 32767 | -1 |
--- 第 5 条 ---
failure
--- 第 6 条 ---
failure
```

> **预期失败**：以上 `insert into nums values(3, 128, 0);`、`insert into nums values(3, 0, 32768);` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：37 FOREIGN KEY 外键约束](./37_FOREIGN_KEY_外键约束.md) | [下一篇：39 YEAR 与 TIMESTAMP 时间类型 →](./39_YEAR_与_TIMESTAMP_时间类型.md)
