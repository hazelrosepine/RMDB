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

| # | 功能笔记 | 用途与已有基础 | 涉及语法 / 示例 | 相关特性 |
| --- | --- | --- | --- | --- |
| 01 | [不等号 !=](topics/01_不等号_neq.md) | 在 `WHERE` 条件中筛选不等于指定值的记录，与 `<>` 等价，兼容常见 SQL 写法。<br>**已有**：基线已支持 `=`、`<`、`>`、`<=`、`>=` 及 `<>`（`NEQ`）比较运算。 | `... != .../... <> ...` | <> |
| 02 | [BETWEEN 与闭区间](topics/02_BETWEEN_与闭区间.md) | 筛选列值落在 `[下界, 上界]` 闭区间内的记录，简化上下界范围条件并可复用范围索引。<br>**已有**：基线已支持 `WHERE` 中以 `AND` 串联 `>=` 与 `<=` 条件及 B+ 树范围索引扫描。 | `... BETWEEN ... AND ...` | NOT BETWEEN |
| 03 | [NOT BETWEEN 否定闭区间](topics/03_NOT_BETWEEN_否定闭区间.md) | 筛选列值严格小于下界或严格大于上界的记录，用于排除指定闭区间范围。<br>**已有**：基线仅支持 `AND` 连接的单向比较条件，尚不支持 `OR` 与范围取反。 | `... NOT BETWEEN ... AND ...` | BETWEEN |
| 04 | [LIKE 与 NOT LIKE](topics/04_LIKE_与_NOT_LIKE.md) | 按通配符 `%`（任意串）和 `_`（单字符）对字符串列做模糊匹配或反向排除。<br>**已有**：基线已支持 `CHAR(n)` 字符串的精确等值与字典序比较，但无模式匹配。 | `... LIKE .../... NOT LIKE ...` | — |
| 05 | [IN 与 NOT IN 字面量列表](topics/05_IN_与_NOT_IN_字面量列表.md) | 判断列值是否属于（或不属于）给定的常量集合，替代多个 `OR` / `AND` 等值比较。<br>**已有**：基线仅支持单值比较（如 `col = val`），无集合成员判断语法。 | `... IN (...)/... NOT IN (...)` | — |
| 06 | [OR、NOT 和括号](topics/06_OR_NOT_和括号.md) | 支持在 `WHERE` 中使用逻辑或、逻辑非与括号分组，表达任意布尔组合过滤条件。<br>**已有**：基线 `WHERE` 子句仅支持扁平的 `AND` 串联条件列表。 | `WHERE (... OR ...) AND NOT (...)` | — |
| 07 | [NULL 值、IS NULL 与 IS NOT NULL](topics/07_NULL_值_IS_NULL_与_IS_NOT_NULL.md) | 支持存储缺失值 `NULL` 及三值逻辑判断，并用 `IS NULL` / `IS NOT NULL` 筛选空值或非空行。<br>**已有**：基线所有字段均为非空定长存储，无空值位图和空值语义。 | `IS NULL/IS NOT NULL` | NOT NULL / COALESCE |
| 08 | [非相关标量子查询](topics/08_非相关标量子查询.md) | 先执行不依赖外层的子查询得到单个标量值，再与外层列进行比较过滤。<br>**已有**：基线仅支持 `WHERE` 列与常量或列的直接比较，不支持嵌套 `SELECT`。 | `... = (SELECT ...)` | IN / NOT IN 子查询 |
| 09 | [非相关 IN 与 NOT IN 子查询](topics/09_非相关_IN_与_NOT_IN_子查询.md) | 将内层查询结果集作为候选集合，判断外层列值是否存在（或不存在）于其中。<br>**已有**：基线已有独立 `SELECT` 执行流水线与等值过滤，但不支持子查询结果集匹配。 | `... IN (SELECT ...)/... NOT IN (SELECT ...)` | 标量子查询 / EXISTS |
| 10 | [非相关 EXISTS 与 NOT EXISTS](topics/10_非相关_EXISTS_与_NOT_EXISTS.md) | 根据子查询是否至少返回一行来决定外层记录是否保留，常用于存在性判断。<br>**已有**：基线已有完整的 `SELECT` 扫描与过滤执行器，但缺少存在性谓词。 | `EXISTS (SELECT ...)/NOT EXISTS (SELECT ...)` | 相关 EXISTS |
| 11 | [相关子查询 Correlated Subquery](topics/11_相关子查询_Correlated_Subquery.md) | 允许内层子查询引用外层当前行的列值并逐行求值，用于表达行间关联条件。<br>**已有**：基线查询计划与执行器仅处理单层查询上下文，不支持外层行参数传入。 | `EXISTS (... outer.k = inner.k)` | 非相关子查询 |
| 12 | [非相关 ANY 与 ALL 量化比较](topics/12_非相关_ANY_与_ALL_量化比较.md) | 将外层列与子查询结果集中的任意一个值（`ANY`）或全部值（`ALL`）进行比较过滤。<br>**已有**：基线已支持六种基本标量比较符，但右侧操作数仅限单个值或列。 | `... > ANY (SELECT ...)/... > ALL (SELECT ...)` | IN / NOT IN 子查询 |

