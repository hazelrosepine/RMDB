# 41 UPDATE 跨列赋值、交换与运算

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：40 SELECT 与 WHERE 算术表达式](./40_SELECT_与_WHERE_算术表达式.md) | [下一篇：42 CASE WHEN、THEN、ELSE →](./42_CASE_WHEN_THEN_ELSE.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 4 章 · 标量表达式 |
| 补丁编号与难度 | `33.patch` （高频 · 中） |
| SQL 写法 | `UPDATE ... SET a = b, b = a/SET a = a + ...` |
| 验收记录 | 7 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：同一行所有右值都应读取更新前的记录。
- **代码变更**：从旧记录取值并先计算全部新行，检查除零和溢出后再写入。

## 代码文件修改顺序

1. `src/parser/lex.l`。识别新增的算术符号并保留数值的显式符号信息，供赋值表达式区分符号与运算。
2. `src/parser/yacc.y`。允许 SET 右侧引用列和使用四则运算，使跨列赋值与交换进入同一语法。
3. `src/parser/ast.h`。定义算术表达式节点，并为 SET 子句保存通用表达式。
4. `src/common/common.h`。为已绑定赋值增加列或字面量操作数，使执行器能读取正确的输入。
5. `src/analyze/analyze.cpp`。绑定 SET 右侧的列和值，并将算术符号和操作数写进执行用赋值结构。
6. `src/execution/executor_update.h`。从旧记录计算所有右值，先检查除零和溢出及候选行，再执行写入。

## 完整代码 Diff

### `src/parser/lex.l`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -58,7 +58,7 @@</div>
<div class="sbs-row sbs-ctx">    /* 匹配一对单引号及中间内容，按首个结束单引号截断。 */</div>
<div class="sbs-row sbs-ctx">value_string '[^']*'</div>
<div class="sbs-row sbs-ctx">    /* 以字符本身作为记号编号的分隔符、通配符和运算符。 */</div>
<div class="sbs-row sbs-del">single_op ";"|"("|")"|","|"*"|"="|"&gt;"|"&lt;"|"."</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    /* 块注释的独占状态，进入后只运行标有 STATE_COMMENT 的规则。 */</div>
<div class="sbs-row sbs-ctx">%x STATE_COMMENT</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -58,7 +58,7 @@</div>
<div class="sbs-row sbs-ctx">    /* 匹配一对单引号及中间内容，按首个结束单引号截断。 */</div>
<div class="sbs-row sbs-ctx">value_string '[^']*'</div>
<div class="sbs-row sbs-ctx">    /* 以字符本身作为记号编号的分隔符、通配符和运算符。 */</div>
<div class="sbs-row sbs-add">single_op "+"|"-"|"/"|";"|"("|")"|","|"*"|"="|"&gt;"|"&lt;"|"."</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    /* 块注释的独占状态，进入后只运行标有 STATE_COMMENT 的规则。 */</div>
<div class="sbs-row sbs-ctx">%x STATE_COMMENT</div>
</div></div>
</div>
</div>

