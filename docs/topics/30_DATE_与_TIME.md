# 30 DATE 与 TIME

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：29 DOUBLE 类型](./29_DOUBLE_类型.md) | [下一篇：31 NOT NULL 非空约束 →](./31_NOT_NULL_非空约束.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 3 章 · 数据类型和约束 |
| 补丁编号与难度 | `20.patch` （高频 · 中） |
| SQL 写法 | `col DATE/col TIME` |
| 同构变体 | YEAR / TIMESTAMP |
| 验收记录 | 5 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：现有 DATETIME 校验和比较覆盖日历与时分秒。
- **代码变更**：分别补固定时间或固定日期，内部按可比较的整数编码，输出截取对应部分。

## 代码文件修改顺序

1. `src/parser/lex.l`。识别 `DATE` 和 `TIME` 声明所需的类型记号。
2. `src/parser/yacc.y`。把两种声明解析为独立类型，并将物理宽度设为 64 位。
3. `src/parser/ast.h`。为日期和时间增加语法类型枚举，供建表规划区分。
4. `src/parser/ast_printer.h`。登记两种语法类型的名称，使解析树能显示对应声明。
5. `src/defs.h`。登记运行时类型及名称，并用统一判断归类日期、时间和 DATETIME。
6. `src/common/common.h`。为 DATE 补零点、为 TIME 补固定日期，复用 DATETIME 的校验与整数编码。
7. `src/analyze/analyze.cpp`。按左侧日期或时间列的类型转换字符串右值，使比较使用同类编码。
8. `src/optimizer/planner.h`。把两种语法类型分别映射为同名存储类型，便于读取时按声明格式化。
9. `src/execution/execution_manager.cpp`。按内部时间编码还原文本，再截取日期或时间部分作为结果。
10. `src/execution/executor_abstract.h`。把两种类型接入已有的 64 位时间值比较路径。
11. `src/execution/executor_index_scan.h`。为日期和时间索引字段沿用 64 位时间值的扫描边界。
12. `src/index/ix_index_handle.h`。按与记录比较一致的 64 位编码排列日期和时间索引键。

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
<div class="sbs-row sbs-add">"DATE" { return DATE; }</div>
<div class="sbs-row sbs-add">"TIME" { return TIME; }</div>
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
<div class="sbs-row sbs-add">%token DATE TIME</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-ctx">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -281,6 +282,8 @@</div>
<div class="sbs-row sbs-ctx">        // DATETIME 的列长度按 64 位整数计算。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;TypeLen&gt;(SV_TYPE_DATETIME, sizeof(std::int64_t));</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    |   DATE { $$ = std::make_shared&lt;TypeLen&gt;(SV_TYPE_DATE, sizeof(std::int64_t)); }</div>
<div class="sbs-row sbs-add">    |   TIME { $$ = std::make_shared&lt;TypeLen&gt;(SV_TYPE_TIME, sizeof(std::int64_t)); }</div>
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
<div class="sbs-row sbs-add">    SV_TYPE_DATETIME, SV_TYPE_DATE, SV_TYPE_TIME  // 日期时间 DATETIME。</div>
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
<div class="sbs-hunk">@@ -46,11 +46,14 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">enum ColType {</div>
<div class="sbs-row sbs-ctx">    // 元数据保存枚举整数值，新增类型追加在末尾。</div>
<div class="sbs-row sbs-del">    TYPE_INT, TYPE_FLOAT, TYPE_STRING, TYPE_BIGINT, TYPE_DATETIME</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">inline bool is_integer_type(ColType type) {</div>
<div class="sbs-row sbs-ctx">    return type == TYPE_INT || type == TYPE_BIGINT;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">}</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 将内部列类型转换成供命令输出和错误提示使用的名称。</div>
<div class="sbs-hunk">@@ -60,6 +63,8 @@</div>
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
<div class="sbs-hunk">@@ -46,11 +46,14 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">enum ColType {</div>
<div class="sbs-row sbs-ctx">    // 元数据保存枚举整数值，新增类型追加在末尾。</div>
<div class="sbs-row sbs-add">    TYPE_INT, TYPE_FLOAT, TYPE_STRING, TYPE_BIGINT, TYPE_DATETIME, TYPE_DATE, TYPE_TIME</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">inline bool is_integer_type(ColType type) {</div>
<div class="sbs-row sbs-ctx">    return type == TYPE_INT || type == TYPE_BIGINT;</div>
<div class="sbs-row sbs-add">}</div>
<div class="sbs-row sbs-add">inline bool is_temporal_type(ColType type) {</div>
<div class="sbs-row sbs-add">    return type == TYPE_DATETIME || type == TYPE_DATE || type == TYPE_TIME;</div>
<div class="sbs-row sbs-ctx">}</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 将内部列类型转换成供命令输出和错误提示使用的名称。</div>
<div class="sbs-hunk">@@ -60,6 +63,8 @@</div>
<div class="sbs-row sbs-ctx">            {TYPE_FLOAT,  "FLOAT"},</div>
<div class="sbs-row sbs-ctx">            {TYPE_STRING, "STRING"},</div>
<div class="sbs-row sbs-ctx">            {TYPE_BIGINT, "BIGINT"},</div>
<div class="sbs-row sbs-add">            {TYPE_DATE, "DATE"},</div>
<div class="sbs-row sbs-add">            {TYPE_TIME, "TIME"},</div>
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
<div class="sbs-hunk">@@ -71,9 +71,11 @@</div>
<div class="sbs-row sbs-ctx">    void coerce_for_assignment(ColType column_type) {</div>
<div class="sbs-row sbs-ctx">        if (column_type == TYPE_BIGINT &amp;&amp; type == TYPE_INT) {</div>
<div class="sbs-row sbs-ctx">            set_bigint(int_val);</div>
<div class="sbs-row sbs-del">        } else if (column_type == TYPE_DATETIME &amp;&amp; type == TYPE_STRING) {</div>
<div class="sbs-row sbs-del">            datetime_val = parse_datetime(str_val);</div>
<div class="sbs-row sbs-del">            type = TYPE_DATETIME;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        if (type != column_type) {</div>
<div class="sbs-row sbs-ctx">            throw IncompatibleTypeError(coltype2str(column_type), coltype2str(type));</div>
<div class="sbs-hunk">@@ -90,7 +92,7 @@</div>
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
<div class="sbs-hunk">@@ -71,9 +71,11 @@</div>
<div class="sbs-row sbs-ctx">    void coerce_for_assignment(ColType column_type) {</div>
<div class="sbs-row sbs-ctx">        if (column_type == TYPE_BIGINT &amp;&amp; type == TYPE_INT) {</div>
<div class="sbs-row sbs-ctx">            set_bigint(int_val);</div>
<div class="sbs-row sbs-add">        } else if (is_temporal_type(column_type) &amp;&amp; type == TYPE_STRING) {</div>
<div class="sbs-row sbs-add">            if (column_type == TYPE_DATE) datetime_val = parse_datetime(str_val + " 00:00:00");</div>
<div class="sbs-row sbs-add">            else if (column_type == TYPE_TIME) datetime_val = parse_datetime("2000-01-01 " + str_val);</div>
<div class="sbs-row sbs-add">            else datetime_val = parse_datetime(str_val);</div>
<div class="sbs-row sbs-add">            type = column_type;</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        if (type != column_type) {</div>
<div class="sbs-row sbs-ctx">            throw IncompatibleTypeError(coltype2str(column_type), coltype2str(type));</div>
<div class="sbs-hunk">@@ -90,7 +92,7 @@</div>
<div class="sbs-row sbs-ctx">        } else if (type == TYPE_BIGINT) {</div>
<div class="sbs-row sbs-ctx">            assert(len == sizeof(bigint_val));</div>
<div class="sbs-row sbs-ctx">            std::memcpy(raw-&gt;data, &amp;bigint_val, sizeof(bigint_val));</div>
<div class="sbs-row sbs-add">        } else if (is_temporal_type(type)) {</div>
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
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/analyze/analyze.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -197,7 +197,7 @@</div>
<div class="sbs-row sbs-ctx">        ColType rhs_type;</div>
<div class="sbs-row sbs-ctx">        if (cond.is_rhs_val) {</div>
<div class="sbs-row sbs-ctx">            // 带引号的日期字面量保留字符串形式，直到知道目标列是 DATETIME。</div>
<div class="sbs-row sbs-add">            if ((is_temporal_type(lhs_type ) &amp;&amp; cond.rhs_val.type == TYPE_STRING) ||</div>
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
<div class="sbs-row sbs-add">            {ast::SV_TYPE_DATETIME, TYPE_DATETIME}, {ast::SV_TYPE_DATE, TYPE_DATE}, {ast::SV_TYPE_TIME, TYPE_TIME}};</div>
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
<div class="sbs-row sbs-add">            } else if (is_temporal_type(lhs.type) ||</div>
<div class="sbs-row sbs-ctx">                       (is_integer_type(lhs.type) &amp;&amp; is_integer_type(rhs_type))) {</div>
<div class="sbs-row sbs-ctx">                // double 无法区分所有相邻的 64 位整数，整型条件统一用 int64_t 比较。</div>
<div class="sbs-row sbs-ctx">                if (!compare(integer_at(lhs_data, lhs.type), integer_at(rhs_data, rhs_type), condition.op)) {</div>
<div class="sbs-hunk">@@ -125,7 +125,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 记录按列长连续排列，字段地址可能未对齐。</div>
<div class="sbs-row sbs-ctx">    static std::int64_t integer_at(const char* data, ColType type) {</div>
<div class="sbs-row sbs-add">        if (type == TYPE_BIGINT || is_temporal_type(type)) {</div>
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
<div class="sbs-hunk">@@ -39,6 +39,8 @@</div>
<div class="sbs-row sbs-ctx">                break;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            case TYPE_BIGINT:</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            case TYPE_DATETIME: {</div>
<div class="sbs-row sbs-ctx">                const std::int64_t value = maximum ? INT64_MAX : INT64_MIN;</div>
<div class="sbs-row sbs-ctx">                std::memcpy(dest, &amp;value, sizeof(value));</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/executor_index_scan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -39,6 +39,8 @@</div>
<div class="sbs-row sbs-ctx">                break;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            case TYPE_BIGINT:</div>
<div class="sbs-row sbs-add">            case TYPE_DATE:</div>
<div class="sbs-row sbs-add">            case TYPE_TIME:</div>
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
<div class="sbs-hunk">@@ -180,10 +180,12 @@</div>
<div class="sbs-row sbs-ctx">                std::int64_t value;</div>
<div class="sbs-row sbs-ctx">                std::memcpy(&amp;value, rec_buf, sizeof(value));</div>
<div class="sbs-row sbs-ctx">                col_str = std::to_string(value);</div>
<div class="sbs-row sbs-del">            } else if (col.type == TYPE_DATETIME) {</div>
<div class="sbs-row sbs-ctx">                std::int64_t value;</div>
<div class="sbs-row sbs-ctx">                std::memcpy(&amp;value, rec_buf, sizeof(value));</div>
<div class="sbs-row sbs-ctx">                col_str = format_datetime(value);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            } else if (col.type == TYPE_FLOAT) {</div>
<div class="sbs-row sbs-ctx">                float value;</div>
<div class="sbs-row sbs-ctx">                std::memcpy(&amp;value, rec_buf, sizeof(value));</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/execution_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -180,10 +180,12 @@</div>
<div class="sbs-row sbs-ctx">                std::int64_t value;</div>
<div class="sbs-row sbs-ctx">                std::memcpy(&amp;value, rec_buf, sizeof(value));</div>
<div class="sbs-row sbs-ctx">                col_str = std::to_string(value);</div>
<div class="sbs-row sbs-add">            } else if (is_temporal_type(col.type)) {</div>
<div class="sbs-row sbs-ctx">                std::int64_t value;</div>
<div class="sbs-row sbs-ctx">                std::memcpy(&amp;value, rec_buf, sizeof(value));</div>
<div class="sbs-row sbs-ctx">                col_str = format_datetime(value);</div>
<div class="sbs-row sbs-add">                if (col.type == TYPE_DATE) col_str.resize(10);</div>
<div class="sbs-row sbs-add">                if (col.type == TYPE_TIME) col_str = col_str.substr(11);</div>
<div class="sbs-row sbs-ctx">            } else if (col.type == TYPE_FLOAT) {</div>
<div class="sbs-row sbs-ctx">                float value;</div>
<div class="sbs-row sbs-ctx">                std::memcpy(&amp;value, rec_buf, sizeof(value));</div>
</div></div>
</div>
</div>

### `src/index/ix_index_handle.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/index/ix_index_handle.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -28,6 +28,8 @@</div>
<div class="sbs-row sbs-ctx">            return (ia &lt; ib) ? -1 : ((ia &gt; ib) ? 1 : 0);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        case TYPE_BIGINT:</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        case TYPE_DATETIME: {</div>
<div class="sbs-row sbs-ctx">            // 组合索引中的键可能未对齐，按有符号数值而非字节顺序比较。</div>
<div class="sbs-row sbs-ctx">            std::int64_t lhs;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/index/ix_index_handle.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -28,6 +28,8 @@</div>
<div class="sbs-row sbs-ctx">            return (ia &lt; ib) ? -1 : ((ia &gt; ib) ? 1 : 0);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        case TYPE_BIGINT:</div>
<div class="sbs-row sbs-add">        case TYPE_DATE:</div>
<div class="sbs-row sbs-add">        case TYPE_TIME:</div>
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
<div class="sbs-row sbs-add">                {SV_TYPE_DATE, "DATE"},</div>
<div class="sbs-row sbs-add">                {SV_TYPE_TIME, "TIME"},</div>
<div class="sbs-row sbs-ctx">        };</div>
<div class="sbs-row sbs-ctx">        return m.at(type);</div>
<div class="sbs-row sbs-ctx">    }</div>
</div></div>
</div>
</div>

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table ev(id int, d date, tm time);
insert into ev values(1, '2024-02-29', '09:01:02');
insert into ev values(2, '2023-12-31', '23:59:59');
select id, d, tm from ev where d >= '2024-01-01';
insert into ev values(3, '2023-02-29', '00:00:00');
```

**结果核对（output.txt 增量）**

```text
--- 第 4 条 ---
| id | d | tm |
| 1 | 2024-02-29 | 09:01:02 |
--- 第 5 条 ---
failure
```

> **预期失败**：以上 `insert into ev values(3, '2023-02-29', '00:00:00');` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：29 DOUBLE 类型](./29_DOUBLE_类型.md) | [下一篇：31 NOT NULL 非空约束 →](./31_NOT_NULL_非空约束.md)
