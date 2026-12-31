# 01 不等号 !=

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [下一篇：02 BETWEEN 与闭区间 →](./02_BETWEEN_与闭区间.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 1 章 · 比较运算与 WHERE |
| 补丁编号与难度 | `01.patch` （高频 · 易） |
| SQL 写法 | `... != .../... <> ...` |
| 同构变体 | <> |
| 验收记录 | 6 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：词法层已有表示不等的记号。
- **代码变更**：让两种拼写共用 NEQ，沿用原来的分析和执行逻辑。

## 代码文件修改顺序

1. `src/parser/lex.l`。把 `!=` 和 `<>` 都识别为 `NEQ`，以便直接复用已有的不等比较。

## 完整代码 Diff

### `src/parser/lex.l`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -117,7 +117,7 @@</div>
<div class="sbs-row sbs-ctx">    /* 双字符比较符使用专用记号，单字符直接返回字符编码供 yacc.y 匹配。 */</div>
<div class="sbs-row sbs-ctx">"&gt;=" { return GEQ; /* 大于等于。 */ }</div>
<div class="sbs-row sbs-ctx">"&lt;=" { return LEQ; /* 小于等于。 */ }</div>
<div class="sbs-row sbs-del">"&lt;&gt;" { return NEQ; /* 不等于。 */ }</div>
<div class="sbs-row sbs-ctx">{single_op} { return yytext[0]; }</div>
<div class="sbs-row sbs-ctx">    /* 普通标识符的原始文本保存在语义值里，后续作为表名或列名使用。 */</div>
<div class="sbs-row sbs-ctx">{identifier} {</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/lex.l</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -117,7 +117,7 @@</div>
<div class="sbs-row sbs-ctx">    /* 双字符比较符使用专用记号，单字符直接返回字符编码供 yacc.y 匹配。 */</div>
<div class="sbs-row sbs-ctx">"&gt;=" { return GEQ; /* 大于等于。 */ }</div>
<div class="sbs-row sbs-ctx">"&lt;=" { return LEQ; /* 小于等于。 */ }</div>
<div class="sbs-row sbs-add">"&lt;&gt;"|"!=" { return NEQ; /* 不等于。 */ }</div>
<div class="sbs-row sbs-ctx">{single_op} { return yytext[0]; }</div>
<div class="sbs-row sbs-ctx">    /* 普通标识符的原始文本保存在语义值里，后续作为表名或列名使用。 */</div>
<div class="sbs-row sbs-ctx">{identifier} {</div>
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
select id from t where id != 3 order by id;
select id from t where id <> 3 order by id;
```

**结果核对（output.txt 增量）**

```text
--- 第 5 条 ---
| id |
| 1 |
| 5 |
--- 第 6 条 ---
| id |
| 1 |
| 5 |
```

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [下一篇：02 BETWEEN 与闭区间 →](./02_BETWEEN_与闭区间.md)