### 模块 2：聚合、排序和去重（15 篇）

| # | 功能笔记 | 用途与已有基础 | 涉及语法 / 示例 | 相关特性 |
| --- | --- | --- | --- | --- |
| 13 | [AVG 平均值聚合](topics/13_AVG_平均值聚合.md) | 计算满足条件的数值列算术平均值，常用于统计均值指标。<br>**已有**：基线已实现 `COUNT`、`MIN`、`MAX`、`SUM` 四种全表聚合函数。 | `AVG(...)` | MEDIAN / STDDEV / VAR / GROUP_CONCAT |
| 14 | [SUM 支持 BIGINT](topics/14_SUM_支持_BIGINT.md) | 让 `SUM` 聚合支持 64 位整数累加输出，避免大整数求和发生 32 位溢出。<br>**已有**：基线已有 `BIGINT` 列类型和 `SUM` 聚合，但 `SUM` 仅支持 `INT` 和 `FLOAT`。 | `SUM(bigint_col)` | — |
| 15 | [普通列 AS 别名](topics/15_普通列_AS_别名.md) | 在 `SELECT` 中为输出列指定自定义显示名称，提升查询结果表头可读性。<br>**已有**：基线 `AS` 别名仅支持聚合函数输出列，不支持普通投影列。 | `SELECT col AS alias FROM ...` | — |
| 16 | [ORDER BY 引用列别名](topics/16_ORDER_BY_引用列别名.md) | 允许在 `ORDER BY` 中直接使用 `SELECT` 定义的列别名进行排序，减少重复书写。<br>**已有**：基线已有 `ORDER BY col [ASC\|DESC]`，但仅按原表真实列名解析。 | `SELECT col AS alias FROM ... ORDER BY alias` | ORDER BY 2 DESC |
| 17 | [ORDER BY 引用输出列序号](topics/17_ORDER_BY_引用输出列序号.md) | 支持按 `SELECT` 结果列表的第 `N` 列位置排序（如 `ORDER BY 2 DESC`），写法更简洁。<br>**已有**：基线已有 `SortExecutor` 与 `ORDER BY` 列名排序，但不支持按 1-based 列号指定。 | `ORDER BY 2 DESC` | ORDER BY 列别名 |
| 18 | [LIMIT OFFSET 与 LIMIT 逗号写法](topics/18_LIMIT_OFFSET_与_LIMIT_逗号写法.md) | 跳过前 `m` 行后仅返回 `n` 行结果，用于查询分页与 Top-N 截断。<br>**已有**：基线已支持 `LIMIT n` 截取前 `n` 行，但无 `OFFSET` 偏移与 `LIMIT m, n` 写法。 | `LIMIT n OFFSET m/LIMIT m, n` | — |
| 19 | [SELECT DISTINCT 去重](topics/19_SELECT_DISTINCT_去重.md) | 消除查询结果中完全相同的重复行，只保留唯一记录组合。<br>**已有**：基线 `SELECT` 直接输出投影后的全部行，无结果去重算子。 | `SELECT DISTINCT ... FROM ...` | — |
| 20 | [COUNT、SUM、AVG 内部去重](topics/20_COUNT_SUM_AVG_内部去重.md) | 先对目标列去重再执行计数、求和或求均值，用于统计不同取值的聚合指标。<br>**已有**：基线已有 `COUNT`、`SUM` 聚合（均对全部行累加），不支持聚合内部去重。 | `COUNT(DISTINCT ...)/SUM(DISTINCT ...)/AVG(DISTINCT ...)` | — |
| 21 | [GROUP BY、HAVING 与分组聚合](topics/21_GROUP_BY_HAVING_与分组聚合.md) | 按指定列将数据分组并分别计算聚合值，再通过 `HAVING` 对分组结果做二次筛选。<br>**已有**：基线聚合仅支持整表合并为 1 行输出，尚无分组与分组后过滤。 | `SELECT ... FROM ... GROUP BY ... HAVING ...` | — |
| 22 | [SELECT TOP 与 FETCH FIRST](topics/22_SELECT_TOP_与_FETCH_FIRST.md) | 兼容 SQL Server / 标准 SQL 风格的结果行数限制语法，快速截取前 `n` 条记录。<br>**已有**：基线已内置 `LIMIT n` 行数截断执行路径，可直接复用。 | `SELECT TOP n .../FETCH FIRST n ROWS ONLY` | LIMIT / OFFSET |
| 23 | [VAR 总体方差别名](topics/23_VAR_总体方差别名.md) | 提供总体方差聚合函数 `VAR(col)`，作为 `VARIANCE` 的简短别名衡量数据离散程度。<br>**已有**：基线已有通用聚合框架（`COUNT`/`MIN`/`MAX`/`SUM`），但无统计方差类函数。 | `VAR(col)` | VARIANCE / STDDEV |
| 24 | [方差、标准差、极差与平方和](topics/24_方差_标准差_极差与平方和.md) | 提供总体方差、标准差、极差（最大减最小）及平方和聚合函数，满足基础统计分析需求。<br>**已有**：基线仅含 `COUNT`/`MIN`/`MAX`/`SUM` 四种基础聚合函数。 | `VARIANCE(...)/STDDEV(...)/RANGE(...)/SUMSQ(...)` | — |
| 25 | [STD / STDDEV 总体标准差](topics/25_STD_STDDEV_总体标准差.md) | 计算数值列的总体标准差（支持 `STD` 与 `STDDEV` 两种写法），衡量数据相对均值的波动幅度。<br>**已有**：基线仅含基础聚合函数，缺少标准差统计计算及其常用别名。 | `STD(col) / STDDEV(col)` | VAR / VARIANCE |
| 26 | [MEDIAN 中位数聚合](topics/26_MEDIAN_中位数聚合.md) | 对分组或全表数值排序后取中间值（偶数条取均值），抗极端值干扰地反映中心趋势。<br>**已有**：基线已有聚合算子与数值比较逻辑，但无基于排序的中位数聚合。 | `MEDIAN(col)` | AVG / VARIANCE |
| 27 | [GROUP_CONCAT 字符串拼接聚合](topics/27_GROUP_CONCAT_字符串拼接聚合.md) | 将同一分组内的多行字段值按分隔符拼接为单个字符串，便于汇总列表展示。<br>**已有**：基线聚合仅返回数值型标量，不支持字符串拼接聚合输出。 | `GROUP_CONCAT(col)` | GROUP BY |

