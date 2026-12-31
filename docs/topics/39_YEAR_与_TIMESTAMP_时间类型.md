# 39 YEAR 与 TIMESTAMP 时间类型

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：38 TINYINT 与 SMALLINT 短整型](./38_TINYINT_与_SMALLINT_短整型.md) | [下一篇：40 SELECT 与 WHERE 算术表达式 →](./40_SELECT_与_WHERE_算术表达式.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 3 章 · 数据类型和约束 |
| 补丁编号与难度 | `49b.patch` （中频 · 中） |
| SQL 写法 | `col YEAR/col TIMESTAMP` |
| 同构变体 | DATE / TIME / DATETIME |
| 验收记录 | 7 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：窄整数列要求插入、更新和比较阶段执行相应的值域检查。
- **代码变更**：增加 TINYINT（[-128,127]）与 SMALLINT（[-32768,32767]）类型与越界校验。
- **实现范围**：已独立于基线实现并验收（与 49a 拆分）。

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
10. `src/execution/execution_manager.cpp`。分派新增 DDL/工具命令或调整结果输出。
11. `src/index/ix_index_handle.h`。配合本专题调整对应逻辑。
12. `src/parser/ast_printer.h`。配合本专题调整对应逻辑。

## 完整代码 Diff

### `src/parser/lex.l`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -104,6 +104,8 @@</div>
<div class="sbs-row sbs-ctx">"INT" { return INT; /* 整数列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"BIGINT" { return BIGINT; /* 64 位整数列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"DATETIME" { return DATETIME; /* 日期时间列类型。 */ }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">"CHAR" { return CHAR; /* 指定长度的字符列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"FLOAT" { return FLOAT; /* 浮点列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"INDEX" { return INDEX; /* 指定操作对象是索引。 */ }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -104,6 +104,8 @@</div>
<div class="sbs-row sbs-ctx">"INT" { return INT; /* 整数列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"BIGINT" { return BIGINT; /* 64 位整数列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"DATETIME" { return DATETIME; /* 日期时间列类型。 */ }</div>
<div class="sbs-row sbs-add">"YEAR" { return YEAR; }</div>
<div class="sbs-row sbs-add">"TIMESTAMP" { return TIMESTAMP; }</div>
<div class="sbs-row sbs-ctx">"CHAR" { return CHAR; /* 指定长度的字符列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"FLOAT" { return FLOAT; /* 浮点列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"INDEX" { return INDEX; /* 指定操作对象是索引。 */ }</div>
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
<div class="sbs-hunk">@@ -281,6 +282,8 @@</div>
<div class="sbs-row sbs-ctx">        // DATETIME 的列长度按 64 位整数计算。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;TypeLen&gt;(SV_TYPE_DATETIME, sizeof(std::int64_t));</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    |   CHAR '(' VALUE_INT ')'</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // $3 是 CHAR 括号内的长度。</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -32,6 +32,7 @@</div>
<div class="sbs-row sbs-ctx">// 声明关键字记号。Flex 的规则返回这里定义的编号。</div>
<div class="sbs-row sbs-ctx">%token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY</div>
<div class="sbs-row sbs-ctx">WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY</div>
<div class="sbs-row sbs-add">%token YEAR TIMESTAMP</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-ctx">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -281,6 +282,8 @@</div>
<div class="sbs-row sbs-ctx">        // DATETIME 的列长度按 64 位整数计算。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;TypeLen&gt;(SV_TYPE_DATETIME, sizeof(std::int64_t));</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    |   YEAR { $$ = std::make_shared&lt;TypeLen&gt;(SV_TYPE_YEAR, sizeof(int)); }</div>
<div class="sbs-row sbs-add">    |   TIMESTAMP { $$ = std::make_shared&lt;TypeLen&gt;(SV_TYPE_TIMESTAMP, sizeof(std::int64_t)); }</div>
<div class="sbs-row sbs-ctx">    |   CHAR '(' VALUE_INT ')'</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // $3 是 CHAR 括号内的长度。</div>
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
<div class="sbs-row sbs-add">    SV_TYPE_DATETIME, SV_TYPE_YEAR, SV_TYPE_TIMESTAMP  // 日期时间 DATETIME。</div>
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
<div class="sbs-hunk">@@ -46,12 +46,12 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">enum ColType {</div>
<div class="sbs-row sbs-ctx">    // 元数据保存枚举整数值，新增类型追加在末尾。</div>
<div class="sbs-row sbs-del">    TYPE_INT, TYPE_FLOAT, TYPE_STRING, TYPE_BIGINT, TYPE_DATETIME</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-del">inline bool is_integer_type(ColType type) {</div>
<div class="sbs-row sbs-del">    return type == TYPE_INT || type == TYPE_BIGINT;</div>
<div class="sbs-row sbs-del">}</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 将内部列类型转换成供命令输出和错误提示使用的名称。</div>
<div class="sbs-row sbs-ctx">inline std::string coltype2str(ColType type) {</div>
<div class="sbs-hunk">@@ -60,6 +60,8 @@</div>
<div class="sbs-row sbs-ctx">            {TYPE_FLOAT,  "FLOAT"},</div>
<div class="sbs-row sbs-ctx">            {TYPE_STRING, "STRING"},</div>
<div class="sbs-row sbs-ctx">            {TYPE_BIGINT, "BIGINT"},</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            {TYPE_DATETIME, "DATETIME"}</div>
<div class="sbs-row sbs-ctx">    };</div>
<div class="sbs-row sbs-ctx">    return m.at(type);</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/defs.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -46,12 +46,12 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">enum ColType {</div>
<div class="sbs-row sbs-ctx">    // 元数据保存枚举整数值，新增类型追加在末尾。</div>
<div class="sbs-row sbs-add">    TYPE_INT, TYPE_FLOAT, TYPE_STRING, TYPE_BIGINT, TYPE_DATETIME, TYPE_YEAR, TYPE_TIMESTAMP</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">inline bool is_int32_type(ColType type) { return type == TYPE_INT || type == TYPE_YEAR; }</div>
<div class="sbs-row sbs-add">inline bool is_integer_type(ColType type) { return is_int32_type(type) || type == TYPE_BIGINT; }</div>
<div class="sbs-row sbs-add">inline bool is_datetime_type(ColType type) { return type == TYPE_DATETIME || type == TYPE_TIMESTAMP; }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 将内部列类型转换成供命令输出和错误提示使用的名称。</div>
<div class="sbs-row sbs-ctx">inline std::string coltype2str(ColType type) {</div>
<div class="sbs-hunk">@@ -60,6 +60,8 @@</div>
<div class="sbs-row sbs-ctx">            {TYPE_FLOAT,  "FLOAT"},</div>
<div class="sbs-row sbs-ctx">            {TYPE_STRING, "STRING"},</div>
<div class="sbs-row sbs-ctx">            {TYPE_BIGINT, "BIGINT"},</div>
<div class="sbs-row sbs-add">            {TYPE_YEAR, "YEAR"},</div>
<div class="sbs-row sbs-add">            {TYPE_TIMESTAMP, "TIMESTAMP"},</div>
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
<div class="sbs-hunk">@@ -69,11 +69,16 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // INSERT 和 UPDATE 共用写入检查。普通整数字面量可无损扩宽到 BIGINT。</div>
<div class="sbs-row sbs-ctx">    void coerce_for_assignment(ColType column_type) {</div>
<div class="sbs-row sbs-del">        if (column_type == TYPE_BIGINT &amp;&amp; type == TYPE_INT) {</div>
<div class="sbs-row sbs-ctx">            set_bigint(int_val);</div>
<div class="sbs-row sbs-del">        } else if (column_type == TYPE_DATETIME &amp;&amp; type == TYPE_STRING) {</div>
<div class="sbs-row sbs-del">            datetime_val = parse_datetime(str_val);</div>
<div class="sbs-row sbs-del">            type = TYPE_DATETIME;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        if (type != column_type) {</div>
<div class="sbs-row sbs-ctx">            throw IncompatibleTypeError(coltype2str(column_type), coltype2str(type));</div>
<div class="sbs-hunk">@@ -84,13 +89,13 @@</div>
<div class="sbs-row sbs-ctx">    void init_raw(int len) {</div>
<div class="sbs-row sbs-ctx">        assert(raw == nullptr);</div>
<div class="sbs-row sbs-ctx">        raw = std::make_shared&lt;RmRecord&gt;(len);</div>
<div class="sbs-row sbs-del">        if (type == TYPE_INT) {</div>
<div class="sbs-row sbs-ctx">            assert(len == sizeof(int));</div>
<div class="sbs-row sbs-ctx">            *(int *)(raw-&gt;data) = int_val;</div>
<div class="sbs-row sbs-ctx">        } else if (type == TYPE_BIGINT) {</div>
<div class="sbs-row sbs-ctx">            assert(len == sizeof(bigint_val));</div>
<div class="sbs-row sbs-ctx">            std::memcpy(raw-&gt;data, &amp;bigint_val, sizeof(bigint_val));</div>
<div class="sbs-row sbs-del">        } else if (type == TYPE_DATETIME) {</div>
<div class="sbs-row sbs-ctx">            assert(len == sizeof(datetime_val));</div>
<div class="sbs-row sbs-ctx">            std::memcpy(raw-&gt;data, &amp;datetime_val, sizeof(datetime_val));</div>
<div class="sbs-row sbs-ctx">        } else if (type == TYPE_FLOAT) {</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/common/common.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -69,11 +69,16 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // INSERT 和 UPDATE 共用写入检查。普通整数字面量可无损扩宽到 BIGINT。</div>
<div class="sbs-row sbs-ctx">    void coerce_for_assignment(ColType column_type) {</div>
<div class="sbs-row sbs-add">        if (column_type == TYPE_BIGINT &amp;&amp; is_int32_type(type)) {</div>
<div class="sbs-row sbs-ctx">            set_bigint(int_val);</div>
<div class="sbs-row sbs-add">        } else if (column_type == TYPE_YEAR &amp;&amp; is_integer_type(type)) {</div>
<div class="sbs-row sbs-add">            const auto n = type == TYPE_BIGINT ? bigint_val : int_val;</div>
<div class="sbs-row sbs-add">            if (n != 0 &amp;&amp; (n &lt; 1901 || n &gt; 2155)) throw RMDBError("YEAR value out of range");</div>
<div class="sbs-row sbs-add">            int_val = static_cast&lt;int&gt;(n); type = TYPE_YEAR;</div>
<div class="sbs-row sbs-add">        } else if (is_datetime_type(column_type) &amp;&amp; is_datetime_type(type)) {</div>
<div class="sbs-row sbs-add">            type = column_type;</div>
<div class="sbs-row sbs-add">        } else if (is_datetime_type(column_type) &amp;&amp; type == TYPE_STRING) {</div>
<div class="sbs-row sbs-add">            datetime_val = parse_datetime(str_val); type = column_type;</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        if (type != column_type) {</div>
<div class="sbs-row sbs-ctx">            throw IncompatibleTypeError(coltype2str(column_type), coltype2str(type));</div>
<div class="sbs-hunk">@@ -84,13 +89,13 @@</div>
<div class="sbs-row sbs-ctx">    void init_raw(int len) {</div>
<div class="sbs-row sbs-ctx">        assert(raw == nullptr);</div>
<div class="sbs-row sbs-ctx">        raw = std::make_shared&lt;RmRecord&gt;(len);</div>
<div class="sbs-row sbs-add">        if (is_int32_type(type)) {</div>
<div class="sbs-row sbs-ctx">            assert(len == sizeof(int));</div>
<div class="sbs-row sbs-ctx">            *(int *)(raw-&gt;data) = int_val;</div>
<div class="sbs-row sbs-ctx">        } else if (type == TYPE_BIGINT) {</div>
<div class="sbs-row sbs-ctx">            assert(len == sizeof(bigint_val));</div>
<div class="sbs-row sbs-ctx">            std::memcpy(raw-&gt;data, &amp;bigint_val, sizeof(bigint_val));</div>
<div class="sbs-row sbs-add">        } else if (is_datetime_type(type)) {</div>
<div class="sbs-row sbs-ctx">            assert(len == sizeof(datetime_val));</div>
<div class="sbs-row sbs-ctx">            std::memcpy(raw-&gt;data, &amp;datetime_val, sizeof(datetime_val));</div>
<div class="sbs-row sbs-ctx">        } else if (type == TYPE_FLOAT) {</div>
</div></div>
</div>
</div>

### `src/analyze/analyze.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/analyze/analyze.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -197,7 +197,7 @@</div>
<div class="sbs-row sbs-ctx">        ColType rhs_type;</div>
<div class="sbs-row sbs-ctx">        if (cond.is_rhs_val) {</div>
<div class="sbs-row sbs-ctx">            // 带引号的日期字面量保留字符串形式，直到知道目标列是 DATETIME。</div>
<div class="sbs-row sbs-del">            if ((lhs_type == TYPE_DATETIME &amp;&amp; cond.rhs_val.type == TYPE_STRING) ||</div>
<div class="sbs-row sbs-ctx">                (lhs_type == TYPE_BIGINT &amp;&amp; cond.rhs_val.type == TYPE_INT)) {</div>
<div class="sbs-row sbs-ctx">                cond.rhs_val.coerce_for_assignment(lhs_type);</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-hunk">@@ -212,7 +212,8 @@</div>
<div class="sbs-row sbs-ctx">            (is_integer_type(lhs_type) &amp;&amp; is_integer_type(rhs_type)) ||</div>
<div class="sbs-row sbs-ctx">            (lhs_type == TYPE_INT &amp;&amp; rhs_type == TYPE_FLOAT) ||</div>
<div class="sbs-row sbs-ctx">            (lhs_type == TYPE_FLOAT &amp;&amp; rhs_type == TYPE_INT);</div>
<div class="sbs-row sbs-del">        if (lhs_type != rhs_type &amp;&amp; !mixed_numeric) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            throw IncompatibleTypeError(coltype2str(lhs_type), coltype2str(rhs_type));</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        if (cond.is_rhs_val) {</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/analyze/analyze.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -197,7 +197,7 @@</div>
<div class="sbs-row sbs-ctx">        ColType rhs_type;</div>
<div class="sbs-row sbs-ctx">        if (cond.is_rhs_val) {</div>
<div class="sbs-row sbs-ctx">            // 带引号的日期字面量保留字符串形式，直到知道目标列是 DATETIME。</div>
<div class="sbs-row sbs-add">            if ((is_datetime_type(lhs_type ) &amp;&amp; cond.rhs_val.type == TYPE_STRING) ||</div>
<div class="sbs-row sbs-ctx">                (lhs_type == TYPE_BIGINT &amp;&amp; cond.rhs_val.type == TYPE_INT)) {</div>
<div class="sbs-row sbs-ctx">                cond.rhs_val.coerce_for_assignment(lhs_type);</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-hunk">@@ -212,7 +212,8 @@</div>
<div class="sbs-row sbs-ctx">            (is_integer_type(lhs_type) &amp;&amp; is_integer_type(rhs_type)) ||</div>
<div class="sbs-row sbs-ctx">            (lhs_type == TYPE_INT &amp;&amp; rhs_type == TYPE_FLOAT) ||</div>
<div class="sbs-row sbs-ctx">            (lhs_type == TYPE_FLOAT &amp;&amp; rhs_type == TYPE_INT);</div>
<div class="sbs-row sbs-add">        const bool compat_dt = is_datetime_type(lhs_type) &amp;&amp; is_datetime_type(rhs_type);</div>
<div class="sbs-row sbs-add">        if (lhs_type != rhs_type &amp;&amp; !mixed_numeric &amp;&amp; !compat_dt) {</div>
<div class="sbs-row sbs-ctx">            throw IncompatibleTypeError(coltype2str(lhs_type), coltype2str(rhs_type));</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        if (cond.is_rhs_val) {</div>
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
<div class="sbs-row sbs-add">            {ast::SV_TYPE_DATETIME, TYPE_DATETIME}, {ast::SV_TYPE_YEAR, TYPE_YEAR}, {ast::SV_TYPE_TIMESTAMP, TYPE_TIMESTAMP}};</div>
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
<div class="sbs-hunk">@@ -125,7 +125,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 记录按列长连续排列，字段地址可能未对齐。</div>
<div class="sbs-row sbs-ctx">    static std::int64_t integer_at(const char* data, ColType type) {</div>
<div class="sbs-row sbs-del">        if (type == TYPE_BIGINT || type == TYPE_DATETIME) {</div>
<div class="sbs-row sbs-ctx">            std::int64_t value;</div>
<div class="sbs-row sbs-ctx">            std::memcpy(&amp;value, data, sizeof(value));</div>
<div class="sbs-row sbs-ctx">            return value;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/executor_abstract.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -95,7 +95,7 @@</div>
<div class="sbs-row sbs-ctx">                if (!compare(string_at(lhs_data, lhs.len), string_at(rhs_data, rhs_len), condition.op)) {</div>
<div class="sbs-row sbs-ctx">                    return false;</div>
<div class="sbs-row sbs-ctx">                }</div>
<div class="sbs-row sbs-add">            } else if (is_datetime_type(lhs.type) ||</div>
<div class="sbs-row sbs-ctx">                       (is_integer_type(lhs.type) &amp;&amp; is_integer_type(rhs_type))) {</div>
<div class="sbs-row sbs-ctx">                // double 无法区分所有相邻的 64 位整数，整型条件统一用 int64_t 比较。</div>
<div class="sbs-row sbs-ctx">                if (!compare(integer_at(lhs_data, lhs.type), integer_at(rhs_data, rhs_type), condition.op)) {</div>
<div class="sbs-hunk">@@ -125,7 +125,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 记录按列长连续排列，字段地址可能未对齐。</div>
<div class="sbs-row sbs-ctx">    static std::int64_t integer_at(const char* data, ColType type) {</div>
<div class="sbs-row sbs-add">        if (type == TYPE_BIGINT || is_datetime_type(type)) {</div>
<div class="sbs-row sbs-ctx">            std::int64_t value;</div>
<div class="sbs-row sbs-ctx">            std::memcpy(&amp;value, data, sizeof(value));</div>
<div class="sbs-row sbs-ctx">            return value;</div>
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
<div class="sbs-hunk">@@ -39,6 +40,7 @@</div>
<div class="sbs-row sbs-ctx">                break;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            case TYPE_BIGINT:</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            case TYPE_DATETIME: {</div>
<div class="sbs-row sbs-ctx">                const std::int64_t value = maximum ? INT64_MAX : INT64_MIN;</div>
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
<div class="sbs-row sbs-add">            case TYPE_YEAR:</div>
<div class="sbs-row sbs-ctx">            case TYPE_INT: {</div>
<div class="sbs-row sbs-ctx">                const int value = maximum ? std::numeric_limits&lt;int&gt;::max() : std::numeric_limits&lt;int&gt;::min();</div>
<div class="sbs-row sbs-ctx">                std::memcpy(dest, &amp;value, sizeof(value));</div>
<div class="sbs-hunk">@@ -39,6 +40,7 @@</div>
<div class="sbs-row sbs-ctx">                break;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            case TYPE_BIGINT:</div>
<div class="sbs-row sbs-add">            case TYPE_TIMESTAMP:</div>
<div class="sbs-row sbs-ctx">            case TYPE_DATETIME: {</div>
<div class="sbs-row sbs-ctx">                const std::int64_t value = maximum ? INT64_MAX : INT64_MIN;</div>
<div class="sbs-row sbs-ctx">                std::memcpy(dest, &amp;value, sizeof(value));</div>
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
<div class="sbs-hunk">@@ -180,7 +180,7 @@</div>
<div class="sbs-row sbs-ctx">                std::int64_t value;</div>
<div class="sbs-row sbs-ctx">                std::memcpy(&amp;value, rec_buf, sizeof(value));</div>
<div class="sbs-row sbs-ctx">                col_str = std::to_string(value);</div>
<div class="sbs-row sbs-del">            } else if (col.type == TYPE_DATETIME) {</div>
<div class="sbs-row sbs-ctx">                std::int64_t value;</div>
<div class="sbs-row sbs-ctx">                std::memcpy(&amp;value, rec_buf, sizeof(value));</div>
<div class="sbs-row sbs-ctx">                col_str = format_datetime(value);</div>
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
<div class="sbs-hunk">@@ -180,7 +180,7 @@</div>
<div class="sbs-row sbs-ctx">                std::int64_t value;</div>
<div class="sbs-row sbs-ctx">                std::memcpy(&amp;value, rec_buf, sizeof(value));</div>
<div class="sbs-row sbs-ctx">                col_str = std::to_string(value);</div>
<div class="sbs-row sbs-add">            } else if (is_datetime_type(col.type)) {</div>
<div class="sbs-row sbs-ctx">                std::int64_t value;</div>
<div class="sbs-row sbs-ctx">                std::memcpy(&amp;value, rec_buf, sizeof(value));</div>
<div class="sbs-row sbs-ctx">                col_str = format_datetime(value);</div>
</div></div>
</div>
</div>

### `src/index/ix_index_handle.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/index/ix_index_handle.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -22,12 +22,14 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">inline int ix_compare(const char *a, const char *b, ColType type, int col_len) {</div>
<div class="sbs-row sbs-ctx">    switch (type) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        case TYPE_INT: {</div>
<div class="sbs-row sbs-ctx">            int ia = *(int *)a;</div>
<div class="sbs-row sbs-ctx">            int ib = *(int *)b;</div>
<div class="sbs-row sbs-ctx">            return (ia &lt; ib) ? -1 : ((ia &gt; ib) ? 1 : 0);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        case TYPE_BIGINT:</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        case TYPE_DATETIME: {</div>
<div class="sbs-row sbs-ctx">            // 组合索引中的键可能未对齐，按有符号数值而非字节顺序比较。</div>
<div class="sbs-row sbs-ctx">            std::int64_t lhs;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/index/ix_index_handle.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -22,12 +22,14 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">inline int ix_compare(const char *a, const char *b, ColType type, int col_len) {</div>
<div class="sbs-row sbs-ctx">    switch (type) {</div>
<div class="sbs-row sbs-add">        case TYPE_YEAR:</div>
<div class="sbs-row sbs-ctx">        case TYPE_INT: {</div>
<div class="sbs-row sbs-ctx">            int ia = *(int *)a;</div>
<div class="sbs-row sbs-ctx">            int ib = *(int *)b;</div>
<div class="sbs-row sbs-ctx">            return (ia &lt; ib) ? -1 : ((ia &gt; ib) ? 1 : 0);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        case TYPE_BIGINT:</div>
<div class="sbs-row sbs-add">        case TYPE_TIMESTAMP:</div>
<div class="sbs-row sbs-ctx">        case TYPE_DATETIME: {</div>
<div class="sbs-row sbs-ctx">            // 组合索引中的键可能未对齐，按有符号数值而非字节顺序比较。</div>
<div class="sbs-row sbs-ctx">            std::int64_t lhs;</div>
</div></div>
</div>
</div>

### `src/parser/ast_printer.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/ast_printer.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -48,6 +48,8 @@</div>
<div class="sbs-row sbs-ctx">                {SV_TYPE_STRING, "STRING"},</div>
<div class="sbs-row sbs-ctx">                {SV_TYPE_BIGINT, "BIGINT"},</div>
<div class="sbs-row sbs-ctx">                {SV_TYPE_DATETIME, "DATETIME"},</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        };</div>
<div class="sbs-row sbs-ctx">        return m.at(type);</div>
<div class="sbs-row sbs-ctx">    }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/ast_printer.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -48,6 +48,8 @@</div>
<div class="sbs-row sbs-ctx">                {SV_TYPE_STRING, "STRING"},</div>
<div class="sbs-row sbs-ctx">                {SV_TYPE_BIGINT, "BIGINT"},</div>
<div class="sbs-row sbs-ctx">                {SV_TYPE_DATETIME, "DATETIME"},</div>
<div class="sbs-row sbs-add">                {SV_TYPE_YEAR, "YEAR"},</div>
<div class="sbs-row sbs-add">                {SV_TYPE_TIMESTAMP, "TIMESTAMP"},</div>
<div class="sbs-row sbs-ctx">        };</div>
<div class="sbs-row sbs-ctx">        return m.at(type);</div>
<div class="sbs-row sbs-ctx">    }</div>
</div></div>
</div>
</div>

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table ts(id int, yr year, t timestamp);
insert into ts values(1, 2024, '2024-02-29 09:01:02');
insert into ts values(2, 0, '2023-12-31 23:59:59');
create index ts(t);
select id, yr, t from ts where t >= '2024-01-01 00:00:00';
insert into ts values(3, 1900, '2024-02-01 00:00:00');
insert into ts values(3, 2024, '2023-02-29 00:00:00');
```

**结果核对（output.txt 增量）**

```text
--- 第 5 条 ---
| id | yr | t |
| 1 | 2024 | 2024-02-29 09:01:02 |
--- 第 6 条 ---
failure
--- 第 7 条 ---
failure
```

> **预期失败**：以上 `insert into ts values(3, 1900, '2024-02-01 00:00:00');`、`insert into ts values(3, 2024, '2023-02-29 00:00:00');` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：38 TINYINT 与 SMALLINT 短整型](./38_TINYINT_与_SMALLINT_短整型.md) | [下一篇：40 SELECT 与 WHERE 算术表达式 →](./40_SELECT_与_WHERE_算术表达式.md)
