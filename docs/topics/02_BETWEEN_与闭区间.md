# 02 BETWEEN 与闭区间

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：01 不等号 !=](./01_不等号_neq.md) | [下一篇：03 NOT BETWEEN 否定闭区间 →](./03_NOT_BETWEEN_否定闭区间.md)

| 项目 | 说明 |
| --- | --- |
| 所属模块 | 模块 1 · 比较运算与 WHERE |
| 补丁序号 | `02`（`02.patch`） |
| 目标语法 | `... BETWEEN ... AND ...` |
| 关联特性 | NOT BETWEEN |
| 本地实测 | 已通过 9 条本地 SQL 用例测试。 |

## 实现思路

- **切入点**：WHERE 的条件列表已经按 AND 求值。
- **改动概览**：将范围展开成大于等于下界与小于等于上界，可继续使用原有范围索引。

## 改动文件与步骤

1. `src/parser/lex.l`。识别 `BETWEEN` 关键字，供范围条件的产生式使用。
2. `src/parser/yacc.y`。把闭区间展开为大于等于下界和小于等于上界，并将两项并入原有的 AND 条件列表，以便沿用比较和索引路径。

## 代码改动对照

### `src/parser/lex.l`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -96,6 +96,7 @@</div>
<div class="sbs-row sbs-ctx">"SET" { return SET; /* 引出 UPDATE 的赋值项。 */ }</div>
<div class="sbs-row sbs-ctx">"SELECT" { return SELECT; /* 查询数据。 */ }</div>
<div class="sbs-row sbs-ctx">"COUNT" { return COUNT; /* 计数聚合函数。 */ }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">"MIN" { return MIN; /* 最小值聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"MAX" { return MAX; /* 最大值聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"SUM" { return SUM; /* 求和聚合函数。 */ }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -96,6 +96,7 @@</div>
<div class="sbs-row sbs-ctx">"SET" { return SET; /* 引出 UPDATE 的赋值项。 */ }</div>
<div class="sbs-row sbs-ctx">"SELECT" { return SELECT; /* 查询数据。 */ }</div>
<div class="sbs-row sbs-ctx">"COUNT" { return COUNT; /* 计数聚合函数。 */ }</div>
<div class="sbs-row sbs-add">"BETWEEN" { return BETWEEN; }</div>
<div class="sbs-row sbs-ctx">"MIN" { return MIN; /* 最小值聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"MAX" { return MAX; /* 最大值聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"SUM" { return SUM; /* 求和聚合函数。 */ }</div>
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
<div class="sbs-hunk">@@ -56,8 +57,8 @@</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_cols&gt; colList selector</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_set_clause&gt; setClause</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_set_clauses&gt; setClauses</div>
<div class="sbs-row sbs-del">%type &lt;sv_cond&gt; condition</div>
<div class="sbs-row sbs-del">%type &lt;sv_conds&gt; whereClause optWhereClause</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_orderby&gt; order_clause</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_orderby_list&gt; order_list opt_order_clause</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_limit&gt; opt_limit</div>
<div class="sbs-hunk">@@ -329,7 +330,12 @@</div>
<div class="sbs-row sbs-ctx">condition:</div>
<div class="sbs-row sbs-ctx">        col op expr</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-del">        $$ = std::make_shared&lt;BinaryExpr&gt;($1, $2, $3);</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -346,11 +352,12 @@</div>
<div class="sbs-row sbs-ctx">whereClause:</div>
<div class="sbs-row sbs-ctx">        condition </div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-del">        $$ = std::vector&lt;std::shared_ptr&lt;BinaryExpr&gt;&gt;{$1};</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    |   whereClause AND condition</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-del">        $$.push_back($3);</div>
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
<div class="sbs-row sbs-add">%token BETWEEN</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-ctx">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -56,8 +57,8 @@</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_cols&gt; colList selector</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_set_clause&gt; setClause</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_set_clauses&gt; setClauses</div>
<div class="sbs-row sbs-add">%type &lt;sv_conds&gt; condition</div>
<div class="sbs-row sbs-add"> whereClause optWhereClause</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_orderby&gt; order_clause</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_orderby_list&gt; order_list opt_order_clause</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_limit&gt; opt_limit</div>
<div class="sbs-hunk">@@ -329,7 +330,12 @@</div>
<div class="sbs-row sbs-ctx">condition:</div>
<div class="sbs-row sbs-ctx">        col op expr</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-add">        $$ = { std::make_shared&lt;BinaryExpr&gt;($1, $2, $3)};</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    |   col BETWEEN value AND value</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        $$ = {std::make_shared&lt;BinaryExpr&gt;($1, SV_OP_GE, $3),</div>
<div class="sbs-row sbs-add">              std::make_shared&lt;BinaryExpr&gt;($1, SV_OP_LE, $5)};</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -346,11 +352,12 @@</div>
<div class="sbs-row sbs-ctx">whereClause:</div>
<div class="sbs-row sbs-ctx">        condition </div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-add">        $$ = std::move($1);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    |   whereClause AND condition</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-add">        $$= std::move($1);</div>
<div class="sbs-row sbs-add">        $$.insert($$.end(), $3.begin(), $3.end());</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
</div></div>
</div>
</div>

## 本地测试 SQL 与输出

### 测试用例

```sql
create table t(id int, b bigint, x float, s char(8));
insert into t values(1, 3000000000, 1.0, 'abc');
insert into t values(3, -3000000001, 3.0, 'a_c');
insert into t values(5, 0, 3.0, 'zz');
create index t(id);
select id from t where id between 1 and 3 and x >= 1.0 order by id;
update t set s = 'new' where id between 3 and 5;
delete from t where id between 3 and 3;
select id, s from t order by id;
```

**实测输出（output.txt）**

```text
--- 第 6 条 ---
| id |
| 1 |
| 3 |
--- 第 9 条 ---
| id | s |
| 1 | abc |
| 5 | new |
```

---

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：01 不等号 !=](./01_不等号_neq.md) | [下一篇：03 NOT BETWEEN 否定闭区间 →](./03_NOT_BETWEEN_否定闭区间.md)
