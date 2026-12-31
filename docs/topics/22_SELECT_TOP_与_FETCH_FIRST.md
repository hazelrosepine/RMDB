# 22 SELECT TOP 与 FETCH FIRST

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：21 GROUP BY、HAVING 与分组聚合](./21_GROUP_BY_HAVING_与分组聚合.md) | [下一篇：23 VAR 总体方差别名 →](./23_VAR_总体方差别名.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 2 章 · 聚合、排序和去重 |
| 补丁编号与难度 | `58.patch` （中频 · 易） |
| SQL 写法 | `SELECT TOP n .../FETCH FIRST n ROWS ONLY` |
| 同构变体 | LIMIT / OFFSET |
| 验收记录 | 10 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：SQL Server 与 ANSI SQL 标准写法分别使用 TOP 与 FETCH FIRST 限制行数。
- **代码变更**：词法/语法增加 TOP/FETCH/FIRST/NEXT/ROW/ROWS/ONLY，复用 SelectStmt::limit 与 SortPlan。
- **实现范围**：已独立于基线实现并验收（含 TOP 0 与 DESC 排序）。

## 代码文件修改顺序

1. `src/parser/lex.l`。在词法分析中识别新增关键字或操作符记号。
2. `src/parser/yacc.y`。在语法规则中接纳新语句或子句并构造 AST 节点。

## 完整代码 Diff

### `src/parser/lex.l`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -101,6 +101,13 @@</div>
<div class="sbs-row sbs-ctx">"SUM" { return SUM; /* 求和聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"AS" { return AS; /* 引出聚合结果的别名。 */ }</div>
<div class="sbs-row sbs-ctx">"LIMIT" { return LIMIT; /* 引出查询返回行数的上限。 */ }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">"INT" { return INT; /* 整数列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"BIGINT" { return BIGINT; /* 64 位整数列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"DATETIME" { return DATETIME; /* 日期时间列类型。 */ }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -101,6 +101,13 @@</div>
<div class="sbs-row sbs-ctx">"SUM" { return SUM; /* 求和聚合函数。 */ }</div>
<div class="sbs-row sbs-ctx">"AS" { return AS; /* 引出聚合结果的别名。 */ }</div>
<div class="sbs-row sbs-ctx">"LIMIT" { return LIMIT; /* 引出查询返回行数的上限。 */ }</div>
<div class="sbs-row sbs-add">"TOP" { return TOP; }</div>
<div class="sbs-row sbs-add">"FETCH" { return FETCH; }</div>
<div class="sbs-row sbs-add">"FIRST" { return FIRST; }</div>
<div class="sbs-row sbs-add">"NEXT" { return NEXT; }</div>
<div class="sbs-row sbs-add">"ROW" { return ROW; }</div>
<div class="sbs-row sbs-add">"ROWS" { return ROWS; }</div>
<div class="sbs-row sbs-add">"ONLY" { return ONLY; }</div>
<div class="sbs-row sbs-ctx">"INT" { return INT; /* 整数列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"BIGINT" { return BIGINT; /* 64 位整数列类型。 */ }</div>
<div class="sbs-row sbs-ctx">"DATETIME" { return DATETIME; /* 日期时间列类型。 */ }</div>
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
<div class="sbs-hunk">@@ -60,7 +60,7 @@</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_conds&gt; whereClause optWhereClause</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_orderby&gt; order_clause</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_orderby_list&gt; order_list opt_order_clause</div>
<div class="sbs-row sbs-del">%type &lt;sv_limit&gt; opt_limit</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_orderby_dir&gt; opt_asc_desc</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_aggregate_kind&gt; aggregateFunction</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_aggregate&gt; aggregateExpr</div>
<div class="sbs-hunk">@@ -189,16 +189,20 @@</div>
<div class="sbs-row sbs-ctx">        // 保留目标表、SET 赋值列表及可选的筛选条件。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;UpdateStmt&gt;($2, $4, $5);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-del">    |   SELECT selector FROM tableList optWhereClause opt_order_clause opt_limit</div>
<div class="sbs-row sbs-del">    {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // 普通 SELECT 保存输出列、来源表、过滤、排序和行数上限。</div>
<div class="sbs-row sbs-del">        $$ = std::make_shared&lt;SelectStmt&gt;($2, $4, $5, $6, $7);</div>
<div class="sbs-row sbs-del">    }</div>
<div class="sbs-row sbs-del">    |   SELECT aggregates FROM tableList optWhereClause opt_order_clause opt_limit</div>
<div class="sbs-row sbs-del">    {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // 聚合 SELECT 将结果项存入 aggregates，普通输出列列表留空。</div>
<div class="sbs-row sbs-del">        auto stmt = std::make_shared&lt;SelectStmt&gt;(std::vector&lt;std::shared_ptr&lt;Col&gt;&gt;{}, $4, $5, $6, $7);</div>
<div class="sbs-row sbs-del">        stmt-&gt;aggregates = $2;</div>
<div class="sbs-row sbs-ctx">        $$ = std::move(stmt);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-hunk">@@ -475,6 +479,17 @@</div>
<div class="sbs-row sbs-ctx">        order_clause { $$ = {$1}; }</div>
<div class="sbs-row sbs-ctx">    |   order_list ',' order_clause { $$.push_back($3); }</div>
<div class="sbs-row sbs-ctx">    ;</div>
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
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 解析可选的行数上限，接受能表示为 INT 或 BIGINT 的非负整数。 */</div>
<div class="sbs-row sbs-ctx">opt_limit:</div>
<div class="sbs-hunk">@@ -491,6 +506,11 @@</div>
<div class="sbs-row sbs-ctx">            if (!$2 || *$2 &lt; 0) { YYERROR; }</div>
<div class="sbs-row sbs-ctx">            $$ = static_cast&lt;size_t&gt;(*$2);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 为单列及其可选的排序方向构造一个 OrderBy 节点。 */</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -33,7 +33,7 @@</div>
<div class="sbs-row sbs-ctx">%token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY</div>
<div class="sbs-row sbs-ctx">WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-add">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT TOP FETCH FIRST NEXT ROW ROWS ONLY</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">// 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。</div>
<div class="sbs-row sbs-ctx">%token &lt;sv_str&gt; IDENTIFIER VALUE_STRING</div>
<div class="sbs-hunk">@@ -60,7 +60,7 @@</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_conds&gt; whereClause optWhereClause</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_orderby&gt; order_clause</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_orderby_list&gt; order_list opt_order_clause</div>
<div class="sbs-row sbs-add">%type &lt;sv_limit&gt; opt_limit opt_top</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_orderby_dir&gt; opt_asc_desc</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_aggregate_kind&gt; aggregateFunction</div>
<div class="sbs-row sbs-ctx">%type &lt;sv_aggregate&gt; aggregateExpr</div>
<div class="sbs-hunk">@@ -189,16 +189,20 @@</div>
<div class="sbs-row sbs-ctx">        // 保留目标表、SET 赋值列表及可选的筛选条件。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;UpdateStmt&gt;($2, $4, $5);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    |   SELECT opt_top selector FROM tableList optWhereClause opt_order_clause opt_limit</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        std::optional&lt;size_t&gt; lim = $8;</div>
<div class="sbs-row sbs-add">        if ($2) lim = lim ? std::optional&lt;size_t&gt;(std::min(*$2, *lim)) : $2;</div>
<div class="sbs-row sbs-ctx">        // 普通 SELECT 保存输出列、来源表、过滤、排序和行数上限。</div>
<div class="sbs-row sbs-add">        $$ = std::make_shared&lt;SelectStmt&gt;($3, $5, $6, $7, lim);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-add">    |   SELECT opt_top aggregates FROM tableList optWhereClause opt_order_clause opt_limit</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        std::optional&lt;size_t&gt; lim = $8;</div>
<div class="sbs-row sbs-add">        if ($2) lim = lim ? std::optional&lt;size_t&gt;(std::min(*$2, *lim)) : $2;</div>
<div class="sbs-row sbs-ctx">        // 聚合 SELECT 将结果项存入 aggregates，普通输出列列表留空。</div>
<div class="sbs-row sbs-add">        auto stmt = std::make_shared&lt;SelectStmt&gt;(std::vector&lt;std::shared_ptr&lt;Col&gt;&gt;{}, $5, $6, $7, lim);</div>
<div class="sbs-row sbs-add">        stmt-&gt;aggregates = $3;</div>
<div class="sbs-row sbs-ctx">        $$ = std::move(stmt);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-hunk">@@ -475,6 +479,17 @@</div>
<div class="sbs-row sbs-ctx">        order_clause { $$ = {$1}; }</div>
<div class="sbs-row sbs-ctx">    |   order_list ',' order_clause { $$.push_back($3); }</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-add">opt_top:</div>
<div class="sbs-row sbs-add">        %empty { $$ = std::nullopt; }</div>
<div class="sbs-row sbs-add">    |   TOP VALUE_INT</div>
<div class="sbs-row sbs-add">        {</div>
<div class="sbs-row sbs-add">            if ($2 &lt; 0) { YYERROR; }</div>
<div class="sbs-row sbs-add">            $$ = static_cast&lt;size_t&gt;($2);</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">    ;</div>
<div class="sbs-row sbs-add">&nbsp;</div>
<div class="sbs-row sbs-add">first_or_next: FIRST | NEXT ;</div>
<div class="sbs-row sbs-add">row_or_rows: ROW | ROWS ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 解析可选的行数上限，接受能表示为 INT 或 BIGINT 的非负整数。 */</div>
<div class="sbs-row sbs-ctx">opt_limit:</div>
<div class="sbs-hunk">@@ -491,6 +506,11 @@</div>
<div class="sbs-row sbs-ctx">            if (!$2 || *$2 &lt; 0) { YYERROR; }</div>
<div class="sbs-row sbs-ctx">            $$ = static_cast&lt;size_t&gt;(*$2);</div>
<div class="sbs-row sbs-ctx">        }</div>
<div class="sbs-row sbs-add">    |   FETCH first_or_next VALUE_INT row_or_rows ONLY</div>
<div class="sbs-row sbs-add">        {</div>
<div class="sbs-row sbs-add">            if ($3 &lt; 0) { YYERROR; }</div>
<div class="sbs-row sbs-add">            $$ = static_cast&lt;size_t&gt;($3);</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 为单列及其可选的排序方向构造一个 OrderBy 节点。 */</div>
</div></div>
</div>
</div>

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table t(id int, v int);
insert into t values(1, 10);
insert into t values(2, 20);
insert into t values(3, 30);
insert into t values(4, 40);
select top 2 id from t order by id;
select top 2 id from t order by id desc;
select id from t order by id fetch first 2 rows only;
select id from t order by id fetch first 1 row only;
select top 0 id from t;
```

**结果核对（output.txt 增量）**

```text
--- 第 6 条 ---
| id |
| 1 |
| 2 |
--- 第 7 条 ---
| id |
| 4 |
| 3 |
--- 第 8 条 ---
| id |
| 1 |
| 2 |
--- 第 9 条 ---
| id |
| 1 |
--- 第 10 条 ---
| id |
```

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：21 GROUP BY、HAVING 与分组聚合](./21_GROUP_BY_HAVING_与分组聚合.md) | [下一篇：23 VAR 总体方差别名 →](./23_VAR_总体方差别名.md)