### 模块 3：数据类型和约束（13 篇）

| # | 功能笔记 | 用途与已有基础 | 涉及语法 / 示例 | 相关特性 |
| --- | --- | --- | --- | --- |
| 28 | [定长简化版 VARCHAR](topics/28_定长简化版_VARCHAR.md) | 支持 `VARCHAR(n)` 建表类型声明（底层按定长存储），兼容主流 SQL 建表语句。<br>**已有**：基线已支持定长 `CHAR(n)` 字符串类型的存储、索引与比较。 | `VARCHAR(n)` | — |
| 29 | [BOOL 与 BOOLEAN](topics/29_BOOL_与_BOOLEAN.md) | 提供布尔数据类型与 `TRUE`/`FALSE` 字面量，用于存储状态开关与逻辑标志位。<br>**已有**：基线仅内置 `INT`、`BIGINT`、`FLOAT`、`CHAR`、`DATETIME` 五种列类型。 | `col BOOL/col BOOLEAN` | TINYINT / SMALLINT |
| 30 | [DOUBLE 类型](topics/30_DOUBLE_类型.md) | 提供双精度浮点数列类型，满足更高精度的数值存储与计算需求。<br>**已有**：基线已有单精度 `FLOAT` 浮点类型，但缺少 8 字节 `DOUBLE`。 | `col DOUBLE` | TINYINT / SMALLINT |
| 31 | [DATE 与 TIME](topics/31_DATE_与_TIME.md) | 分别存储日期（`YYYY-MM-DD`）与时刻（`HH:MM:SS`），支持按时间顺序比较和过滤。<br>**已有**：基线已支持完整日期时间类型 `DATETIME`，可参考其编解码与校验机制。 | `col DATE/col TIME` | YEAR / TIMESTAMP |
| 32 | [NOT NULL 非空约束](topics/32_NOT_NULL_非空约束.md) | 在插入或更新时禁止指定列出现 `NULL` 值，保证关键字段的数据完整性。<br>**已有**：基线表结构元数据仅记录列名、类型、长度与偏移，不含列级约束标记。 | `col INT NOT NULL` | PRIMARY KEY / UNIQUE |
| 33 | [PRIMARY KEY 主键](topics/33_PRIMARY_KEY_主键.md) | 为表声明单列或联合主键，强制记录唯一非空并自动维护主键唯一性检查。<br>**已有**：基线已有普通 B+ 树索引与表元数据管理，但无主键概念和唯一性校验。 | `col INT PRIMARY KEY/PRIMARY KEY (col, ...)` | 列级及表级 UNIQUE |
| 34 | [列级及表级 UNIQUE 约束](topics/34_列级及表级_UNIQUE_约束.md) | 保证单列或多列组合在表内不出现重复值，防止业务唯一键冲突。<br>**已有**：基线 `CREATE TABLE` 仅接受纯列定义，无列级或表级唯一约束。 | `col INT UNIQUE/UNIQUE (col, ...)` | PRIMARY KEY |
| 35 | [DEFAULT 默认值](topics/35_DEFAULT_默认值.md) | 在 `INSERT` 未显式提供某列值时自动填充预设默认值，简化写入操作。<br>**已有**：基线 `INSERT` 要求按表定义顺序提供全部列的显式字面量。 | `col INT DEFAULT ...` | 列级及表级 UNIQUE |
| 36 | [CHECK 约束](topics/36_CHECK_约束.md) | 在写入和更新时校验自定义条件表达式，拒绝不符合业务规则的非法数据。<br>**已有**：基线已有 `WHERE` 条件求值逻辑，但 `INSERT`/`UPDATE` 不做约束表达式检查。 | `CHECK (col > ...)` | 列级及表级 UNIQUE |
| 37 | [AUTO_INCREMENT 自增列](topics/37_AUTO_INCREMENT_自增列.md) | 在插入新记录时自动递增生成唯一整数编号，常用于自动分配主键 ID。<br>**已有**：基线 `INT`/`BIGINT` 主键或编号列均需用户在 `INSERT` 中手动指定值。 | `col INT AUTO_INCREMENT` | — |
| 38 | [FOREIGN KEY 外键约束](topics/38_FOREIGN_KEY_外键约束.md) | 建立子表与父表之间的参照完整性约束，防止插入孤立记录或误删被引用的父行。<br>**已有**：基线 `SmManager` 独立维护各表元数据与记录，表间无参照约束检查。 | `FOREIGN KEY (c) REFERENCES p(k)` | PRIMARY KEY / CHECK |
| 39 | [TINYINT 与 SMALLINT 短整型](topics/39_TINYINT_与_SMALLINT_短整型.md) | 提供 1 字节和 2 字节有符号整数类型并校验取值范围，节省小数值列存储空间。<br>**已有**：基线已有 4 字节 `INT` 和 8 字节 `BIGINT` 整型及溢出检查。 | `col TINYINT/col SMALLINT` | INT / BIGINT |
| 40 | [YEAR 与 TIMESTAMP 时间类型](topics/40_YEAR_与_TIMESTAMP_时间类型.md) | 提供年份与时间戳列类型并校验合法范围，便于记录年份属性与事件时间点。<br>**已有**：基线已有 `DATETIME` 类型，尚未拆分独立的 `YEAR` 和 `TIMESTAMP` 类型。 | `col YEAR/col TIMESTAMP` | DATE / TIME / DATETIME |

