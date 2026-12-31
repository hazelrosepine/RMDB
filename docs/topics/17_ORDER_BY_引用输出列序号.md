# 17 ORDER BY 引用输出列序号

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：16 ORDER BY 引用列别名](./16_ORDER_BY_引用列别名.md) | [下一篇：18 LIMIT OFFSET 与 LIMIT 逗号写法 →](./18_LIMIT_OFFSET_与_LIMIT_逗号写法.md)

| 项目 | 说明 |
| --- | --- |
| 所属模块 | 模块 2 · 聚合、排序和去重 |
| 功能用途 | 支持按 `SELECT` 结果列表的第 `N` 列位置排序（如 `ORDER BY 2 DESC`），写法更简洁。 |
| 相关已有功能 | 基线已有 `SortExecutor` 与 `ORDER BY` 列名排序，但不支持按 1-based 列号指定。 |
| 目标语法 | `ORDER BY 2 DESC` |
| 关联特性 | ORDER BY 列别名 |
| 本地实测 | 已通过 7 条本地 SQL 用例测试。 |

## 实现思路

- **切入点**：序号引用选择列表中的位置，可能指向普通列、计算列或聚合列。
- **改动概览**：解析从 1 开始的序号，规划时校验上界，并按绑定后的输出位置排序。
- **边界说明**：支持与 ASC、DESC、多个排序键和 LIMIT 合用。

## 改动文件与步骤

1. `src/parser/yacc.y`。接受正整数排序位置和可选方向，在解析时拒绝序号 0。
2. `src/parser/ast.h`。保留排序项的列序号，供计划器区分名称引用与位置引用。
3. `src/optimizer/plan.h`。允许排序键引用已绑定的字段或子算子的字段位置。
4. `src/optimizer/planner.cpp`。按投影顺序或聚合输出顺序查找序号，并检查是否超出范围。
5. `src/execution/execution_sort.h`。针对位置排序键直接使用子算子的对应列元数据，复用原排序算法。

## 代码改动对照

### `src/parser/yacc.y`

```diff
@@ -499,6 +499,11 @@
     { 
         $$ = std::make_shared<OrderBy>($1, $2);
     }
+    | VALUE_INT opt_asc_desc
+    {
+        if ($1 <= 0) { YYERROR; }
+        $$ = std::make_shared<OrderBy>(static_cast<size_t>($1), $2);
+    }
     ;   
 
 /* 识别升序、降序或省略方向，计划器把省略方向当作升序。 */
```

### `src/parser/ast.h`

```diff
@@ -233,6 +233,8 @@
 {
     std::shared_ptr<Col> cols;  // 参与这一项排序的单个列。
     OrderByDir orderby_dir;  // 这一排序键的方向，也记录是否省略方向。
+    std::optional<size_t> ordinal;
+    OrderBy(size_t position, OrderByDir dir) : orderby_dir(dir), ordinal(position) {}
     // 保存 ORDER BY 的列引用以及排序方向。
     OrderBy( std::shared_ptr<Col> cols_, OrderByDir orderby_dir_) :
        cols(std::move(cols_)), orderby_dir(std::move(orderby_dir_)) {}
```

### `src/optimizer/planner.cpp`

```diff
@@ -289,6 +289,11 @@
     }
     std::vector<SortKey> keys;
     for (const auto& order : stmt->order) {
+        if (order->ordinal) {
+            if (*order->ordinal > query->cols.size()) throw RMDBError("ORDER BY position out of range");
+            keys.emplace_back(query->cols[*order->ordinal - 1], order->orderby_dir == ast::OrderBy_DESC);
+            continue;
+        }
         std::optional<TabCol> match;
         for (const auto& table : query->tables) {
             if (!order->cols->tab_name.empty() && table != order->cols->tab_name) {
```

## 本地测试 SQL 与输出

### 测试用例

```sql
create table t(id int, b bigint, x float, s char(8));
insert into t values(1, 3000000000, 1.0, 'abc');
insert into t values(3, -3000000001, 3.0, 'a_c');
insert into t values(5, 0, 3.0, 'zz');
select id, s from t order by 2 desc, 1 asc;
select id, s from t order by 1 desc;
select id from t order by 2;
```

**实测输出（output.txt）**

```text
--- 第 5 条 ---
| id | s |
| 5 | zz |
| 1 | abc |
| 3 | a_c |
--- 第 6 条 ---
| id | s |
| 5 | zz |
| 3 | a_c |
| 1 | abc |
--- 第 7 条 ---
failure
```

> **预期报错**：以上 `select id from t order by 2;` 均按预期返回 `failure` 或 `abort`。

---

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：16 ORDER BY 引用列别名](./16_ORDER_BY_引用列别名.md) | [下一篇：18 LIMIT OFFSET 与 LIMIT 逗号写法 →](./18_LIMIT_OFFSET_与_LIMIT_逗号写法.md)
