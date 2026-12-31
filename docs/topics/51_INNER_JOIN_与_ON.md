# 51 INNER JOIN 与 ON

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：50 NOW 当前时间函数](./50_NOW_当前时间函数.md) | [下一篇：52 CROSS JOIN 笛卡尔积连接 →](./52_CROSS_JOIN_笛卡尔积连接.md)

| 项目 | 说明 |
| --- | --- |
| 所属模块 | 模块 5 · 连接和集合 |
| 功能用途 | 按 `ON` 连接条件匹配两表均满足关联关系的记录，是多表关联查询的基础形式。 |
| 相关已有功能 | 基线仅支持 `FROM t1, t2` 或 `FROM t1 JOIN t2`（无 `ON`，关联条件需写在 `WHERE`）。 |
| 目标语法 | `... INNER JOIN ... ON ...` |
| 关联特性 | CROSS JOIN / JOIN USING / NATURAL JOIN |
| 本地实测 | 已通过 10 条本地 SQL 用例测试。 |

## 实现思路

- **切入点**：内连接的 ON 谓词可交给现有的条件处理流程。
- **改动概览**：合并 ON 和 WHERE 条件，再由计划器处理单表和跨表谓词。

## 改动文件与步骤

1. `src/parser/lex.l`。识别 `INNER` 和 `ON`，使词法层能将显式连接与表名区分开。
2. `src/parser/yacc.y`。解析显式内连接，并把 ON 与 WHERE 条件合并，交给已有条件规划流程。
3. `src/parser/ast.h`。让表来源的语义值同时保存表列表和 ON 谓词，供构造 SELECT 节点。

## 代码改动对照

### `src/parser/lex.l`

```diff
@@ -109,6 +109,8 @@
 "INDEX" { return INDEX; /* 指定操作对象是索引。 */ }
 "AND" { return AND; /* 连接多个比较条件。 */ }
 "JOIN" {return JOIN; /* 引入另一张参与查询的表。 */}
+"ON" { return ON; }
+"INNER" { return INNER; }
 "EXIT" { return EXIT; /* 退出命令。 */ }
 "HELP" { return HELP; /* 帮助命令。 */ }
 "ORDER" { return ORDER; /* 开始 ORDER BY 子句。 */ }
```

### `src/parser/yacc.y`

```diff
@@ -33,6 +33,7 @@
 %token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY
 WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY
 // 声明双字符比较符、输入状态以及其余关键字。
+%token ON INNER
 %token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT
 
 // 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。
@@ -51,7 +52,8 @@
 %type <sv_val> value
 %type <sv_vals> valueList
 %type <sv_str> tbName colName
-%type <sv_strs> tableList colNameList
+%type <sv_strs> colNameList
+%type <sv_sources> tableList 
 %type <sv_col> col
 %type <sv_cols> colList selector
 %type <sv_set_clause> setClause
@@ -192,12 +194,14 @@
     |   SELECT selector FROM tableList optWhereClause opt_order_clause opt_limit
     {
         // 普通 SELECT 保存输出列、来源表、过滤、排序和行数上限。
-        $$ = std::make_shared<SelectStmt>($2, $4, $5, $6, $7);
+        $5.insert($5.end(), $4.on.begin(), $4.on.end());
+        $$ = std::make_shared<SelectStmt>($2, $4.tables, $5, $6, $7);
     }
     |   SELECT aggregates FROM tableList optWhereClause opt_order_clause opt_limit
     {
+        $5.insert($5.end(), $4.on.begin(), $4.on.end());
         // 聚合 SELECT 将结果项存入 aggregates，普通输出列列表留空。
-        auto stmt = std::make_shared<SelectStmt>(std::vector<std::shared_ptr<Col>>{}, $4, $5, $6, $7);
+        auto stmt = std::make_shared<SelectStmt>(std::vector<std::shared_ptr<Col>>{}, $4.tables, $5, $6, $7);
         stmt->aggregates = $2;
         $$ = std::move(stmt);
     }
@@ -452,15 +456,17 @@
 tableList:
         tbName
     {
-        $$ = std::vector<std::string>{$1};
+        $$ = {}; $$.tables.push_back( std::move($1));
     }
     |   tableList ',' tbName
     {
-        $$.push_back($3);
+        $$ = std::move($1); $$.tables.push_back(std::move($3));
     }
     |   tableList JOIN tbName
     {
-        $$.push_back($3);
+        $$ = std::move($1); $$.tables.push_back(std::move($3)); }
+    |   tableList JOIN tbName ON whereClause { $$ = std::move($1); $$.tables.push_back(std::move($3)); $$.on.insert($$.on.end(), $5.begin(), $5.end()); }
+    |   tableList INNER JOIN tbName ON whereClause { $$ = std::move($1); $$.tables.push_back(std::move($4)); $$.on.insert($$.on.end(), $6.begin(), $6.end());
     }
     ;
```

### `src/parser/ast.h`

```diff
@@ -300,6 +300,8 @@
 };
 
 // SELECT 查询节点，供语义分析和查询计划器使用。
+struct TableSource { std::vector<std::string> tables; std::vector<std::shared_ptr<BinaryExpr>> on; };
+
 struct SelectStmt : public TreeNode {
     std::vector<AggregateExpr> aggregates;  // 按输出顺序排列的聚合项。普通查询时为空。
     std::vector<std::shared_ptr<Col>> cols;  // 普通查询的显式输出列。SELECT * 时为空，由语义分析展开，聚合查询也留空。
@@ -329,6 +331,7 @@
     std::string sv_str;  // 标识符和字符串字面量的文本，也用于表名、列名或别名。
     OrderByDir sv_orderby_dir;  // 可选的排序方向。
     std::vector<std::string> sv_strs;  // 表名列表或索引列名列表。
+    TableSource sv_sources;
 
     std::shared_ptr<TreeNode> sv_node;  // 已解析的语句节点，如 SELECT 或 CREATE TABLE。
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
select l.id, a, b from l inner join r on l.id = r.id order by b;
select l.id, b from l join r on l.id = r.id and b = 201;
```

**实测输出（output.txt）**

```text
--- 第 9 条 ---
| id | a | b |
| 2 | 20 | 200 |
| 2 | 20 | 201 |
--- 第 10 条 ---
| id | b |
| 2 | 201 |
```

---

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：50 NOW 当前时间函数](./50_NOW_当前时间函数.md) | [下一篇：52 CROSS JOIN 笛卡尔积连接 →](./52_CROSS_JOIN_笛卡尔积连接.md)
