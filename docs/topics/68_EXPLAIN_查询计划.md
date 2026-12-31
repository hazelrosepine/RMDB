# 68 EXPLAIN 查询计划

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：67 INSERT IGNORE 与 REPLACE INTO](./67_INSERT_IGNORE_与_REPLACE_INTO.md) | [下一篇：69 INSERT INTO SELECT →](./69_INSERT_INTO_SELECT.md)

| 项目 | 说明 |
| --- | --- |
| 所属模块 | 模块 6 · 表管理、数据写入和诊断 |
| 功能用途 | 在不实际返回结果集的情况下输出优化后的物理执行计划树，用于调试索引选择与连接顺序。 |
| 相关已有功能 | 基线已有 `Planner` 生成 `Plan` 树，但查询入口直接执行而不提供计划打印。 |
| 目标语法 | `EXPLAIN SELECT ... FROM ...` |
| 本地实测 | 已通过 8 条本地 SQL 用例测试。 |

## 实现思路

- **切入点**：执行计划在运行算子之前已经构造完成。
- **改动概览**：递归打印扫描、连接、聚合和投影节点，直接返回计划说明。

## 改动文件与步骤

1. `src/parser/lex.l`。识别 `EXPLAIN`，使语法层能标记计划查看请求。
2. `src/parser/yacc.y`。只接受 EXPLAIN 包裹 SELECT，并在查询节点上设置标记。
3. `src/parser/ast.h`。保存 SELECT 的解释标记，使查询继续进入正常的分析与规划流程。
4. `src/optimizer/plan.h`。使查询的 DML 计划携带解释标记，供入口区分查看计划与执行。
5. `src/optimizer/planner.cpp`。照常构建查询计划并传递解释标记，提供可打印的计划树。
6. `src/portal.h`。递归格式化扫描、连接、投影和聚合节点，在启动数据算子前返回说明。

## 代码改动对照

### `src/parser/lex.l`

```diff
@@ -95,6 +95,7 @@
 "UPDATE" { return UPDATE; /* 更新记录。 */ }
 "SET" { return SET; /* 引出 UPDATE 的赋值项。 */ }
 "SELECT" { return SELECT; /* 查询数据。 */ }
+"EXPLAIN" { return EXPLAIN; }
 "COUNT" { return COUNT; /* 计数聚合函数。 */ }
 "MIN" { return MIN; /* 最小值聚合函数。 */ }
 "MAX" { return MAX; /* 最大值聚合函数。 */ }
```

### `src/parser/yacc.y`

```diff
@@ -32,6 +32,7 @@
 // 声明关键字记号。Flex 的规则返回这里定义的编号。
 %token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY
 WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY
+%token EXPLAIN
 // 声明双字符比较符、输入状态以及其余关键字。
 %token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT
 
@@ -102,6 +103,12 @@
         dbStmt
     |   ddl
     |   dml
+    |   EXPLAIN dml
+    {
+        auto sel = std::dynamic_pointer_cast<SelectStmt>($2);
+        if (!sel) { YYERROR; }
+        sel->explain = true; $$ = std::move(sel);
+    }
     |   txnStmt
     ;
```

### `src/parser/ast.h`

```diff
@@ -301,6 +301,7 @@
 
 // SELECT 查询节点，供语义分析和查询计划器使用。
 struct SelectStmt : public TreeNode {
+    bool explain = false;
     std::vector<AggregateExpr> aggregates;  // 按输出顺序排列的聚合项。普通查询时为空。
     std::vector<std::shared_ptr<Col>> cols;  // 普通查询的显式输出列。SELECT * 时为空，由语义分析展开，聚合查询也留空。
     std::vector<std::string> tabs;  // FROM 里的表名，包含逗号或 JOIN 引入的表。
```

### `src/optimizer/plan.h`

```diff
@@ -175,6 +175,7 @@
         std::shared_ptr<Plan> subplan_;
         std::string tab_name_;
         std::vector<Value> values_;
+        bool explain_ = false;
         std::vector<Condition> conds_;
         std::vector<SetClause> set_clauses_;
 };
```

### `src/optimizer/planner.cpp`

