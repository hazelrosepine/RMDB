# 62 INTEGER / REAL / DESCRIBE / SHOW KEYS 别名

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：61 EXCEPT 集合差集](./61_EXCEPT_集合差集.md) | [下一篇：63 建表和删表的 IF EXISTS 条件 →](./63_建表和删表的_IF_EXISTS_条件.md)

| 项目 | 说明 |
| --- | --- |
| 所属模块 | 模块 6 · 表管理、数据写入和诊断 |
| 功能用途 | 兼容常见 SQL 关键字别名（`INTEGER`、`REAL`、`DESCRIBE`、`SHOW KEYS`），无缝复用已有类型与元数据展示命令。 |
| 相关已有功能 | 基线已完整实现 `INT`、`FLOAT`、`DESC t` 与 `SHOW INDEX FROM t`。 |
| 目标语法 | `INTEGER / REAL / DESCRIBE t / SHOW KEYS FROM t` |
| 关联特性 | INT / FLOAT / DESC / SHOW INDEX |
| 本地实测 | 已通过 15 条本地 SQL 用例测试。 |

## 实现思路

- **切入点**：相同类型和查看命令在题面中可能使用不同拼写。
- **改动概览**：解析阶段把四个别名规约为已有类型或已有查看命令，复用后续执行路径。
- **边界说明**：INTEGER 对应 INT，REAL 对应 FLOAT，DESCRIBE 对应 DESC，SHOW KEYS FROM 对应 SHOW INDEX FROM。

## 改动文件与步骤

1. `src/parser/lex.l`。识别四个新词面并保留原文，供标识符产生式使用。
2. `src/parser/yacc.y`。仅在建表类型、查看表结构或 SHOW 语法的对应位置解释为别名。

## 代码改动对照

### `src/parser/lex.l`

```diff
@@ -85,6 +85,7 @@
 "CREATE" { return CREATE; /* 创建表或索引。 */ }
 "TABLE" { return TABLE; /* 指定操作对象是表。 */ }
 "DROP" { return DROP; /* 删除表或索引。 */ }
+"DESCRIBE" { yylval->sv_str = yytext; return DESCRIBE; }
 "DESC" { return DESC; /* 查看表结构，或在 ORDER BY 中表示降序。 */ }
 "INSERT" { return INSERT; /* 插入记录。 */ }
 "INTO" { return INTO; /* 引出 INSERT 的目标表。 */ }
@@ -101,11 +102,14 @@
 "SUM" { return SUM; /* 求和聚合函数。 */ }
 "AS" { return AS; /* 引出聚合结果的别名。 */ }
 "LIMIT" { return LIMIT; /* 引出查询返回行数的上限。 */ }
+"INTEGER" { yylval->sv_str = yytext; return INTEGER; }
 "INT" { return INT; /* 整数列类型。 */ }
 "BIGINT" { return BIGINT; /* 64 位整数列类型。 */ }
 "DATETIME" { return DATETIME; /* 日期时间列类型。 */ }
 "CHAR" { return CHAR; /* 指定长度的字符列类型。 */ }
+"REAL" { yylval->sv_str = yytext; return REAL; }
 "FLOAT" { return FLOAT; /* 浮点列类型。 */ }
+"KEYS" { yylval->sv_str = yytext; return KEYS; }
 "INDEX" { return INDEX; /* 指定操作对象是索引。 */ }
 "AND" { return AND; /* 连接多个比较条件。 */ }
 "JOIN" {return JOIN; /* 引入另一张参与查询的表。 */}
```

### `src/parser/yacc.y`

```diff
@@ -36,7 +36,7 @@
 %token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT
 
 // 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。
-%token <sv_str> IDENTIFIER VALUE_STRING
+%token <sv_str> IDENTIFIER VALUE_STRING INTEGER REAL DESCRIBE KEYS
 %token <sv_int> VALUE_INT
 %token <sv_bigint> VALUE_BIGINT
 %token <sv_float> VALUE_FLOAT
@@ -50,7 +50,7 @@
 %type <sv_expr> expr
 %type <sv_val> value
 %type <sv_vals> valueList
-%type <sv_str> tbName colName
+%type <sv_str> tbName colName identifier
 %type <sv_strs> tableList colNameList
 %type <sv_col> col
 %type <sv_cols> colList selector
@@ -136,6 +136,10 @@
         // 列出表的命令无需携带表名。
         $$ = std::make_shared<ShowTables>();
     }
+    |   SHOW KEYS FROM tbName
+    {
+        $$ = std::make_shared<ShowIndex>($4);
+    }
     |   SHOW INDEX FROM tbName
     {
         // $4 是 FROM 后面的表名。
@@ -154,6 +158,10 @@
     {
         // 记录待删除的表。
         $$ = std::make_shared<DropTable>($3);
+    }
+    |   DESCRIBE tbName
+    {
+        $$ = std::make_shared<DescTable>($2);
     }
     |   DESC tbName
     {
@@ -231,7 +239,7 @@
 /* 识别 AS 后指定的输出列名，省略 AS 时返回空字符串。 */
 optAlias:
         %empty { $$ = {}; }
-    |   AS IDENTIFIER { $$ = $2; }
+    |   AS identifier { $$ = $2; }
     ;
 
 /* 按声明顺序收集 CREATE TABLE 的字段定义。 */
@@ -290,6 +298,8 @@
     {
         $$ = std::make_shared<TypeLen>(SV_TYPE_FLOAT, sizeof(float));
     }
+    |   INTEGER { $$ = std::make_shared<TypeLen>(SV_TYPE_INT, sizeof(int)); }
+    |   REAL { $$ = std::make_shared<TypeLen>(SV_TYPE_FLOAT, sizeof(float)); }
     ;
 
 /* 收集 INSERT 的 VALUES 括号内按逗号分隔的字面量。 */
@@ -509,8 +519,10 @@
     ;    
 
 /* 把标识符的原始文本用作表名。 */
-tbName: IDENTIFIER;
+tbName: identifier;
 
 /* 把标识符的原始文本用作列名。 */
-colName: IDENTIFIER;
+colName: identifier;
+
+identifier: IDENTIFIER | INTEGER | REAL | DESCRIBE | KEYS;
 %%
```

## 本地测试 SQL 与输出

### 测试用例

```sql
create table t(id integer, score real);
insert into t values(1, 1.25);
insert into t values(2, 0.5);
create index t(id);
describe t;
desc t;
show keys from t;
show index from t;
select id, score from t order by score desc;
select id from t order by id describe;
create keys t(score);
describe missing;
create table describe(integer int, real float, keys int);
insert into describe values(1, 0.5, 2);
select integer, real, keys from describe;
```

**实测输出（output.txt）**

```text
--- 第 7 条 ---
| t | unique | (id) |
--- 第 8 条 ---
| t | unique | (id) |
--- 第 9 条 ---
| id | score |
| 1 | 1.250000 |
| 2 | 0.500000 |
--- 第 10 条 ---
failure
--- 第 11 条 ---
failure
--- 第 12 条 ---
failure
--- 第 15 条 ---
| integer | real | keys |
| 1 | 0.500000 | 2 |
```

> **预期报错**：DESCRIBE 不作为排序方向，KEYS 不作为创建索引的关键字。

---

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：61 EXCEPT 集合差集](./61_EXCEPT_集合差集.md) | [下一篇：63 建表和删表的 IF EXISTS 条件 →](./63_建表和删表的_IF_EXISTS_条件.md)
