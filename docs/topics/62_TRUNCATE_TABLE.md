# 62 TRUNCATE TABLE

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：61 建表和删表的 IF EXISTS 条件](./61_建表和删表的_IF_EXISTS_条件.md) | [下一篇：63 多行 INSERT VALUES →](./63_多行_INSERT_VALUES.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 6 章 · 表管理、数据写入和诊断 |
| 补丁编号与难度 | `15.patch` （高频 · 易） |
| SQL 写法 | `TRUNCATE TABLE ...` |
| 验收记录 | 8 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：清空记录可以通过已有的删除执行路径完成。
- **代码变更**：将命令规约为无条件删除，复用索引维护、日志与事务回滚。

## 代码文件修改顺序

1. `src/parser/lex.l`。识别 `TRUNCATE`，供清空表语法使用。
2. `src/parser/yacc.y`。把 TRUNCATE TABLE 规约为无条件删除，以复用删除的锁、索引维护和日志。

## 完整代码 Diff

### `src/parser/lex.l`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -89,7 +89,8 @@</div>
<div class="sbs-row sbs-ctx">"INSERT" { return INSERT; /* 插入记录。 */ }</div>
<div class="sbs-row sbs-ctx">"INTO" { return INTO; /* 引出 INSERT 的目标表。 */ }</div>
<div class="sbs-row sbs-ctx">"VALUES" { return VALUES; /* 引出待插入的值列表。 */ }</div>
<div class="sbs-row sbs-del">"DELETE" { return DELETE; /* 删除记录。 */ }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">"FROM" { return FROM; /* 引出来源表或操作目标表。 */ }</div>
<div class="sbs-row sbs-ctx">"WHERE" { return WHERE; /* 引出行筛选条件。 */ }</div>
<div class="sbs-row sbs-ctx">"UPDATE" { return UPDATE; /* 更新记录。 */ }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -89,7 +89,8 @@</div>
<div class="sbs-row sbs-ctx">"INSERT" { return INSERT; /* 插入记录。 */ }</div>
<div class="sbs-row sbs-ctx">"INTO" { return INTO; /* 引出 INSERT 的目标表。 */ }</div>
<div class="sbs-row sbs-ctx">"VALUES" { return VALUES; /* 引出待插入的值列表。 */ }</div>
<div class="sbs-row sbs-add">"DELETE" { return DELETE; }</div>
<div class="sbs-row sbs-add">"TRUNCATE" { return TRUNCATE; /* 删除记录。 */ }</div>
<div class="sbs-row sbs-ctx">"FROM" { return FROM; /* 引出来源表或操作目标表。 */ }</div>
<div class="sbs-row sbs-ctx">"WHERE" { return WHERE; /* 引出行筛选条件。 */ }</div>
<div class="sbs-row sbs-ctx">"UPDATE" { return UPDATE; /* 更新记录。 */ }</div>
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
<div class="sbs-hunk">@@ -179,6 +180,10 @@</div>
<div class="sbs-row sbs-ctx">        // 保留待插入的表名及一行的值列表。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;InsertStmt&gt;($3, $6);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    |   DELETE FROM tbName optWhereClause</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 保留目标表名和可选的筛选条件。</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -32,6 +32,7 @@</div>
<div class="sbs-row sbs-ctx">// 声明关键字记号。Flex 的规则返回这里定义的编号。</div>
<div class="sbs-row sbs-ctx">%token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY</div>
<div class="sbs-row sbs-ctx">WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY</div>
<div class="sbs-row sbs-add">%token TRUNCATE</div>
<div class="sbs-row sbs-ctx">// 声明双字符比较符、输入状态以及其余关键字。</div>
<div class="sbs-row sbs-ctx">%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-hunk">@@ -179,6 +180,10 @@</div>
<div class="sbs-row sbs-ctx">        // 保留待插入的表名及一行的值列表。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;InsertStmt&gt;($3, $6);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    |   TRUNCATE TABLE tbName</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        $$ = std::make_shared&lt;DeleteStmt&gt;($3, std::vector&lt;std::shared_ptr&lt;BinaryExpr&gt;&gt;{});</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">    |   DELETE FROM tbName optWhereClause</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 保留目标表名和可选的筛选条件。</div>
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
truncate table t;
select count(*) from t;
insert into t values(9, 10, 2.0, 'ok');
select id, s from t;
```

**结果核对（output.txt 增量）**

```text
--- 第 6 条 ---
| COUNT(*) |
| 0 |
--- 第 8 条 ---
| id | s |
| 9 | ok |
```

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：61 建表和删表的 IF EXISTS 条件](./61_建表和删表的_IF_EXISTS_条件.md) | [下一篇：63 多行 INSERT VALUES →](./63_多行_INSERT_VALUES.md)
