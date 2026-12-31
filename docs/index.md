---
layout: default
title: RMDB 备赛开发手记
---

- [GitHub 仓库](https://github.com/hazelrosepine/RMDB)
- [编译与测试指南](topics/build_and_test.md)
- [系统架构梳理](architecture.md)

## 编译与测试速查

```bash
# 1. 编译服务端（Debug 模式；注意 git apply 必须在仓库根目录执行）
mkdir -p build && cd build
cmake -DCMAKE_BUILD_TYPE=DEBUG ..
make rmdb -j4

# 2. 启动服务端（清空旧库：pkill -x rmdb && rm -rf testdb）
./bin/rmdb testdb

# 3. 另开终端用 .sql 文件测试并查看 output.txt
cd rmdb_client/build && ./rmdb_client < ../../test.sql
cat ../../build/testdb/output.txt
```

完整说明（客户端编译、多行粘贴、注释/CRLF 处理、单元测试）见 [编译、运行与 SQL 测试指南](topics/build_and_test.md)。

## 功能开发笔记目录

### 模块 1：比较运算与 WHERE（12 篇）

| # | 功能笔记 | 涉及语法 / 示例 | 相关特性 |
| --- | --- | --- | --- |
| 01 | [不等号 !=](topics/01_不等号_neq.md) | `... != .../... <> ...` | <> |
| 02 | [BETWEEN 与闭区间](topics/02_BETWEEN_与闭区间.md) | `... BETWEEN ... AND ...` | NOT BETWEEN |
| 03 | [NOT BETWEEN 否定闭区间](topics/03_NOT_BETWEEN_否定闭区间.md) | `... NOT BETWEEN ... AND ...` | BETWEEN |
| 04 | [LIKE 与 NOT LIKE](topics/04_LIKE_与_NOT_LIKE.md) | `... LIKE .../... NOT LIKE ...` | — |
| 05 | [IN 与 NOT IN 字面量列表](topics/05_IN_与_NOT_IN_字面量列表.md) | `... IN (...)/... NOT IN (...)` | — |
| 06 | [OR、NOT 和括号](topics/06_OR_NOT_和括号.md) | `WHERE (... OR ...) AND NOT (...)` | — |
| 07 | [NULL 值、IS NULL 与 IS NOT NULL](topics/07_NULL_值_IS_NULL_与_IS_NOT_NULL.md) | `IS NULL/IS NOT NULL` | NOT NULL / COALESCE |
| 08 | [非相关标量子查询](topics/08_非相关标量子查询.md) | `... = (SELECT ...)` | IN / NOT IN 子查询 |
| 09 | [非相关 IN 与 NOT IN 子查询](topics/09_非相关_IN_与_NOT_IN_子查询.md) | `... IN (SELECT ...)/... NOT IN (SELECT ...)` | 标量子查询 / EXISTS |
| 10 | [非相关 EXISTS 与 NOT EXISTS](topics/10_非相关_EXISTS_与_NOT_EXISTS.md) | `EXISTS (SELECT ...)/NOT EXISTS (SELECT ...)` | 相关 EXISTS |
| 11 | [相关子查询 Correlated Subquery](topics/11_相关子查询_Correlated_Subquery.md) | `EXISTS (... outer.k = inner.k)` | 非相关子查询 |
| 12 | [非相关 ANY 与 ALL 量化比较](topics/12_非相关_ANY_与_ALL_量化比较.md) | `... > ANY (SELECT ...)/... > ALL (SELECT ...)` | IN / NOT IN 子查询 |

### 模块 2：聚合、排序和去重（15 篇）

| # | 功能笔记 | 涉及语法 / 示例 | 相关特性 |
| --- | --- | --- | --- |
| 13 | [AVG 平均值聚合](topics/13_AVG_平均值聚合.md) | `AVG(...)` | MEDIAN / STDDEV / VAR / GROUP_CONCAT |
| 14 | [SUM 支持 BIGINT](topics/14_SUM_支持_BIGINT.md) | `SUM(bigint_col)` | — |
| 15 | [普通列 AS 别名](topics/15_普通列_AS_别名.md) | `SELECT col AS alias FROM ...` | — |
| 16 | [ORDER BY 引用列别名](topics/16_ORDER_BY_引用列别名.md) | `SELECT col AS alias FROM ... ORDER BY alias` | ORDER BY 2 DESC |
| 17 | [ORDER BY 引用输出列序号](topics/17_ORDER_BY_引用输出列序号.md) | `ORDER BY 2 DESC` | ORDER BY 列别名 |
| 18 | [LIMIT OFFSET 与 LIMIT 逗号写法](topics/18_LIMIT_OFFSET_与_LIMIT_逗号写法.md) | `LIMIT n OFFSET m/LIMIT m, n` | — |
| 19 | [SELECT DISTINCT 去重](topics/19_SELECT_DISTINCT_去重.md) | `SELECT DISTINCT ... FROM ...` | — |
| 20 | [COUNT、SUM、AVG 内部去重](topics/20_COUNT_SUM_AVG_内部去重.md) | `COUNT(DISTINCT ...)/SUM(DISTINCT ...)/AVG(DISTINCT ...)` | — |
| 21 | [GROUP BY、HAVING 与分组聚合](topics/21_GROUP_BY_HAVING_与分组聚合.md) | `SELECT ... FROM ... GROUP BY ... HAVING ...` | — |
| 22 | [SELECT TOP 与 FETCH FIRST](topics/22_SELECT_TOP_与_FETCH_FIRST.md) | `SELECT TOP n .../FETCH FIRST n ROWS ONLY` | LIMIT / OFFSET |
| 23 | [VAR 总体方差别名](topics/23_VAR_总体方差别名.md) | `VAR(col)` | VARIANCE / STDDEV |
| 24 | [方差、标准差、极差与平方和](topics/24_方差_标准差_极差与平方和.md) | `VARIANCE(...)/STDDEV(...)/RANGE(...)/SUMSQ(...)` | — |
| 25 | [STD / STDDEV 总体标准差](topics/25_STD_STDDEV_总体标准差.md) | `STD(col) / STDDEV(col)` | VAR / VARIANCE |
| 26 | [MEDIAN 中位数聚合](topics/26_MEDIAN_中位数聚合.md) | `MEDIAN(col)` | AVG / VARIANCE |
| 27 | [GROUP_CONCAT 字符串拼接聚合](topics/27_GROUP_CONCAT_字符串拼接聚合.md) | `GROUP_CONCAT(col)` | GROUP BY |

### 模块 3：数据类型和约束（13 篇）

| # | 功能笔记 | 涉及语法 / 示例 | 相关特性 |
| --- | --- | --- | --- |
| 28 | [定长简化版 VARCHAR](topics/28_定长简化版_VARCHAR.md) | `VARCHAR(n)` | — |
| 29 | [BOOL 与 BOOLEAN](topics/29_BOOL_与_BOOLEAN.md) | `col BOOL/col BOOLEAN` | TINYINT / SMALLINT |
| 30 | [DOUBLE 类型](topics/30_DOUBLE_类型.md) | `col DOUBLE` | TINYINT / SMALLINT |
| 31 | [DATE 与 TIME](topics/31_DATE_与_TIME.md) | `col DATE/col TIME` | YEAR / TIMESTAMP |
| 32 | [NOT NULL 非空约束](topics/32_NOT_NULL_非空约束.md) | `col INT NOT NULL` | PRIMARY KEY / UNIQUE |
| 33 | [PRIMARY KEY 主键](topics/33_PRIMARY_KEY_主键.md) | `col INT PRIMARY KEY/PRIMARY KEY (col, ...)` | 列级及表级 UNIQUE |
| 34 | [列级及表级 UNIQUE 约束](topics/34_列级及表级_UNIQUE_约束.md) | `col INT UNIQUE/UNIQUE (col, ...)` | PRIMARY KEY |
| 35 | [DEFAULT 默认值](topics/35_DEFAULT_默认值.md) | `col INT DEFAULT ...` | 列级及表级 UNIQUE |
| 36 | [CHECK 约束](topics/36_CHECK_约束.md) | `CHECK (col > ...)` | 列级及表级 UNIQUE |
| 37 | [AUTO_INCREMENT 自增列](topics/37_AUTO_INCREMENT_自增列.md) | `col INT AUTO_INCREMENT` | — |
| 38 | [FOREIGN KEY 外键约束](topics/38_FOREIGN_KEY_外键约束.md) | `FOREIGN KEY (c) REFERENCES p(k)` | PRIMARY KEY / CHECK |
| 39 | [TINYINT 与 SMALLINT 短整型](topics/39_TINYINT_与_SMALLINT_短整型.md) | `col TINYINT/col SMALLINT` | INT / BIGINT |
| 40 | [YEAR 与 TIMESTAMP 时间类型](topics/40_YEAR_与_TIMESTAMP_时间类型.md) | `col YEAR/col TIMESTAMP` | DATE / TIME / DATETIME |

### 模块 4：标量表达式（10 篇）

| # | 功能笔记 | 涉及语法 / 示例 | 相关特性 |
| --- | --- | --- | --- |
| 41 | [SELECT 与 WHERE 算术表达式](topics/41_SELECT_与_WHERE_算术表达式.md) | `SELECT a + b FROM ... WHERE a * b > ...` | 取模运算符 % / MOD |
| 42 | [UPDATE 跨列赋值、交换与运算](topics/42_UPDATE_跨列赋值_交换与运算.md) | `UPDATE ... SET a = b, b = a/SET a = a + ...` | — |
| 43 | [CASE WHEN、THEN、ELSE](topics/43_CASE_WHEN_THEN_ELSE.md) | `CASE WHEN ... THEN ... ELSE ... END` | — |
| 44 | [ABS 与 ROUND 数值函数](topics/44_ABS_与_ROUND_数值函数.md) | `ABS(x)/ROUND(x, d)` | CEIL / FLOOR |
| 45 | [UPPER、LOWER 与 LENGTH 字符串函数](topics/45_UPPER_LOWER_与_LENGTH_字符串函数.md) | `UPPER(s)/LOWER(s)/LENGTH(s)` | SUBSTR / CONCAT / TRIM |
| 46 | [COALESCE 与 IFNULL 空值回退](topics/46_COALESCE_与_IFNULL_空值回退.md) | `COALESCE(a, b, ...)/IFNULL(a, b)` | NULL / CASE WHEN |
| 47 | [取模运算符 % 与 MOD 函数](topics/47_取模运算符_mod_与_MOD_函数.md) | `a % b/MOD(a, b)` | 算术表达式 |
| 48 | [CEIL 与 FLOOR 取整函数](topics/48_CEIL_与_FLOOR_取整函数.md) | `CEIL(x)/FLOOR(x)` | CEILING / ROUND |
| 49 | [SUBSTR、CONCAT 与 TRIM 字符串函数](topics/49_SUBSTR_CONCAT_与_TRIM_字符串函数.md) | `SUBSTR(...)/CONCAT(...)/TRIM(...)` | SUBSTRING / UPPER / LOWER |
| 50 | [NOW 当前时间函数](topics/50_NOW_当前时间函数.md) | `NOW()` | DATETIME |

### 模块 5：连接和集合（11 篇）

| # | 功能笔记 | 涉及语法 / 示例 | 相关特性 |
| --- | --- | --- | --- |
| 51 | [INNER JOIN 与 ON](topics/51_INNER_JOIN_与_ON.md) | `... INNER JOIN ... ON ...` | CROSS JOIN / JOIN USING / NATURAL JOIN |
| 52 | [CROSS JOIN 笛卡尔积连接](topics/52_CROSS_JOIN_笛卡尔积连接.md) | `t1 CROSS JOIN t2` | INNER JOIN |
| 53 | [表别名与自连接](topics/53_表别名与自连接.md) | `FROM t AS a JOIN t AS b ON ...` | — |
| 54 | [SEMI JOIN 半连接](topics/54_SEMI_JOIN_半连接.md) | `... SEMI JOIN ... ON ...` | ANTI JOIN |
| 55 | [UNION 与 UNION ALL](topics/55_UNION_与_UNION_ALL.md) | `SELECT ... UNION SELECT .../UNION ALL` | INTERSECT / EXCEPT |
| 56 | [LEFT JOIN 与 RIGHT JOIN 外连接](topics/56_LEFT_JOIN_与_RIGHT_JOIN_外连接.md) | `LEFT [OUTER] JOIN ... ON .../RIGHT [OUTER] JOIN ... ON ...` | INNER JOIN / SEMI / ANTI |
| 57 | [JOIN USING 同名列连接](topics/57_JOIN_USING_同名列连接.md) | `t1 JOIN t2 USING (col)` | NATURAL JOIN |
| 58 | [NATURAL JOIN 自然连接](topics/58_NATURAL_JOIN_自然连接.md) | `t1 NATURAL JOIN t2` | JOIN USING |
| 59 | [ANTI JOIN 反连接](topics/59_ANTI_JOIN_反连接.md) | `t1 ANTI JOIN t2 ON ...` | SEMI JOIN |
| 60 | [INTERSECT 集合交集](topics/60_INTERSECT_集合交集.md) | `SELECT ... INTERSECT SELECT ...` | UNION / EXCEPT |
| 61 | [EXCEPT 集合差集](topics/61_EXCEPT_集合差集.md) | `SELECT ... EXCEPT SELECT ...` | UNION / INTERSECT |

### 模块 6：表管理、数据写入和诊断（19 篇）

| # | 功能笔记 | 涉及语法 / 示例 | 相关特性 |
| --- | --- | --- | --- |
| 62 | [INTEGER / REAL / DESCRIBE / SHOW KEYS 别名](topics/62_INTEGER_REAL_DESCRIBE_SHOW_KEYS_别名.md) | `INTEGER / REAL / DESCRIBE t / SHOW KEYS FROM t` | INT / FLOAT / DESC / SHOW INDEX |
| 63 | [建表和删表的 IF EXISTS 条件](topics/63_建表和删表的_IF_EXISTS_条件.md) | `CREATE TABLE IF NOT EXISTS .../DROP TABLE IF EXISTS ...` | 条件式索引 / CREATE LIKE / SHOW 列与统计 |
| 64 | [TRUNCATE TABLE](topics/64_TRUNCATE_TABLE.md) | `TRUNCATE TABLE ...` | — |
| 65 | [多行 INSERT VALUES](topics/65_多行_INSERT_VALUES.md) | `INSERT INTO ... VALUES (...), (...)` | — |
| 66 | [指定列 INSERT](topics/66_指定列_INSERT.md) | `INSERT INTO t(col, ...) VALUES (...)` | — |
| 67 | [INSERT IGNORE 与 REPLACE INTO](topics/67_INSERT_IGNORE_与_REPLACE_INTO.md) | `INSERT IGNORE INTO ... / REPLACE INTO ...` | INSERT VALUES / 唯一索引 |
| 68 | [EXPLAIN 查询计划](topics/68_EXPLAIN_查询计划.md) | `EXPLAIN SELECT ... FROM ...` | — |
| 69 | [INSERT INTO SELECT](topics/69_INSERT_INTO_SELECT.md) | `INSERT INTO ... SELECT ... FROM ...` | — |
| 70 | [CREATE TABLE AS SELECT（CTAS）](topics/70_CREATE_TABLE_AS_SELECT_CTAS.md) | `CREATE TABLE dst AS SELECT ...` | CREATE TABLE LIKE / INSERT INTO SELECT |
| 71 | [CREATE UNIQUE INDEX 唯一索引](topics/71_CREATE_UNIQUE_INDEX_唯一索引.md) | `CREATE UNIQUE INDEX ...` | UNIQUE 约束 / CREATE INDEX |
| 72 | [ALTER TABLE RENAME](topics/72_ALTER_TABLE_RENAME.md) | `ALTER TABLE ... RENAME TO ...` | — |
| 73 | [ALTER TABLE ADD / DROP COLUMN 增删列](topics/73_ALTER_TABLE_ADD_DROP_COLUMN_增删列.md) | `ALTER TABLE t ADD/DROP COLUMN c` | ALTER TABLE RENAME |
| 74 | [CREATE / DROP VIEW](topics/74_CREATE_DROP_VIEW.md) | `CREATE VIEW ... AS SELECT .../DROP VIEW ...` | — |
| 75 | [WITH 公共表表达式 CTE](topics/75_WITH_公共表表达式_CTE.md) | `WITH name AS (SELECT ...) SELECT ...` | 派生表 / 子查询 |
| 76 | [CREATE / DROP INDEX IF [NOT] EXISTS](topics/76_CREATE_DROP_INDEX_IF_NOT_EXISTS.md) | `DROP INDEX IF EXISTS ...` | 建表/删表 IF EXISTS |
| 77 | [CREATE TABLE LIKE 复制表结构](topics/77_CREATE_TABLE_LIKE_复制表结构.md) | `CREATE TABLE t2 LIKE t1` | CREATE TABLE |
| 78 | [SHOW COLUMNS 与 SHOW STATS](topics/78_SHOW_COLUMNS_与_SHOW_STATS.md) | `SHOW COLUMNS / STATS FROM t` | DESC / SHOW INDEX |
| 79 | [UPDATE / DELETE 支持 ORDER BY 与 LIMIT](topics/79_UPDATE_DELETE_支持_ORDER_BY_与_LIMIT.md) | `UPDATE/DELETE ... ORDER BY ... LIMIT n` | SELECT ORDER BY / LIMIT |
| 80 | [LOAD DATA INFILE](topics/80_LOAD_DATA_INFILE.md) | `LOAD DATA INFILE '...' INTO TABLE ...` | — |

### 模块 7：事务与恢复（2 篇）

| # | 功能笔记 | 涉及语法 / 示例 | 相关特性 |
| --- | --- | --- | --- |
| 81 | [SAVEPOINT 与局部回滚](topics/81_SAVEPOINT_与局部回滚.md) | `SAVEPOINT s/ROLLBACK TO SAVEPOINT s/RELEASE SAVEPOINT s` | — |
| 82 | [静态检查点](topics/82_静态检查点.md) | `CREATE STATIC_CHECKPOINT` | — |

### 模块 8：git常用指令（1 篇）

| # | 功能笔记 | 涉及语法 / 示例 | 相关特性 |
| --- | --- | --- | --- |
| Git | [git常用指令](topics/git_commands.md) | `git status` / `git switch` / `git stash` / `git restore` / `git apply` | 分支合并、Stash、回退排查、远程同步与补丁复测 |