### 模块 4：标量表达式（10 篇）

| # | 功能笔记 | 用途与已有基础 | 涉及语法 / 示例 | 相关特性 |
| --- | --- | --- | --- | --- |
| 41 | [SELECT 与 WHERE 算术表达式](topics/41_SELECT_与_WHERE_算术表达式.md) | 支持在查询投影和过滤条件中进行 `+`、`-`、`*`、`/` 四则运算，直接在库内完成衍生计算。<br>**已有**：基线 `SELECT` 和 `WHERE` 仅支持裸列名与常量，不支持算术表达式树。 | `SELECT a + b FROM ... WHERE a * b > ...` | 取模运算符 % / MOD |
| 42 | [UPDATE 跨列赋值、交换与运算](topics/42_UPDATE_跨列赋值_交换与运算.md) | 支持在 `UPDATE SET` 中引用旧行其他列做运算或互换列值（如 `a = b, b = a`），避免中间覆盖错误。<br>**已有**：基线 `UPDATE SET` 仅支持 `col = 常量` 的简单字面量赋值。 | `UPDATE ... SET a = b, b = a/SET a = a + ...` | — |
| 43 | [CASE WHEN、THEN、ELSE](topics/43_CASE_WHEN_THEN_ELSE.md) | 在 SQL 中按条件分支返回不同值，用于行内分类打标、分段统计与条件转换。<br>**已有**：基线仅支持固定列投影和静态 `WHERE` 过滤，无条件分支求值能力。 | `CASE WHEN ... THEN ... ELSE ... END` | — |
| 44 | [ABS 与 ROUND 数值函数](topics/44_ABS_与_ROUND_数值函数.md) | 计算绝对值及按指定小数位四舍五入，用于数值规范化与报表精度控制。<br>**已有**：基线支持 `INT`/`FLOAT`/`BIGINT` 数值读写，但无标量数学函数。 | `ABS(x)/ROUND(x, d)` | CEIL / FLOOR |
| 45 | [UPPER、LOWER 与 LENGTH 字符串函数](topics/45_UPPER_LOWER_与_LENGTH_字符串函数.md) | 提供大小写转换与字符串长度计算，便于文本清洗、统一比对与长度过滤。<br>**已有**：基线支持 `CHAR(n)` 定长字符串存取，但无内置标量字符串函数。 | `UPPER(s)/LOWER(s)/LENGTH(s)` | SUBSTR / CONCAT / TRIM |
| 46 | [COALESCE 与 IFNULL 空值回退](topics/46_COALESCE_与_IFNULL_空值回退.md) | 从参数列表中返回首个非 `NULL` 值，在空值场景下提供安全的默认替代值。<br>**已有**：基线无 `NULL` 空值回退函数，缺少对缺失值的内联兜底转换。 | `COALESCE(a, b, ...)/IFNULL(a, b)` | NULL / CASE WHEN |
| 47 | [取模运算符 % 与 MOD 函数](topics/47_取模运算符_mod_与_MOD_函数.md) | 计算两数相除的余数，常用于奇偶判断、周期分组与哈希分桶筛选。<br>**已有**：基线词法与语法未支持 `%` 运算符和 `MOD` 标量函数。 | `a % b/MOD(a, b)` | 算术表达式 |
| 48 | [CEIL 与 FLOOR 取整函数](topics/48_CEIL_与_FLOOR_取整函数.md) | 分别对浮点数向上取整和向下取整，常用于分档计费与区间边界归整。<br>**已有**：基线已有浮点数值类型，但无取整类标量数学函数。 | `CEIL(x)/FLOOR(x)` | CEILING / ROUND |
| 49 | [SUBSTR、CONCAT 与 TRIM 字符串函数](topics/49_SUBSTR_CONCAT_与_TRIM_字符串函数.md) | 支持子串截取、多段拼接与去除首尾空白，满足常见字符串加工需求。<br>**已有**：基线仅支持整串存储与比较，无字符串裁剪、拼接与空白清理函数。 | `SUBSTR(...)/CONCAT(...)/TRIM(...)` | SUBSTRING / UPPER / LOWER |
| 50 | [NOW 当前时间函数](topics/50_NOW_当前时间函数.md) | 在查询或写入时获取系统当前日期时间（`DATETIME`），常用于记录操作时间或时间对比。<br>**已有**：基线已有 `DATETIME` 类型与格式解析，但时间值只能靠字符串字面量手工输入。 | `NOW()` | DATETIME |

