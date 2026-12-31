# 29 DOUBLE 类型

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：28 BOOL 与 BOOLEAN](./28_BOOL_与_BOOLEAN.md) | [下一篇：30 DATE 与 TIME →](./30_DATE_与_TIME.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 3 章 · 数据类型和约束 |
| 补丁编号与难度 | `25.patch` （高频 · 易） |
| SQL 写法 | `col DOUBLE` |
| 同构变体 | TINYINT / SMALLINT |
| 验收记录 | 5 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：双精度列需要从字面量解析到输出都保留精度。
- **代码变更**：增加新存储类型并贯通比较、索引、去重、聚合与结果打印。

## 代码文件修改顺序

1. `src/parser/lex.l`。识别 `DOUBLE`，并按双精度读取小数字面量，避免解析阶段先丢失精度。
2. `src/parser/yacc.y`。把 DOUBLE 声明解析为双精度列，保留该列的物理宽度。
3. `src/parser/ast.h`。添加 DOUBLE 的语法类型，并以双精度保存浮点字面量及其解析语义值。
4. `src/parser/ast_printer.h`。为 DOUBLE 增加类型显示名称，便于调试语法树。
5. `src/defs.h`。登记运行时 DOUBLE 类型及其名称，使元数据和类型报错能够表达它。
6. `src/common/common.h`。在运行时值中保留双精度副本，支持数值赋值转换及双精度记录编码。
7. `src/analyze/analyze.cpp`。按 DOUBLE 列要求绑定数值条件，并容许受支持的混合数值列比较。
8. `src/optimizer/planner.h`。将语法类型 DOUBLE 映射为运行时的双精度存储类型。
9. `src/execution/execution_manager.cpp`。按双精度记录宽度解码字段并格式化 SELECT 输出。
10. `src/execution/executor_abstract.h`。补齐 DOUBLE 的数值读取与比较，使条件执行能处理双精度操作数。
11. `src/execution/executor_aggregate.h`。按实际数值类型读取聚合输入，并为双精度结果生成对应宽度的记录。
12. `src/execution/executor_index_scan.h`。按双精度类型构造无界扫描所需的上下界键值。
13. `src/execution/executor_projection.h`。处理 DOUBLE 去重键，并将正负零归入相同的键。
14. `src/index/ix_index_handle.h`。按双精度数值比较索引键，使索引排序支持 DOUBLE 列。

## 完整代码 Diff

### `src/parser/lex.l`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -106,6 +106,7 @@</div>
<div class="sbs-row sbs-ctx">"DATETIME" { return DATETIME; /* 日期时间列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"CHAR" { return CHAR; /* 指定长度的字符列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"FLOAT" { return FLOAT; /* 浮点列类型。 */ }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">"INDEX" { return INDEX; /* 指定操作对象是索引。 */ }</div>
<div class="sbs-row sbs-ctx">"AND" { return AND; /* 连接多个比较条件。 */ }</div>
<div class="sbs-row sbs-ctx">"JOIN" {return JOIN; /* 引入另一张参与查询的表。 */}</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -106,6 +106,7 @@</div>
<div class="sbs-row sbs-ctx">"DATETIME" { return DATETIME; /* 日期时间列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"CHAR" { return CHAR; /* 指定长度的字符列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"FLOAT" { return FLOAT; /* 浮点列类型。 */ }</div>
<div class="sbs-row sbs-add">"DOUBLE" { return DOUBLE; }</div>
<div class="sbs-row sbs-ctx">"INDEX" { return INDEX; /* 指定操作对象是索引。 */ }</div>
<div class="sbs-row sbs-ctx">"AND" { return AND; /* 连接多个比较条件。 */ }</div>
<div class="sbs-row sbs-ctx">"JOIN" {return JOIN; /* 引入另一张参与查询的表。 */}</div>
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
<div class="sbs-hunk">@@ -290,6 +291,7 @@</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;TypeLen&gt;(SV_TYPE_FLOAT, sizeof(float));</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 收集 INSERT 的 VALUES 括号内按逗号分隔的字面量。 */</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -32,6 +32,7 @@</div>
<div class="sbs-row sbs-ctx">// 声明关键字记号。Flex 的规则返回这里定义的编号。</div>
<div class="sbs-row sbs-ctx">%token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY</div>
<div class="sbs-row sbs-ctx">WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY</div>
<div class="sbs-row sbs-add">%token DOUBLE</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-ctx">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -290,6 +291,7 @@</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;TypeLen&gt;(SV_TYPE_FLOAT, sizeof(float));</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    |   DOUBLE { $$ = std::make_shared&lt;TypeLen&gt;(SV_TYPE_DOUBLE, sizeof(double)); }</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 收集 INSERT 的 VALUES 括号内按逗号分隔的字面量。 */</div>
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
<div class="sbs-hunk">@@ -183,10 +183,10 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 浮点数字面量节点。</div>
<div class="sbs-row sbs-ctx">struct FloatLit : public Value {</div>
<div class="sbs-row sbs-del">    float val;  // 转换后的单精度浮点值。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保存 SQL 中的浮点数字面量。</div>
<div class="sbs-row sbs-del">    FloatLit(float val_) : val(val_) {}</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 字符串字面量节点。</div>
<div class="sbs-hunk">@@ -325,7 +325,7 @@</div>
<div class="sbs-row sbs-ctx">struct SemValue {</div>
<div class="sbs-row sbs-ctx">    int sv_int;  // VALUE_INT 记号的整数值。</div>
<div class="sbs-row sbs-ctx">    std::optional&lt;std::int64_t&gt; sv_bigint;  // VALUE_BIGINT 记号的 64 位整数，无值表示越界。</div>
<div class="sbs-row sbs-del">    float sv_float;  // VALUE_FLOAT 记号的浮点值。</div>
<div class="sbs-row sbs-ctx">    std::string sv_str;  // 标识符和字符串字面量的文本，也用于表名、列名或别名。</div>
<div class="sbs-row sbs-ctx">    OrderByDir sv_orderby_dir;  // 可选的排序方向。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::string&gt; sv_strs;  // 表名列表或索引列名列表。</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -30,7 +30,7 @@</div>
<div class="sbs-row sbs-ctx">    SV_TYPE_FLOAT,  // 浮点数 FLOAT。</div>
<div class="sbs-row sbs-ctx">    SV_TYPE_STRING,  // 定长字符类型 CHAR。</div>
<div class="sbs-row sbs-ctx">    SV_TYPE_BIGINT,  // 64 位整数 BIGINT。</div>
<div class="sbs-row sbs-add">    SV_TYPE_DATETIME, SV_TYPE_DOUBLE  // 日期时间 DATETIME。</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// WHERE 比较条件使用的运算符。</div>
<div class="sbs-hunk">@@ -183,10 +183,10 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 浮点数字面量节点。</div>
<div class="sbs-row sbs-ctx">struct FloatLit : public Value {</div>
<div class="sbs-row sbs-add">    double val;  // 转换后的单精度浮点值。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保存 SQL 中的浮点数字面量。</div>
<div class="sbs-row sbs-add">    FloatLit(double val_) : val(val_) {}</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 字符串字面量节点。</div>
<div class="sbs-hunk">@@ -325,7 +325,7 @@</div>
<div class="sbs-row sbs-ctx">struct SemValue {</div>
<div class="sbs-row sbs-ctx">    int sv_int;  // VALUE_INT 记号的整数值。</div>
<div class="sbs-row sbs-ctx">    std::optional&lt;std::int64_t&gt; sv_bigint;  // VALUE_BIGINT 记号的 64 位整数，无值表示越界。</div>
<div class="sbs-row sbs-add">    double sv_float;  // VALUE_FLOAT 记号的浮点值。</div>
<div class="sbs-row sbs-ctx">    std::string sv_str;  // 标识符和字符串字面量的文本，也用于表名、列名或别名。</div>
<div class="sbs-row sbs-ctx">    OrderByDir sv_orderby_dir;  // 可选的排序方向。</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::string&gt; sv_strs;  // 表名列表或索引列名列表。</div>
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
<div class="sbs-hunk">@@ -58,6 +58,7 @@</div>
<div class="sbs-row sbs-ctx">    std::map&lt;ColType, std::string&gt; m = {</div>
<div class="sbs-row sbs-ctx">            {TYPE_INT,    "INT"},</div>
<div class="sbs-row sbs-ctx">            {TYPE_FLOAT,  "FLOAT"},</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            {TYPE_STRING, "STRING"},</div>
<div class="sbs-row sbs-ctx">            {TYPE_BIGINT, "BIGINT"},</div>
<div class="sbs-row sbs-ctx">            {TYPE_DATETIME, "DATETIME"}</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/defs.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -46,7 +46,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">enum ColType {</div>
<div class="sbs-row sbs-ctx">    // 元数据保存枚举整数值，新增类型追加在末尾。</div>
<div class="sbs-row sbs-add">    TYPE_INT, TYPE_FLOAT, TYPE_STRING, TYPE_BIGINT, TYPE_DATETIME, TYPE_DOUBLE</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">inline bool is_integer_type(ColType type) {</div>
<div class="sbs-hunk">@@ -58,6 +58,7 @@</div>
<div class="sbs-row sbs-ctx">    std::map&lt;ColType, std::string&gt; m = {</div>
<div class="sbs-row sbs-ctx">            {TYPE_INT,    "INT"},</div>
<div class="sbs-row sbs-ctx">            {TYPE_FLOAT,  "FLOAT"},</div>
<div class="sbs-row sbs-add">            {TYPE_DOUBLE, "DOUBLE"},</div>
<div class="sbs-row sbs-ctx">            {TYPE_STRING, "STRING"},</div>
<div class="sbs-row sbs-ctx">            {TYPE_BIGINT, "BIGINT"},</div>
<div class="sbs-row sbs-ctx">            {TYPE_DATETIME, "DATETIME"}</div>
</div></div>
</div>
</div>

### `src/common/common.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/common/common.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -56,9 +56,11 @@</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 将 Value 标记为 FLOAT，并保存浮点值。</div>
<div class="sbs-row sbs-del">    void set_float(float float_val_) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        type = TYPE_FLOAT;</div>
<div class="sbs-row sbs-del">        float_val = float_val_;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 将 Value 标记为字符串，并接收字符串内容。</div>
<div class="sbs-hunk">@@ -69,7 +71,11 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // INSERT 和 UPDATE 共用写入检查。普通整数字面量可无损扩宽到 BIGINT。</div>
<div class="sbs-row sbs-ctx">    void coerce_for_assignment(ColType column_type) {</div>
<div class="sbs-row sbs-del">        if (column_type == TYPE_BIGINT &amp;&amp; type == TYPE_INT) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            set_bigint(int_val);</div>
<div class="sbs-row sbs-ctx">        } else if (column_type == TYPE_DATETIME &amp;&amp; type == TYPE_STRING) {</div>
<div class="sbs-row sbs-ctx">            datetime_val = parse_datetime(str_val);</div>
<div class="sbs-hunk">@@ -93,6 +99,9 @@</div>
<div class="sbs-row sbs-ctx">        } else if (type == TYPE_DATETIME) {</div>
<div class="sbs-row sbs-ctx">            assert(len == sizeof(datetime_val));</div>
<div class="sbs-row sbs-ctx">            std::memcpy(raw-&gt;data, &amp;datetime_val, sizeof(datetime_val));</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        } else if (type == TYPE_FLOAT) {</div>
<div class="sbs-row sbs-ctx">            assert(len == sizeof(float));</div>
<div class="sbs-row sbs-ctx">            *(float *)(raw-&gt;data) = float_val;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/common/common.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -56,9 +56,11 @@</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 将 Value 标记为 FLOAT，并保存浮点值。</div>
<div class="sbs-row sbs-add">    double precise_real = 0;</div>
<div class="sbs-row sbs-add">    void set_float(double float_val_) {</div>
<div class="sbs-row sbs-ctx">        type = TYPE_FLOAT;</div>
<div class="sbs-row sbs-add">        precise_real = float_val_;</div>
<div class="sbs-row sbs-add">        float_val = static_cast&lt;float&gt;(float_val_);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 将 Value 标记为字符串，并接收字符串内容。</div>
<div class="sbs-hunk">@@ -69,7 +71,11 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // INSERT 和 UPDATE 共用写入检查。普通整数字面量可无损扩宽到 BIGINT。</div>
<div class="sbs-row sbs-ctx">    void coerce_for_assignment(ColType column_type) {</div>
<div class="sbs-row sbs-add">        if (column_type == TYPE_DOUBLE &amp;&amp; (type == TYPE_FLOAT || is_integer_type(type))) {</div>
<div class="sbs-row sbs-add">            if (type == TYPE_INT) precise_real = int_val;</div>
<div class="sbs-row sbs-add">            if (type == TYPE_BIGINT) precise_real = static_cast&lt;double&gt;(bigint_val);</div>
<div class="sbs-row sbs-add">            type = TYPE_DOUBLE;</div>
<div class="sbs-row sbs-add">        } else if (column_type == TYPE_BIGINT &amp;&amp; type == TYPE_INT) {</div>
<div class="sbs-row sbs-ctx">            set_bigint(int_val);</div>
<div class="sbs-row sbs-ctx">        } else if (column_type == TYPE_DATETIME &amp;&amp; type == TYPE_STRING) {</div>
<div class="sbs-row sbs-ctx">            datetime_val = parse_datetime(str_val);</div>
<div class="sbs-hunk">@@ -93,6 +99,9 @@</div>
<div class="sbs-row sbs-ctx">        } else if (type == TYPE_DATETIME) {</div>
<div class="sbs-row sbs-ctx">            assert(len == sizeof(datetime_val));</div>
<div class="sbs-row sbs-ctx">            std::memcpy(raw-&gt;data, &amp;datetime_val, sizeof(datetime_val));</div>
<div class="sbs-row sbs-add">        } else if (type == TYPE_DOUBLE) {</div>
<div class="sbs-row sbs-add">            assert(len == sizeof(precise_real));</div>
<div class="sbs-row sbs-add">            std::memcpy(raw-&gt;data, &amp;precise_real, sizeof(precise_real));</div>
<div class="sbs-row sbs-ctx">        } else if (type == TYPE_FLOAT) {</div>
<div class="sbs-row sbs-ctx">            assert(len == sizeof(float));</div>
<div class="sbs-row sbs-ctx">            *(float *)(raw-&gt;data) = float_val;</div>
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
<div class="sbs-hunk">@@ -208,7 +209,10 @@</div>
<div class="sbs-row sbs-ctx">            rhs_type = rhs_col-&gt;type;</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        // 允许 INT 与 BIGINT 比较。右侧常量保留自己的类型和字节宽度。</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        const bool mixed_numeric =</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            (is_integer_type(lhs_type) &amp;&amp; is_integer_type(rhs_type)) ||</div>
<div class="sbs-row sbs-ctx">            (lhs_type == TYPE_INT &amp;&amp; rhs_type == TYPE_FLOAT) ||</div>
<div class="sbs-row sbs-ctx">            (lhs_type == TYPE_FLOAT &amp;&amp; rhs_type == TYPE_INT);</div>
<div class="sbs-hunk">@@ -221,6 +225,8 @@</div>
<div class="sbs-row sbs-ctx">                raw_len = sizeof(int);</div>
<div class="sbs-row sbs-ctx">            } else if (rhs_type == TYPE_BIGINT) {</div>
<div class="sbs-row sbs-ctx">                raw_len = sizeof(std::int64_t);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            } else if (rhs_type == TYPE_FLOAT) {</div>
<div class="sbs-row sbs-ctx">                raw_len = sizeof(float);</div>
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
<div class="sbs-row sbs-add">            if ((lhs_type == TYPE_DOUBLE &amp;&amp; (cond.rhs_val.type == TYPE_FLOAT || is_integer_type(cond.rhs_val.type))) ||</div>
<div class="sbs-row sbs-add">                (lhs_type == TYPE_DATETIME &amp;&amp; cond.rhs_val.type == TYPE_STRING) ||</div>
<div class="sbs-row sbs-ctx">                (lhs_type == TYPE_BIGINT &amp;&amp; cond.rhs_val.type == TYPE_INT)) {</div>
<div class="sbs-row sbs-ctx">                cond.rhs_val.coerce_for_assignment(lhs_type);</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-hunk">@@ -208,7 +209,10 @@</div>
<div class="sbs-row sbs-ctx">            rhs_type = rhs_col-&gt;type;</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        // 允许 INT 与 BIGINT 比较。右侧常量保留自己的类型和字节宽度。</div>
<div class="sbs-row sbs-add">        const auto is_double_in = [](ColType t) { return t == TYPE_FLOAT || is_integer_type(t); };</div>
<div class="sbs-row sbs-ctx">        const bool mixed_numeric =</div>
<div class="sbs-row sbs-add">            (lhs_type == TYPE_DOUBLE &amp;&amp; is_double_in(rhs_type)) ||</div>
<div class="sbs-row sbs-add">            (rhs_type == TYPE_DOUBLE &amp;&amp; is_double_in(lhs_type)) ||</div>
<div class="sbs-row sbs-ctx">            (is_integer_type(lhs_type) &amp;&amp; is_integer_type(rhs_type)) ||</div>
<div class="sbs-row sbs-ctx">            (lhs_type == TYPE_INT &amp;&amp; rhs_type == TYPE_FLOAT) ||</div>
<div class="sbs-row sbs-ctx">            (lhs_type == TYPE_FLOAT &amp;&amp; rhs_type == TYPE_INT);</div>
<div class="sbs-hunk">@@ -221,6 +225,8 @@</div>
<div class="sbs-row sbs-ctx">                raw_len = sizeof(int);</div>
<div class="sbs-row sbs-ctx">            } else if (rhs_type == TYPE_BIGINT) {</div>
<div class="sbs-row sbs-ctx">                raw_len = sizeof(std::int64_t);</div>
<div class="sbs-row sbs-add">            } else if (rhs_type == TYPE_DOUBLE) {</div>
<div class="sbs-row sbs-add">                raw_len = sizeof(double);</div>
<div class="sbs-row sbs-ctx">            } else if (rhs_type == TYPE_FLOAT) {</div>
<div class="sbs-row sbs-ctx">                raw_len = sizeof(float);</div>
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
<div class="sbs-row sbs-add">            {ast::SV_TYPE_DATETIME, TYPE_DATETIME}, {ast::SV_TYPE_DOUBLE, TYPE_DOUBLE}};</div>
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
<div class="sbs-hunk">@@ -137,9 +137,8 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保留原有 INT 与 FLOAT 的比较规则。</div>
<div class="sbs-row sbs-ctx">    static double number_at(const char* data, ColType type) {</div>
<div class="sbs-row sbs-del">        if (type == TYPE_INT) {</div>
<div class="sbs-row sbs-del">            return static_cast&lt;double&gt;(integer_at(data, type));</div>
<div class="sbs-row sbs-del">        }</div>
<div class="sbs-row sbs-ctx">        float value;</div>
<div class="sbs-row sbs-ctx">        std::memcpy(&amp;value, data, sizeof(value));</div>
<div class="sbs-row sbs-ctx">        return value;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/executor_abstract.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -137,9 +137,8 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保留原有 INT 与 FLOAT 的比较规则。</div>
<div class="sbs-row sbs-ctx">    static double number_at(const char* data, ColType type) {</div>
<div class="sbs-row sbs-add">        if (is_integer_type(type)) return static_cast&lt;double&gt;(integer_at(data, type));</div>
<div class="sbs-row sbs-add">        if (type == TYPE_DOUBLE) { double v; std::memcpy(&amp;v, data, sizeof(v)); return v; }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        float value;</div>
<div class="sbs-row sbs-ctx">        std::memcpy(&amp;value, data, sizeof(value));</div>
<div class="sbs-row sbs-ctx">        return value;</div>
</div></div>
</div>
</div>

### `src/execution/executor_index_scan.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/executor_index_scan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -32,6 +32,11 @@</div>
<div class="sbs-row sbs-ctx">                const int value = maximum ? std::numeric_limits&lt;int&gt;::max() : std::numeric_limits&lt;int&gt;::min();</div>
<div class="sbs-row sbs-ctx">                std::memcpy(dest, &amp;value, sizeof(value));</div>
<div class="sbs-row sbs-ctx">                break;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            case TYPE_FLOAT: {</div>
<div class="sbs-row sbs-ctx">                const float value = maximum ? std::numeric_limits&lt;float&gt;::infinity() : -std::numeric_limits&lt;float&gt;::infinity();</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/executor_index_scan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -32,6 +32,11 @@</div>
<div class="sbs-row sbs-ctx">                const int value = maximum ? std::numeric_limits&lt;int&gt;::max() : std::numeric_limits&lt;int&gt;::min();</div>
<div class="sbs-row sbs-ctx">                std::memcpy(dest, &amp;value, sizeof(value));</div>
<div class="sbs-row sbs-ctx">                break;</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            case TYPE_DOUBLE: {</div>
<div class="sbs-row sbs-add">                const double inf = std::numeric_limits&lt;double&gt;::infinity();</div>
<div class="sbs-row sbs-add">                const double v = maximum ? inf : -inf;</div>
<div class="sbs-row sbs-add">                std::memcpy(dest, &amp;v, sizeof(v)); break;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            case TYPE_FLOAT: {</div>
<div class="sbs-row sbs-ctx">                const float value = maximum ? std::numeric_limits&lt;float&gt;::infinity() : -std::numeric_limits&lt;float&gt;::infinity();</div>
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
<div class="sbs-hunk">@@ -69,7 +69,7 @@</div>
<div class="sbs-row sbs-ctx">                //     - 如果是 MIN / MAX（即 != Sum）：输出类型和宽度与输入列完全一致</div>
<div class="sbs-row sbs-ctx">                //     - 如果是 SUM 且输入是 FLOAT：输出改为 FLOAT（4 字节）</div>
<div class="sbs-row sbs-ctx">                //     - 唯独 SUM(INT) 两个条件都不满足，跳过这里，保留默认的 TYPE_BIGINT（8 字节）</div>
<div class="sbs-row sbs-del">                if (spec.kind != AggregateKind::Sum || input.type == TYPE_FLOAT) {</div>
<div class="sbs-row sbs-ctx">                    type = input.type;</div>
<div class="sbs-row sbs-ctx">                    width = input.len;</div>
<div class="sbs-row sbs-ctx">                }</div>
<div class="sbs-hunk">@@ -131,9 +131,10 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">                } else if (kind == AggregateKind::Sum) {</div>
<div class="sbs-row sbs-ctx">                    // 2c. SUM(FLOAT)：拷贝出 4 字节 float，累加到更高精度的 state.real（通常是 double）中</div>
<div class="sbs-row sbs-del">                    float value;</div>
<div class="sbs-row sbs-del">                    std::memcpy(&amp;value, data, sizeof(value));</div>
<div class="sbs-row sbs-del">                    state.real += value;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">                } else {</div>
<div class="sbs-row sbs-ctx">                    // 2d. MIN / MAX：直接拿输出缓冲区 dest 当作“当前最值”的存放位置</div>
<div class="sbs-hunk">@@ -162,8 +163,9 @@</div>
<div class="sbs-row sbs-ctx">                std::memcpy(dest, &amp;state.integer, sizeof(state.integer));</div>
<div class="sbs-row sbs-ctx">            } else if (kind == AggregateKind::Sum) {</div>
<div class="sbs-row sbs-ctx">                // 3b. SUM(FLOAT)：将累加用的高精度 state.real 转回 4 字节 float 后写入缓冲区</div>
<div class="sbs-row sbs-del">                const float value = static_cast&lt;float&gt;(state.real);</div>
<div class="sbs-row sbs-del">                std::memcpy(dest, &amp;value, sizeof(value));</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            // （注：MIN / MAX 在阶段 2 已经直接原地更新到 dest 里了，这里不需要再拷贝）</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/executor_aggregate.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -61,7 +61,7 @@</div>
<div class="sbs-row sbs-ctx">                const auto&amp; input = inputs_.back().value();</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">                // 3a. 类型合法性校验：SUM 只能作用于 INT 或 FLOAT，遇到字符串等类型直接报错</div>
<div class="sbs-row sbs-add">                if (spec.kind == AggregateKind::Sum &amp;&amp; input.type != TYPE_INT &amp;&amp; input.type != TYPE_FLOAT &amp;&amp; input.type != TYPE_DOUBLE) {</div>
<div class="sbs-row sbs-ctx">                    throw IncompatibleTypeError("SUM", coltype2str(input.type));</div>
<div class="sbs-row sbs-ctx">                }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -69,7 +69,7 @@</div>
<div class="sbs-row sbs-ctx">                //     - 如果是 MIN / MAX（即 != Sum）：输出类型和宽度与输入列完全一致</div>
<div class="sbs-row sbs-ctx">                //     - 如果是 SUM 且输入是 FLOAT：输出改为 FLOAT（4 字节）</div>
<div class="sbs-row sbs-ctx">                //     - 唯独 SUM(INT) 两个条件都不满足，跳过这里，保留默认的 TYPE_BIGINT（8 字节）</div>
<div class="sbs-row sbs-add">                if (spec.kind != AggregateKind::Sum || input.type == TYPE_FLOAT || input.type == TYPE_DOUBLE) {</div>
<div class="sbs-row sbs-ctx">                    type = input.type;</div>
<div class="sbs-row sbs-ctx">                    width = input.len;</div>
<div class="sbs-row sbs-ctx">                }</div>
<div class="sbs-hunk">@@ -131,9 +131,10 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">                } else if (kind == AggregateKind::Sum) {</div>
<div class="sbs-row sbs-ctx">                    // 2c. SUM(FLOAT)：拷贝出 4 字节 float，累加到更高精度的 state.real（通常是 double）中</div>
<div class="sbs-row sbs-add">                    if (input.type == TYPE_DOUBLE) { double v;</div>
<div class="sbs-row sbs-add">                    std::memcpy(&amp;v, data, sizeof(v));</div>
<div class="sbs-row sbs-add">                    state.real += v; }</div>
<div class="sbs-row sbs-add">                    else { float v; std::memcpy(&amp;v, data, sizeof(v)); state.real += v; }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">                } else {</div>
<div class="sbs-row sbs-ctx">                    // 2d. MIN / MAX：直接拿输出缓冲区 dest 当作“当前最值”的存放位置</div>
<div class="sbs-hunk">@@ -162,8 +163,9 @@</div>
<div class="sbs-row sbs-ctx">                std::memcpy(dest, &amp;state.integer, sizeof(state.integer));</div>
<div class="sbs-row sbs-ctx">            } else if (kind == AggregateKind::Sum) {</div>
<div class="sbs-row sbs-ctx">                // 3b. SUM(FLOAT)：将累加用的高精度 state.real 转回 4 字节 float 后写入缓冲区</div>
<div class="sbs-row sbs-add">                if (outputs_[i].type == TYPE_DOUBLE) { std::memcpy(dest, &amp;state.real, sizeof(double)); }</div>
<div class="sbs-row sbs-add">                else {                 const float v = static_cast&lt;float&gt;(state.real);</div>
<div class="sbs-row sbs-add">                std::memcpy(dest, &amp;v, sizeof(v)); }</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            // （注：MIN / MAX 在阶段 2 已经直接原地更新到 dest 里了，这里不需要再拷贝）</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
</div></div>
</div>
</div>

### `src/execution/execution_manager.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/execution_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -184,6 +184,9 @@</div>
<div class="sbs-row sbs-ctx">                std::int64_t value;</div>
<div class="sbs-row sbs-ctx">                std::memcpy(&amp;value, rec_buf, sizeof(value));</div>
<div class="sbs-row sbs-ctx">                col_str = format_datetime(value);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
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
<div class="sbs-hunk">@@ -184,6 +184,9 @@</div>
<div class="sbs-row sbs-ctx">                std::int64_t value;</div>
<div class="sbs-row sbs-ctx">                std::memcpy(&amp;value, rec_buf, sizeof(value));</div>
<div class="sbs-row sbs-ctx">                col_str = format_datetime(value);</div>
<div class="sbs-row sbs-add">            } else if (col.type == TYPE_DOUBLE) {</div>
<div class="sbs-row sbs-add">                double value; std::memcpy(&amp;value, rec_buf, sizeof(value));</div>
<div class="sbs-row sbs-add">                col_str = std::to_string(value);</div>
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
<div class="sbs-hunk">@@ -34,6 +34,10 @@</div>
<div class="sbs-row sbs-ctx">            std::int64_t rhs;</div>
<div class="sbs-row sbs-ctx">            std::memcpy(&amp;lhs, a, sizeof(lhs));</div>
<div class="sbs-row sbs-ctx">            std::memcpy(&amp;rhs, b, sizeof(rhs));</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            return (lhs &gt; rhs) - (lhs &lt; rhs);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        case TYPE_FLOAT: {</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/index/ix_index_handle.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -34,6 +34,10 @@</div>
<div class="sbs-row sbs-ctx">            std::int64_t rhs;</div>
<div class="sbs-row sbs-ctx">            std::memcpy(&amp;lhs, a, sizeof(lhs));</div>
<div class="sbs-row sbs-ctx">            std::memcpy(&amp;rhs, b, sizeof(rhs));</div>
<div class="sbs-row sbs-add">            return (lhs &gt; rhs) - (lhs &lt; rhs);</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        case TYPE_DOUBLE: {</div>
<div class="sbs-row sbs-add">            double lhs, rhs; std::memcpy(&amp;lhs, a, sizeof(lhs)); std::memcpy(&amp;rhs, b, sizeof(rhs));</div>
<div class="sbs-row sbs-ctx">            return (lhs &gt; rhs) - (lhs &lt; rhs);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        case TYPE_FLOAT: {</div>
</div></div>
</div>
</div>

### `src/parser/ast_printer.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/ast_printer.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -45,6 +45,7 @@</div>
<div class="sbs-row sbs-ctx">        static std::map&lt;SvType, std::string&gt; m{</div>
<div class="sbs-row sbs-ctx">                {SV_TYPE_INT,    "INT"},</div>
<div class="sbs-row sbs-ctx">                {SV_TYPE_FLOAT,  "FLOAT"},</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">                {SV_TYPE_STRING, "STRING"},</div>
<div class="sbs-row sbs-ctx">                {SV_TYPE_BIGINT, "BIGINT"},</div>
<div class="sbs-row sbs-ctx">                {SV_TYPE_DATETIME, "DATETIME"},</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/ast_printer.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -45,6 +45,7 @@</div>
<div class="sbs-row sbs-ctx">        static std::map&lt;SvType, std::string&gt; m{</div>
<div class="sbs-row sbs-ctx">                {SV_TYPE_INT,    "INT"},</div>
<div class="sbs-row sbs-ctx">                {SV_TYPE_FLOAT,  "FLOAT"},</div>
<div class="sbs-row sbs-add">                {SV_TYPE_DOUBLE, "DOUBLE"},</div>
<div class="sbs-row sbs-ctx">                {SV_TYPE_STRING, "STRING"},</div>
<div class="sbs-row sbs-ctx">                {SV_TYPE_BIGINT, "BIGINT"},</div>
<div class="sbs-row sbs-ctx">                {SV_TYPE_DATETIME, "DATETIME"},</div>
</div></div>
</div>
</div>

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table d(id int, x double);
insert into d values(1, 0.123456789);
insert into d values(2, 2.5);
select id, x from d where x > 1.0 order by id;
select sum(x) from d;
```

**结果核对（output.txt 增量）**

```text
--- 第 4 条 ---
| id | x |
| 2 | 2.500000 |
--- 第 5 条 ---
| SUM(x) |
| 2.623457 |
```

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：28 BOOL 与 BOOLEAN](./28_BOOL_与_BOOLEAN.md) | [下一篇：30 DATE 与 TIME →](./30_DATE_与_TIME.md)