```diff
@@ -424,8 +424,9 @@
         // 1. 交给 generate_select_plan 拼装具体的查询计划树（扫描 -> 连接 -> 聚合/投影 -> 排序）
         std::shared_ptr<Plan> projection = generate_select_plan(std::move(query), context);
         // 2. 在最外层统一套一个 T_select 的 DMLPlan 外壳，交给后续 portal 转换为执行算子
-        plannerRoot = std::make_shared<DMLPlan>(T_select, projection, std::string(), std::vector<Value>(),
+        auto sp = std::make_shared<DMLPlan>(T_select, projection, std::string(), std::vector<Value>(),
                                                 std::vector<Condition>(), std::vector<SetClause>());
+        sp->explain_ = x->explain; plannerRoot = std::move(sp);
 
     } else {
         // 兜底：遇到前面都不认识的未知语法树根节点，直接报错
```

### `src/portal.h`

```diff
@@ -15,6 +15,7 @@
 #include <string>
 #include "optimizer/plan.h"
 #include "execution/executor_abstract.h"
+#include <fstream>
 #include "execution/executor_aggregate.h"
 #include "execution/executor_nestedloop_join.h"
 #include "execution/executor_projection.h"
@@ -71,6 +72,14 @@
             switch(x->tag) {
                 case T_select:
                 {
+                    if (x->explain_) {
+                        const auto desc = describe_plan(x->subplan_);
+                        std::ofstream("output.txt", std::ios::app) << desc;
+                        const auto len = std::min(desc.size(), static_cast<size_t>(BUFFER_LENGTH - 1));
+                        std::memcpy(context->data_send_, desc.data(), len);
+                        *context->offset_ = len;
+                        return nullptr;
+                    }
                     auto root = convert_plan_executor(x->subplan_, context);
                     std::vector<TabCol> headers;
                     for (const auto& column : root->cols()) {
@@ -127,6 +136,7 @@
 
     // 遍历算子树并执行算子生成执行结果
     void run(std::shared_ptr<PortalStmt> portal, QlManager* ql, txn_id_t *txn_id, Context *context){
+        if (!portal) return;
         switch(portal->tag) {
             // SELECT 的执行器树交给 QlManager 逐行取结果并输出。
             case PORTAL_ONE_SELECT:
@@ -160,6 +170,22 @@
 
     // 清空资源
     void drop(){}
+
+
+    // 从计划树递归构造算子树。每个父算子通过子算子的统一游标接口取数据。
+    static std::string describe_plan(const std::shared_ptr<Plan>& plan, std::string indent = {}) {
+        const auto next = indent + "  ";
+        if (auto n = std::dynamic_pointer_cast<ScanPlan>(plan))
+            return indent + (n->tag == T_IndexScan ? "IndexScan " : "SeqScan ") + n->tab_name_ + "\n";
+        if (auto n = std::dynamic_pointer_cast<JoinPlan>(plan))
+            return indent + "NestedLoopJoin\n" + describe_plan(n->left_, next) + describe_plan(n->right_, next);
+        if (auto n = std::dynamic_pointer_cast<ProjectionPlan>(plan))
+            return indent + "Projection\n" + describe_plan(n->subplan_, next);
+        if (auto n = std::dynamic_pointer_cast<AggregatePlan>(plan))
+            return indent + "Aggregate\n" + describe_plan(n->subplan_, next);
+        if (auto n = std::dynamic_pointer_cast<SortPlan>(plan))
+            return indent + (n->keys_.empty() ? "Limit\n" : (n->limit_ ? "Sort Limit\n" : "Sort\n")) + describe_plan(n->subplan_, next);
+        throw InternalError("Unknown EXPLAIN node");}
 
 
     // 从计划树（Plan）递归构造算子树（Executor）。
```

## 本地测试 SQL 与输出

### 测试用例

```sql
create table t(id int, b bigint, x float, s char(8));
insert into t values(1, 3000000000, 1.0, 'abc');
insert into t values(3, -3000000001, 3.0, 'a_c');
insert into t values(5, 0, 3.0, 'zz');
explain select id from t where id = 1;
create index t(id);
explain select id from t where id = 1;
explain select id from t order by id limit 2;
```

**实测输出（output.txt）**

```text
--- 第 5 条 ---
Projection
  SeqScan t
--- 第 7 条 ---
Projection
  IndexScan t
--- 第 8 条 ---
Projection
  Sort Limit
    SeqScan t
```

---

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：67 INSERT IGNORE 与 REPLACE INTO](./67_INSERT_IGNORE_与_REPLACE_INTO.md) | [下一篇：69 INSERT INTO SELECT →](./69_INSERT_INTO_SELECT.md)