### 模块 5：连接和集合（11 篇）

| # | 功能笔记 | 用途与已有基础 | 涉及语法 / 示例 | 相关特性 |
| --- | --- | --- | --- | --- |
| 51 | [INNER JOIN 与 ON](topics/51_INNER_JOIN_与_ON.md) | 按 `ON` 连接条件匹配两表均满足关联关系的记录，是多表关联查询的基础形式。<br>**已有**：基线仅支持 `FROM t1, t2` 或 `FROM t1 JOIN t2`（无 `ON`，关联条件需写在 `WHERE`）。 | `... INNER JOIN ... ON ...` | CROSS JOIN / JOIN USING / NATURAL JOIN |
| 52 | [CROSS JOIN 笛卡尔积连接](topics/52_CROSS_JOIN_笛卡尔积连接.md) | 显式生成两张表所有行的笛卡尔积组合，用于穷举配对或无条件组合展开。<br>**已有**：基线 `NestedLoopJoinExecutor` 在无连接条件时已天然产出笛卡尔积，缺 `CROSS JOIN` 语法。 | `t1 CROSS JOIN t2` | INNER JOIN |
| 53 | [表别名与自连接](topics/53_表别名与自连接.md) | 为表起简短别名并允许同一张表多次参与连接，用于树形层级查询与表内行间比较。<br>**已有**：基线 `FROM` 仅接受原始表名，同表出现两次会导致列名归属歧义报错。 | `FROM t AS a JOIN t AS b ON ...` | — |
| 54 | [SEMI JOIN 半连接](topics/54_SEMI_JOIN_半连接.md) | 仅返回左表中在右表存在匹配行的记录且不重复展开右表列，适合存在性关联筛选。<br>**已有**：基线仅有普通内连接（`NestedLoopJoinExecutor`），右表多行匹配会导致左表行重复。 | `... SEMI JOIN ... ON ...` | ANTI JOIN |
| 55 | [UNION 与 UNION ALL](topics/55_UNION_与_UNION_ALL.md) | 纵向合并多个 `SELECT` 的结果集；`UNION` 自动去重，`UNION ALL` 保留全部行以提升性能。<br>**已有**：基线仅支持单条 `SELECT` 查询，不支持多查询结果集纵向拼接。 | `SELECT ... UNION SELECT .../UNION ALL` | INTERSECT / EXCEPT |
| 56 | [LEFT JOIN 与 RIGHT JOIN 外连接](topics/56_LEFT_JOIN_与_RIGHT_JOIN_外连接.md) | 保留主表全部记录，未在另一侧匹配到行时对应列补 `NULL`，防止关联查询丢失未匹配数据。<br>**已有**：基线 `NestedLoopJoinExecutor` 只输出双侧都匹配成功的行，无外连接补空能力。 | `LEFT [OUTER] JOIN ... ON .../RIGHT [OUTER] JOIN ... ON ...` | INNER JOIN / SEMI / ANTI |
| 57 | [JOIN USING 同名列连接](topics/57_JOIN_USING_同名列连接.md) | 按两表同名列自动做等值连接并合并输出重复连接列，简化 `ON t1.c = t2.c` 写法。<br>**已有**：基线连接需在 `WHERE` 中显式写出 `t1.c = t2.c` 且输出中会保留两份同名列。 | `t1 JOIN t2 USING (col)` | NATURAL JOIN |
| 58 | [NATURAL JOIN 自然连接](topics/58_NATURAL_JOIN_自然连接.md) | 自动找出两表所有同名列执行等值连接并去重同名列，进一步简化关联语法。<br>**已有**：基线已有两表列元数据与嵌套循环连接，但不支持自动按同名列推导连接条件。 | `t1 NATURAL JOIN t2` | JOIN USING |
| 59 | [ANTI JOIN 反连接](topics/59_ANTI_JOIN_反连接.md) | 返回左表中在右表找不到任何匹配行的记录，常用于差集排查与缺失记录检测。<br>**已有**：基线仅有正向匹配连接算子，缺少“仅保留未匹配左表行”的反连接执行器。 | `t1 ANTI JOIN t2 ON ...` | SEMI JOIN |
| 60 | [INTERSECT 集合交集](topics/60_INTERSECT_集合交集.md) | 求两个结构一致的 `SELECT` 结果集的公共行（去重），用于找出同时满足两套条件的记录。<br>**已有**：基线仅支持单查询执行，不含集合交集运算符。 | `SELECT ... INTERSECT SELECT ...` | UNION / EXCEPT |
| 61 | [EXCEPT 集合差集](topics/61_EXCEPT_集合差集.md) | 返回出现在左侧查询结果中但未出现在右侧结果中的唯一行，用于结果比对与排除。<br>**已有**：基线仅支持单查询执行，不含集合差集运算符。 | `SELECT ... EXCEPT SELECT ...` | UNION / INTERSECT |

