# 64 指定列 INSERT

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：63 多行 INSERT VALUES](./63_多行_INSERT_VALUES.md) | [下一篇：65 EXPLAIN 查询计划 →](./65_EXPLAIN_查询计划.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 6 章 · 表管理、数据写入和诊断 |
| 补丁编号与难度 | `27.patch` （高频 · 易） |
| SQL 写法 | `INSERT INTO t(col, ...) VALUES (...)` |
| 验收记录 | 5 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：VALUES 的位置由显式的目标列列表决定。
- **代码变更**：绑定和校验列名，然后将各列值重新排到物理字段位置。

## 代码文件修改顺序

1. `src/parser/yacc.y`。读取 VALUES 之前的目标列列表，使分析阶段知道每个值对应的字段。
2. `src/analyze/analyze.cpp`。校验列名和输入数量，按显式列顺序建立到物理字段的映射并重排每行。

## 完整代码 Diff

### `src/parser/yacc.y`

```diff
diff --git a/src/parser/yacc.y b/src/parser/yacc.y
--- a/src/parser/yacc.y
+++ b/src/parser/yacc.y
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
diff --git a/src/parser/ast.h b/src/parser/ast.h
--- a/src/parser/ast.h
+++ b/src/parser/ast.h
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
diff --git a/src/analyze/analyze.cpp b/src/analyze/analyze.cpp
--- a/src/analyze/analyze.cpp
+++ b/src/analyze/analyze.cpp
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

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table n(id int, s char(8), x float);
insert into n(s, x, id) values('hi', 2.5, 7);
select id, s, x from n;
insert into n(id, id, s) values(1, 2, 'a');
insert into n(id) values(1);
```

**结果核对（output.txt 增量）**

```text
--- 第 3 条 ---
| id | s | x |
| 7 | hi | 2.500000 |
--- 第 4 条 ---
failure
--- 第 5 条 ---
failure
```

> **预期失败**：以上 `insert into n(id, id, s) values(1, 2, 'a');`、`insert into n(id) values(1);` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：63 多行 INSERT VALUES](./63_多行_INSERT_VALUES.md) | [下一篇：65 EXPLAIN 查询计划 →](./65_EXPLAIN_查询计划.md)
