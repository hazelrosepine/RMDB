# 27 定长简化版 VARCHAR

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：26 GROUP_CONCAT 字符串拼接聚合](./26_GROUP_CONCAT_字符串拼接聚合.md) | [下一篇：28 BOOL 与 BOOLEAN →](./28_BOOL_与_BOOLEAN.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 3 章 · 数据类型和约束 |
| 补丁编号与难度 | `06.patch` （高频 · 易） |
| SQL 写法 | `VARCHAR(n)` |
| 验收记录 | 5 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：现有存储层按固定列宽布局记录。
- **代码变更**：复用 CHAR 的物理编码，VARCHAR 参数指定可保存的最大字节数。

## 代码文件修改顺序

1. `src/parser/lex.l`。识别 `VARCHAR`，让建表语句可以声明该类型。
2. `src/parser/yacc.y`。检查声明长度为正数，并将其映射到已有的定长字符串类型。

## 完整代码 Diff

### `src/parser/lex.l`

```diff
diff --git a/src/parser/lex.l b/src/parser/lex.l
--- a/src/parser/lex.l
+++ b/src/parser/lex.l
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
diff --git a/src/parser/yacc.y b/src/parser/yacc.y
--- a/src/parser/yacc.y
+++ b/src/parser/yacc.y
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

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table v(id int, name varchar(10));
insert into v values(1, 'hello');
insert into v values(2, 'world');
select id, name from v order by id;
insert into v values(3, '01234567890');
```

**结果核对（output.txt 增量）**

```text
--- 第 4 条 ---
| id | name |
| 1 | hello |
| 2 | world |
--- 第 5 条 ---
failure
```

> **预期失败**：以上 `insert into v values(3, '01234567890');` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：26 GROUP_CONCAT 字符串拼接聚合](./26_GROUP_CONCAT_字符串拼接聚合.md) | [下一篇：28 BOOL 与 BOOLEAN →](./28_BOOL_与_BOOLEAN.md)
