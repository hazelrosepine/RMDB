# 14 SUM 支持 BIGINT

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：13 AVG 平均值聚合](./13_AVG_平均值聚合.md) | [下一篇：15 普通列 AS 别名 →](./15_普通列_AS_别名.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 2 章 · 聚合、排序和去重 |
| 补丁编号与难度 | `03.patch` （高频 · 易） |
| SQL 写法 | `SUM(bigint_col)` |
| 验收记录 | 7 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：已有 BIGINT 存储和结果输出，整数求和还缺少长整型读取分支。
- **代码变更**：按字段宽度读取整数，并在加法之前检查 64 位溢出。

## 代码文件修改顺序

1. `src/execution/executor_aggregate.h`。允许 SUM 接收 BIGINT，按字段宽度读取整数，并在累加前检查 64 位溢出。

## 完整代码 Diff

### `src/execution/executor_aggregate.h`

```diff
diff --git a/src/execution/executor_aggregate.h b/src/execution/executor_aggregate.h
--- a/src/execution/executor_aggregate.h
+++ b/src/execution/executor_aggregate.h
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

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table t(id int, b bigint, x float, s char(8));
insert into t values(1, 3000000000, 1.0, 'abc');
insert into t values(3, -3000000001, 3.0, 'a_c');
insert into t values(5, 0, 3.0, 'zz');
select sum(b) from t;
select sum(id) from t;
select sum(b) from t where id < 0;
```

**结果核对（output.txt 增量）**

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

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：13 AVG 平均值聚合](./13_AVG_平均值聚合.md) | [下一篇：15 普通列 AS 别名 →](./15_普通列_AS_别名.md)
