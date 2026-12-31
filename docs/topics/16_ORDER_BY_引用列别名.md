# 16 ORDER BY 引用列别名

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：15 普通列 AS 别名](./15_普通列_AS_别名.md) | [下一篇：17 ORDER BY 引用输出列序号 →](./17_ORDER_BY_引用输出列序号.md)

| 项目 | 说明 |
| --- | --- |
| 所属模块 | 模块 2 · 聚合、排序和去重 |
| 功能用途 | 允许在 `ORDER BY` 中直接使用 `SELECT` 定义的列别名进行排序，减少重复书写。 |
| 相关已有功能 | 基线已有 `ORDER BY col [ASC\|DESC]`，但仅按原表真实列名解析。 |
| 目标语法 | `SELECT col AS alias FROM ... ORDER BY alias` |
| 关联特性 | ORDER BY 2 DESC |
| 本地实测 | 已通过 6 条本地 SQL 用例测试。 |

## 实现思路

- **切入点**：排序可能发生在投影之前。
- **改动概览**：把排序别名映射回绑定后的源字段，并检查重复别名。

## 改动文件与步骤

1. `src/optimizer/planner.cpp`。将未限定表名的排序项先匹配投影别名，检查重名，并以绑定后的源字段构造排序键。

## 代码改动对照

### `src/parser/yacc.y`

```diff
@@ -52,8 +52,8 @@
 %type <sv_vals> valueList
 %type <sv_str> tbName colName
 %type <sv_strs> tableList colNameList
-%type <sv_col> col
-%type <sv_cols> colList selector
+%type <sv_col> col selectItem
+%type <sv_cols>  selector selectItems
 %type <sv_set_clause> setClause
 %type <sv_set_clauses> setClauses
 %type <sv_cond> condition
@@ -368,16 +368,6 @@
     ;
 
 /* 收集普通 SELECT 中逗号分隔的显式输出列。 */
-colList:
-        col
-    {
-        $$ = std::vector<std::shared_ptr<Col>>{$1};
-    }
-    |   colList ',' col
-    {
-        $$.push_back($3);
-    }
-    ;
 
 /* 把比较符号映射为 AST 中统一使用的 SvCompOp 枚举。 */
 op:
@@ -445,7 +435,16 @@
     {
         $$ = {};
     }
-    |   colList
+    |   selectItems
+    ;
+
+selectItems:
+        selectItem { $$ = {$1}; }
+    |   selectItems ',' selectItem { $$ = std::move($1); $$.push_back($3); }
+    ;
+
+selectItem:
+        col optAlias { $$ = std::move($1); $$->alias = std::move($2); }
     ;
 
 /* 收集 FROM 的来源表。逗号和 JOIN 两种写法都向同一个列表追加表名。 */
```

### `src/parser/ast.h`

```diff
@@ -199,6 +199,7 @@
 
 // 列引用，如 id 或 users.id，由语义分析补全省略的表名。
 struct Col : public Expr {
+    std::string alias;
     std::string tab_name;  // 限定列所属的表名。SQL 省略表名前缀时为空字符串。
     std::string col_name;  // 被引用的列名。
```

### `src/optimizer/plan.h`

```diff
@@ -125,6 +125,7 @@
         ~ProjectionPlan(){}
         std::shared_ptr<Plan> subplan_;
         std::vector<TabCol> sel_cols_;
+        std::vector<std::string> aliases_;
         
 };
```

### `src/optimizer/planner.cpp`

```diff
@@ -290,6 +290,22 @@
     std::vector<SortKey> keys;
     for (const auto& order : stmt->order) {
         std::optional<TabCol> match;
+        if (order->cols->tab_name.empty()) {
+            for (const auto& col : stmt->cols) {
+                if (!col->alias.empty() && col->alias == order->cols->col_name) {
+                    if (match) throw AmbiguousColumnError(order->cols->col_name);
+                    for (size_t ci = 0; ci < query->cols.size(); ++ci) {
+                        if (stmt->cols[ci].get() == col.get()) {
+                            match = query->cols[ci]; break;
+                        }
+                    }
+                }
+            }
+            if (match) {
+                keys.emplace_back(std::move(*match), order->orderby_dir == ast::OrderBy_DESC);
+                continue;
+            }
+        }
         for (const auto& table : query->tables) {
             if (!order->cols->tab_name.empty() && table != order->cols->tab_name) {
                 continue;
@@ -333,10 +349,12 @@
         }
         return aggregate;
     }
-    plannerRoot = std::make_shared<ProjectionPlan>(T_Projection, std::move(plannerRoot), 
+    auto projection = std::make_shared<ProjectionPlan>(T_Projection, std::move(plannerRoot), 
                                                         std::move(sel_cols));
-
-    return plannerRoot;
+    const auto stmt = std::dynamic_pointer_cast<ast::SelectStmt>(query->parse);
+    for (const auto& col : stmt->cols) projection->aliases_.push_back(col->alias);
+
+    return projection;
 }
 
 // 查询规划总入口：根据 AST 语句类型，将语义分析生成的 Query 转换成对应的执行计划（Plan）
```

### `src/portal.h`

```diff
@@ -170,7 +170,7 @@
             // 1. 投影计划 -> 投影算子：先递归造出子算子，再套一层投影（只保留 sel_cols_ 指定的列）
             return std::make_unique<ProjectionExecutor>(
                 convert_plan_executor(x->subplan_, context),
-                x->sel_cols_);
+                x->sel_cols_, x->aliases_);
 
         } else if (auto x = std::dynamic_pointer_cast<AggregatePlan>(plan)) {
             // 2. 聚合计划 -> 聚合算子（COUNT / MIN / MAX / SUM / AVG 最终都落在这里）：
```

### `src/execution/executor_projection.h`

```diff
@@ -27,7 +27,8 @@
 
    public:
     // 接收子算子，解析所选列的输入下标并计算投影结果的偏移及长度。
-    ProjectionExecutor(std::unique_ptr<AbstractExecutor> prev, const std::vector<TabCol> &sel_cols) {
+    ProjectionExecutor(std::unique_ptr<AbstractExecutor> prev, const std::vector<TabCol> &sel_cols,
+                       const std::vector<std::string>& aliases = {}) {
         prev_ = std::move(prev);
 
         // 按 SELECT 列表保存子记录的列下标，并为输出记录重新计算字段偏移。
@@ -39,6 +40,7 @@
             auto col = *pos;
             col.offset = curr_offset;
             curr_offset += col.len;
+            if (!aliases.empty() && !aliases[cols_.size()].empty()) col.name = aliases[cols_.size()];
             cols_.push_back(col);
         }
         len_ = curr_offset;
```

## 本地测试 SQL 与输出

### 测试用例

```sql
create table t(id int, b bigint, x float, s char(8));
insert into t values(1, 3000000000, 1.0, 'abc');
insert into t values(3, -3000000001, 3.0, 'a_c');
insert into t values(5, 0, 3.0, 'zz');
select id as k, s from t order by k desc;
select s as label from t order by label asc;
```

**实测输出（output.txt）**

```text
--- 第 5 条 ---
| k | s |
| 5 | zz |
| 3 | a_c |
| 1 | abc |
--- 第 6 条 ---
| label |
| a_c |
| abc |
| zz |
```

---

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：15 普通列 AS 别名](./15_普通列_AS_别名.md) | [下一篇：17 ORDER BY 引用输出列序号 →](./17_ORDER_BY_引用输出列序号.md)
