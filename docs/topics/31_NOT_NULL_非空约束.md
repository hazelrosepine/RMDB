# 31 NOT NULL 非空约束

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：30 DATE 与 TIME](./30_DATE_与_TIME.md) | [下一篇：32 PRIMARY KEY 主键 →](./32_PRIMARY_KEY_主键.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 3 章 · 数据类型和约束 |
| 补丁编号与难度 | `59.patch` （高频 · 中） |
| SQL 写法 | `col INT NOT NULL` |
| 同构变体 | PRIMARY KEY / UNIQUE |
| 验收记录 | 8 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：数据完整性考题高频要求建表声明非空并在写入 NULL 时报错拒绝。
- **代码变更**：在 ColMeta 持久化 not_null 标记并附带末尾 NULL 位图，在 INSERT/UPDATE 阶段拦截向非空列写入 NULL。
- **实现范围**：已独立于基线实现并验收（可空列正常存储并打印 NULL）。

## 代码文件修改顺序

1. `src/parser/lex.l`。在词法分析中识别新增关键字或操作符记号。
2. `src/parser/yacc.y`。在语法规则中接纳新语句或子句并构造 AST 节点。
3. `src/parser/ast.h`。扩充语法树节点、枚举或语义值字段。
4. `src/common/common.h`。扩充 Value / CompOp / Condition 等内部数据结构。
5. `src/system/sm_meta.h`。扩充元数据字段及其 db.meta 序列化逻辑。
6. `src/system/sm_manager.h`。声明新增的系统管理接口或内存状态。
7. `src/system/sm_manager.cpp`。实现建表、删表、索引、元数据或 DDL 管理逻辑。
8. `src/analyze/analyze.cpp`。完成语义校验、列解析、类型检查与 AST 转换。
9. `src/optimizer/planner.cpp`。将 Query 转化为对应的扫描、过滤、连接、排序或 DDL 计划。
10. `src/execution/executor_abstract.h`。调整公共谓词求值或空值接口。
11. `src/execution/executor_insert.h`。在插入路径执行值编码、空值或约束检查。
12. `src/execution/executor_update.h`。在更新路径执行值写入、空值或约束检查。
13. `src/execution/executor_seq_scan.h`。在顺序扫描中读取空值位图并求值谓词。
14. `src/execution/executor_index_scan.h`。在索引扫描中保持空值位图与残余谓词一致。
15. `src/execution/executor_projection.h`。在投影算子中传递列布局与空值标记。
16. `src/execution/execution_sort.h`。在排序算子中维护排序键、NULL 顺序与 Rid。

## 完整代码 Diff

### `src/parser/lex.l`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -100,6 +100,9 @@</div>
<div class="sbs-row sbs-ctx">"MAX" { return MAX; /* 最大值聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"SUM" { return SUM; /* 求和聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"AS" { return AS; /* 引出聚合结果的别名。 */ }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">"LIMIT" { return LIMIT; /* 引出查询返回行数的上限。 */ }</div>
<div class="sbs-row sbs-ctx">"INT" { return INT; /* 整数列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"BIGINT" { return BIGINT; /* 64 位整数列类型。 */ }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -100,6 +100,9 @@</div>
<div class="sbs-row sbs-ctx">"MAX" { return MAX; /* 最大值聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"SUM" { return SUM; /* 求和聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"AS" { return AS; /* 引出聚合结果的别名。 */ }</div>
<div class="sbs-row sbs-add">"IS" { return IS; }</div>
<div class="sbs-row sbs-add">"NOT" { return NOT; }</div>
<div class="sbs-row sbs-add">"NULL" { return SQL_NULL; }</div>
<div class="sbs-row sbs-ctx">"LIMIT" { return LIMIT; /* 引出查询返回行数的上限。 */ }</div>
<div class="sbs-row sbs-ctx">"INT" { return INT; /* 整数列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"BIGINT" { return BIGINT; /* 64 位整数列类型。 */ }</div>
</div></div>
</div>
</div>

### `src/parser/yacc.y`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -33,7 +33,7 @@</div>
<div class="sbs-row sbs-ctx">%token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY</div>
<div class="sbs-row sbs-ctx">WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-del">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。</div>
<div class="sbs-row sbs-ctx">%token &lt;sv_str&gt; IDENTIFIER VALUE_STRING</div>
<div class="sbs-hunk">@@ -262,7 +262,15 @@</div>
<div class="sbs-row sbs-ctx">field:</div>
<div class="sbs-row sbs-ctx">        colName type</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-del">        $$ = std::make_shared&lt;ColDef&gt;($1, $2);</div>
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
<div class="sbs-hunk">@@ -323,6 +331,10 @@</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;StringLit&gt;($1);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 组装一次比较，包括左侧列、运算符及右侧表达式。 */</div>
<div class="sbs-hunk">@@ -330,6 +342,14 @@</div>
<div class="sbs-row sbs-ctx">        col op expr</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;BinaryExpr&gt;($1, $2, $3);</div>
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
<div class="sbs-hunk">@@ -33,7 +33,7 @@</div>
<div class="sbs-row sbs-ctx">%token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY</div>
<div class="sbs-row sbs-ctx">WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-add">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT IS NOT SQL_NULL</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。</div>
<div class="sbs-row sbs-ctx">%token &lt;sv_str&gt; IDENTIFIER VALUE_STRING</div>
<div class="sbs-hunk">@@ -262,7 +262,15 @@</div>
<div class="sbs-row sbs-ctx">field:</div>
<div class="sbs-row sbs-ctx">        colName type</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-add">        $$ = std::make_shared&lt;ColDef&gt;($1, $2, false);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    |   colName type NOT SQL_NULL</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        $$ = std::make_shared&lt;ColDef&gt;($1, $2, true);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    |   colName type SQL_NULL</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        $$ = std::make_shared&lt;ColDef&gt;($1, $2, false);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -323,6 +331,10 @@</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;StringLit&gt;($1);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    |   SQL_NULL</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        $$ = std::make_shared&lt;NullLit&gt;();</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 组装一次比较，包括左侧列、运算符及右侧表达式。 */</div>
<div class="sbs-hunk">@@ -330,6 +342,14 @@</div>
<div class="sbs-row sbs-ctx">        col op expr</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;BinaryExpr&gt;($1, $2, $3);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    |   col IS SQL_NULL</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        $$ = std::make_shared&lt;BinaryExpr&gt;($1, SV_OP_IS_NULL, std::make_shared&lt;NullLit&gt;());</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    |   col IS NOT SQL_NULL</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        $$ = std::make_shared&lt;BinaryExpr&gt;($1, SV_OP_IS_NOT_NULL, std::make_shared&lt;NullLit&gt;());</div>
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
<div class="sbs-hunk">@@ -40,7 +40,7 @@</div>
<div class="sbs-row sbs-ctx">    SV_OP_LT,  // 小于（&lt;）。</div>
<div class="sbs-row sbs-ctx">    SV_OP_GT,  // 大于（&gt;）。</div>
<div class="sbs-row sbs-ctx">    SV_OP_LE,  // 小于等于（&lt;=）。</div>
<div class="sbs-row sbs-del">    SV_OP_GE  // 大于等于（&gt;=）。</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// ORDER BY 中一项排序键的方向。</div>
<div class="sbs-hunk">@@ -105,10 +105,11 @@</div>
<div class="sbs-row sbs-ctx">struct ColDef : public Field {</div>
<div class="sbs-row sbs-ctx">    std::string col_name;  // 新列的名称。</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;TypeLen&gt; type_len;  // 列的数据类型及存储长度。</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保存列名及其类型定义，供建表节点使用。</div>
<div class="sbs-row sbs-del">    ColDef(std::string col_name_, std::shared_ptr&lt;TypeLen&gt; type_len_) :</div>
<div class="sbs-row sbs-del">            col_name(std::move(col_name_)), type_len(std::move(type_len_)) {}</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// CREATE TABLE 语句节点。</div>
<div class="sbs-hunk">@@ -163,6 +164,9 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 字面量节点的基类，供 INSERT、SET 和比较条件统一接收。</div>
<div class="sbs-row sbs-ctx">struct Value : public Expr {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 整数字面量节点。</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -40,7 +40,7 @@</div>
<div class="sbs-row sbs-ctx">    SV_OP_LT,  // 小于（&lt;）。</div>
<div class="sbs-row sbs-ctx">    SV_OP_GT,  // 大于（&gt;）。</div>
<div class="sbs-row sbs-ctx">    SV_OP_LE,  // 小于等于（&lt;=）。</div>
<div class="sbs-row sbs-add">    SV_OP_GE, SV_OP_IS_NULL, SV_OP_IS_NOT_NULL  // 大于等于（&gt;=）。</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// ORDER BY 中一项排序键的方向。</div>
<div class="sbs-hunk">@@ -105,10 +105,11 @@</div>
<div class="sbs-row sbs-ctx">struct ColDef : public Field {</div>
<div class="sbs-row sbs-ctx">    std::string col_name;  // 新列的名称。</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;TypeLen&gt; type_len;  // 列的数据类型及存储长度。</div>
<div class="sbs-row sbs-add">    bool not_null = false;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保存列名及其类型定义，供建表节点使用。</div>
<div class="sbs-row sbs-add">    ColDef(std::string col_name_, std::shared_ptr&lt;TypeLen&gt; type_len_, bool not_null_ = false) :</div>
<div class="sbs-row sbs-add">            col_name(std::move(col_name_)), type_len(std::move(type_len_)), not_null(not_null_) {}</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// CREATE TABLE 语句节点。</div>
<div class="sbs-hunk">@@ -163,6 +164,9 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 字面量节点的基类，供 INSERT、SET 和比较条件统一接收。</div>
<div class="sbs-row sbs-ctx">struct Value : public Expr {</div>
<div class="sbs-row sbs-add">};</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">struct NullLit : public Value {</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 整数字面量节点。</div>
</div></div>
</div>
</div>

### `src/common/common.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/common/common.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -34,6 +34,7 @@</div>
<div class="sbs-row sbs-ctx">// 在字面量的 C++ 值和记录里的定长字节之间传递数据。</div>
<div class="sbs-row sbs-ctx">struct Value {</div>
<div class="sbs-row sbs-ctx">    ColType type;  // type of value</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    union {</div>
<div class="sbs-row sbs-ctx">        int int_val;      // int value</div>
<div class="sbs-row sbs-ctx">        std::int64_t bigint_val;</div>
<div class="sbs-hunk">@@ -84,6 +85,10 @@</div>
<div class="sbs-row sbs-ctx">    void init_raw(int len) {</div>
<div class="sbs-row sbs-ctx">        assert(raw == nullptr);</div>
<div class="sbs-row sbs-ctx">        raw = std::make_shared&lt;RmRecord&gt;(len);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        if (type == TYPE_INT) {</div>
<div class="sbs-row sbs-ctx">            assert(len == sizeof(int));</div>
<div class="sbs-row sbs-ctx">            *(int *)(raw-&gt;data) = int_val;</div>
<div class="sbs-hunk">@@ -106,7 +111,7 @@</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-del">enum CompOp { OP_EQ, OP_NE, OP_LT, OP_GT, OP_LE, OP_GE };</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 分析后的谓词绑定了参与比较的列，右侧可以是常量或另一列。</div>
<div class="sbs-row sbs-ctx">struct Condition {</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/common/common.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -34,6 +34,7 @@</div>
<div class="sbs-row sbs-ctx">// 在字面量的 C++ 值和记录里的定长字节之间传递数据。</div>
<div class="sbs-row sbs-ctx">struct Value {</div>
<div class="sbs-row sbs-ctx">    ColType type;  // type of value</div>
<div class="sbs-row sbs-add">    bool is_null = false;</div>
<div class="sbs-row sbs-ctx">    union {</div>
<div class="sbs-row sbs-ctx">        int int_val;      // int value</div>
<div class="sbs-row sbs-ctx">        std::int64_t bigint_val;</div>
<div class="sbs-hunk">@@ -84,6 +85,10 @@</div>
<div class="sbs-row sbs-ctx">    void init_raw(int len) {</div>
<div class="sbs-row sbs-ctx">        assert(raw == nullptr);</div>
<div class="sbs-row sbs-ctx">        raw = std::make_shared&lt;RmRecord&gt;(len);</div>
<div class="sbs-row sbs-add">        if (is_null) {</div>
<div class="sbs-row sbs-add">            std::memset(raw-&gt;data, 0, len);</div>
<div class="sbs-row sbs-add">            return;</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-ctx">        if (type == TYPE_INT) {</div>
<div class="sbs-row sbs-ctx">            assert(len == sizeof(int));</div>
<div class="sbs-row sbs-ctx">            *(int *)(raw-&gt;data) = int_val;</div>
<div class="sbs-hunk">@@ -106,7 +111,7 @@</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">enum CompOp { OP_EQ, OP_NE, OP_LT, OP_GT, OP_LE, OP_GE, OP_IS_NULL, OP_IS_NOT_NULL };</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 分析后的谓词绑定了参与比较的列，右侧可以是常量或另一列。</div>
<div class="sbs-row sbs-ctx">struct Condition {</div>
</div></div>
</div>
</div>

### `src/system/sm_meta.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/system/sm_meta.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -27,16 +27,16 @@</div>
<div class="sbs-row sbs-ctx">    int len;                // 字段长度</div>
<div class="sbs-row sbs-ctx">    int offset;             // 字段位于记录中的偏移量</div>
<div class="sbs-row sbs-ctx">    bool index;             /** unused */</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    friend std::ostream &amp;operator&lt;&lt;(std::ostream &amp;os, const ColMeta &amp;col) {</div>
<div class="sbs-row sbs-del">        // ColMeta中有各个基本类型的变量，然后调用重载的这些变量的操作符&lt;&lt;（具体实现逻辑在defs.h）</div>
<div class="sbs-row sbs-ctx">        return os &lt;&lt; col.tab_name &lt;&lt; ' ' &lt;&lt; col.name &lt;&lt; ' ' &lt;&lt; col.type &lt;&lt; ' ' &lt;&lt; col.len &lt;&lt; ' ' &lt;&lt; col.offset &lt;&lt; ' '</div>
<div class="sbs-row sbs-del">                  &lt;&lt; col.index;</div>
<div class="sbs-row sbs-del">    }</div>
<div class="sbs-row sbs-del">&nbsp;</div>
<div class="sbs-row sbs-del">    // 按序从流中读取列所属的表名、列名、类型、长度、偏移和索引标记。</div>
<div class="sbs-row sbs-ctx">    friend std::istream &amp;operator&gt;&gt;(std::istream &amp;is, ColMeta &amp;col) {</div>
<div class="sbs-row sbs-del">        return is &gt;&gt; col.tab_name &gt;&gt; col.name &gt;&gt; col.type &gt;&gt; col.len &gt;&gt; col.offset &gt;&gt; col.index;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -178,6 +178,32 @@</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">};</div>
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
<div class="sbs-row sbs-ctx">// 注意重载了操作符 &lt;&lt; 和 &gt;&gt;，这需要更底层同样重载TabMeta、ColMeta的操作符 &lt;&lt; 和 &gt;&gt;</div>
<div class="sbs-row sbs-ctx">/* 数据库元数据 */</div>
<div class="sbs-row sbs-ctx">class DbMeta {</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/system/sm_meta.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -27,16 +27,16 @@</div>
<div class="sbs-row sbs-ctx">    int len;                // 字段长度</div>
<div class="sbs-row sbs-ctx">    int offset;             // 字段位于记录中的偏移量</div>
<div class="sbs-row sbs-ctx">    bool index;             /** unused */</div>
<div class="sbs-row sbs-add">    bool not_null = false;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    friend std::ostream &amp;operator&lt;&lt;(std::ostream &amp;os, const ColMeta &amp;col) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        return os &lt;&lt; col.tab_name &lt;&lt; ' ' &lt;&lt; col.name &lt;&lt; ' ' &lt;&lt; col.type &lt;&lt; ' ' &lt;&lt; col.len &lt;&lt; ' ' &lt;&lt; col.offset &lt;&lt; ' '</div>
<div class="sbs-row sbs-add">                  &lt;&lt; col.index &lt;&lt; ' ' &lt;&lt; col.not_null;</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    // 按序从流中读取列所属的表名、列名、类型、长度、偏移、索引标记和非空标记。</div>
<div class="sbs-row sbs-ctx">    friend std::istream &amp;operator&gt;&gt;(std::istream &amp;is, ColMeta &amp;col) {</div>
<div class="sbs-row sbs-add">        return is &gt;&gt; col.tab_name &gt;&gt; col.name &gt;&gt; col.type &gt;&gt; col.len &gt;&gt; col.offset &gt;&gt; col.index &gt;&gt; col.not_null;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -178,6 +178,32 @@</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">/* NULL 位图辅助函数：位图紧跟定长列数据末尾，每列占 1 bit。 */</div>
<div class="sbs-row sbs-add">inline int null_bitmap_bytes(size_t col_count) {</div>
<div class="sbs-row sbs-add">    return static_cast&lt;int&gt;((col_count + 7) / 8);</div>
<div class="sbs-row sbs-add">}</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">inline int null_bitmap_offset(const TabMeta &amp;tab) {</div>
<div class="sbs-row sbs-add">    return tab.cols.empty() ? 0 : tab.cols.back().offset + tab.cols.back().len;</div>
<div class="sbs-row sbs-add">}</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">inline int null_bitmap_offset(const std::vector&lt;ColMeta&gt; &amp;cols) {</div>
<div class="sbs-row sbs-add">    return cols.empty() ? 0 : cols.back().offset + cols.back().len;</div>
<div class="sbs-row sbs-add">}</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">inline bool record_is_null(const char *data, int bm_off, size_t idx) {</div>
<div class="sbs-row sbs-add">    return ((static_cast&lt;unsigned char&gt;(data[bm_off + idx / 8]) &gt;&gt; (idx % 8)) &amp; 1u) != 0;</div>
<div class="sbs-row sbs-add">}</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">inline void record_set_null(char *data, int bm_off, size_t idx, bool is_null) {</div>
<div class="sbs-row sbs-add">    auto &amp;byte = reinterpret_cast&lt;unsigned char &amp;&gt;(data[bm_off + idx / 8]);</div>
<div class="sbs-row sbs-add">    if (is_null) {</div>
<div class="sbs-row sbs-add">        byte |= static_cast&lt;unsigned char&gt;(1u &lt;&lt; (idx % 8));</div>
<div class="sbs-row sbs-add">    } else {</div>
<div class="sbs-row sbs-add">        byte &amp;= static_cast&lt;unsigned char&gt;(~(1u &lt;&lt; (idx % 8)));</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">}</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 注意重载了操作符 &lt;&lt; 和 &gt;&gt;，这需要更底层同样重载TabMeta、ColMeta的操作符 &lt;&lt; 和 &gt;&gt;</div>
<div class="sbs-row sbs-ctx">/* 数据库元数据 */</div>
<div class="sbs-row sbs-ctx">class DbMeta {</div>
</div></div>
</div>
</div>

### `src/system/sm_manager.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/system/sm_manager.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -23,6 +23,7 @@</div>
<div class="sbs-row sbs-ctx">    std::string name;  // Column name</div>
<div class="sbs-row sbs-ctx">    ColType type;      // Type of column</div>
<div class="sbs-row sbs-ctx">    int len;           // Length of column，字段在一条记录中占用的字节数</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 系统管理器，负责元数据管理和DDL语句的执行 */</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/system/sm_manager.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -23,6 +23,7 @@</div>
<div class="sbs-row sbs-ctx">    std::string name;  // Column name</div>
<div class="sbs-row sbs-ctx">    ColType type;      // Type of column</div>
<div class="sbs-row sbs-ctx">    int len;           // Length of column，字段在一条记录中占用的字节数</div>
<div class="sbs-row sbs-add">    bool not_null = false;</div>
<div class="sbs-row sbs-ctx">};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 系统管理器，负责元数据管理和DDL语句的执行 */</div>
</div></div>
</div>
</div>

### `src/system/sm_manager.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/system/sm_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -277,17 +277,12 @@</div>
<div class="sbs-row sbs-ctx">    TabMeta tab;</div>
<div class="sbs-row sbs-ctx">    tab.name = tab_name;</div>
<div class="sbs-row sbs-ctx">    for (auto &amp;col_def : col_defs) {</div>
<div class="sbs-row sbs-del">        ColMeta col = {.tab_name = tab_name,</div>
<div class="sbs-row sbs-del">                       .name = col_def.name,</div>
<div class="sbs-row sbs-del">                       .type = col_def.type,</div>
<div class="sbs-row sbs-del">                       .len = col_def.len,</div>
<div class="sbs-row sbs-del">                       .offset = curr_offset,</div>
<div class="sbs-row sbs-del">                       .index = false};</div>
<div class="sbs-row sbs-ctx">        curr_offset += col_def.len;</div>
<div class="sbs-row sbs-ctx">        tab.cols.push_back(col);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    // Create &amp; open record file</div>
<div class="sbs-row sbs-del">    int record_size = curr_offset;  // record_size就是col meta所占的大小（表的元数据也是以记录的形式进行存储的）</div>
<div class="sbs-row sbs-ctx">    if (context != nullptr &amp;&amp; context-&gt;log_mgr_ != nullptr) {</div>
<div class="sbs-row sbs-ctx">        context-&gt;log_mgr_-&gt;log_reset_table(tab_name);</div>
<div class="sbs-row sbs-ctx">    }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/system/sm_manager.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -277,17 +277,12 @@</div>
<div class="sbs-row sbs-ctx">    TabMeta tab;</div>
<div class="sbs-row sbs-ctx">    tab.name = tab_name;</div>
<div class="sbs-row sbs-ctx">    for (auto &amp;col_def : col_defs) {</div>
<div class="sbs-row sbs-add">        ColMeta col = {tab_name, col_def.name, col_def.type, col_def.len, curr_offset, false, col_def.not_null};</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        curr_offset += col_def.len;</div>
<div class="sbs-row sbs-ctx">        tab.cols.push_back(col);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    // Create &amp; open record file</div>
<div class="sbs-row sbs-add">    int record_size = curr_offset + null_bitmap_bytes(tab.cols.size());</div>
<div class="sbs-row sbs-ctx">    if (context != nullptr &amp;&amp; context-&gt;log_mgr_ != nullptr) {</div>
<div class="sbs-row sbs-ctx">        context-&gt;log_mgr_-&gt;log_reset_table(tab_name);</div>
<div class="sbs-row sbs-ctx">    }</div>
</div></div>
</div>
</div>

### `src/analyze/analyze.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/analyze/analyze.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -80,10 +80,18 @@</div>
<div class="sbs-row sbs-ctx">            const auto column = table.get_col(assignment-&gt;col_name);</div>
<div class="sbs-row sbs-ctx">            Value value = convert_sv_value(assignment-&gt;val);</div>
<div class="sbs-row sbs-ctx">            // 浮点列接受整数字面量，例如 SET score = 0。</div>
<div class="sbs-row sbs-del">            if (column-&gt;type == TYPE_FLOAT &amp;&amp; value.type == TYPE_INT) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">                value.set_float(static_cast&lt;float&gt;(value.int_val));</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            value.coerce_for_assignment(column-&gt;type);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            value.init_raw(column-&gt;len);</div>
<div class="sbs-row sbs-ctx">            query-&gt;set_clauses.push_back(SetClause{TabCol{x-&gt;tab_name, assignment-&gt;col_name}, std::move(value)});</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-hunk">@@ -188,11 +196,21 @@</div>
<div class="sbs-row sbs-ctx">    for (auto &amp;cond : conds) {</div>
<div class="sbs-row sbs-ctx">        // Infer table name from column name</div>
<div class="sbs-row sbs-ctx">        cond.lhs_col = check_column(all_cols, cond.lhs_col);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        if (!cond.is_rhs_val) {</div>
<div class="sbs-row sbs-ctx">            cond.rhs_col = check_column(all_cols, cond.rhs_col);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        TabMeta &amp;lhs_tab = sm_manager_-&gt;db_.get_table(cond.lhs_col.tab_name);</div>
<div class="sbs-row sbs-ctx">        auto lhs_col = lhs_tab.get_col(cond.lhs_col.col_name);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        ColType lhs_type = lhs_col-&gt;type;</div>
<div class="sbs-row sbs-ctx">        ColType rhs_type;</div>
<div class="sbs-row sbs-ctx">        if (cond.is_rhs_val) {</div>
<div class="sbs-hunk">@@ -244,6 +262,9 @@</div>
<div class="sbs-row sbs-ctx">        val.set_float(float_lit-&gt;val);</div>
<div class="sbs-row sbs-ctx">    } else if (auto str_lit = std::dynamic_pointer_cast&lt;ast::StringLit&gt;(sv_val)) {</div>
<div class="sbs-row sbs-ctx">        val.set_str(str_lit-&gt;val);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    } else {</div>
<div class="sbs-row sbs-ctx">        throw InternalError("Unexpected sv value type");</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-hunk">@@ -255,6 +276,7 @@</div>
<div class="sbs-row sbs-ctx">    std::map&lt;ast::SvCompOp, CompOp&gt; m = {</div>
<div class="sbs-row sbs-ctx">        {ast::SV_OP_EQ, OP_EQ}, {ast::SV_OP_NE, OP_NE}, {ast::SV_OP_LT, OP_LT},</div>
<div class="sbs-row sbs-ctx">        {ast::SV_OP_GT, OP_GT}, {ast::SV_OP_LE, OP_LE}, {ast::SV_OP_GE, OP_GE},</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    };</div>
<div class="sbs-row sbs-ctx">    return m.at(op);</div>
<div class="sbs-row sbs-ctx">}</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/analyze/analyze.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -80,10 +80,18 @@</div>
<div class="sbs-row sbs-ctx">            const auto column = table.get_col(assignment-&gt;col_name);</div>
<div class="sbs-row sbs-ctx">            Value value = convert_sv_value(assignment-&gt;val);</div>
<div class="sbs-row sbs-ctx">            // 浮点列接受整数字面量，例如 SET score = 0。</div>
<div class="sbs-row sbs-add">            if (value.is_null) {</div>
<div class="sbs-row sbs-add">                if (column-&gt;not_null) {</div>
<div class="sbs-row sbs-add">                    throw InternalError("Column " + column-&gt;name + " cannot be NULL");</div>
<div class="sbs-row sbs-add">                }</div>
<div class="sbs-row sbs-add">                value.type = column-&gt;type;</div>
<div class="sbs-row sbs-add">            } else {</div>
<div class="sbs-row sbs-add">                // 浮点列接受整数字面量，例如 SET score = 0。</div>
<div class="sbs-row sbs-add">                if (column-&gt;type == TYPE_FLOAT &amp;&amp; value.type == TYPE_INT) {</div>
<div class="sbs-row sbs-ctx">                value.set_float(static_cast&lt;float&gt;(value.int_val));</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            value.coerce_for_assignment(column-&gt;type);</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-ctx">            value.init_raw(column-&gt;len);</div>
<div class="sbs-row sbs-ctx">            query-&gt;set_clauses.push_back(SetClause{TabCol{x-&gt;tab_name, assignment-&gt;col_name}, std::move(value)});</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-hunk">@@ -188,11 +196,21 @@</div>
<div class="sbs-row sbs-ctx">    for (auto &amp;cond : conds) {</div>
<div class="sbs-row sbs-ctx">        // Infer table name from column name</div>
<div class="sbs-row sbs-ctx">        cond.lhs_col = check_column(all_cols, cond.lhs_col);</div>
<div class="sbs-row sbs-add">        if (cond.op == OP_IS_NULL || cond.op == OP_IS_NOT_NULL) {</div>
<div class="sbs-row sbs-add">            cond.is_rhs_val = true;</div>
<div class="sbs-row sbs-add">            cond.rhs_val.is_null = true;</div>
<div class="sbs-row sbs-add">            continue;</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-ctx">        if (!cond.is_rhs_val) {</div>
<div class="sbs-row sbs-ctx">            cond.rhs_col = check_column(all_cols, cond.rhs_col);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        TabMeta &amp;lhs_tab = sm_manager_-&gt;db_.get_table(cond.lhs_col.tab_name);</div>
<div class="sbs-row sbs-ctx">        auto lhs_col = lhs_tab.get_col(cond.lhs_col.col_name);</div>
<div class="sbs-row sbs-add">        if (cond.is_rhs_val &amp;&amp; cond.rhs_val.is_null) {</div>
<div class="sbs-row sbs-add">            cond.rhs_val.type = lhs_col-&gt;type;</div>
<div class="sbs-row sbs-add">            cond.rhs_val.init_raw(lhs_col-&gt;len);</div>
<div class="sbs-row sbs-add">            continue;</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-ctx">        ColType lhs_type = lhs_col-&gt;type;</div>
<div class="sbs-row sbs-ctx">        ColType rhs_type;</div>
<div class="sbs-row sbs-ctx">        if (cond.is_rhs_val) {</div>
<div class="sbs-hunk">@@ -244,6 +262,9 @@</div>
<div class="sbs-row sbs-ctx">        val.set_float(float_lit-&gt;val);</div>
<div class="sbs-row sbs-ctx">    } else if (auto str_lit = std::dynamic_pointer_cast&lt;ast::StringLit&gt;(sv_val)) {</div>
<div class="sbs-row sbs-ctx">        val.set_str(str_lit-&gt;val);</div>
<div class="sbs-row sbs-add">    } else if (std::dynamic_pointer_cast&lt;ast::NullLit&gt;(sv_val)) {</div>
<div class="sbs-row sbs-add">        val.type = TYPE_INT;</div>
<div class="sbs-row sbs-add">        val.is_null = true;</div>
<div class="sbs-row sbs-ctx">    } else {</div>
<div class="sbs-row sbs-ctx">        throw InternalError("Unexpected sv value type");</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-hunk">@@ -255,6 +276,7 @@</div>
<div class="sbs-row sbs-ctx">    std::map&lt;ast::SvCompOp, CompOp&gt; m = {</div>
<div class="sbs-row sbs-ctx">        {ast::SV_OP_EQ, OP_EQ}, {ast::SV_OP_NE, OP_NE}, {ast::SV_OP_LT, OP_LT},</div>
<div class="sbs-row sbs-ctx">        {ast::SV_OP_GT, OP_GT}, {ast::SV_OP_LE, OP_LE}, {ast::SV_OP_GE, OP_GE},</div>
<div class="sbs-row sbs-add">        {ast::SV_OP_IS_NULL, OP_IS_NULL}, {ast::SV_OP_IS_NOT_NULL, OP_IS_NOT_NULL},</div>
<div class="sbs-row sbs-ctx">    };</div>
<div class="sbs-row sbs-ctx">    return m.at(op);</div>
<div class="sbs-row sbs-ctx">}</div>
</div></div>
</div>
</div>

### `src/optimizer/planner.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/optimizer/planner.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -34,7 +34,8 @@</div>
<div class="sbs-row sbs-ctx">            bool equal = false;</div>
<div class="sbs-row sbs-ctx">            bool range = false;</div>
<div class="sbs-row sbs-ctx">            for (const auto&amp; cond : curr_conds) {</div>
<div class="sbs-row sbs-del">                if (!cond.is_rhs_val || cond.lhs_col.tab_name != tab_name ||</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">                    cond.lhs_col.col_name != column.name || cond.rhs_val.type != column.type) {</div>
<div class="sbs-row sbs-ctx">                    continue;</div>
<div class="sbs-row sbs-ctx">                }</div>
<div class="sbs-hunk">@@ -350,9 +351,10 @@</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;ColDef&gt; col_defs;</div>
<div class="sbs-row sbs-ctx">        for (auto &amp;field : x-&gt;fields) {</div>
<div class="sbs-row sbs-ctx">            if (auto sv_col_def = std::dynamic_pointer_cast&lt;ast::ColDef&gt;(field)) {</div>
<div class="sbs-row sbs-del">                ColDef col_def = {.name = sv_col_def-&gt;col_name,</div>
<div class="sbs-row sbs-del">                                  .type = interp_sv_type(sv_col_def-&gt;type_len-&gt;type),</div>
<div class="sbs-row sbs-del">                                  .len = sv_col_def-&gt;type_len-&gt;len};</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">                col_defs.push_back(col_def);</div>
<div class="sbs-row sbs-ctx">            } else {</div>
<div class="sbs-row sbs-ctx">                throw InternalError("Unexpected field type");</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/planner.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -34,7 +34,8 @@</div>
<div class="sbs-row sbs-ctx">            bool equal = false;</div>
<div class="sbs-row sbs-ctx">            bool range = false;</div>
<div class="sbs-row sbs-ctx">            for (const auto&amp; cond : curr_conds) {</div>
<div class="sbs-row sbs-add">                if (!cond.is_rhs_val || cond.rhs_val.is_null ||</div>
<div class="sbs-row sbs-add">                    cond.op == OP_IS_NULL || cond.op == OP_IS_NOT_NULL || cond.lhs_col.tab_name != tab_name ||</div>
<div class="sbs-row sbs-ctx">                    cond.lhs_col.col_name != column.name || cond.rhs_val.type != column.type) {</div>
<div class="sbs-row sbs-ctx">                    continue;</div>
<div class="sbs-row sbs-ctx">                }</div>
<div class="sbs-hunk">@@ -350,9 +351,10 @@</div>
<div class="sbs-row sbs-ctx">        std::vector&lt;ColDef&gt; col_defs;</div>
<div class="sbs-row sbs-ctx">        for (auto &amp;field : x-&gt;fields) {</div>
<div class="sbs-row sbs-ctx">            if (auto sv_col_def = std::dynamic_pointer_cast&lt;ast::ColDef&gt;(field)) {</div>
<div class="sbs-row sbs-add">                ColDef col_def = { sv_col_def-&gt;col_name,</div>
<div class="sbs-row sbs-add">                                   interp_sv_type(sv_col_def-&gt;type_len-&gt;type),</div>
<div class="sbs-row sbs-add">                                   sv_col_def-&gt;type_len-&gt;len,</div>
<div class="sbs-row sbs-add">                                  sv_col_def-&gt;not_null};</div>
<div class="sbs-row sbs-ctx">                col_defs.push_back(col_def);</div>
<div class="sbs-row sbs-ctx">            } else {</div>
<div class="sbs-row sbs-ctx">                throw InternalError("Unexpected field type");</div>
</div></div>
</div>
</div>

### `src/execution/executor_abstract.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/executor_abstract.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -72,20 +72,38 @@</div>
<div class="sbs-row sbs-ctx">   protected:</div>
<div class="sbs-row sbs-ctx">    // 顺序扫描和连接共用条件判断。记录必须满足所有与 AND 对应的条件。</div>
<div class="sbs-row sbs-ctx">    bool matches_conditions(const RmRecord&amp; record, const std::vector&lt;ColMeta&gt;&amp; columns,</div>
<div class="sbs-row sbs-del">                            const std::vector&lt;Condition&gt;&amp; conditions) {</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; condition : conditions) {</div>
<div class="sbs-row sbs-del">            const auto&amp; lhs = *get_col(columns, condition.lhs_col);</div>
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
<div class="sbs-row sbs-ctx">            const char* lhs_data = record.data + lhs.offset;</div>
<div class="sbs-row sbs-ctx">            const char* rhs_data;</div>
<div class="sbs-row sbs-ctx">            ColType rhs_type;</div>
<div class="sbs-row sbs-ctx">            size_t rhs_len;</div>
<div class="sbs-row sbs-ctx">            // 比较右侧可以是分析阶段编码好的常量，也可以是当前记录中的另一列。</div>
<div class="sbs-row sbs-ctx">            if (condition.is_rhs_val) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">                rhs_data = condition.rhs_val.raw-&gt;data;</div>
<div class="sbs-row sbs-ctx">                rhs_type = condition.rhs_val.type;</div>
<div class="sbs-row sbs-ctx">                rhs_len = condition.rhs_val.raw-&gt;size;</div>
<div class="sbs-row sbs-ctx">            } else {</div>
<div class="sbs-row sbs-del">                const auto&amp; rhs = *get_col(columns, condition.rhs_col);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">                rhs_data = record.data + rhs.offset;</div>
<div class="sbs-row sbs-ctx">                rhs_type = rhs.type;</div>
<div class="sbs-row sbs-ctx">                rhs_len = rhs.len;</div>
<div class="sbs-hunk">@@ -119,6 +137,8 @@</div>
<div class="sbs-row sbs-ctx">            case OP_GT: return lhs &gt; rhs;</div>
<div class="sbs-row sbs-ctx">            case OP_LE: return lhs &lt;= rhs;</div>
<div class="sbs-row sbs-ctx">            case OP_GE: return lhs &gt;= rhs;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        throw InternalError("Unexpected comparison operator");</div>
<div class="sbs-row sbs-ctx">    }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/executor_abstract.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -72,20 +72,38 @@</div>
<div class="sbs-row sbs-ctx">   protected:</div>
<div class="sbs-row sbs-ctx">    // 顺序扫描和连接共用条件判断。记录必须满足所有与 AND 对应的条件。</div>
<div class="sbs-row sbs-ctx">    bool matches_conditions(const RmRecord&amp; record, const std::vector&lt;ColMeta&gt;&amp; columns,</div>
<div class="sbs-row sbs-add">                            const std::vector&lt;Condition&gt;&amp; conditions, int null_bm_off = -1) {</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; condition : conditions) {</div>
<div class="sbs-row sbs-add">            const auto lhs_it = get_col(columns, condition.lhs_col);</div>
<div class="sbs-row sbs-add">            const size_t lhs_idx = static_cast&lt;size_t&gt;(lhs_it - columns.begin());</div>
<div class="sbs-row sbs-add">            const bool lhs_null = null_bm_off &gt;= 0 &amp;&amp; record_is_null(record.data, null_bm_off, lhs_idx);</div>
<div class="sbs-row sbs-add">            if (condition.op == OP_IS_NULL) {</div>
<div class="sbs-row sbs-add">                if (!lhs_null) return false;</div>
<div class="sbs-row sbs-add">                continue;</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            if (condition.op == OP_IS_NOT_NULL) {</div>
<div class="sbs-row sbs-add">                if (lhs_null) return false;</div>
<div class="sbs-row sbs-add">                continue;</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            if (lhs_null) {</div>
<div class="sbs-row sbs-add">                return false;</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            const auto&amp; lhs = *lhs_it;</div>
<div class="sbs-row sbs-ctx">            const char* lhs_data = record.data + lhs.offset;</div>
<div class="sbs-row sbs-ctx">            const char* rhs_data;</div>
<div class="sbs-row sbs-ctx">            ColType rhs_type;</div>
<div class="sbs-row sbs-ctx">            size_t rhs_len;</div>
<div class="sbs-row sbs-ctx">            // 比较右侧可以是分析阶段编码好的常量，也可以是当前记录中的另一列。</div>
<div class="sbs-row sbs-ctx">            if (condition.is_rhs_val) {</div>
<div class="sbs-row sbs-add">                if (condition.rhs_val.is_null) return false;</div>
<div class="sbs-row sbs-ctx">                rhs_data = condition.rhs_val.raw-&gt;data;</div>
<div class="sbs-row sbs-ctx">                rhs_type = condition.rhs_val.type;</div>
<div class="sbs-row sbs-ctx">                rhs_len = condition.rhs_val.raw-&gt;size;</div>
<div class="sbs-row sbs-ctx">            } else {</div>
<div class="sbs-row sbs-add">                const auto rhs_it = get_col(columns, condition.rhs_col);</div>
<div class="sbs-row sbs-add">                const size_t rhs_idx = static_cast&lt;size_t&gt;(rhs_it - columns.begin());</div>
<div class="sbs-row sbs-add">                if (null_bm_off &gt;= 0 &amp;&amp; record_is_null(record.data, null_bm_off, rhs_idx)) return false;</div>
<div class="sbs-row sbs-add">                const auto&amp; rhs = *rhs_it;</div>
<div class="sbs-row sbs-ctx">                rhs_data = record.data + rhs.offset;</div>
<div class="sbs-row sbs-ctx">                rhs_type = rhs.type;</div>
<div class="sbs-row sbs-ctx">                rhs_len = rhs.len;</div>
<div class="sbs-hunk">@@ -119,6 +137,8 @@</div>
<div class="sbs-row sbs-ctx">            case OP_GT: return lhs &gt; rhs;</div>
<div class="sbs-row sbs-ctx">            case OP_LE: return lhs &lt;= rhs;</div>
<div class="sbs-row sbs-ctx">            case OP_GE: return lhs &gt;= rhs;</div>
<div class="sbs-row sbs-add">            case OP_IS_NULL:</div>
<div class="sbs-row sbs-add">            case OP_IS_NOT_NULL: return false;</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        throw InternalError("Unexpected comparison operator");</div>
<div class="sbs-row sbs-ctx">    }</div>
</div></div>
</div>
</div>

### `src/execution/executor_insert.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/executor_insert.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -41,12 +41,22 @@</div>
<div class="sbs-row sbs-ctx">    // 检查并编码各列值，将记录写入数据文件并为已有索引插入键值。</div>
<div class="sbs-row sbs-ctx">    std::unique_ptr&lt;RmRecord&gt; Next() override {</div>
<div class="sbs-row sbs-ctx">        RmRecord rec(fh_-&gt;get_file_hdr().record_size);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        for (size_t i = 0; i &lt; values_.size(); i++) {</div>
<div class="sbs-row sbs-ctx">            auto &amp;col = tab_.cols[i];</div>
<div class="sbs-row sbs-ctx">            auto &amp;val = values_[i];</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            val.coerce_for_assignment(col.type);</div>
<div class="sbs-row sbs-ctx">            val.init_raw(col.len);</div>
<div class="sbs-row sbs-ctx">            memcpy(rec.data + col.offset, val.raw-&gt;data, col.len);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        Transaction* txn = context_ == nullptr ? nullptr : context_-&gt;txn_;</div>
<div class="sbs-row sbs-ctx">        LockManager* lock_mgr = context_ == nullptr ? nullptr : context_-&gt;lock_mgr_;</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/executor_insert.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -41,12 +41,22 @@</div>
<div class="sbs-row sbs-ctx">    // 检查并编码各列值，将记录写入数据文件并为已有索引插入键值。</div>
<div class="sbs-row sbs-ctx">    std::unique_ptr&lt;RmRecord&gt; Next() override {</div>
<div class="sbs-row sbs-ctx">        RmRecord rec(fh_-&gt;get_file_hdr().record_size);</div>
<div class="sbs-row sbs-add">        std::memset(rec.data, 0, rec.size);</div>
<div class="sbs-row sbs-add">        const int bm_off = null_bitmap_offset(tab_);</div>
<div class="sbs-row sbs-ctx">        for (size_t i = 0; i &lt; values_.size(); i++) {</div>
<div class="sbs-row sbs-ctx">            auto &amp;col = tab_.cols[i];</div>
<div class="sbs-row sbs-ctx">            auto &amp;val = values_[i];</div>
<div class="sbs-row sbs-add">            if (val.is_null) {</div>
<div class="sbs-row sbs-add">                if (col.not_null) {</div>
<div class="sbs-row sbs-add">                    throw InternalError("Column " + col.name + " cannot be NULL");</div>
<div class="sbs-row sbs-add">                }</div>
<div class="sbs-row sbs-add">                record_set_null(rec.data, bm_off, i, true);</div>
<div class="sbs-row sbs-add">                continue;</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-ctx">            val.coerce_for_assignment(col.type);</div>
<div class="sbs-row sbs-ctx">            val.init_raw(col.len);</div>
<div class="sbs-row sbs-ctx">            memcpy(rec.data + col.offset, val.raw-&gt;data, col.len);</div>
<div class="sbs-row sbs-add">            record_set_null(rec.data, bm_off, i, false);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        Transaction* txn = context_ == nullptr ? nullptr : context_-&gt;txn_;</div>
<div class="sbs-row sbs-ctx">        LockManager* lock_mgr = context_ == nullptr ? nullptr : context_-&gt;lock_mgr_;</div>
</div></div>
</div>
</div>

### `src/execution/executor_update.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/executor_update.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -67,8 +67,14 @@</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            auto before = fh_-&gt;get_record(rid, context_);</div>
<div class="sbs-row sbs-ctx">            RmRecord after(*before);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">            for (const auto&amp; assignment : set_clauses_) {</div>
<div class="sbs-row sbs-ctx">                const auto col = tab_.get_col(assignment.lhs.col_name);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">                std::memcpy(after.data + col-&gt;offset, assignment.rhs.raw-&gt;data, col-&gt;len);</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            sm_manager_-&gt;check_index_keys(tab_, after.data, &amp;rid, txn, lock_mgr);</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/executor_update.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -67,8 +67,14 @@</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            auto before = fh_-&gt;get_record(rid, context_);</div>
<div class="sbs-row sbs-ctx">            RmRecord after(*before);</div>
<div class="sbs-row sbs-add">            const int bm_off = null_bitmap_offset(tab_);</div>
<div class="sbs-row sbs-ctx">            for (const auto&amp; assignment : set_clauses_) {</div>
<div class="sbs-row sbs-ctx">                const auto col = tab_.get_col(assignment.lhs.col_name);</div>
<div class="sbs-row sbs-add">                const size_t col_idx = static_cast&lt;size_t&gt;(col - tab_.cols.begin());</div>
<div class="sbs-row sbs-add">                if (col-&gt;not_null &amp;&amp; assignment.rhs.is_null) {</div>
<div class="sbs-row sbs-add">                    throw InternalError("Column " + col-&gt;name + " cannot be NULL");</div>
<div class="sbs-row sbs-add">                }</div>
<div class="sbs-row sbs-add">                record_set_null(after.data, bm_off, col_idx, assignment.rhs.is_null);</div>
<div class="sbs-row sbs-ctx">                std::memcpy(after.data + col-&gt;offset, assignment.rhs.raw-&gt;data, col-&gt;len);</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-row sbs-ctx">            sm_manager_-&gt;check_index_keys(tab_, after.data, &amp;rid, txn, lock_mgr);</div>
</div></div>
</div>
</div>

### `src/execution/executor_seq_scan.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/executor_seq_scan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -37,7 +37,7 @@</div>
<div class="sbs-row sbs-ctx">        current_record_.reset();</div>
<div class="sbs-row sbs-ctx">        while (!scan_-&gt;is_end()) {</div>
<div class="sbs-row sbs-ctx">            auto record = fh_-&gt;get_record(scan_-&gt;rid(), context_);</div>
<div class="sbs-row sbs-del">            if (matches_conditions(*record, cols_, fed_conds_)) {</div>
<div class="sbs-row sbs-ctx">                rid_ = scan_-&gt;rid();</div>
<div class="sbs-row sbs-ctx">                current_record_ = std::move(record);</div>
<div class="sbs-row sbs-ctx">                return;</div>
<div class="sbs-hunk">@@ -87,6 +87,9 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 判断当前是否还有可输出的记录。</div>
<div class="sbs-row sbs-ctx">    bool is_end() const override { return current_record_ == nullptr; }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 返回表中一条定长记录占用的字节数。</div>
<div class="sbs-row sbs-ctx">    size_t tupleLen() const override { return len_; }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/executor_seq_scan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -37,7 +37,7 @@</div>
<div class="sbs-row sbs-ctx">        current_record_.reset();</div>
<div class="sbs-row sbs-ctx">        while (!scan_-&gt;is_end()) {</div>
<div class="sbs-row sbs-ctx">            auto record = fh_-&gt;get_record(scan_-&gt;rid(), context_);</div>
<div class="sbs-row sbs-add">            if (matches_conditions(*record, cols_, fed_conds_, null_bitmap_offset(cols_))) {</div>
<div class="sbs-row sbs-ctx">                rid_ = scan_-&gt;rid();</div>
<div class="sbs-row sbs-ctx">                current_record_ = std::move(record);</div>
<div class="sbs-row sbs-ctx">                return;</div>
<div class="sbs-hunk">@@ -87,6 +87,9 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 判断当前是否还有可输出的记录。</div>
<div class="sbs-row sbs-ctx">    bool is_end() const override { return current_record_ == nullptr; }</div>
<div class="sbs-row sbs-add">    bool is_null(size_t column) const override {</div>
<div class="sbs-row sbs-add">        return current_record_ != nullptr &amp;&amp; record_is_null(current_record_-&gt;data, null_bitmap_offset(cols_), column);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 返回表中一条定长记录占用的字节数。</div>
<div class="sbs-row sbs-ctx">    size_t tupleLen() const override { return len_; }</div>
</div></div>
</div>
</div>

### `src/execution/executor_index_scan.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/executor_index_scan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -55,7 +55,7 @@</div>
<div class="sbs-row sbs-ctx">        while (!scan_-&gt;is_end()) {</div>
<div class="sbs-row sbs-ctx">            const Rid candidate = scan_-&gt;rid();</div>
<div class="sbs-row sbs-ctx">            auto record = file_-&gt;get_record(candidate, context_);</div>
<div class="sbs-row sbs-del">            if (matches_conditions(*record, columns_, conditions_)) {</div>
<div class="sbs-row sbs-ctx">                current_rid_ = candidate;</div>
<div class="sbs-row sbs-ctx">                current_ = std::move(record);</div>
<div class="sbs-row sbs-ctx">                return;</div>
<div class="sbs-hunk">@@ -147,6 +147,9 @@</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    bool is_end() const override { return current_ == nullptr; }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    size_t tupleLen() const override { return file_-&gt;get_file_hdr().record_size; }</div>
<div class="sbs-row sbs-ctx">    const std::vector&lt;ColMeta&gt;&amp; cols() const override { return columns_; }</div>
<div class="sbs-row sbs-ctx">    std::unique_ptr&lt;RmRecord&gt; Next() override {</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/executor_index_scan.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -55,7 +55,7 @@</div>
<div class="sbs-row sbs-ctx">        while (!scan_-&gt;is_end()) {</div>
<div class="sbs-row sbs-ctx">            const Rid candidate = scan_-&gt;rid();</div>
<div class="sbs-row sbs-ctx">            auto record = file_-&gt;get_record(candidate, context_);</div>
<div class="sbs-row sbs-add">            if (matches_conditions(*record, columns_, conditions_, null_bitmap_offset(columns_))) {</div>
<div class="sbs-row sbs-ctx">                current_rid_ = candidate;</div>
<div class="sbs-row sbs-ctx">                current_ = std::move(record);</div>
<div class="sbs-row sbs-ctx">                return;</div>
<div class="sbs-hunk">@@ -147,6 +147,9 @@</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    bool is_end() const override { return current_ == nullptr; }</div>
<div class="sbs-row sbs-add">    bool is_null(size_t column) const override {</div>
<div class="sbs-row sbs-add">        return current_ != nullptr &amp;&amp; record_is_null(current_-&gt;data, null_bitmap_offset(columns_), column);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">    size_t tupleLen() const override { return file_-&gt;get_file_hdr().record_size; }</div>
<div class="sbs-row sbs-ctx">    const std::vector&lt;ColMeta&gt;&amp; cols() const override { return columns_; }</div>
<div class="sbs-row sbs-ctx">    std::unique_ptr&lt;RmRecord&gt; Next() override {</div>
</div></div>
</div>
</div>

### `src/execution/executor_projection.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/executor_projection.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -70,6 +70,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 根据子算子的游标状态判断投影结果是否结束。</div>
<div class="sbs-row sbs-ctx">    bool is_end() const override { return prev_-&gt;is_end(); }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 返回所选字段组成的输出记录长度。</div>
<div class="sbs-row sbs-ctx">    size_t tupleLen() const override { return len_; }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/executor_projection.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -70,6 +70,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 根据子算子的游标状态判断投影结果是否结束。</div>
<div class="sbs-row sbs-ctx">    bool is_end() const override { return prev_-&gt;is_end(); }</div>
<div class="sbs-row sbs-add">    bool is_null(size_t column) const override { return prev_-&gt;is_null(sel_idxs_[column]); }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 返回所选字段组成的输出记录长度。</div>
<div class="sbs-row sbs-ctx">    size_t tupleLen() const override { return len_; }</div>
</div></div>
</div>
</div>

### `src/execution/execution_sort.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/execution/execution_sort.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -18,30 +18,54 @@</div>
<div class="sbs-row sbs-ctx">class SortExecutor : public AbstractExecutor {</div>
<div class="sbs-row sbs-ctx">    using File = std::unique_ptr&lt;std::FILE, decltype(&amp;std::fclose)&gt;;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    struct RunRow {</div>
<div class="sbs-row sbs-ctx">        size_t run;</div>
<div class="sbs-row sbs-del">        std::shared_ptr&lt;RmRecord&gt; row;</div>
<div class="sbs-row sbs-ctx">    };</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    struct MergeOrder {</div>
<div class="sbs-row sbs-ctx">        const SortExecutor* owner;</div>
<div class="sbs-row sbs-ctx">        bool operator()(const RunRow&amp; a, const RunRow&amp; b) const {</div>
<div class="sbs-row sbs-del">            const int order = owner-&gt;compare(*a.row, *b.row);</div>
<div class="sbs-row sbs-ctx">            return order == 0 ? a.run &gt; b.run : order &gt; 0;</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">    };</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::unique_ptr&lt;AbstractExecutor&gt; child_;</div>
<div class="sbs-row sbs-del">    std::vector&lt;std::pair&lt;ColMeta, bool&gt;&gt; keys_;</div>
<div class="sbs-row sbs-ctx">    std::optional&lt;size_t&gt; limit_;</div>
<div class="sbs-row sbs-ctx">    size_t emitted_ = 0;</div>
<div class="sbs-row sbs-del">    std::vector&lt;std::unique_ptr&lt;RmRecord&gt;&gt; memory_;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;File&gt; runs_;</div>
<div class="sbs-row sbs-ctx">    std::priority_queue&lt;RunRow, std::vector&lt;RunRow&gt;, MergeOrder&gt; merge_{MergeOrder{this}};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-del">    int compare(const RmRecord&amp; lhs, const RmRecord&amp; rhs) const {</div>
<div class="sbs-row sbs-del">        for (const auto&amp; [column, descending] : keys_) {</div>
<div class="sbs-row sbs-del">            const auto result = ix_compare(lhs.data + column.offset, rhs.data + column.offset, column.type, column.len);</div>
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
<div class="sbs-row sbs-ctx">            if (result != 0) {</div>
<div class="sbs-row sbs-ctx">                if (!descending) {</div>
<div class="sbs-row sbs-ctx">                    return result;</div>
<div class="sbs-hunk">@@ -60,16 +84,37 @@</div>
<div class="sbs-row sbs-ctx">        return file;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-del">    void write_row(std::FILE* file, const RmRecord&amp; row) {</div>
<div class="sbs-row sbs-del">        if (std::fwrite(row.data, tupleLen(), 1, file) != 1) {</div>
<div class="sbs-row sbs-ctx">            throw UnixError();</div>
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
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    void read_head(size_t i) {</div>
<div class="sbs-row sbs-ctx">        auto row = std::make_shared&lt;RmRecord&gt;(tupleLen());</div>
<div class="sbs-row sbs-ctx">        if (std::fread(row-&gt;data, tupleLen(), 1, runs_[i].get()) == 1) {</div>
<div class="sbs-row sbs-del">            merge_.push({i, std::move(row)});</div>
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
<div class="sbs-row sbs-ctx">        } else if (std::ferror(runs_[i].get())) {</div>
<div class="sbs-row sbs-ctx">            throw UnixError();</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-hunk">@@ -88,7 +133,7 @@</div>
<div class="sbs-row sbs-ctx">        while (!merge_.empty()) {</div>
<div class="sbs-row sbs-ctx">            const auto row = merge_.top();</div>
<div class="sbs-row sbs-ctx">            merge_.pop();</div>
<div class="sbs-row sbs-del">            write_row(output.get(), *row.row);</div>
<div class="sbs-row sbs-ctx">            read_head(row.run);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        runs_.clear();</div>
<div class="sbs-hunk">@@ -97,7 +142,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    void sort_memory() {</div>
<div class="sbs-row sbs-ctx">        std::stable_sort(memory_.begin(), memory_.end(), [this](const auto&amp; a, const auto&amp; b) {</div>
<div class="sbs-row sbs-del">            return compare(*a, *b) &lt; 0;</div>
<div class="sbs-row sbs-ctx">        });</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -105,7 +150,7 @@</div>
<div class="sbs-row sbs-ctx">        sort_memory();</div>
<div class="sbs-row sbs-ctx">        auto run = temp_run();</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; row : memory_) {</div>
<div class="sbs-row sbs-del">            write_row(run.get(), *row);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        memory_.clear();</div>
<div class="sbs-row sbs-ctx">        runs_.push_back(std::move(run));</div>
<div class="sbs-hunk">@@ -118,7 +163,8 @@</div>
<div class="sbs-row sbs-ctx">    SortExecutor(std::unique_ptr&lt;AbstractExecutor&gt; child, const std::vector&lt;SortKey&gt;&amp; keys,</div>
<div class="sbs-row sbs-ctx">                 std::optional&lt;size_t&gt; limit) : child_(std::move(child)), limit_(limit) {</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; [column, descending] : keys) {</div>
<div class="sbs-row sbs-del">            keys_.emplace_back(*get_col(child_-&gt;cols(), column), descending);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -139,7 +185,7 @@</div>
<div class="sbs-row sbs-ctx">        // 结果超过内存预算时生成磁盘归并段，输出时每段只保留一行。</div>
<div class="sbs-row sbs-ctx">        const size_t max_rows = std::max&lt;size_t&gt;(1, 8 * 1024 * 1024 / (tupleLen() + sizeof(RmRecord) + sizeof(void*)));</div>
<div class="sbs-row sbs-ctx">        for (; !child_-&gt;is_end(); child_-&gt;nextTuple()) {</div>
<div class="sbs-row sbs-del">            memory_.push_back(child_-&gt;Next());</div>
<div class="sbs-row sbs-ctx">            if (memory_.size() == max_rows) {</div>
<div class="sbs-row sbs-ctx">                spill();</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-hunk">@@ -187,10 +233,15 @@</div>
<div class="sbs-row sbs-ctx">        if (keys_.empty()) {</div>
<div class="sbs-row sbs-ctx">            return child_-&gt;Next();</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-del">        return std::make_unique&lt;RmRecord&gt;(runs_.empty() ? *memory_[emitted_] : *merge_.top().row);</div>
<div class="sbs-row sbs-del">    }</div>
<div class="sbs-row sbs-del">&nbsp;</div>
<div class="sbs-row sbs-del">    bool is_null(size_t column) const override { return keys_.empty() &amp;&amp; child_-&gt;is_null(column); }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    size_t tupleLen() const override { return child_-&gt;tupleLen(); }</div>
<div class="sbs-row sbs-ctx">    const std::vector&lt;ColMeta&gt;&amp; cols() const override { return child_-&gt;cols(); }</div>
<div class="sbs-row sbs-ctx">    Rid &amp;rid() override { return _abstract_rid; }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/execution/execution_sort.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -18,30 +18,54 @@</div>
<div class="sbs-row sbs-ctx">class SortExecutor : public AbstractExecutor {</div>
<div class="sbs-row sbs-ctx">    using File = std::unique_ptr&lt;std::FILE, decltype(&amp;std::fclose)&gt;;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">    struct SortEntry {</div>
<div class="sbs-row sbs-add">        std::shared_ptr&lt;RmRecord&gt; row;</div>
<div class="sbs-row sbs-add">        std::vector&lt;bool&gt; nulls;</div>
<div class="sbs-row sbs-add">    };</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-ctx">    struct RunRow {</div>
<div class="sbs-row sbs-ctx">        size_t run;</div>
<div class="sbs-row sbs-add">        SortEntry entry;</div>
<div class="sbs-row sbs-ctx">    };</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    struct MergeOrder {</div>
<div class="sbs-row sbs-ctx">        const SortExecutor* owner;</div>
<div class="sbs-row sbs-ctx">        bool operator()(const RunRow&amp; a, const RunRow&amp; b) const {</div>
<div class="sbs-row sbs-add">            const int order = owner-&gt;compare(a.entry, b.entry);</div>
<div class="sbs-row sbs-ctx">            return order == 0 ? a.run &gt; b.run : order &gt; 0;</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">    };</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::unique_ptr&lt;AbstractExecutor&gt; child_;</div>
<div class="sbs-row sbs-add">    std::vector&lt;std::pair&lt;std::pair&lt;ColMeta, size_t&gt;, bool&gt;&gt; keys_;</div>
<div class="sbs-row sbs-ctx">    std::optional&lt;size_t&gt; limit_;</div>
<div class="sbs-row sbs-ctx">    size_t emitted_ = 0;</div>
<div class="sbs-row sbs-add">    std::vector&lt;SortEntry&gt; memory_;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;File&gt; runs_;</div>
<div class="sbs-row sbs-ctx">    std::priority_queue&lt;RunRow, std::vector&lt;RunRow&gt;, MergeOrder&gt; merge_{MergeOrder{this}};</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">    size_t null_bytes() const { return (child_-&gt;cols().size() + 7) / 8; }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    std::vector&lt;bool&gt; capture_nulls() const {</div>
<div class="sbs-row sbs-add">        std::vector&lt;bool&gt; flags(child_-&gt;cols().size(), false);</div>
<div class="sbs-row sbs-add">        for (size_t i = 0; i &lt; flags.size(); ++i) {</div>
<div class="sbs-row sbs-add">            flags[i] = child_-&gt;is_null(i);</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        return flags;</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    int compare(const SortEntry&amp; lhs, const SortEntry&amp; rhs) const {</div>
<div class="sbs-row sbs-add">        for (const auto&amp; [col_pair, descending] : keys_) {</div>
<div class="sbs-row sbs-add">            const auto&amp; column = col_pair.first;</div>
<div class="sbs-row sbs-add">            const size_t idx = col_pair.second;</div>
<div class="sbs-row sbs-add">            const bool ln = idx &lt; lhs.nulls.size() &amp;&amp; lhs.nulls[idx];</div>
<div class="sbs-row sbs-add">            const bool rn = idx &lt; rhs.nulls.size() &amp;&amp; rhs.nulls[idx];</div>
<div class="sbs-row sbs-add">            if (ln != rn) {</div>
<div class="sbs-row sbs-add">                const int null_order = ln ? -1 : 1;</div>
<div class="sbs-row sbs-add">                return descending ? -null_order : null_order;</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            if (ln &amp;&amp; rn) continue;</div>
<div class="sbs-row sbs-add">            const auto result = ix_compare(lhs.row-&gt;data + column.offset, rhs.row-&gt;data + column.offset, column.type, column.len);</div>
<div class="sbs-row sbs-ctx">            if (result != 0) {</div>
<div class="sbs-row sbs-ctx">                if (!descending) {</div>
<div class="sbs-row sbs-ctx">                    return result;</div>
<div class="sbs-hunk">@@ -60,16 +84,37 @@</div>
<div class="sbs-row sbs-ctx">        return file;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-add">    void write_row(std::FILE* file, const SortEntry&amp; entry) {</div>
<div class="sbs-row sbs-add">        if (std::fwrite(entry.row-&gt;data, tupleLen(), 1, file) != 1) {</div>
<div class="sbs-row sbs-ctx">            throw UnixError();</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        const size_t nb = null_bytes();</div>
<div class="sbs-row sbs-add">        if (nb &gt; 0) {</div>
<div class="sbs-row sbs-add">            std::vector&lt;unsigned char&gt; bm(nb, 0);</div>
<div class="sbs-row sbs-add">            for (size_t i = 0; i &lt; entry.nulls.size(); ++i) {</div>
<div class="sbs-row sbs-add">                if (entry.nulls[i]) bm[i / 8] |= static_cast&lt;unsigned char&gt;(1u &lt;&lt; (i % 8));</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            if (std::fwrite(bm.data(), nb, 1, file) != 1) {</div>
<div class="sbs-row sbs-add">                throw UnixError();</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    void read_head(size_t i) {</div>
<div class="sbs-row sbs-ctx">        auto row = std::make_shared&lt;RmRecord&gt;(tupleLen());</div>
<div class="sbs-row sbs-ctx">        if (std::fread(row-&gt;data, tupleLen(), 1, runs_[i].get()) == 1) {</div>
<div class="sbs-row sbs-add">            const size_t nb = null_bytes();</div>
<div class="sbs-row sbs-add">            std::vector&lt;bool&gt; flags(child_-&gt;cols().size(), false);</div>
<div class="sbs-row sbs-add">            if (nb &gt; 0) {</div>
<div class="sbs-row sbs-add">                std::vector&lt;unsigned char&gt; bm(nb, 0);</div>
<div class="sbs-row sbs-add">                if (std::fread(bm.data(), nb, 1, runs_[i].get()) != 1) {</div>
<div class="sbs-row sbs-add">                    throw UnixError();</div>
<div class="sbs-row sbs-add">                }</div>
<div class="sbs-row sbs-add">                for (size_t c = 0; c &lt; flags.size(); ++c) {</div>
<div class="sbs-row sbs-add">                    flags[c] = ((bm[c / 8] &gt;&gt; (c % 8)) &amp; 1u) != 0;</div>
<div class="sbs-row sbs-add">                }</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">            merge_.push({i, {std::move(row), std::move(flags)}});</div>
<div class="sbs-row sbs-ctx">        } else if (std::ferror(runs_[i].get())) {</div>
<div class="sbs-row sbs-ctx">            throw UnixError();</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-hunk">@@ -88,7 +133,7 @@</div>
<div class="sbs-row sbs-ctx">        while (!merge_.empty()) {</div>
<div class="sbs-row sbs-ctx">            const auto row = merge_.top();</div>
<div class="sbs-row sbs-ctx">            merge_.pop();</div>
<div class="sbs-row sbs-add">            write_row(output.get(), row.entry);</div>
<div class="sbs-row sbs-ctx">            read_head(row.run);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        runs_.clear();</div>
<div class="sbs-hunk">@@ -97,7 +142,7 @@</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    void sort_memory() {</div>
<div class="sbs-row sbs-ctx">        std::stable_sort(memory_.begin(), memory_.end(), [this](const auto&amp; a, const auto&amp; b) {</div>
<div class="sbs-row sbs-add">            return compare(a, b) &lt; 0;</div>
<div class="sbs-row sbs-ctx">        });</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -105,7 +150,7 @@</div>
<div class="sbs-row sbs-ctx">        sort_memory();</div>
<div class="sbs-row sbs-ctx">        auto run = temp_run();</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; row : memory_) {</div>
<div class="sbs-row sbs-add">            write_row(run.get(), row);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">        memory_.clear();</div>
<div class="sbs-row sbs-ctx">        runs_.push_back(std::move(run));</div>
<div class="sbs-hunk">@@ -118,7 +163,8 @@</div>
<div class="sbs-row sbs-ctx">    SortExecutor(std::unique_ptr&lt;AbstractExecutor&gt; child, const std::vector&lt;SortKey&gt;&amp; keys,</div>
<div class="sbs-row sbs-ctx">                 std::optional&lt;size_t&gt; limit) : child_(std::move(child)), limit_(limit) {</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; [column, descending] : keys) {</div>
<div class="sbs-row sbs-add">            auto pos = get_col(child_-&gt;cols(), column);</div>
<div class="sbs-row sbs-add">            keys_.emplace_back(std::make_pair(*pos, static_cast&lt;size_t&gt;(pos - child_-&gt;cols().begin())), descending);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -139,7 +185,7 @@</div>
<div class="sbs-row sbs-ctx">        // 结果超过内存预算时生成磁盘归并段，输出时每段只保留一行。</div>
<div class="sbs-row sbs-ctx">        const size_t max_rows = std::max&lt;size_t&gt;(1, 8 * 1024 * 1024 / (tupleLen() + sizeof(RmRecord) + sizeof(void*)));</div>
<div class="sbs-row sbs-ctx">        for (; !child_-&gt;is_end(); child_-&gt;nextTuple()) {</div>
<div class="sbs-row sbs-add">            memory_.push_back({std::shared_ptr&lt;RmRecord&gt;(child_-&gt;Next().release()), capture_nulls()});</div>
<div class="sbs-row sbs-ctx">            if (memory_.size() == max_rows) {</div>
<div class="sbs-row sbs-ctx">                spill();</div>
<div class="sbs-row sbs-ctx">            }</div>
<div class="sbs-hunk">@@ -187,10 +233,15 @@</div>
<div class="sbs-row sbs-ctx">        if (keys_.empty()) {</div>
<div class="sbs-row sbs-ctx">            return child_-&gt;Next();</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-add">        return std::make_unique&lt;RmRecord&gt;(runs_.empty() ? *memory_[emitted_].row : *merge_.top().entry.row);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">    bool is_null(size_t column) const override {</div>
<div class="sbs-row sbs-add">        if (is_end()) return false;</div>
<div class="sbs-row sbs-add">        if (keys_.empty()) return child_-&gt;is_null(column);</div>
<div class="sbs-row sbs-add">        const auto&amp; flags = runs_.empty() ? memory_[emitted_].nulls : merge_.top().entry.nulls;</div>
<div class="sbs-row sbs-add">        return column &lt; flags.size() &amp;&amp; flags[column];</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">    size_t tupleLen() const override { return child_-&gt;tupleLen(); }</div>
<div class="sbs-row sbs-ctx">    const std::vector&lt;ColMeta&gt;&amp; cols() const override { return child_-&gt;cols(); }</div>
<div class="sbs-row sbs-ctx">    Rid &amp;rid() override { return _abstract_rid; }</div>
</div></div>
</div>
</div>

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table u(id int not null, name char(8));
insert into u values(1, 'alice');
insert into u values(2, NULL);
select id, name from u order by id;
insert into u values(NULL, 'bob');
update u set id = NULL where id = 1;
update u set name = NULL where id = 1;
select id, name from u where id = 1;
```

**结果核对（output.txt 增量）**

```text
--- 第 4 条 ---
| id | name |
| 1 | alice |
| 2 | NULL |
--- 第 5 条 ---
failure
--- 第 6 条 ---
failure
--- 第 8 条 ---
| id | name |
| 1 | NULL |
```

> **预期失败**：以上 `insert into u values(NULL, 'bob');`、`update u set id = NULL where id = 1;` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：30 DATE 与 TIME](./30_DATE_与_TIME.md) | [下一篇：32 PRIMARY KEY 主键 →](./32_PRIMARY_KEY_主键.md)
