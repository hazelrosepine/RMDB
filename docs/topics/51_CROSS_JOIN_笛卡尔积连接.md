# 51 CROSS JOIN 笛卡尔积连接

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：50 INNER JOIN 与 ON](./50_INNER_JOIN_与_ON.md) | [下一篇：52 表别名与自连接 →](./52_表别名与自连接.md)

| 项目 | 说明 |
| --- | --- |
| 所属模块 | 模块 5 · 连接和集合 |
| 补丁序号 | `53a`（`53a.patch`） |
| 目标语法 | `t1 CROSS JOIN t2` |
| 关联特性 | INNER JOIN |
| 本地实测 | 已通过 10 条本地 SQL 用例测试。 |

## 实现思路

- **切入点**：显式 CROSS JOIN 表达无连接条件的两表笛卡尔积。
- **改动概览**：在语法层把 CROSS JOIN 映射到无 ON 条件的连接节点并复用 NestedLoopJoin。
- **边界说明**：已独立于基线实现并验证（由原 53 拆分）。

## 改动文件与步骤

1. `src/parser/lex.l`。在词法分析中识别新增关键字或操作符记号。
2. `src/parser/yacc.y`。在语法规则中接纳新语句或子句并构造 AST 节点。

## 代码改动对照

### `src/parser/lex.l`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -109,6 +109,7 @@</div>
<div class="sbs-row sbs-ctx">"INDEX" { return INDEX; /* 指定操作对象是索引。 */ }</div>
<div class="sbs-row sbs-ctx">"AND" { return AND; /* 连接多个比较条件。 */ }</div>
<div class="sbs-row sbs-ctx">"JOIN" {return JOIN; /* 引入另一张参与查询的表。 */}</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">"EXIT" { return EXIT; /* 退出命令。 */ }</div>
<div class="sbs-row sbs-ctx">"HELP" { return HELP; /* 帮助命令。 */ }</div>
<div class="sbs-row sbs-ctx">"ORDER" { return ORDER; /* 开始 ORDER BY 子句。 */ }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -109,6 +109,7 @@</div>
<div class="sbs-row sbs-ctx">"INDEX" { return INDEX; /* 指定操作对象是索引。 */ }</div>
<div class="sbs-row sbs-ctx">"AND" { return AND; /* 连接多个比较条件。 */ }</div>
<div class="sbs-row sbs-ctx">"JOIN" {return JOIN; /* 引入另一张参与查询的表。 */}</div>
<div class="sbs-row sbs-add">"CROSS" { return CROSS; }</div>
<div class="sbs-row sbs-ctx">"EXIT" { return EXIT; /* 退出命令。 */ }</div>
<div class="sbs-row sbs-ctx">"HELP" { return HELP; /* 帮助命令。 */ }</div>
<div class="sbs-row sbs-ctx">"ORDER" { return ORDER; /* 开始 ORDER BY 子句。 */ }</div>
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
<div class="sbs-hunk">@@ -462,6 +463,10 @@</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$.push_back($3);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 没有 ORDER BY 时返回空列表，有该子句时传递排序键列表。 */</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -32,6 +32,7 @@</div>
<div class="sbs-row sbs-ctx">// 声明关键字记号。Flex 的规则返回这里定义的编号。</div>
<div class="sbs-row sbs-ctx">%token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY</div>
<div class="sbs-row sbs-ctx">WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY</div>
<div class="sbs-row sbs-add">%token CROSS</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-ctx">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -462,6 +463,10 @@</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        $$.push_back($3);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    |   tableList CROSS JOIN tbName</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        $$.push_back($4);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">    ;</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 没有 ORDER BY 时返回空列表，有该子句时传递排序键列表。 */</div>
</div></div>
</div>
</div>

## 本地测试 SQL 与输出

### 测试用例

```sql
create table l(id int, a int);
create table r(id int, b int);
insert into l values(1, 10);
insert into l values(2, 20);
insert into l values(3, 30);
insert into r values(2, 200);
insert into r values(2, 201);
insert into r values(4, 400);
select count(*) from l cross join r;
select l.id, r.id from l cross join r where l.id = 1 and r.id = 4;
```

**实测输出（output.txt）**

```text
--- 第 9 条 ---
| COUNT(*) |
| 9 |
--- 第 10 条 ---
| id | id |
| 1 | 4 |
```

---

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：50 INNER JOIN 与 ON](./50_INNER_JOIN_与_ON.md) | [下一篇：52 表别名与自连接 →](./52_表别名与自连接.md)
