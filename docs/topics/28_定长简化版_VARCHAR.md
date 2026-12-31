# 28 定长简化版 VARCHAR

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：27 GROUP_CONCAT 字符串拼接聚合](./27_GROUP_CONCAT_字符串拼接聚合.md) | [下一篇：29 BOOL 与 BOOLEAN →](./29_BOOL_与_BOOLEAN.md)

| 项目 | 说明 |
| --- | --- |
| 所属模块 | 模块 3 · 数据类型和约束 |
| 功能用途 | 支持 `VARCHAR(n)` 建表类型声明（底层按定长存储），兼容主流 SQL 建表语句。 |
| 相关已有功能 | 基线已支持定长 `CHAR(n)` 字符串类型的存储、索引与比较。 |
| 目标语法 | `VARCHAR(n)` |
| 本地实测 | 已通过 5 条本地 SQL 用例测试。 |

## 实现思路

- **切入点**：现有存储层按固定列宽布局记录。
- **改动概览**：复用 CHAR 的物理编码，VARCHAR 参数指定可保存的最大字节数。

## 改动文件与步骤

1. `src/parser/lex.l`。识别 `VARCHAR`，让建表语句可以声明该类型。
2. `src/parser/yacc.y`。检查声明长度为正数，并将其映射到已有的定长字符串类型。

## 代码改动对照

### `src/parser/lex.l`

```diff
@@ -105,6 +105,7 @@
 "BIGINT" { return BIGINT; /* 64 位整数列类型。 */ }
 "DATETIME" { return DATETIME; /* 日期时间列类型。 */ }
 "CHAR" { return CHAR; /* 指定长度的字符列类型。 */ }
+"VARCHAR" { return VARCHAR; }
 "FLOAT" { return FLOAT; /* 浮点列类型。 */ }
 "INDEX" { return INDEX; /* 指定操作对象是索引。 */ }
 "AND" { return AND; /* 连接多个比较条件。 */ }
```

### `src/parser/yacc.y`

```diff
@@ -32,6 +32,7 @@
 // 声明关键字记号。Flex 的规则返回这里定义的编号。
 %token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY
 WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY
+%token VARCHAR
 // 声明双字符比较符、输入状态以及其余关键字。
 %token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT
 
@@ -286,6 +287,11 @@
         // $3 是 CHAR 括号内的长度。
         $$ = std::make_shared<TypeLen>(SV_TYPE_STRING, $3);
     }
+    |   VARCHAR '(' VALUE_INT ')'
+    {
+        if ($3 <= 0) { YYERROR; }
+        $$ = std::make_shared<TypeLen>(SV_TYPE_STRING, $3);
+    }
     |   FLOAT
     {
         $$ = std::make_shared<TypeLen>(SV_TYPE_FLOAT, sizeof(float));
```

## 本地测试 SQL 与输出

### 测试用例

```sql
create table v(id int, name varchar(10));
insert into v values(1, 'hello');
insert into v values(2, 'world');
select id, name from v order by id;
insert into v values(3, '01234567890');
```

**实测输出（output.txt）**

```text
--- 第 4 条 ---
| id | name |
| 1 | hello |
| 2 | world |
--- 第 5 条 ---
failure
```

> **预期报错**：以上 `insert into v values(3, '01234567890');` 均按预期返回 `failure` 或 `abort`。

---

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：27 GROUP_CONCAT 字符串拼接聚合](./27_GROUP_CONCAT_字符串拼接聚合.md) | [下一篇：29 BOOL 与 BOOLEAN →](./29_BOOL_与_BOOLEAN.md)
