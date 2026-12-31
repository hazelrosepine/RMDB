# 56 JOIN USING 同名列连接

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：55 LEFT JOIN 与 RIGHT JOIN 外连接](./55_LEFT_JOIN_与_RIGHT_JOIN_外连接.md) | [下一篇：57 NATURAL JOIN 自然连接 →](./57_NATURAL_JOIN_自然连接.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 5 章 · 连接和集合 |
| 补丁编号与难度 | `53b.patch` （中频 · 中） |
| SQL 写法 | `t1 JOIN t2 USING (col)` |
| 同构变体 | NATURAL JOIN |
| 验收记录 | 10 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：USING 省略了重复表前缀并约定按指定同名列做等值连接。
- **代码变更**：把 USING 列展开成 t1.col = t2.col 等值连接条件。
- **实现范围**：已独立于基线实现并验收（由原 53 拆分）。

## 代码文件修改顺序

1. `src/parser/lex.l`。在词法分析中识别新增关键字或操作符记号。
2. `src/parser/yacc.y`。在语法规则中接纳新语句或子句并构造 AST 节点。
3. `src/parser/ast.h`。扩充语法树节点、枚举或语义值字段。
4. `src/system/sm_meta.h`。扩充元数据字段及其 db.meta 序列化逻辑。
5. `src/analyze/analyze.h`。扩充 Query 中间表示结构。
6. `src/analyze/analyze.cpp`。完成语义校验、列解析、类型检查与 AST 转换。

## 完整代码 Diff

### `src/parser/lex.l`

```diff
diff --git a/src/parser/lex.l b/src/parser/lex.l
--- a/src/parser/lex.l
+++ b/src/parser/lex.l
@@ -109,6 +109,7 @@
 "INDEX" { return INDEX; /* 指定操作对象是索引。 */ }
 "AND" { return AND; /* 连接多个比较条件。 */ }
 "JOIN" {return JOIN; /* 引入另一张参与查询的表。 */}
+"USING" { return USING; }
 "EXIT" { return EXIT; /* 退出命令。 */ }
 "HELP" { return HELP; /* 帮助命令。 */ }
 "ORDER" { return ORDER; /* 开始 ORDER BY 子句。 */ }
```

### `src/parser/yacc.y`

```diff
diff --git a/src/parser/yacc.y b/src/parser/yacc.y
--- a/src/parser/yacc.y
+++ b/src/parser/yacc.y
@@ -33,6 +33,7 @@
 %token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY
 WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY
 // 声明双字符比较符、输入状态以及其余关键字。
+%token USING
 %token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT
 
 // 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。
@@ -51,7 +52,8 @@
 %type <sv_val> value
 %type <sv_vals> valueList
 %type <sv_str> tbName colName
-%type <sv_strs> tableList colNameList
+%type <sv_strs> colNameList
+%type <sv_sources> tableList 
 %type <sv_col> col
 %type <sv_cols> colList selector
 %type <sv_set_clause> setClause
@@ -192,12 +194,15 @@
     |   SELECT selector FROM tableList optWhereClause opt_order_clause opt_limit
     {
         // 普通 SELECT 保存输出列、来源表、过滤、排序和行数上限。
-        $$ = std::make_shared<SelectStmt>($2, $4, $5, $6, $7);
+        auto stmt = std::make_shared<SelectStmt>($2, $4.tables, $5, $6, $7);
+        stmt->join_columns = std::move($4.join_cols);
+        $$ = std::move(stmt);
     }
     |   SELECT aggregates FROM tableList optWhereClause opt_order_clause opt_limit
     {
         // 聚合 SELECT 将结果项存入 aggregates，普通输出列列表留空。
-        auto stmt = std::make_shared<SelectStmt>(std::vector<std::shared_ptr<Col>>{}, $4, $5, $6, $7);
+        auto stmt = std::make_shared<SelectStmt>(std::vector<std::shared_ptr<Col>>{}, $4.tables, $5, $6, $7);
+        stmt->join_columns = std::move($4.join_cols);
         stmt->aggregates = $2;
         $$ = std::move(stmt);
     }
@@ -452,15 +457,17 @@
 tableList:
         tbName
     {
-        $$ = std::vector<std::string>{$1};
+        $$ = {}; $$.tables.push_back( std::move($1));
     }
     |   tableList ',' tbName
     {
-        $$.push_back($3);
+        $$ = std::move($1); $$.tables.push_back(std::move($3));
     }
     |   tableList JOIN tbName
     {
-        $$.push_back($3);
+        $$ = std::move($1); $$.tables.push_back(std::move($3)); }
+    |   tableList JOIN tbName USING '(' colNameList ')'
+        { $$ = std::move($1); $$.tables.push_back($3); $$.join_cols.push_back({std::move($3), false, std::move($6)});
     }
     ;
```

### `src/parser/ast.h`

```diff
diff --git a/src/parser/ast.h b/src/parser/ast.h
--- a/src/parser/ast.h
+++ b/src/parser/ast.h
@@ -300,7 +300,11 @@
 };
 
 // SELECT 查询节点，供语义分析和查询计划器使用。
+struct JoinColsSpec { std::string right_tab; bool natural = false; std::vector<std::string> names; };
+struct TableSource { std::vector<std::string> tables; std::vector<JoinColsSpec> join_cols; };
+
 struct SelectStmt : public TreeNode {
+    std::vector<JoinColsSpec> join_columns;
     std::vector<AggregateExpr> aggregates;  // 按输出顺序排列的聚合项。普通查询时为空。
     std::vector<std::shared_ptr<Col>> cols;  // 普通查询的显式输出列。SELECT * 时为空，由语义分析展开，聚合查询也留空。
     std::vector<std::string> tabs;  // FROM 里的表名，包含逗号或 JOIN 引入的表。
@@ -329,6 +333,7 @@
     std::string sv_str;  // 标识符和字符串字面量的文本，也用于表名、列名或别名。
     OrderByDir sv_orderby_dir;  // 可选的排序方向。
     std::vector<std::string> sv_strs;  // 表名列表或索引列名列表。
+    TableSource sv_sources;
 
     std::shared_ptr<TreeNode> sv_node;  // 已解析的语句节点，如 SELECT 或 CREATE TABLE。
```

### `src/system/sm_meta.h`

```diff
diff --git a/src/system/sm_meta.h b/src/system/sm_meta.h
--- a/src/system/sm_meta.h
+++ b/src/system/sm_meta.h
@@ -27,6 +27,7 @@
     int len;                // 字段长度
     int offset;             // 字段位于记录中的偏移量
     bool index;             /** unused */
+    bool qualified_only = false;
 
     friend std::ostream &operator<<(std::ostream &os, const ColMeta &col) {
         // ColMeta中有各个基本类型的变量，然后调用重载的这些变量的操作符<<（具体实现逻辑在defs.h）
```

### `src/analyze/analyze.h`

```diff
diff --git a/src/analyze/analyze.h b/src/analyze/analyze.h
--- a/src/analyze/analyze.h
+++ b/src/analyze/analyze.h
@@ -69,7 +69,7 @@
     // 将语法树里的比较条件转换为执行计划使用的统一结构。
     void get_clause(const std::vector<std::shared_ptr<ast::BinaryExpr>> &sv_conds, std::vector<Condition> &conds);
     // 解析条件中的列引用并检查比较两侧的数据类型。
-    void check_clause(const std::vector<std::string> &tab_names, std::vector<Condition> &conds);
+    void check_clause(const std::vector<ColMeta> &all_cols, std::vector<Condition> &conds);
     // 将语法树中的 SQL 字面量转换为内部 Value。
     Value convert_sv_value(const std::shared_ptr<ast::Value> &sv_val);
     // 将语法树中的关系运算符转换为内部 CompOp。
```

### `src/analyze/analyze.cpp`

```diff
diff --git a/src/analyze/analyze.cpp b/src/analyze/analyze.cpp
--- a/src/analyze/analyze.cpp
+++ b/src/analyze/analyze.cpp
@@ -34,6 +34,35 @@
         
         std::vector<ColMeta> all_cols;
         get_all_cols(query->tables, all_cols);
+        std::vector<TabCol> star_cols;
+        for (const auto& c : all_cols) star_cols.push_back({c.tab_name, c.name});
+        std::vector<std::shared_ptr<ast::BinaryExpr>> join_conds;
+        for (const auto& j : x->join_columns) {
+            auto rbeg = std::find_if(all_cols.begin(), all_cols.end(), [&](const auto& c){ return c.tab_name == j.right_tab; });
+            auto rend = std::find_if(rbeg, all_cols.end(), [&](const auto& c){ return c.tab_name != j.right_tab; });
+            std::vector<std::string> names = j.names;
+            if (j.natural) {
+                for (auto c = all_cols.begin(); c != rbeg; ++c)
+                    if (!c->qualified_only && std::any_of(rbeg, rend, [&](const auto& o){ return o.name == c->name; }))
+                        names.push_back(c->name);
+            }
+            std::vector<TabCol> merged;
+            for (const auto& n : names) {
+                std::vector<ColMeta> lscope(all_cols.begin(), rbeg);
+                auto lhs = check_column(lscope, {"", n});
+                auto rhs = std::find_if(rbeg, rend, [&](const auto& c){ return c.name == n; });
+                if (rhs == rend) throw ColumnNotFoundError(j.right_tab + "." + n);
+                rhs->qualified_only = true;
+                join_conds.push_back(std::make_shared<ast::BinaryExpr>(
+                    std::make_shared<ast::Col>(lhs.tab_name, n), ast::SV_OP_EQ,
+                    std::make_shared<ast::Col>(j.right_tab, n)));
+                star_cols.erase(std::remove_if(star_cols.begin(), star_cols.end(), [&](const auto& c){
+                    return c.col_name == n && (c.tab_name == lhs.tab_name || c.tab_name == j.right_tab);
+                }), star_cols.end());
+                merged.push_back(lhs);
+            }
+            star_cols.insert(star_cols.begin(), merged.begin(), merged.end());
+        }
         if (!x->aggregates.empty()) {
             for (const auto& expr : x->aggregates) {
                 AggregateSpec spec{expr.kind, std::nullopt, expr.alias};
@@ -57,10 +86,7 @@
             }
         } else if (query->cols.empty()) {
             // select all columns
-            for (auto &col : all_cols) {
-                TabCol sel_col = {.tab_name = col.tab_name, .col_name = col.name};
-                query->cols.push_back(sel_col);
-            }
+                query->cols= std::move(star_cols);
         } else {
             // infer table name from column name
             for (auto &sel_col : query->cols) {
@@ -68,8 +94,10 @@
             }
         }
         //处理where条件
-        get_clause(x->conds, query->conds);
-        check_clause(query->tables, query->conds);
+        auto combined =x->conds;
+        combined.insert(combined.end(), join_conds.begin(), join_conds.end());
+        get_clause(combined, query->conds);
+        check_clause(all_cols, query->conds);
     } else if (auto x = std::dynamic_pointer_cast<ast::UpdateStmt>(parse)) {
         /** TODO: */
 
@@ -89,11 +117,11 @@
         }
         get_clause(x->conds, query->conds);
         // 检查 WHERE 引用的列及比较类型。计划器会把条件交给扫描算子来筛选 RID。
-        check_clause({x->tab_name}, query->conds);
+        { std::vector<ColMeta> sc; get_all_cols({x->tab_name}, sc); check_clause(sc, query->conds); }
     } else if (auto x = std::dynamic_pointer_cast<ast::DeleteStmt>(parse)) {
         //处理where条件
         get_clause(x->conds, query->conds);
-        check_clause({x->tab_name}, query->conds);        
+        { std::vector<ColMeta> sc; get_all_cols({x->tab_name}, sc); check_clause(sc, query->conds); }        
     } else if (auto x = std::dynamic_pointer_cast<ast::InsertStmt>(parse)) {
         // 处理insert 的values值
         for (auto &sv_val : x->vals) {
@@ -113,7 +141,7 @@
         // Table name not specified, infer table name from column name
         std::string tab_name;
         for (auto &col : all_cols) {
-            if (col.name == target.col_name) {
+            if (col.name == target.col_name && !col.qualified_only) {
                 if (!tab_name.empty()) {
                     throw AmbiguousColumnError(target.col_name);
                 }
@@ -180,19 +208,20 @@
 }
 
 // 解析 WHERE 条件中的列引用，校验比较类型并编码右侧常量。
-void Analyze::check_clause(const std::vector<std::string> &tab_names, std::vector<Condition> &conds) {
+void Analyze::check_clause(const std::vector<ColMeta> &all_cols, std::vector<Condition> &conds) {
     // auto all_cols = get_all_cols(tab_names);
-    std::vector<ColMeta> all_cols;
-    get_all_cols(tab_names, all_cols);
+    auto find_meta = [&](const TabCol& k) {
+        return     std::find_if( all_cols.begin(), all_cols.end(), [&](const ColMeta& c) {
+            return c.tab_name == k.tab_name && c.name == k.col_name;
+        });
+    };
     // Get raw values in where clause
     for (auto &cond : conds) {
         // Infer table name from column name
         cond.lhs_col = check_column(all_cols, cond.lhs_col);
-        if (!cond.is_rhs_val) {
+        if (!cond.is_rhs_val) 
             cond.rhs_col = check_column(all_cols, cond.rhs_col);
-        }
-        TabMeta &lhs_tab = sm_manager_->db_.get_table(cond.lhs_col.tab_name);
-        auto lhs_col = lhs_tab.get_col(cond.lhs_col.col_name);
+        auto lhs_col = find_meta(cond.lhs_col);
         ColType lhs_type = lhs_col->type;
         ColType rhs_type;
         if (cond.is_rhs_val) {
@@ -203,8 +232,7 @@
             }
             rhs_type = cond.rhs_val.type;
         } else {
-            TabMeta &rhs_tab = sm_manager_->db_.get_table(cond.rhs_col.tab_name);
-            auto rhs_col = rhs_tab.get_col(cond.rhs_col.col_name);
+            auto rhs_col = find_meta(cond.rhs_col);
             rhs_type = rhs_col->type;
         }
         // 允许 INT 与 BIGINT 比较。右侧常量保留自己的类型和字节宽度。
```

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table l(id int, a int);
create table r(id int, b int);
insert into l values(1, 10);
insert into l values(2, 20);
insert into l values(3, 30);
insert into r values(2, 200);
insert into r values(2, 201);
insert into r values(4, 400);
select * from l join r using(id) order by b;
select id, a, b from l join r using(id) order by b;
```

**结果核对（output.txt 增量）**

```text
--- 第 9 条 ---
| id | a | b |
| 2 | 20 | 200 |
| 2 | 20 | 201 |
--- 第 10 条 ---
| id | a | b |
| 2 | 20 | 200 |
| 2 | 20 | 201 |
```

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：55 LEFT JOIN 与 RIGHT JOIN 外连接](./55_LEFT_JOIN_与_RIGHT_JOIN_外连接.md) | [下一篇：57 NATURAL JOIN 自然连接 →](./57_NATURAL_JOIN_自然连接.md)