### 模块 6：表管理、数据写入和诊断（19 篇）

| # | 功能笔记 | 用途与已有基础 | 涉及语法 / 示例 | 相关特性 |
| --- | --- | --- | --- | --- |
| 62 | [INTEGER / REAL / DESCRIBE / SHOW KEYS 别名](topics/62_INTEGER_REAL_DESCRIBE_SHOW_KEYS_别名.md) | 兼容常见 SQL 关键字别名（`INTEGER`、`REAL`、`DESCRIBE`、`SHOW KEYS`），无缝复用已有类型与元数据展示命令。<br>**已有**：基线已完整实现 `INT`、`FLOAT`、`DESC t` 与 `SHOW INDEX FROM t`。 | `INTEGER / REAL / DESCRIBE t / SHOW KEYS FROM t` | INT / FLOAT / DESC / SHOW INDEX |
| 63 | [建表和删表的 IF EXISTS 条件](topics/63_建表和删表的_IF_EXISTS_条件.md) | 建表或删表时在表已存在或不存在的情况下跳过报错，保证 DDL 脚本可重复幂等执行。<br>**已有**：基线已有 `CREATE TABLE` 和 `DROP TABLE`，但重复建表或删不存在表会直接抛错。 | `CREATE TABLE IF NOT EXISTS .../DROP TABLE IF EXISTS ...` | 条件式索引 / CREATE LIKE / SHOW 列与统计 |
| 64 | [TRUNCATE TABLE](topics/64_TRUNCATE_TABLE.md) | 快速清空整张表的所有记录和索引数据但保留表结构定义，比逐行 `DELETE` 更简洁高效。<br>**已有**：基线仅支持 `DELETE FROM t` 逐行删除或 `DROP TABLE` 连同表结构一并删除。 | `TRUNCATE TABLE ...` | — |
| 65 | [多行 INSERT VALUES](topics/65_多行_INSERT_VALUES.md) | 在单条 `INSERT` 语句中一次性插入多组元组，减少客户端往返并提升批量写入效率。<br>**已有**：基线 `INSERT INTO t VALUES (...)` 每次仅接受单组元组。 | `INSERT INTO ... VALUES (...), (...)` | — |
| 66 | [指定列 INSERT](topics/66_指定列_INSERT.md) | 允许在 `INSERT` 中显式列出部分列名及顺序，未指定列自动使用默认值或空值填充。<br>**已有**：基线 `INSERT` 必须按建表列顺序提供全部列值，不支持指定列名列表。 | `INSERT INTO t(col, ...) VALUES (...)` | — |
| 67 | [INSERT IGNORE 与 REPLACE INTO](topics/67_INSERT_IGNORE_与_REPLACE_INTO.md) | 写入遇到唯一键或主键冲突时，`INSERT IGNORE` 静默跳过冲突行，`REPLACE INTO` 删除旧行后替换为新行。<br>**已有**：基线普通 `INSERT` 无冲突处理策略，唯一索引/主键冲突时会直接报错中止。 | `INSERT IGNORE INTO ... / REPLACE INTO ...` | INSERT VALUES / 唯一索引 |
| 68 | [EXPLAIN 查询计划](topics/68_EXPLAIN_查询计划.md) | 在不实际返回结果集的情况下输出优化后的物理执行计划树，用于调试索引选择与连接顺序。<br>**已有**：基线已有 `Planner` 生成 `Plan` 树，但查询入口直接执行而不提供计划打印。 | `EXPLAIN SELECT ... FROM ...` | — |
| 69 | [INSERT INTO SELECT](topics/69_INSERT_INTO_SELECT.md) | 将一条 `SELECT` 查询的结果直接批量写入目标表，常用于表间数据迁移与汇总落表。<br>**已有**：基线 `INSERT` 仅支持字面量 `VALUES`，不支持从 `SELECT` 子查询读取数据源。 | `INSERT INTO ... SELECT ... FROM ...` | — |
| 70 | [CREATE TABLE AS SELECT（CTAS）](topics/70_CREATE_TABLE_AS_SELECT_CTAS.md) | 依据查询结果的列结构直接创建新表并同步写入查询数据，一步完成建表与拷贝。<br>**已有**：基线需分别执行 `CREATE TABLE` 与 `INSERT`，尚不支持从查询结果自动推导建表。 | `CREATE TABLE dst AS SELECT ...` | CREATE TABLE LIKE / INSERT INTO SELECT |
| 71 | [CREATE UNIQUE INDEX 唯一索引](topics/71_CREATE_UNIQUE_INDEX_唯一索引.md) | 在指定列上建立 B+ 树索引并强制键值唯一，同时加速等值/范围查询与防止重复写入。<br>**已有**：基线 `CREATE INDEX` 建立的是普通 B+ 树索引，未限制重复索引键。 | `CREATE UNIQUE INDEX ...` | UNIQUE 约束 / CREATE INDEX |
| 72 | [ALTER TABLE RENAME](topics/72_ALTER_TABLE_RENAME.md) | 在线重命名已有数据表及其底层数据/索引元数据，无需重建表或搬迁记录。<br>**已有**：基线 `SmManager` 支持建表、删表和查看元数据，尚无 `ALTER TABLE` 改表操作。 | `ALTER TABLE ... RENAME TO ...` | — |
| 73 | [ALTER TABLE ADD / DROP COLUMN 增删列](topics/73_ALTER_TABLE_ADD_DROP_COLUMN_增删列.md) | 支持在已有表上动态新增列或删除列并同步重写存量记录布局，适应表结构演进。<br>**已有**：基线表结构在 `CREATE TABLE` 后即固定，无法增删列。 | `ALTER TABLE t ADD/DROP COLUMN c` | ALTER TABLE RENAME |
| 74 | [CREATE / DROP VIEW](topics/74_CREATE_DROP_VIEW.md) | 将常用复杂查询保存为命名的虚拟视图并在查询时展开复用，简化 SQL 并隐藏底层表结构。<br>**已有**：基线仅支持物理基表，系统目录中不含视图定义与查询展开机制。 | `CREATE VIEW ... AS SELECT .../DROP VIEW ...` | — |
| 75 | [WITH 公共表表达式 CTE](topics/75_WITH_公共表表达式_CTE.md) | 在单条查询前定义可复用的临时命名结果集，拆分多层嵌套子查询以提升 SQL 可读性。<br>**已有**：基线 `SELECT` 只能直接查物理基表，不支持 `WITH` 公共表表达式。 | `WITH name AS (SELECT ...) SELECT ...` | 派生表 / 子查询 |
| 76 | [CREATE / DROP INDEX IF [NOT] EXISTS](topics/76_CREATE_DROP_INDEX_IF_NOT_EXISTS.md) | 创建或删除索引时避免因索引已存在/不存在而报错，使索引维护脚本具备幂等性。<br>**已有**：基线已有 `CREATE INDEX` 与 `DROP INDEX`，但遇重复创建或不存在索引时直接报错。 | `DROP INDEX IF EXISTS ...` | 建表/删表 IF EXISTS |
| 77 | [CREATE TABLE LIKE 复制表结构](topics/77_CREATE_TABLE_LIKE_复制表结构.md) | 仅复制源表的列定义与结构创建空新表而不拷贝数据，常用于创建临时表或备份表结构。<br>**已有**：基线 `CREATE TABLE` 需手动逐列写出全部字段定义，不支持按已有表克隆结构。 | `CREATE TABLE t2 LIKE t1` | CREATE TABLE |
| 78 | [SHOW COLUMNS 与 SHOW STATS](topics/78_SHOW_COLUMNS_与_SHOW_STATS.md) | 查看表的列定义详情以及表行数、页数等统计信息，辅助诊断数据结构与查询代价。<br>**已有**：基线已支持 `SHOW TABLES`、`DESC t` 和 `SHOW INDEX FROM t`，缺少列扩展与统计展示。 | `SHOW COLUMNS / STATS FROM t` | DESC / SHOW INDEX |
| 79 | [UPDATE / DELETE 支持 ORDER BY 与 LIMIT](topics/79_UPDATE_DELETE_支持_ORDER_BY_与_LIMIT.md) | 按指定顺序仅更新或删除前 `n` 条记录，适用于分批清理数据或精确修改 Top-N 行。<br>**已有**：基线 `ORDER BY` 和 `LIMIT` 仅支持 `SELECT`，`UPDATE`/`DELETE` 会作用于全部匹配行。 | `UPDATE/DELETE ... ORDER BY ... LIMIT n` | SELECT ORDER BY / LIMIT |
| 80 | [LOAD DATA INFILE](topics/80_LOAD_DATA_INFILE.md) | 从本地 CSV/文本文件高速批量导入数据到目标表，显著提升大规模数据初始化速度。<br>**已有**：基线仅支持通过客户端逐条发送 `INSERT` 语句写入数据。 | `LOAD DATA INFILE '...' INTO TABLE ...` | — |

