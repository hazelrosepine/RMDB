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

```diff
diff --git a/src/parser/lex.l b/src/parser/lex.l
--- a/src/parser/lex.l
+++ b/src/parser/lex.l
@@ -101,6 +101,13 @@
 "SUM" { return SUM; /* 求和聚合函数。 */ }
 "AS" { return AS; /* 引出聚合结果的别名。 */ }
 "LIMIT" { return LIMIT; /* 引出查询返回行数的上限。 */ }
+"TOP" { return TOP; }
+"FETCH" { return FETCH; }
+"FIRST" { return FIRST; }
+"NEXT" { return NEXT; }
+"ROW" { return ROW; }
+"ROWS" { return ROWS; }
+"ONLY" { return ONLY; }
 "INT" { return INT; /* 整数列类型。 */ }
 "BIGINT" { return BIGINT; /* 64 位整数列类型。 */ }
 "DATETIME" { return DATETIME; /* 日期时间列类型。 */ }
```

### `src/parser/yacc.y`

```diff
diff --git a/src/parser/yacc.y b/src/parser/yacc.y
--- a/src/parser/yacc.y
+++ b/src/parser/yacc.y
@@ -33,7 +33,7 @@
 %token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY
 WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY
 // 声明双字符比较符、输入状态以及其余关键字。
-%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT
+%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT TOP FETCH FIRST NEXT ROW ROWS ONLY
 
 // 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。
 %token <sv_str> IDENTIFIER VALUE_STRING
@@ -60,7 +60,7 @@
 %type <sv_conds> whereClause optWhereClause
 %type <sv_orderby> order_clause
 %type <sv_orderby_list> order_list opt_order_clause
-%type <sv_limit> opt_limit
+%type <sv_limit> opt_limit opt_top
 %type <sv_orderby_dir> opt_asc_desc
 %type <sv_aggregate_kind> aggregateFunction
 %type <sv_aggregate> aggregateExpr
@@ -189,16 +189,20 @@
         // 保留目标表、SET 赋值列表及可选的筛选条件。
         $$ = std::make_shared<UpdateStmt>($2, $4, $5);
     }
-    |   SELECT selector FROM tableList optWhereClause opt_order_clause opt_limit
-    {
+    |   SELECT opt_top selector FROM tableList optWhereClause opt_order_clause opt_limit
+    {
+        std::optional<size_t> lim = $8;
+        if ($2) lim = lim ? std::optional<size_t>(std::min(*$2, *lim)) : $2;
         // 普通 SELECT 保存输出列、来源表、过滤、排序和行数上限。
-        $$ = std::make_shared<SelectStmt>($2, $4, $5, $6, $7);
-    }
-    |   SELECT aggregates FROM tableList optWhereClause opt_order_clause opt_limit
-    {
+        $$ = std::make_shared<SelectStmt>($3, $5, $6, $7, lim);
+    }
+    |   SELECT opt_top aggregates FROM tableList optWhereClause opt_order_clause opt_limit
+    {
+        std::optional<size_t> lim = $8;
+        if ($2) lim = lim ? std::optional<size_t>(std::min(*$2, *lim)) : $2;
         // 聚合 SELECT 将结果项存入 aggregates，普通输出列列表留空。
-        auto stmt = std::make_shared<SelectStmt>(std::vector<std::shared_ptr<Col>>{}, $4, $5, $6, $7);
-        stmt->aggregates = $2;
+        auto stmt = std::make_shared<SelectStmt>(std::vector<std::shared_ptr<Col>>{}, $5, $6, $7, lim);
+        stmt->aggregates = $3;
         $$ = std::move(stmt);
     }
     ;
@@ -475,6 +479,17 @@
         order_clause { $$ = {$1}; }
     |   order_list ',' order_clause { $$.push_back($3); }
     ;
+opt_top:
+        %empty { $$ = std::nullopt; }
+    |   TOP VALUE_INT
+        {
+            if ($2 < 0) { YYERROR; }
+            $$ = static_cast<size_t>($2);
+        }
+    ;
+
+first_or_next: FIRST | NEXT ;
+row_or_rows: ROW | ROWS ;
 
 /* 解析可选的行数上限，接受能表示为 INT 或 BIGINT 的非负整数。 */
 opt_limit:
@@ -491,6 +506,11 @@
             if (!$2 || *$2 < 0) { YYERROR; }
             $$ = static_cast<size_t>(*$2);
         }
+    |   FETCH first_or_next VALUE_INT row_or_rows ONLY
+        {
+            if ($3 < 0) { YYERROR; }
+            $$ = static_cast<size_t>($3);
+        }
     ;
 
 /* 为单列及其可选的排序方向构造一个 OrderBy 节点。 */
```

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
