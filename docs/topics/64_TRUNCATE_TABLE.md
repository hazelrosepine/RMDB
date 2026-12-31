# 64 TRUNCATE TABLE

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：63 建表和删表的 IF EXISTS 条件](./63_建表和删表的_IF_EXISTS_条件.md) | [下一篇：65 多行 INSERT VALUES →](./65_多行_INSERT_VALUES.md)

| 项目 | 说明 |
| --- | --- |
| 所属模块 | 模块 6 · 表管理、数据写入和诊断 |
| 功能用途 | 快速清空整张表的所有记录和索引数据但保留表结构定义，比逐行 `DELETE` 更简洁高效。 |
| 相关已有功能 | 基线仅支持 `DELETE FROM t` 逐行删除或 `DROP TABLE` 连同表结构一并删除。 |
| 目标语法 | `TRUNCATE TABLE ...` |
| 本地实测 | 已通过 8 条本地 SQL 用例测试。 |

## 实现思路

- **切入点**：清空记录可以通过已有的删除执行路径完成。
- **改动概览**：将命令规约为无条件删除，复用索引维护、日志与事务回滚。

## 改动文件与步骤

1. `src/parser/lex.l`。识别 `TRUNCATE`，供清空表语法使用。
2. `src/parser/yacc.y`。把 TRUNCATE TABLE 规约为无条件删除，以复用删除的锁、索引维护和日志。

## 代码改动对照

### `src/parser/lex.l`

```diff
@@ -89,7 +89,8 @@
 "INSERT" { return INSERT; /* 插入记录。 */ }
 "INTO" { return INTO; /* 引出 INSERT 的目标表。 */ }
 "VALUES" { return VALUES; /* 引出待插入的值列表。 */ }
-"DELETE" { return DELETE; /* 删除记录。 */ }
+"DELETE" { return DELETE; }
+"TRUNCATE" { return TRUNCATE; /* 删除记录。 */ }
 "FROM" { return FROM; /* 引出来源表或操作目标表。 */ }
 "WHERE" { return WHERE; /* 引出行筛选条件。 */ }
 "UPDATE" { return UPDATE; /* 更新记录。 */ }
```

### `src/parser/yacc.y`

```diff
@@ -32,6 +32,7 @@
 // 声明关键字记号。Flex 的规则返回这里定义的编号。
 %token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY
 WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY
+%token TRUNCATE
 // 声明双字符比较符、输入状态以及其余关键字。
 %token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT
 
@@ -179,6 +180,10 @@
         // 保留待插入的表名及一行的值列表。
         $$ = std::make_shared<InsertStmt>($3, $6);
     }
+    |   TRUNCATE TABLE tbName
+    {
+        $$ = std::make_shared<DeleteStmt>($3, std::vector<std::shared_ptr<BinaryExpr>>{});
+    }
     |   DELETE FROM tbName optWhereClause
     {
         // 保留目标表名和可选的筛选条件。
```

## 本地测试 SQL 与输出

### 测试用例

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

**实测输出（output.txt）**

```text
--- 第 6 条 ---
| COUNT(*) |
| 0 |
--- 第 8 条 ---
| id | s |
| 9 | ok |
```

---

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：63 建表和删表的 IF EXISTS 条件](./63_建表和删表的_IF_EXISTS_条件.md) | [下一篇：65 多行 INSERT VALUES →](./65_多行_INSERT_VALUES.md)
