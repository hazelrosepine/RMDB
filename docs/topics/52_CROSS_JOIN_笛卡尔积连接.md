# 52 CROSS JOIN 笛卡尔积连接

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：51 INNER JOIN 与 ON](./51_INNER_JOIN_与_ON.md) | [下一篇：53 表别名与自连接 →](./53_表别名与自连接.md)

| 项目 | 说明 |
| --- | --- |
| 所属模块 | 模块 5 · 连接和集合 |
| 功能用途 | 显式生成两张表所有行的笛卡尔积组合，用于穷举配对或无条件组合展开。 |
| 相关已有功能 | 基线 `NestedLoopJoinExecutor` 在无连接条件时已天然产出笛卡尔积，缺 `CROSS JOIN` 语法。 |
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

```diff
@@ -109,6 +109,7 @@
 "INDEX" { return INDEX; /* 指定操作对象是索引。 */ }
 "AND" { return AND; /* 连接多个比较条件。 */ }
 "JOIN" {return JOIN; /* 引入另一张参与查询的表。 */}
+"CROSS" { return CROSS; }
 "EXIT" { return EXIT; /* 退出命令。 */ }
 "HELP" { return HELP; /* 帮助命令。 */ }
 "ORDER" { return ORDER; /* 开始 ORDER BY 子句。 */ }
```

### `src/parser/yacc.y`

```diff
@@ -32,6 +32,7 @@
 // 声明关键字记号。Flex 的规则返回这里定义的编号。
 %token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY
 WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY
+%token CROSS
 // 声明双字符比较符、输入状态以及其余关键字。
 %token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT
 
@@ -462,6 +463,10 @@
     {
         $$.push_back($3);
     }
+    |   tableList CROSS JOIN tbName
+    {
+        $$.push_back($4);
+    }
     ;
 
 /* 没有 ORDER BY 时返回空列表，有该子句时传递排序键列表。 */
```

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

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：51 INNER JOIN 与 ON](./51_INNER_JOIN_与_ON.md) | [下一篇：53 表别名与自连接 →](./53_表别名与自连接.md)
