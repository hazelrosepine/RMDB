# 70 CREATE / DROP VIEW

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：69 ALTER TABLE ADD / DROP COLUMN 增删列](./69_ALTER_TABLE_ADD_DROP_COLUMN_增删列.md) | [下一篇：71 WITH 公共表表达式 CTE →](./71_WITH_公共表表达式_CTE.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 6 章 · 表管理、数据写入和诊断 |
| 补丁编号与难度 | `43.patch` （中频 · 难） |
| SQL 写法 | `CREATE VIEW ... AS SELECT .../DROP VIEW ...` |
| 验收记录 | 10 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：视图读取可以复用已有的查询分析和规划。
- **代码变更**：保存查询定义，引用视图时展开对应的输入。
- **实现范围**：只读视图复用相应的 SELECT。专项验收覆盖普通列投影、别名、过滤及重启。

## 代码文件修改顺序

1. `src/rmdb.cpp`。为视图 DDL 获取目录锁，递归锁定视图的底层表，并接入定义 SQL 的保存与重载。
2. `src/parser/lex.l`。识别 `VIEW`，供创建和删除视图语法使用。
3. `src/parser/yacc.y`。解析视图名与创建时的 SELECT，以同类节点区分创建和删除。
4. `src/parser/ast.h`。定义视图语法树节点，保留视图名、查询和原始定义文本。
5. `src/analyze/analyze.cpp`。从视图定义取得输出列元数据，使外层查询可以按视图名或别名绑定列。
6. `src/optimizer/plan.h`。扩展扫描计划，使它可携带视图查询计划及输出列定义。
7. `src/optimizer/planner.cpp`。展开视图的 SELECT 并构建扫描子计划，为视图 DDL 选择对应的处理计划。
8. `src/portal.h`。分派视图 DDL，并将视图子计划转换为重命名输出列和按需过滤的执行路径。
9. `src/execution/executor_view.h`。转发视图子算子的记录与空值信息，并对外提供视图的列限定名。
10. `src/system/sm_manager.h`。声明视图定义、目录读写和依赖查询接口，供启动及 DDL 使用。
11. `src/system/sm_manager.cpp`。保存、加载、删除视图定义，并维护与基表或其他视图的依赖关系。

## 完整代码 Diff

### `src/parser/lex.l`

```diff
diff --git a/src/parser/lex.l b/src/parser/lex.l
--- a/src/parser/lex.l
+++ b/src/parser/lex.l
@@ -83,7 +83,8 @@
 "ROLLBACK" { return TXN_ROLLBACK; /* 回滚事务。 */ }
 "TABLES" { return TABLES; /* 配合 SHOW 列出表。 */ }
 "CREATE" { return CREATE; /* 创建表或索引。 */ }
-"TABLE" { return TABLE; /* 指定操作对象是表。 */ }
+"TABLE" { return TABLE; }
+"VIEW" { return VIEW; /* 指定操作对象是表。 */ }
 "DROP" { return DROP; /* 删除表或索引。 */ }
 "DESC" { return DESC; /* 查看表结构，或在 ORDER BY 中表示降序。 */ }
 "INSERT" { return INSERT; /* 插入记录。 */ }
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
+%token VIEW
 %token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT
 
 // 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。
@@ -42,7 +43,7 @@
 %token <sv_float> VALUE_FLOAT
 
 // 给各条语法规则的结果指定 ast::SemValue 字段，例如 value 的 $$ 对应 sv_val。
-%type <sv_node> stmt dbStmt ddl dml txnStmt
+%type <sv_node> stmt dbStmt ddl dml txnStmt selectStmt
 %type <sv_field> field
 %type <sv_fields> fieldList
 %type <sv_type_len> type
@@ -150,6 +151,8 @@
         // $3 是新表名，$5 是括号内的字段列表。
         $$ = std::make_shared<CreateTable>($3, $5);
     }
+    |   CREATE VIEW tbName AS selectStmt { $$ = std::make_shared<ViewStmt>($3, $5); }
+    |   DROP VIEW tbName { $$ = std::make_shared<ViewStmt>($3, nullptr); }
     |   DROP TABLE tbName
     {
         // 记录待删除的表。
@@ -189,7 +192,10 @@
         // 保留目标表、SET 赋值列表及可选的筛选条件。
         $$ = std::make_shared<UpdateStmt>($2, $4, $5);
     }
-    |   SELECT selector FROM tableList optWhereClause opt_order_clause opt_limit
+    |   selectStmt
+    ;
+
+selectStmt:   SELECT selector FROM tableList optWhereClause opt_order_clause opt_limit
     {
         // 普通 SELECT 保存输出列、来源表、过滤、排序和行数上限。
         $$ = std::make_shared<SelectStmt>($2, $4, $5, $6, $7);
```

### `src/parser/ast.h`

```diff
diff --git a/src/parser/ast.h b/src/parser/ast.h
--- a/src/parser/ast.h
+++ b/src/parser/ast.h
@@ -121,6 +121,11 @@
             tab_name(std::move(tab_name_)), fields(std::move(fields_)) {}
 };
 
+struct ViewStmt : public TreeNode {
+    std::string name; std::shared_ptr<TreeNode> source; std::string sql;
+    ViewStmt(std::string n, std::shared_ptr<TreeNode> s) : name(std::move(n)), source(std::move(s)) {}
+};
+
 // DROP TABLE 语句节点。
 struct DropTable : public TreeNode {
     std::string tab_name;  // 要删除的表名。
```

### `src/system/sm_manager.h`

```diff
diff --git a/src/system/sm_manager.h b/src/system/sm_manager.h
--- a/src/system/sm_manager.h
+++ b/src/system/sm_manager.h
@@ -17,6 +17,8 @@
 #include "common/context.h"
 
 class Context;
+namespace ast { struct TreeNode; }
+struct ViewDefinition { std::string sql; std::vector<ColMeta> cols; std::shared_ptr<ast::TreeNode> select; };
 
 // 建表时传入的列定义。创建表时根据各列长度计算记录布局。
 struct ColDef {
@@ -78,6 +80,10 @@
 
     // 将内存中的 db_ 写入当前数据库的元数据文件。
     void flush_meta();
+    std::map<std::string, ViewDefinition> views;
+    void load_views();
+    void flush_views();
+    bool view_depends_on(const std::string& name) const;
 
     // 输出当前数据库的表名列表，并将结果追加到 output.txt。
     void show_tables(Context* context);
```

### `src/system/sm_manager.cpp`

```diff
diff --git a/src/system/sm_manager.cpp b/src/system/sm_manager.cpp
--- a/src/system/sm_manager.cpp
+++ b/src/system/sm_manager.cpp
@@ -9,6 +9,8 @@
 See the Mulan PSL v2 for more details. */
 
 #include "sm_manager.h"
+#include "parser/ast.h"
+#include <iomanip>
 
 #include <fcntl.h>
 #include <sys/stat.h>
@@ -268,7 +270,7 @@
  * @param {Context*} context 
  */
 void SmManager::create_table(const std::string& tab_name, const std::vector<ColDef>& col_defs, Context* context) {
-    if (db_.is_table(tab_name)) {
+    if (db_.is_table(tab_name) || views.count(tab_name)) {
         throw TableExistsError(tab_name);
     }
     // Create table meta
@@ -305,6 +307,7 @@
  * @param {Context*} context
  */
 void SmManager::drop_table(const std::string& tab_name, Context* /*context*/) {
+    if (view_depends_on(tab_name)) throw RMDBError("A view depends on this table");
     TabMeta &tab = db_.get_table(tab_name);
     const std::string table_name = tab.name;
     auto table_file = fhs_.find(table_name);
@@ -625,3 +628,34 @@
     // 2. 调用已经实现的删除索引函数
     drop_index(tab_name, col_names, context);
 }
+
+bool SmManager::view_depends_on(const std::string& name) const {
+    for (const auto& [vn, def] : views) {
+        if (auto sel = std::dynamic_pointer_cast<ast::SelectStmt>(def.select))
+            if (std::find(sel->tabs.begin(), sel->tabs.end(), name) != sel->tabs.end()) return true;
+    }
+    return false;
+}
+
+void SmManager::flush_views() {
+    std::ofstream out(".views.meta.tmp");
+    out << views.size() << '\n';
+    for (const auto& [n, d] : views) {
+        out << n << '\n' << std::quoted(d.sql) << '\n' << d.cols.size() << '\n';
+        for (const auto& c : d.cols) out << c << '\n';
+    }
+    out.close();
+    if (!out || ::rename(".views.meta.tmp", ".views.meta") != 0) throw RMDBError("Cannot publish view catalog");
+}
+
+void SmManager::load_views() {
+    std::ifstream in(".views.meta"); if (!in) return;
+    size_t count = 0, nc = 0;
+    if (!(in >> count)) throw RMDBError("Invalid view catalog");
+    for (size_t i = 0; i < count; ++i) {
+        std::string n; ViewDefinition d;
+        if (!(in >> n >> std::quoted(d.sql) >> nc)) throw RMDBError("Invalid view catalog");
+        for (size_t j = 0; j < nc; ++j) { ColMeta c; if (!(in >> c)) throw RMDBError("Invalid view col"); d.cols.push_back(std::move(c)); }
+        views.emplace(std::move(n), std::move(d));
+    }
+}
```

### `src/analyze/analyze.cpp`

```diff
diff --git a/src/analyze/analyze.cpp b/src/analyze/analyze.cpp
--- a/src/analyze/analyze.cpp
+++ b/src/analyze/analyze.cpp
@@ -23,7 +23,7 @@
     if (auto x = std::dynamic_pointer_cast<ast::SelectStmt>(parse))
     {
         // 处理表名
-        query->tables = std::move(x->tabs);
+        query->tables = x->tabs;
         /** TODO: 检查表是否存在 */
 
         // 处理target list，再target list中添加上表名，例如 a.id
@@ -141,9 +141,10 @@
 // 按给定表名收集各表的列元数据，供列引用解析使用。
 void Analyze::get_all_cols(const std::vector<std::string> &tab_names, std::vector<ColMeta> &all_cols) {
     for (auto &sel_tab_name : tab_names) {
+        auto vit = sm_manager_->views.find(sel_tab_name);
         // 这里db_不能写成get_db(), 注意要传指针
-        const auto &sel_tab_cols = sm_manager_->db_.get_table(sel_tab_name).cols;
-        all_cols.insert(all_cols.end(), sel_tab_cols.begin(), sel_tab_cols.end());
+        const auto &cols = vit == sm_manager_->views.end() ? sm_manager_->db_.get_table(sel_tab_name).cols : vit->second.cols;
+        all_cols.insert(all_cols.end(), cols.begin(), cols.end());
     }
 }
 
@@ -191,8 +192,8 @@
         if (!cond.is_rhs_val) {
             cond.rhs_col = check_column(all_cols, cond.rhs_col);
         }
-        TabMeta &lhs_tab = sm_manager_->db_.get_table(cond.lhs_col.tab_name);
-        auto lhs_col = lhs_tab.get_col(cond.lhs_col.col_name);
+        auto lhs_col = std::find_if(all_cols.begin(), all_cols.end(), [ &](const ColMeta& c){
+            return c.tab_name ==cond.lhs_col.tab_name&& c.name ==cond.lhs_col.col_name; });
         ColType lhs_type = lhs_col->type;
         ColType rhs_type;
         if (cond.is_rhs_val) {
@@ -203,8 +204,8 @@
             }
             rhs_type = cond.rhs_val.type;
         } else {
-            TabMeta &rhs_tab = sm_manager_->db_.get_table(cond.rhs_col.tab_name);
-            auto rhs_col = rhs_tab.get_col(cond.rhs_col.col_name);
+            auto rhs_col = std::find_if(all_cols.begin(), all_cols.end(), [ &](const ColMeta& c){
+                return c.tab_name ==cond.rhs_col.tab_name&& c.name ==cond.rhs_col.col_name; });
             rhs_type = rhs_col->type;
         }
         // 允许 INT 与 BIGINT 比较。右侧常量保留自己的类型和字节宽度。
```

### `src/optimizer/plan.h`

```diff
diff --git a/src/optimizer/plan.h b/src/optimizer/plan.h
--- a/src/optimizer/plan.h
+++ b/src/optimizer/plan.h
@@ -73,7 +73,11 @@
         
         }
         // 析构扫描节点并销毁保存的列、条件与索引列列表。
+        ScanPlan(std::string view, std::vector<ColMeta> cols, std::shared_ptr<Plan> src, std::vector<Condition> preds) {
+            tag = T_SeqScan; tab_name_ = std::move(view); cols_ = std::move(cols); source_ = std::move(src); conds_ = std::move(preds);
+        }
         ~ScanPlan(){}
+        std::shared_ptr<Plan> source_;
         // 以下变量同ScanExecutor中的变量
         std::string tab_name_;                     
         std::vector<ColMeta> cols_;                
@@ -128,6 +132,12 @@
         
 };
 
+class ViewDDLPlan : public Plan {
+public:
+    std::shared_ptr<ast::ViewStmt> stmt_; std::shared_ptr<Plan> source_;
+    explicit ViewDDLPlan(std::shared_ptr<ast::ViewStmt> s) : stmt_(std::move(s)) { tag = T_Invalid; }
+};
+
 class AggregatePlan : public Plan {
 public:
     std::shared_ptr<Plan> subplan_;
```

### `src/optimizer/planner.cpp`

```diff
diff --git a/src/optimizer/planner.cpp b/src/optimizer/planner.cpp
--- a/src/optimizer/planner.cpp
+++ b/src/optimizer/planner.cpp
@@ -179,6 +179,12 @@
     std::vector<std::shared_ptr<Plan>> table_scan_executors(tables.size());
     for (size_t i = 0; i < tables.size(); i++) {
         auto curr_conds = pop_conds(query->conds, tables[i]);
+        if (auto vit = sm_manager_->views.find(tables[i]); vit != sm_manager_->views.end()) {
+            auto sq = Analyze(sm_manager_).do_analyze(vit->second.select);
+            auto src = std::dynamic_pointer_cast<DMLPlan>(do_planner(std::move(sq), nullptr));
+            table_scan_executors[i] = std::make_shared<ScanPlan>(tables[i], vit->second.cols, src->subplan_, std::move(curr_conds));
+            continue;
+        }
         // int index_no = get_indexNo(tables[i], curr_conds);
         std::vector<std::string> index_col_names;
         bool index_exist = get_index_cols(tables[i], curr_conds, index_col_names);
@@ -294,7 +300,10 @@
             if (!order->cols->tab_name.empty() && table != order->cols->tab_name) {
                 continue;
             }
-            if (!sm_manager_->db_.get_table(table).is_col(order->cols->col_name)) {
+            auto vit = sm_manager_->views.find (table);
+            bool found = vit == sm_manager_->views.end() ?sm_manager_->db_.get_table(table).is_col(order->cols->col_name) :
+                std::any_of(vit->second.cols.begin(), vit->second.cols.end(), [&](const ColMeta& c){ return c.name == order->cols->col_name; });
+            if (!found) {
                 continue;
             }
             if (match) {
@@ -345,7 +354,15 @@
     std::shared_ptr<Plan> plannerRoot;
 
     // ==================== 1. DDL 语句（表与索引结构操作） ====================
-    if (auto x = std::dynamic_pointer_cast<ast::CreateTable>(query->parse)) {
+    if (auto x = std::dynamic_pointer_cast<ast::ViewStmt>(query->parse)) {
+        auto ddl = std::make_shared<ViewDDLPlan>(x);
+        if (x->source) {
+            if (sm_manager_->db_.is_table(x->name) || sm_manager_->views.count(x->name)) throw TableExistsError(x->name);
+            auto sq = Analyze(sm_manager_).do_analyze(x->source);
+            ddl->source_ = std::dynamic_pointer_cast<DMLPlan>(do_planner(std::move(sq), context))->subplan_;
+        }
+        plannerRoot = std::move(ddl);
+    } else     if (auto x = std::dynamic_pointer_cast<ast::CreateTable>(query->parse)) {
         // CREATE TABLE：把语法树里的列定义逐个翻译成内部 ColDef（列名、类型、长度）
         std::vector<ColDef> col_defs;
         for (auto &field : x->fields) {
```

### `src/portal.h`

```diff
diff --git a/src/portal.h b/src/portal.h
--- a/src/portal.h
+++ b/src/portal.h
@@ -16,6 +16,8 @@
 #include "optimizer/plan.h"
 #include "execution/executor_abstract.h"
 #include "execution/executor_aggregate.h"
+#include "execution/executor_filter.h"
+#include "execution/executor_view.h"
 #include "execution/executor_nestedloop_join.h"
 #include "execution/executor_projection.h"
 #include "execution/executor_seq_scan.h"
@@ -62,6 +64,20 @@
     // 将查询执行计划转换成对应的算子树
     std::shared_ptr<PortalStmt> start(std::shared_ptr<Plan> plan, Context *context)
     {
+        if (auto v = std::dynamic_pointer_cast<ViewDDLPlan>(plan)) {
+            auto& cat = sm_manager_->views; const auto& name = v->stmt_->name;
+            if (v->source_) {
+                auto src = convert_plan_executor(v->source_, context); auto cols = src->cols();
+                for (auto& c : cols) c.tab_name = name;
+                cat.emplace(name, ViewDefinition{v->stmt_->sql, std::move(cols), v->stmt_->source});
+                sm_manager_->flush_views();
+            } else {
+                if (sm_manager_->view_depends_on(name)) throw RMDBError("Another view depends on this view");
+                if (!cat.erase(name)) throw TableNotFoundError(name);
+                sm_manager_->flush_views();
+            }
+            return nullptr;
+        }
         // 这里可以将select进行拆分，例如：一个select，带有return的select等
         if (auto x = std::dynamic_pointer_cast<OtherPlan>(plan)) {
             return std::make_shared<PortalStmt>(PORTAL_CMD_UTILITY, std::vector<TabCol>(), std::unique_ptr<AbstractExecutor>(),plan);
@@ -127,6 +143,7 @@
 
     // 遍历算子树并执行算子生成执行结果
     void run(std::shared_ptr<PortalStmt> portal, QlManager* ql, txn_id_t *txn_id, Context *context){
+        if (!portal) return;
         switch(portal->tag) {
             // SELECT 的执行器树交给 QlManager 逐行取结果并输出。
             case PORTAL_ONE_SELECT:
@@ -181,7 +198,12 @@
 
         } else if (auto x = std::dynamic_pointer_cast<ScanPlan>(plan)) {
             // 3. 扫描计划 -> 扫描算子（递归终点 / 叶子节点，直接负责从表或索引读数据）
-            if (x->tag == T_SeqScan) {
+            if (x->source_) {
+                auto v = std::make_unique<ViewExecutor>(convert_plan_executor(x->source_, context), x->tab_name_);
+                if (x->conds_.empty()) return v;
+                return std::make_unique<FilterExecutor>(std::move(v), x->conds_);
+            }
+            if(x->tag == T_SeqScan) {
                 // 全表顺序扫描
                 return std::make_unique<SeqScanExecutor>(
                     sm_manager_, x->tab_name_, x->conds_, context);
```

### `src/execution/executor_filter.h` （新增文件）

```diff
diff --git a/src/execution/executor_filter.h b/src/execution/executor_filter.h
new file mode 100644
--- /dev/null
+++ b/src/execution/executor_filter.h
@@ -0,0 +1,29 @@
+#pragma once
+#include "executor_abstract.h"
+
+class FilterExecutor : public AbstractExecutor {
+    std::unique_ptr<AbstractExecutor> child_;
+    std::vector<Condition> predicates_;
+    std::unique_ptr<RmRecord> current_;
+    void seek() {
+        current_.reset();
+        while (!child_->is_end()) {
+            auto row = child_->Next();
+            if (matches_conditions(*row, child_->cols(), predicates_)) {
+                current_ = std::move(row); return;
+            }
+            child_->nextTuple();
+        }
+    }
+public:
+    FilterExecutor(std::unique_ptr<AbstractExecutor> c, std::vector<Condition> p)
+        : child_(std::move(c)), predicates_(std::move(p)) {}
+    void beginTuple() override { child_->beginTuple(); seek(); }
+    void nextTuple() override { if (!is_end()) { child_->nextTuple(); seek(); } }
+    bool is_end() const override { return !current_; }
+    bool is_null(size_t i) const override { return child_->is_null(i); }
+    size_t tupleLen() const override { return child_->tupleLen(); }
+    const std::vector<ColMeta>& cols() const override { return child_->cols(); }
+    std::unique_ptr<RmRecord> Next() override { return current_ ? std::make_unique<RmRecord>(*current_) : nullptr; }
+    Rid& rid() override { return child_->rid(); }
+};
```

### `src/execution/executor_view.h` （新增文件）

```diff
diff --git a/src/execution/executor_view.h b/src/execution/executor_view.h
new file mode 100644
--- /dev/null
+++ b/src/execution/executor_view.h
@@ -0,0 +1,20 @@
+#pragma once
+#include "executor_abstract.h"
+
+class ViewExecutor : public AbstractExecutor {
+    std::unique_ptr<AbstractExecutor> child_;
+    std::vector<ColMeta> cols_;
+public:
+    ViewExecutor(std::unique_ptr<AbstractExecutor> child, const std::string& alias)
+        : child_(std::move(child)), cols_(child_->cols()) {
+        for (auto& col : cols_) col.tab_name = alias;
+    }
+    void beginTuple() override { child_->beginTuple(); }
+    void nextTuple() override { child_->nextTuple(); }
+    bool is_end() const override { return child_->is_end(); }
+    bool is_null(size_t i) const override { return child_->is_null(i); }
+    size_t tupleLen() const override { return child_->tupleLen(); }
+    const std::vector<ColMeta>& cols() const override { return cols_; }
+    std::unique_ptr<RmRecord> Next() override { return child_->Next(); }
+    Rid& rid() override { return child_->rid(); }
+};
```

### `src/rmdb.cpp`

```diff
diff --git a/src/rmdb.cpp b/src/rmdb.cpp
--- a/src/rmdb.cpp
+++ b/src/rmdb.cpp
@@ -94,6 +94,10 @@
         return;
     }
 
+    if (dynamic_cast<const ast::ViewStmt*>(&statement)) {
+        if (txn->get_txn_mode()) throw RMDBError("View DDL requires an implicit transaction");
+        lock_manager->lock_exclusive_on_table(txn, catalog_fd); return;
+    }
     if (dynamic_cast<const ast::CreateTable*>(&statement) || dynamic_cast<const ast::DropTable*>(&statement) ||
         dynamic_cast<const ast::CreateIndex*>(&statement) || dynamic_cast<const ast::DropIndex*>(&statement)) {
         lock_manager->lock_exclusive_on_table(txn, catalog_fd);
@@ -106,7 +110,8 @@
     };
     if (const auto* query = dynamic_cast<const ast::SelectStmt*>(&statement)) {
         for (const auto& table : query->tabs) {
-            lock_manager->lock_shared_on_table(txn, table_fd(table));
+            if (auto v = sm_manager->views.find(table); v != sm_manager->views.end()) lock_statement(*v->second.select, context);
+            else lock_manager->lock_shared_on_table(txn, table_fd(table));
         }
     } else if (const auto* insert = dynamic_cast<const ast::InsertStmt*>(&statement)) {
         lock_manager->lock_IX_on_table(txn, table_fd(insert->tab_name));
@@ -210,6 +215,7 @@
         if (parse_status == 0) {
             if (ast::parse_tree != nullptr) {
                 try {
+                    if (auto v = std::dynamic_pointer_cast<ast::ViewStmt>(ast::parse_tree)) v->sql = data_recv;
                     lock_statement(*ast::parse_tree, context);
                     // analyze and rewrite
                     std::shared_ptr<Query> query = analyze->do_analyze(ast::parse_tree);
@@ -406,6 +412,13 @@
         // 先打开数据库并加载元数据与文件句柄，再执行逻辑 WAL 恢复与索引重建。
         sm_manager->open_db(db_name);
         txn_manager->set_recovered_next_id(recovery->recover());
+        sm_manager->load_views();
+        for (auto& [n, def] : sm_manager->views) {
+            auto b = yy_scan_string(def.sql.c_str()); int rc = yyparse(); yy_delete_buffer(b);
+            auto ddl = std::dynamic_pointer_cast<ast::ViewStmt>(ast::parse_tree);
+            if (rc != 0 || !ddl || ddl->name != n || !ddl->source) throw RMDBError("Invalid stored view SQL");
+            def.select = ddl->source;
+        }
         buffer_pool_manager->set_before_write_dirty([]() {
             log_manager->flush_log_to_disk();
         });
```

## SQL 验证示例与输出

### 阶段 1：创建并查询视图

```sql
create table t(id int, b bigint, x float, s char(8));
insert into t values(1, 3000000000, 1.0, 'abc');
insert into t values(3, -3000000001, 3.0, 'a_c');
insert into t values(5, 0, 3.0, 'zz');
create view high as select id, s from t where id >= 3;
select id, s from high order by id;
insert into t values(7, 0, 0.0, 'new');
```

**结果核对（output.txt 增量）**

```text
--- 第 6 条 ---
| id | s |
| 3 | a_c |
| 5 | zz |
```

> **阶段说明**：正常停止（SIGINT）并刷盘退出，使用同一数据库目录重启 RMDB 后继续执行下一阶段。

### 阶段 2：重启后验证视图持久化与删除

```sql
select id, s from high order by id;
drop view high;
select * from high;
```

**结果核对（output.txt 增量）**

```text
--- 第 1 条 ---
| id | s |
| 3 | a_c |
| 5 | zz |
| 7 | new |
--- 第 3 条 ---
failure
```

> **预期失败**：以上 `select * from high;` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：69 ALTER TABLE ADD / DROP COLUMN 增删列](./69_ALTER_TABLE_ADD_DROP_COLUMN_增删列.md) | [下一篇：71 WITH 公共表表达式 CTE →](./71_WITH_公共表表达式_CTE.md)