### 模块 7：事务与恢复（2 篇）

| # | 功能笔记 | 用途与已有基础 | 涉及语法 / 示例 | 相关特性 |
| --- | --- | --- | --- | --- |
| 81 | [SAVEPOINT 与局部回滚](topics/81_SAVEPOINT_与局部回滚.md) | 在长事务中设置保存点并支持仅回滚到指定保存点或释放保存点，实现更细粒度的事务错误恢复。<br>**已有**：基线已支持 `BEGIN`、`COMMIT`、`ABORT`/`ROLLBACK` 整事务提交或全量回滚。 | `SAVEPOINT s/ROLLBACK TO SAVEPOINT s/RELEASE SAVEPOINT s` | — |
| 82 | [静态检查点](topics/82_静态检查点.md) | 在无活跃写事务时将脏页刷盘并写入检查点日志，缩短崩溃恢复时的日志扫描长度。<br>**已有**：基线已有 WAL 日志记录与启动崩溃恢复，但每次恢复都需从日志头全量重放。 | `CREATE STATIC_CHECKPOINT` | — |

### 模块 8：git常用指令（1 篇）

| # | 功能笔记 | 用途与已有基础 | 涉及语法 / 示例 | 相关特性 |
| --- | --- | --- | --- | --- |
| Git | [git常用指令](topics/git_commands.md) | 汇总备赛开发与补丁隔离回归中常用的 Git 指令速查 | `git status` / `git switch` / `git stash` / `git restore` / `git apply` | 分支合并、Stash、回退排查、远程同步与补丁复测 |
