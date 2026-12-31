# 51 CROSS JOIN 笛卡尔积连接

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：50 INNER JOIN 与 ON](./50_INNER_JOIN_与_ON.md) | [下一篇：52 表别名与自连接 →](./52_表别名与自连接.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 5 章 · 连接和集合 |
| 补丁编号与难度 | `53a.patch` （高频 · 中） |
| SQL 写法 | `t1 CROSS JOIN t2` |
| 同构变体 | INNER JOIN |
| 验收记录 | 10 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：显式 CROSS JOIN 表达无连接条件的两表笛卡尔积。
- **代码变更**：在语法层把 CROSS JOIN 映射到无 ON 条件的连接节点并复用 NestedLoopJoin。
- **实现范围**：已独立于基线实现并验收（由原 53 拆分）。

## 代码文件修改顺序

1. `src/parser/lex.l`。在词法分析中识别新增关键字或操作符记号。
2. `src/parser/yacc.y`。在语法规则中接纳新语句或子句并构造 AST 节点。

## 完整代码 Diff

### `src/parser/lex.l`

```diff
diff --git a/src/parser/lex.l b/src/parser/lex.l
--- a/src/parser/lex.l
+++ b/src/parser/lex.l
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
diff --git a/src/parser/yacc.y b/src/parser/yacc.y
--- a/src/parser/yacc.y
+++ b/src/parser/yacc.y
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

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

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

**结果核对（output.txt 增量）**

```text
--- 第 9 条 ---
| COUNT(*) |
| 9 |
--- 第 10 条 ---
| id | id |
| 1 | 4 |
```

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：50 INNER JOIN 与 ON](./50_INNER_JOIN_与_ON.md) | [下一篇：52 表别名与自连接 →](./52_表别名与自连接.md)
