# 02 BETWEEN 与闭区间

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：01 不等号 !=](./01_不等号_neq.md) | [下一篇：03 NOT BETWEEN 否定闭区间 →](./03_NOT_BETWEEN_否定闭区间.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 1 章 · 比较运算与 WHERE |
| 补丁编号与难度 | `04.patch` （高频 · 易） |
| SQL 写法 | `... BETWEEN ... AND ...` |
| 同构变体 | NOT BETWEEN |
| 验收记录 | 9 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：WHERE 的条件列表已经按 AND 求值。
- **代码变更**：将范围展开成大于等于下界与小于等于上界，可继续使用原有范围索引。

## 代码文件修改顺序

1. `src/parser/lex.l`。识别 `BETWEEN` 关键字，供范围条件的产生式使用。
2. `src/parser/yacc.y`。把闭区间展开为大于等于下界和小于等于上界，并将两项并入原有的 AND 条件列表，以便沿用比较和索引路径。

## 完整代码 Diff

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

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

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

**结果核对（output.txt 增量）**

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

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：01 不等号 !=](./01_不等号_neq.md) | [下一篇：03 NOT BETWEEN 否定闭区间 →](./03_NOT_BETWEEN_否定闭区间.md)
