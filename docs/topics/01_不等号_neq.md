# 01 不等号 !=

> [← 返回手记首页](../index.md) | [目录](../README.md) | [下一篇：02 BETWEEN 与闭区间 →](./02_BETWEEN_与闭区间.md)

| 项目 | 说明 |
| --- | --- |
| 所属模块 | 模块 1 · 比较运算与 WHERE |
| 功能用途 | 在 `WHERE` 条件中筛选不等于指定值的记录，与 `<>` 等价，兼容常见 SQL 写法。 |
| 相关已有功能 | 基线已支持 `=`、`<`、`>`、`<=`、`>=` 及 `<>`（`NEQ`）比较运算。 |
| 目标语法 | `... != .../... <> ...` |
| 关联特性 | <> |
| 本地实测 | 已通过 6 条本地 SQL 用例测试。 |

## 实现思路

- **切入点**：词法层已有表示不等的记号。
- **改动概览**：让两种拼写共用 NEQ，沿用原来的分析和执行逻辑。

## 改动文件与步骤

1. `src/parser/lex.l`。把 `!=` 和 `<>` 都识别为 `NEQ`，以便直接复用已有的不等比较。

## 代码改动对照

### `src/parser/lex.l`

```diff
@@ -117,7 +117,7 @@
     /* 双字符比较符使用专用记号，单字符直接返回字符编码供 yacc.y 匹配。 */
 ">=" { return GEQ; /* 大于等于。 */ }
 "<=" { return LEQ; /* 小于等于。 */ }
-"<>" { return NEQ; /* 不等于。 */ }
+"<>"|"!=" { return NEQ; /* 不等于。 */ }
 {single_op} { return yytext[0]; }
     /* 普通标识符的原始文本保存在语义值里，后续作为表名或列名使用。 */
 {identifier} {
```

## 本地测试 SQL 与输出

### 测试用例

```sql
create table t(id int, b bigint, x float, s char(8));
insert into t values(1, 3000000000, 1.0, 'abc');
insert into t values(3, -3000000001, 3.0, 'a_c');
insert into t values(5, 0, 3.0, 'zz');
select id from t where id != 3 order by id;
select id from t where id <> 3 order by id;
```

**实测输出（output.txt）**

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

> [← 返回手记首页](../index.md) | [目录](../README.md) | [下一篇：02 BETWEEN 与闭区间 →](./02_BETWEEN_与闭区间.md)
