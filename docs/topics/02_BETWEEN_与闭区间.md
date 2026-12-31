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

```diff
diff --git a/src/parser/lex.l b/src/parser/lex.l
--- a/src/parser/lex.l
+++ b/src/parser/lex.l
@@ -96,6 +96,7 @@
 "SET" { return SET; /* 引出 UPDATE 的赋值项。 */ }
 "SELECT" { return SELECT; /* 查询数据。 */ }
 "COUNT" { return COUNT; /* 计数聚合函数。 */ }
+"BETWEEN" { return BETWEEN; }
 "MIN" { return MIN; /* 最小值聚合函数。 */ }
 "MAX" { return MAX; /* 最大值聚合函数。 */ }
 "SUM" { return SUM; /* 求和聚合函数。 */ }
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
+%token BETWEEN
 // 声明双字符比较符、输入状态以及其余关键字。
 %token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT
 
@@ -56,8 +57,8 @@
 %type <sv_cols> colList selector
 %type <sv_set_clause> setClause
 %type <sv_set_clauses> setClauses
-%type <sv_cond> condition
-%type <sv_conds> whereClause optWhereClause
+%type <sv_conds> condition
+ whereClause optWhereClause
 %type <sv_orderby> order_clause
 %type <sv_orderby_list> order_list opt_order_clause
 %type <sv_limit> opt_limit
@@ -329,7 +330,12 @@
 condition:
         col op expr
     {
-        $$ = std::make_shared<BinaryExpr>($1, $2, $3);
+        $$ = { std::make_shared<BinaryExpr>($1, $2, $3)};
+    }
+    |   col BETWEEN value AND value
+    {
+        $$ = {std::make_shared<BinaryExpr>($1, SV_OP_GE, $3),
+              std::make_shared<BinaryExpr>($1, SV_OP_LE, $5)};
     }
     ;
 
@@ -346,11 +352,12 @@
 whereClause:
         condition 
     {
-        $$ = std::vector<std::shared_ptr<BinaryExpr>>{$1};
+        $$ = std::move($1);
     }
     |   whereClause AND condition
     {
-        $$.push_back($3);
+        $$= std::move($1);
+        $$.insert($$.end(), $3.begin(), $3.end());
     }
     ;
```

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
