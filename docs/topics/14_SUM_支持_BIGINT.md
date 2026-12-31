# 14 SUM 支持 BIGINT

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：13 AVG 平均值聚合](./13_AVG_平均值聚合.md) | [下一篇：15 普通列 AS 别名 →](./15_普通列_AS_别名.md)

| 项目 | 说明 |
| --- | --- |
| 所属模块 | 模块 2 · 聚合、排序和去重 |
| 功能用途 | 让 `SUM` 聚合支持 64 位整数累加输出，避免大整数求和发生 32 位溢出。 |
| 相关已有功能 | 基线已有 `BIGINT` 列类型和 `SUM` 聚合，但 `SUM` 仅支持 `INT` 和 `FLOAT`。 |
| 目标语法 | `SUM(bigint_col)` |
| 本地实测 | 已通过 7 条本地 SQL 用例测试。 |

## 实现思路

- **切入点**：已有 BIGINT 存储和结果输出，整数求和还缺少长整型读取分支。
- **改动概览**：按字段宽度读取整数，并在加法之前检查 64 位溢出。

## 改动文件与步骤

1. `src/execution/executor_aggregate.h`。允许 SUM 接收 BIGINT，按字段宽度读取整数，并在累加前检查 64 位溢出。

## 代码改动对照

### `src/execution/executor_aggregate.h`

```diff
@@ -61,7 +61,7 @@
                 const auto& input = inputs_.back().value();
 
                 // 3a. 类型合法性校验：SUM 只能作用于 INT 或 FLOAT，遇到字符串等类型直接报错
-                if (spec.kind == AggregateKind::Sum && input.type != TYPE_INT && input.type != TYPE_FLOAT) {
+                if (spec.kind == AggregateKind::Sum && !is_integer_type( input.type ) && input.type != TYPE_FLOAT) {
                     throw IncompatibleTypeError("SUM", coltype2str(input.type));
                 }
 
@@ -118,10 +118,14 @@
                 const char* data = row->data + input.offset;
                 char* dest = result_->data + outputs_[i].offset;
 
-                if (kind == AggregateKind::Sum && input.type == TYPE_INT) {
+                if (kind == AggregateKind::Sum && is_integer_type(input.type)) {
+                    std::int64_t value;
+                    if ( input.type == TYPE_BIGINT) {
                     // 2b. SUM(INT)：从原始字节安全拷贝出 4 字节 int，累加到 64 位整数 state.integer 中
-                    int value;
                     std::memcpy(&value, data, sizeof(value));
+                    } else {
+                        int v32; std::memcpy(&v32, data, sizeof(v32)); value = v32;
+                    }
                     // 溢出检查：防止加上 value 后超出 int64_t 的正负范围
                     if ((value > 0 && state.integer > INT64_MAX - value) ||
                         (value < 0 && state.integer < INT64_MIN - value)) {
```

## 本地测试 SQL 与输出

### 测试用例

```sql
create table t(id int, b bigint, x float, s char(8));
insert into t values(1, 3000000000, 1.0, 'abc');
insert into t values(3, -3000000001, 3.0, 'a_c');
insert into t values(5, 0, 3.0, 'zz');
select sum(b) from t;
select sum(id) from t;
select sum(b) from t where id < 0;
```

**实测输出（output.txt）**

```text
--- 第 5 条 ---
| SUM(b) |
| -1 |
--- 第 6 条 ---
| SUM(id) |
| 9 |
--- 第 7 条 ---
| SUM(b) |
| NULL |
```

---

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：13 AVG 平均值聚合](./13_AVG_平均值聚合.md) | [下一篇：15 普通列 AS 别名 →](./15_普通列_AS_别名.md)
