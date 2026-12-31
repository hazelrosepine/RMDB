# 66 指定列 INSERT

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：65 多行 INSERT VALUES](./65_多行_INSERT_VALUES.md) | [下一篇：67 INSERT IGNORE 与 REPLACE INTO →](./67_INSERT_IGNORE_与_REPLACE_INTO.md)

| 项目 | 说明 |
| --- | --- |
| 所属模块 | 模块 6 · 表管理、数据写入和诊断 |
| 功能用途 | 允许在 `INSERT` 中显式列出部分列名及顺序，未指定列自动使用默认值或空值填充。 |
| 相关已有功能 | 基线 `INSERT` 必须按建表列顺序提供全部列值，不支持指定列名列表。 |
| 目标语法 | `INSERT INTO t(col, ...) VALUES (...)` |
| 本地实测 | 已通过 5 条本地 SQL 用例测试。 |

## 实现思路

- **切入点**：VALUES 的位置由显式的目标列列表决定。
- **改动概览**：绑定和校验列名，然后将各列值重新排到物理字段位置。

## 改动文件与步骤

1. `src/parser/yacc.y`。读取 VALUES 之前的目标列列表，使分析阶段知道每个值对应的字段。
2. `src/analyze/analyze.cpp`。校验列名和输入数量，按显式列顺序建立到物理字段的映射并重排每行。

## 代码改动对照

### `src/parser/yacc.y`

```diff
@@ -179,6 +179,10 @@
         // 保留待插入的表名及一行的值列表。
         $$ = std::make_shared<InsertStmt>($3, $6);
     }
+    |   INSERT INTO tbName '(' colNameList ')' VALUES '(' valueList ')'
+    {
+        auto s = std::make_shared<InsertStmt>($3, $9); s->columns = std::move($5); $$ = std::move(s);
+    }
     |   DELETE FROM tbName optWhereClause
     {
         // 保留目标表名和可选的筛选条件。
```

### `src/parser/ast.h`

```diff
@@ -241,6 +241,7 @@
 // INSERT 语句节点。
 struct InsertStmt : public TreeNode {
     std::string tab_name;  // 接收新行的表名。
+    std::vector<std::string> columns;
     std::vector<std::shared_ptr<Value>> vals;  // VALUES 括号内按输入顺序排列的字面量。
 
     // 保存 INSERT 的目标表名及按顺序排列的待插入值。
```

### `src/analyze/analyze.cpp`

```diff
@@ -95,10 +95,21 @@
         get_clause(x->conds, query->conds);
         check_clause({x->tab_name}, query->conds);        
     } else if (auto x = std::dynamic_pointer_cast<ast::InsertStmt>(parse)) {
+        auto& tab = sm_manager_->db_.get_table(x->tab_name);
+        std::vector<size_t> order;
+        if (x->columns.empty()) {
         // 处理insert 的values值
-        for (auto &sv_val : x->vals) {
-            query->values.push_back(convert_sv_value(sv_val));
-        }
+        for (size_t i = 0; i < tab.cols.size(); ++i) order.push_back(i);
+        } else {
+            for (const auto &c : x->columns) {
+                size_t idx = tab.get_col(c) - tab.cols.begin();
+                if (std::find(order.begin(), order.end(), idx) != order.end()) throw RMDBError("Duplicate target column: " + c);
+                order.push_back(idx);
+            }
+        }
+        if (order.size() != tab.cols.size() || x->vals.size() != order.size()) throw InvalidValueCountError();
+            query->values.resize(tab.cols.size());
+        for (size_t i = 0; i < order.size(); ++i) query->values[order[i]] = convert_sv_value(x->vals[i]);
     } else {
         // do nothing
     }
```

## 本地测试 SQL 与输出

### 测试用例

```sql
create table n(id int, s char(8), x float);
insert into n(s, x, id) values('hi', 2.5, 7);
select id, s, x from n;
insert into n(id, id, s) values(1, 2, 'a');
insert into n(id) values(1);
```

**实测输出（output.txt）**

```text
--- 第 3 条 ---
| id | s | x |
| 7 | hi | 2.500000 |
--- 第 4 条 ---
failure
--- 第 5 条 ---
failure
```

> **预期报错**：以上 `insert into n(id, id, s) values(1, 2, 'a');`、`insert into n(id) values(1);` 均按预期返回 `failure` 或 `abort`。

---

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：65 多行 INSERT VALUES](./65_多行_INSERT_VALUES.md) | [下一篇：67 INSERT IGNORE 与 REPLACE INTO →](./67_INSERT_IGNORE_与_REPLACE_INTO.md)