### `src/parser/yacc.y`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -47,7 +47,7 @@</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_fields&gt; fieldList</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_type_len&gt; type</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_comp_op&gt; op</div>
<div class="sbs-row sbs-del">%type &lt;sv_expr&gt; expr</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_val&gt; value</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_vals&gt; valueList</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_str&gt; tbName colName</div>
<div class="sbs-hunk">@@ -433,9 +433,18 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 从目标列名及等号右边的字面量生成一项赋值。 */</div>
<div class="sbs-row sbs-ctx">setClause:</div>
<div class="sbs-row sbs-del">        colName '=' value</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;SetClause&gt;($1, $3);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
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
<div class="sbs-hunk">@@ -47,7 +47,7 @@</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_fields&gt; fieldList</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_type_len&gt; type</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_comp_op&gt; op</div>
<div class="sbs-row sbs-add">%type &lt;sv_expr&gt; expr assignmentExpr</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_val&gt; value</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_vals&gt; valueList</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_str&gt; tbName colName</div>
<div class="sbs-hunk">@@ -433,9 +433,18 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 从目标列名及等号右边的字面量生成一项赋值。 */</div>
<div class="sbs-row sbs-ctx">setClause:</div>
<div class="sbs-row sbs-add">        colName '=' assignmentExpr</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;SetClause&gt;($1, $3);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    ;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">assignmentExpr:</div>
<div class="sbs-row sbs-add">        expr</div>
<div class="sbs-row sbs-add">    |   col '+' expr { $$ = std::make_shared&lt;Arithmetic&gt;($1, '+', $3); }</div>
<div class="sbs-row sbs-add">    |   col '-' expr { $$ = std::make_shared&lt;Arithmetic&gt;($1, '-', $3); }</div>
<div class="sbs-row sbs-add">    |   col '*' expr { $$ = std::make_shared&lt;Arithmetic&gt;($1, '*', $3); }</div>
<div class="sbs-row sbs-add">    |   col '/' expr { $$ = std::make_shared&lt;Arithmetic&gt;($1, '/', $3);</div>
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
<div class="sbs-hunk">@@ -208,12 +208,17 @@</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// UPDATE 中的一项赋值，列和值的类型匹配在 Analyze 阶段处理。</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">struct SetClause : public TreeNode {</div>
<div class="sbs-row sbs-ctx">    std::string col_name;  // 要修改的列名。</div>
<div class="sbs-row sbs-del">    std::shared_ptr&lt;Value&gt; val;  // 等号右侧要写入的字面量。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保存 UPDATE 的一项 SET 赋值，包括目标列名和值。</div>
<div class="sbs-row sbs-del">    SetClause(std::string col_name_, std::shared_ptr&lt;Value&gt; val_) :</div>
<div class="sbs-row sbs-ctx">            col_name(std::move(col_name_)), val(std::move(val_)) {}</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -208,12 +208,17 @@</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// UPDATE 中的一项赋值，列和值的类型匹配在 Analyze 阶段处理。</div>
<div class="sbs-row sbs-add">struct Arithmetic : public Expr {</div>
<div class="sbs-row sbs-add">    std::shared_ptr&lt;Expr&gt; lhs, rhs; char op;</div>
<div class="sbs-row sbs-add">    Arithmetic(std::shared_ptr&lt;Expr&gt; l, char o, std::shared_ptr&lt;Expr&gt; r) : lhs(std::move(l)), rhs(std::move(r)), op(o) {}</div>
<div class="sbs-row sbs-add">};</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-ctx">struct SetClause : public TreeNode {</div>
<div class="sbs-row sbs-ctx">    std::string col_name;  // 要修改的列名。</div>
<div class="sbs-row sbs-add">    std::shared_ptr&lt;Expr&gt; val;  // 等号右侧要写入的字面量。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保存 UPDATE 的一项 SET 赋值，包括目标列名和值。</div>
<div class="sbs-row sbs-add">    SetClause(std::string col_name_, std::shared_ptr&lt;Expr&gt; val_) :</div>
<div class="sbs-row sbs-ctx">            col_name(std::move(col_name_)), val(std::move(val_)) {}</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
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
<div class="sbs-hunk">@@ -118,7 +127,12 @@</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 执行层通过绑定后的目标列和编码值来更新记录的指定字段。</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">struct SetClause {</div>
<div class="sbs-row sbs-ctx">    TabCol lhs;</div>
<div class="sbs-row sbs-ctx">    Value rhs;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">};</div>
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
<div class="sbs-hunk">@@ -118,7 +127,12 @@</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 执行层通过绑定后的目标列和编码值来更新记录的指定字段。</div>
<div class="sbs-row sbs-add">struct AssignmentOperand { std::optional&lt;TabCol&gt; column; Value literal{}; };</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-ctx">struct SetClause {</div>
<div class="sbs-row sbs-ctx">    TabCol lhs;</div>
<div class="sbs-row sbs-ctx">    Value rhs;</div>
<div class="sbs-row sbs-add">    std::optional&lt;AssignmentOperand&gt; source;</div>
<div class="sbs-row sbs-add">    std::optional&lt;AssignmentOperand&gt; other;</div>
<div class="sbs-row sbs-add">    char arithmetic = '\0';</div>
<div class="sbs-row sbs-ctx">};</div>
</div></div>
</div>
</div>

### `src/analyze/analyze.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/analyze/analyze.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -78,7 +78,22 @@</div>
<div class="sbs-row sbs-ctx">        query-&gt;set_clauses.reserve(x-&gt;set_clauses.size());</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; assignment : x-&gt;set_clauses) {</div>
<div class="sbs-row sbs-ctx">            const auto column = table.get_col(assignment-&gt;col_name);</div>
<div class="sbs-row sbs-del">            Value value = convert_sv_value(assignment-&gt;val);</div>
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
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            // 浮点列接受整数字面量，例如 SET score = 0。</div>
<div class="sbs-row sbs-ctx">            if (column-&gt;type == TYPE_FLOAT &amp;&amp; value.type == TYPE_INT) {</div>
<div class="sbs-row sbs-ctx">                value.set_float(static_cast&lt;float&gt;(value.int_val));</div>
<div class="sbs-hunk">@@ -208,7 +223,10 @@</div>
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
<div class="sbs-hunk">@@ -221,6 +239,8 @@</div>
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
<div class="sbs-hunk">@@ -78,7 +78,22 @@</div>
<div class="sbs-row sbs-ctx">        query-&gt;set_clauses.reserve(x-&gt;set_clauses.size());</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; assignment : x-&gt;set_clauses) {</div>
<div class="sbs-row sbs-ctx">            const auto column = table.get_col(assignment-&gt;col_name);</div>
<div class="sbs-row sbs-add">            const auto bind_op = [&amp;](const std::shared_ptr&lt;ast::Expr&gt;&amp; e) {</div>
<div class="sbs-row sbs-add">                AssignmentOperand op;</div>
<div class="sbs-row sbs-add">                if (auto c = std::dynamic_pointer_cast&lt;ast::Col&gt;(e)) op.column = check_column(table.cols, {c-&gt;tab_name, c-&gt;col_name});</div>
<div class="sbs-row sbs-add">                else op.literal = convert_sv_value(std::dynamic_pointer_cast&lt;ast::Value&gt;(e));</div>
<div class="sbs-row sbs-add">                return op;</div>
<div class="sbs-row sbs-add">            };</div>
<div class="sbs-row sbs-add">            TabCol lhs{x-&gt;tab_name, assignment-&gt;col_name};</div>
<div class="sbs-row sbs-add">            if (auto ar = std::dynamic_pointer_cast&lt;ast::Arithmetic&gt;(assignment-&gt;val)) {</div>
<div class="sbs-row sbs-add">                SetClause item{lhs, {}}; item.source = bind_op(ar-&gt;lhs); item.other = bind_op(ar-&gt;rhs); item.arithmetic = ar-&gt;op;</div>
<div class="sbs-row sbs-add">                query-&gt;set_clauses.push_back(std::move(item)); continue;</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            if (std::dynamic_pointer_cast&lt;ast::Col&gt;(assignment-&gt;val)) {</div>
<div class="sbs-row sbs-add">                SetClause item{lhs, {}}; item.source = bind_op(assignment-&gt;val);</div>
<div class="sbs-row sbs-add">                query-&gt;set_clauses.push_back(std::move(item)); continue;</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            Value value = convert_sv_value(std::dynamic_pointer_cast&lt;ast::Value&gt;(assignment-&gt;val));</div>
<div class="sbs-row sbs-ctx">            // 浮点列接受整数字面量，例如 SET score = 0。</div>
<div class="sbs-row sbs-ctx">            if (column-&gt;type == TYPE_FLOAT &amp;&amp; value.type == TYPE_INT) {</div>
<div class="sbs-row sbs-ctx">                value.set_float(static_cast&lt;float&gt;(value.int_val));</div>
<div class="sbs-hunk">@@ -208,7 +223,10 @@</div>
<div class="sbs-row sbs-ctx">            rhs_type = rhs_col-&gt;type;</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        // 允许 INT 与 BIGINT 比较。右侧常量保留自己的类型和字节宽度。</div>
<div class="sbs-row sbs-add">        const auto is_dbl_in = [](ColType t) { return t == TYPE_FLOAT || is_integer_type(t); };</div>
<div class="sbs-row sbs-ctx">        const bool mixed_numeric =</div>
<div class="sbs-row sbs-add">            (lhs_type == TYPE_DOUBLE &amp;&amp; is_dbl_in(rhs_type)) ||</div>
<div class="sbs-row sbs-add">            (rhs_type == TYPE_DOUBLE &amp;&amp; is_dbl_in(lhs_type)) ||</div>
<div class="sbs-row sbs-ctx">            (is_integer_type(lhs_type) &amp;&amp; is_integer_type(rhs_type)) ||</div>
<div class="sbs-row sbs-ctx">            (lhs_type == TYPE_INT &amp;&amp; rhs_type == TYPE_FLOAT) ||</div>
<div class="sbs-row sbs-ctx">            (lhs_type == TYPE_FLOAT &amp;&amp; rhs_type == TYPE_INT);</div>
<div class="sbs-hunk">@@ -221,6 +239,8 @@</div>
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

### `src/execution/executor_update.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/executor_update.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -12,6 +12,8 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">#include &lt;cstring&gt;</div>
<div class="sbs-row sbs-ctx">#include &lt;unordered_set&gt;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">#include "execution_defs.h"</div>
<div class="sbs-row sbs-ctx">#include "execution_manager.h"</div>
<div class="sbs-hunk">@@ -29,7 +31,54 @@</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;SetClause&gt; set_clauses_;</div>
<div class="sbs-row sbs-ctx">    SmManager *sm_manager_;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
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
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">   public:</div>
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
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保存目标表、记录文件句柄、SET 赋值和待更新的 RID 列表。</div>
<div class="sbs-row sbs-ctx">    UpdateExecutor(SmManager *sm_manager, const std::string &amp;tab_name, std::vector&lt;SetClause&gt; set_clauses,</div>
<div class="sbs-row sbs-ctx">                   std::vector&lt;Condition&gt; conds, std::vector&lt;Rid&gt; rids, Context *context) {</div>
<div class="sbs-hunk">@@ -69,7 +118,12 @@</div>
<div class="sbs-row sbs-ctx">            RmRecord after(*before);</div>
<div class="sbs-row sbs-ctx">            for (const auto&amp; assignment : set_clauses_) {</div>
<div class="sbs-row sbs-ctx">                const auto col = tab_.get_col(assignment.lhs.col_name);</div>
<div class="sbs-row sbs-del">                std::memcpy(after.data + col-&gt;offset, assignment.rhs.raw-&gt;data, col-&gt;len);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            sm_manager_-&gt;check_index_keys(tab_, after.data, &amp;rid, txn, lock_mgr);</div>
<div class="sbs-row sbs-ctx">            for (size_t i = 0; i &lt; tab_.indexes.size(); ++i) {</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/executor_update.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -12,6 +12,8 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">#include &lt;cstring&gt;</div>
<div class="sbs-row sbs-ctx">#include &lt;unordered_set&gt;</div>
<div class="sbs-row sbs-add">#include &lt;cmath&gt;</div>
<div class="sbs-row sbs-add">#include &lt;limits&gt;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">#include "execution_defs.h"</div>
<div class="sbs-row sbs-ctx">#include "execution_manager.h"</div>
<div class="sbs-hunk">@@ -29,7 +31,54 @@</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;SetClause&gt; set_clauses_;</div>
<div class="sbs-row sbs-ctx">    SmManager *sm_manager_;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">    Value read_operand(const AssignmentOperand&amp; op, const RmRecord&amp; row) {</div>
<div class="sbs-row sbs-add">        if (!op.column) return op.literal;</div>
<div class="sbs-row sbs-add">        const auto col = tab_.get_col(op.column-&gt;col_name);</div>
<div class="sbs-row sbs-add">        const char* f = row.data + col-&gt;offset;</div>
<div class="sbs-row sbs-add">        Value r{}; r.type = col-&gt;type;</div>
<div class="sbs-row sbs-add">        if (col-&gt;type == TYPE_INT) std::memcpy(&amp;r.int_val, f, sizeof(r.int_val));</div>
<div class="sbs-row sbs-add">        else if (col-&gt;type == TYPE_BIGINT) std::memcpy(&amp;r.bigint_val, f, sizeof(r.bigint_val));</div>
<div class="sbs-row sbs-add">        else if (col-&gt;type == TYPE_DOUBLE) std::memcpy(&amp;r.precise_real, f, sizeof(r.precise_real));</div>
<div class="sbs-row sbs-add">        else if (col-&gt;type == TYPE_FLOAT) { std::memcpy(&amp;r.float_val, f, sizeof(r.float_val)); r.precise_real = r.float_val; }</div>
<div class="sbs-row sbs-add">        else if (col-&gt;type == TYPE_STRING) { std::string_view t(f, col-&gt;len); r.str_val = t.substr(0, t.find('\0')); }</div>
<div class="sbs-row sbs-add">        else std::memcpy(&amp;r.datetime_val, f, sizeof(r.datetime_val));</div>
<div class="sbs-row sbs-add">        return r;</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-ctx">   public:</div>
<div class="sbs-row sbs-add">    static Value arithmetic(Value left, char op, const Value&amp; right, ColType target) {</div>
<div class="sbs-row sbs-add">        const auto integer = [](const Value&amp; v) -&gt; std::int64_t {</div>
<div class="sbs-row sbs-add">            if (v.type == TYPE_BIGINT) return v.bigint_val;</div>
<div class="sbs-row sbs-add">            if (v.type == TYPE_INT) return v.int_val;</div>
<div class="sbs-row sbs-add">            throw RMDBError("Integer arithmetic requires integer inputs");</div>
<div class="sbs-row sbs-add">        };</div>
<div class="sbs-row sbs-add">        if (is_integer_type(target)) {</div>
<div class="sbs-row sbs-add">            const __int128 a = integer(left), b = integer(right);</div>
<div class="sbs-row sbs-add">            if ((op == '/' || op == '%') &amp;&amp; b == 0) throw RMDBError("Division by zero");</div>
<div class="sbs-row sbs-add">            const __int128 r = op == '%' ? a % b : op == '+' ? a + b : op == '-' ? a - b : op == '*' ? a * b : a / b;</div>
<div class="sbs-row sbs-add">            if (target == TYPE_INT) {</div>
<div class="sbs-row sbs-add">                if (r &lt; INT32_MIN || r &gt; INT32_MAX) throw BigIntOverflowError();</div>
<div class="sbs-row sbs-add">                left.set_int(static_cast&lt;int&gt;(r));</div>
<div class="sbs-row sbs-add">            } else {</div>
<div class="sbs-row sbs-add">                if (r &lt; INT64_MIN || r &gt; INT64_MAX) throw BigIntOverflowError();</div>
<div class="sbs-row sbs-add">                left.set_bigint(static_cast&lt;std::int64_t&gt;(r));</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            return left;</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        if (target != TYPE_FLOAT &amp;&amp; target != TYPE_DOUBLE) throw RMDBError("Arithmetic target must be numeric");</div>
<div class="sbs-row sbs-add">        const auto real = [&amp;](const Value&amp; v) -&gt; long double {</div>
<div class="sbs-row sbs-add">            if (v.type == TYPE_FLOAT || v.type == TYPE_DOUBLE) return v.precise_real;</div>
<div class="sbs-row sbs-add">            return integer(v);</div>
<div class="sbs-row sbs-add">        };</div>
<div class="sbs-row sbs-add">        const auto a = real(left), b = real(right);</div>
<div class="sbs-row sbs-add">        if ((op == '/' || op == '%') &amp;&amp; b == 0) throw RMDBError("Division by zero");</div>
<div class="sbs-row sbs-add">        const auto r = op == '%' ? std::fmod(a, b) : op == '+' ? a + b : op == '-' ? a - b : op == '*' ? a * b : a / b;</div>
<div class="sbs-row sbs-add">        if (!std::isfinite(r) || std::abs(r) &gt; (target == TYPE_FLOAT ? std::numeric_limits&lt;float&gt;::max() : std::numeric_limits&lt;double&gt;::max()))</div>
<div class="sbs-row sbs-add">            throw RMDBError("Arithmetic result out of range");</div>
<div class="sbs-row sbs-add">        left.set_float(static_cast&lt;double&gt;(r));</div>
<div class="sbs-row sbs-add">        return left;</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保存目标表、记录文件句柄、SET 赋值和待更新的 RID 列表。</div>
<div class="sbs-row sbs-ctx">    UpdateExecutor(SmManager *sm_manager, const std::string &amp;tab_name, std::vector&lt;SetClause&gt; set_clauses,</div>
<div class="sbs-row sbs-ctx">                   std::vector&lt;Condition&gt; conds, std::vector&lt;Rid&gt; rids, Context *context) {</div>
<div class="sbs-hunk">@@ -69,7 +118,12 @@</div>
<div class="sbs-row sbs-ctx">            RmRecord after(*before);</div>
<div class="sbs-row sbs-ctx">            for (const auto&amp; assignment : set_clauses_) {</div>
<div class="sbs-row sbs-ctx">                const auto col = tab_.get_col(assignment.lhs.col_name);</div>
<div class="sbs-row sbs-add">                if (!assignment.source) { std::memcpy(after.data + col-&gt;offset, assignment.rhs.raw-&gt;data, col-&gt;len); continue; }</div>
<div class="sbs-row sbs-add">                auto value = read_operand(*assignment.source, *before);</div>
<div class="sbs-row sbs-add">                if (assignment.other) value = arithmetic(std::move(value), assignment.arithmetic, read_operand(*assignment.other, *before), col-&gt;type);</div>
<div class="sbs-row sbs-add">                if (col-&gt;type == TYPE_FLOAT &amp;&amp; value.type == TYPE_INT) value.set_float(value.int_val);</div>
<div class="sbs-row sbs-add">                value.coerce_for_assignment(col-&gt;type); value.init_raw(col-&gt;len);</div>
<div class="sbs-row sbs-add">                std::memcpy(after.data + col-&gt;offset, value.raw-&gt;data, col-&gt;len);</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            sm_manager_-&gt;check_index_keys(tab_, after.data, &amp;rid, txn, lock_mgr);</div>
<div class="sbs-row sbs-ctx">            for (size_t i = 0; i &lt; tab_.indexes.size(); ++i) {</div>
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

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table p(id int, a int, b int);
insert into p values(1, 10, 20);
update p set a = b, b = a where id = 1;
select a, b from p where id = 1;
update p set a = a + 5, b = b * 2 where id = 1;
select a, b from p where id = 1;
update p set a = a / 0 where id = 1;
```

**结果核对（output.txt 增量）**

```text
--- 第 4 条 ---
| a | b |
| 20 | 10 |
--- 第 6 条 ---
| a | b |
| 25 | 20 |
--- 第 7 条 ---
failure
```

> **预期失败**：以上 `update p set a = a / 0 where id = 1;` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：40 SELECT 与 WHERE 算术表达式](./40_SELECT_与_WHERE_算术表达式.md) | [下一篇：42 CASE WHEN、THEN、ELSE →](./42_CASE_WHEN_THEN_ELSE.md)
