# 36 AUTO_INCREMENT 自增列

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：35 CHECK 约束](./35_CHECK_约束.md) | [下一篇：37 FOREIGN KEY 外键约束 →](./37_FOREIGN_KEY_外键约束.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 3 章 · 数据类型和约束 |
| 补丁编号与难度 | `35.patch` （高频 · 难） |
| SQL 写法 | `col INT AUTO_INCREMENT` |
| 验收记录 | 9 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：生成键需要在写入时协调并保留序列值。
- **代码变更**：在目录锁保护下更新持久化高水位。约定对未指定的整型列生成键。
- **实现范围**：省略指定的整型列时自动生成。序列允许留空号，自增列不参与 UPDATE。

## 代码文件修改顺序

1. `src/rmdb.cpp`。对自增表的插入取得目录排他锁，使并发写入按顺序推进高水位。
2. `src/parser/lex.l`。识别 `AUTO_INCREMENT`，供列定义语法使用。
3. `src/parser/yacc.y`。接受列声明中的自增修饰符，并在对应列定义上设置标记。
4. `src/parser/ast.h`。在列定义语法树中保留自增标记，便于建表规划校验。
5. `src/common/common.h`。为待写入的值增加生成标记，使执行器能区分显式值与待分配值。
6. `src/analyze/analyze.cpp`。标记插入时省略的自增列，并防止 UPDATE 直接修改自增列。
7. `src/optimizer/plan.h`。在建表计划中保存自增列名，供目录在建表时登记。
8. `src/optimizer/planner.cpp`。校验每张表只声明一个 INT 或 BIGINT 自增列，并记录该列名。
9. `src/execution/execution_manager.cpp`。执行建表时将自增列名与其他列约束一并交给目录。
10. `src/execution/executor_insert.h`。在写入时分配生成键，检查整数上限，并在高水位变化时更新持久化元数据。
11. `src/system/sm_meta.h`。记录自增列名及高水位，并提供序列化与恢复逻辑，供重启后继续分配。
12. `src/system/sm_manager.h`。让目录建表接口可接收自增列配置。
13. `src/system/sm_manager.cpp`。在新表元数据中登记自增列名，使插入路径能够取得序列配置。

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
+"AUTO_INCREMENT" { return AUTO_INCREMENT; /* 指定操作对象是表。 */ }
 "DROP" { return DROP; /* 删除表或索引。 */ }
 "DESC" { return DESC; /* 查看表结构，或在 ORDER BY 中表示降序。 */ }
 "INSERT" { return INSERT; /* 插入记录。 */ }
```

### `src/parser/yacc.y`

```diff
diff --git a/src/parser/yacc.y b/src/parser/yacc.y
--- a/src/parser/yacc.y
+++ b/src/parser/yacc.y
@@ -32,6 +32,7 @@
 // 声明关键字记号。Flex 的规则返回这里定义的编号。
 %token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY
 WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY
+%token AUTO_INCREMENT
 // 声明双字符比较符、输入状态以及其余关键字。
 %token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT
 
@@ -179,6 +180,10 @@
         // 保留待插入的表名及一行的值列表。
         $$ = std::make_shared<InsertStmt>($3, $6);
     }
+    |   INSERT INTO tbName '(' colNameList ')' VALUES '(' valueList ')'
+    {
+        $$ = std::make_shared<InsertStmt>($3, $9, $5);
+    }
     |   DELETE FROM tbName optWhereClause
     {
         // 保留目标表名和可选的筛选条件。
@@ -263,6 +268,12 @@
         colName type
     {
         $$ = std::make_shared<ColDef>($1, $2);
+    }
+    |   colName type AUTO_INCREMENT
+    {
+        auto col = std::make_shared<ColDef>($1, $2);
+        col->auto_increment = true;
+        $$ = std::move(col);
     }
     ;
```

### `src/parser/ast.h`

```diff
diff --git a/src/parser/ast.h b/src/parser/ast.h
--- a/src/parser/ast.h
+++ b/src/parser/ast.h
@@ -103,6 +103,7 @@
 
 // CREATE TABLE 中的一项列定义。
 struct ColDef : public Field {
+    bool auto_increment = false;
     std::string col_name;  // 新列的名称。
     std::shared_ptr<TypeLen> type_len;  // 列的数据类型及存储长度。
 
@@ -241,11 +242,13 @@
 // INSERT 语句节点。
 struct InsertStmt : public TreeNode {
     std::string tab_name;  // 接收新行的表名。
+    std::vector<std::string> col_names;
     std::vector<std::shared_ptr<Value>> vals;  // VALUES 括号内按输入顺序排列的字面量。
 
     // 保存 INSERT 的目标表名及按顺序排列的待插入值。
-    InsertStmt(std::string tab_name_, std::vector<std::shared_ptr<Value>> vals_) :
-            tab_name(std::move(tab_name_)), vals(std::move(vals_)) {}
+    InsertStmt(std::string tab_name_, std::vector<std::shared_ptr<Value>> vals_,
+               std::vector<std::string> cols = {}) :
+            tab_name(std::move(tab_name_)), col_names(std::move(cols)), vals(std::move(vals_)) {}
 };
 
 // DELETE 语句节点。
```

### `src/common/common.h`

```diff
diff --git a/src/common/common.h b/src/common/common.h
--- a/src/common/common.h
+++ b/src/common/common.h
@@ -33,6 +33,7 @@
 
 // 在字面量的 C++ 值和记录里的定长字节之间传递数据。
 struct Value {
+    bool generate_auto = false;
     ColType type;  // type of value
     union {
         int int_val;      // int value
```

### `src/system/sm_meta.h`

```diff
diff --git a/src/system/sm_meta.h b/src/system/sm_meta.h
--- a/src/system/sm_meta.h
+++ b/src/system/sm_meta.h
@@ -82,6 +82,8 @@
     std::string name;                   // 表名称
     std::vector<ColMeta> cols;          // 表包含的字段
     std::vector<IndexMeta> indexes;     // 表上建立的索引
+    std::string auto_column;
+    std::int64_t auto_high_water = 0;
 
     // 构造一个尚未填充表名和列定义的表元数据对象。
     TabMeta(){}
@@ -147,6 +149,9 @@
         for (auto &index : tab.indexes) {
             os << index << "\n";
         }
+        if (!tab.auto_column.empty()) {
+            os << "AUTOINC " << tab.auto_column << " " << tab.auto_high_water << "\n";
+        }
         return os;
     }
 
@@ -174,6 +179,11 @@
             }
             tab.indexes.push_back(index);
         }
+        std::string marker;
+        auto pos = is.tellg();
+        if (is >> marker && marker == "AUTOINC") {
+            is >> tab.auto_column >> tab.auto_high_water;
+        } else if (pos != std::streampos(-1)) { is.clear(); is.seekg(pos); }
         return is;
     }
 };
```

### `src/system/sm_manager.h`

```diff
diff --git a/src/system/sm_manager.h b/src/system/sm_manager.h
--- a/src/system/sm_manager.h
+++ b/src/system/sm_manager.h
@@ -95,7 +95,8 @@
     void desc_table(const std::string& tab_name, Context* context);
 
     // 根据列定义计算每列的偏移量，创建并打开记录文件，然后保存表元数据。
-    void create_table(const std::string& tab_name, const std::vector<ColDef>& col_defs, Context* context);
+    void create_table(const std::string& tab_name, const std::vector<ColDef>& col_defs, Context* context,
+                      const std::string& auto_column = {});
 
     // 删除指定表的记录文件和索引文件，并更新数据库元数据。
     void drop_table(const std::string& tab_name, Context* context);
```

### `src/system/sm_manager.cpp`

```diff
diff --git a/src/system/sm_manager.cpp b/src/system/sm_manager.cpp
--- a/src/system/sm_manager.cpp
+++ b/src/system/sm_manager.cpp
@@ -267,7 +267,8 @@
  * @param {vector<ColDef>&} col_defs 表的字段
  * @param {Context*} context 
  */
-void SmManager::create_table(const std::string& tab_name, const std::vector<ColDef>& col_defs, Context* context) {
+void SmManager::create_table(const std::string& tab_name, const std::vector<ColDef>& col_defs, Context* context,
+                             const std::string& auto_column) {
     if (db_.is_table(tab_name)) {
         throw TableExistsError(tab_name);
     }
@@ -276,6 +277,7 @@
     int curr_offset = 0;
     TabMeta tab;
     tab.name = tab_name;
+    tab.auto_column = auto_column;
     for (auto &col_def : col_defs) {
         ColMeta col = {.tab_name = tab_name,
                        .name = col_def.name,
```

### `src/analyze/analyze.cpp`

```diff
diff --git a/src/analyze/analyze.cpp b/src/analyze/analyze.cpp
--- a/src/analyze/analyze.cpp
+++ b/src/analyze/analyze.cpp
@@ -77,6 +77,7 @@
         // 根据表元数据解析每条 SET 赋值，把值编码成目标字段的定长字节。
         query->set_clauses.reserve(x->set_clauses.size());
         for (const auto& assignment : x->set_clauses) {
+            if (assignment->col_name == table.auto_column) throw RMDBError("Cannot update AUTO_INCREMENT column");
             const auto column = table.get_col(assignment->col_name);
             Value value = convert_sv_value(assignment->val);
             // 浮点列接受整数字面量，例如 SET score = 0。
@@ -95,9 +96,26 @@
         get_clause(x->conds, query->conds);
         check_clause({x->tab_name}, query->conds);        
     } else if (auto x = std::dynamic_pointer_cast<ast::InsertStmt>(parse)) {
+        auto& tab = sm_manager_->db_.get_table(x->tab_name);
+        std::vector<size_t> order;
+        if (x->col_names.empty()) {
+            if (x->vals.size() != tab.cols.size()) throw InvalidValueCountError();
         // 处理insert 的values值
-        for (auto &sv_val : x->vals) {
-            query->values.push_back(convert_sv_value(sv_val));
+        for (size_t i = 0; i < tab.cols.size(); ++i) order.push_back(i);
+        } else {
+            if (x->col_names.size() != x->vals.size()) throw InvalidValueCountError();
+            for (const auto &name : x->col_names) {
+                size_t idx = std::distance(tab.cols.begin(), tab.get_col(name));
+                order.push_back(idx);
+            }
+        }
+            query->values.resize(tab.cols.size());
+        for (size_t i = 0; i < order.size(); ++i) query->values[order[i]] = convert_sv_value(x->vals[i]);
+        for (size_t i = 0; i < tab.cols.size(); ++i) {
+            if (std::find(order.begin(), order.end(), i) != order.end()) continue;
+            if (tab.cols[i].name != tab.auto_column) throw InvalidValueCountError();
+            query->values[i].type = tab.cols[i].type;
+            query->values[i].generate_auto = true;
         }
     } else {
         // do nothing
```

### `src/optimizer/plan.h`

```diff
diff --git a/src/optimizer/plan.h b/src/optimizer/plan.h
--- a/src/optimizer/plan.h
+++ b/src/optimizer/plan.h
@@ -196,6 +196,7 @@
         ~DDLPlan(){}
         std::string tab_name_;
         std::vector<std::string> tab_col_names_;
+        std::string auto_column_;
         std::vector<ColDef> cols_;
 };
```

### `src/optimizer/planner.cpp`

```diff
diff --git a/src/optimizer/planner.cpp b/src/optimizer/planner.cpp
--- a/src/optimizer/planner.cpp
+++ b/src/optimizer/planner.cpp
@@ -348,17 +348,25 @@
     if (auto x = std::dynamic_pointer_cast<ast::CreateTable>(query->parse)) {
         // CREATE TABLE：把语法树里的列定义逐个翻译成内部 ColDef（列名、类型、长度）
         std::vector<ColDef> col_defs;
+        std::string auto_column;
         for (auto &field : x->fields) {
             if (auto sv_col_def = std::dynamic_pointer_cast<ast::ColDef>(field)) {
                 ColDef col_def = {.name = sv_col_def->col_name,
                                   .type = interp_sv_type(sv_col_def->type_len->type),
                                   .len = sv_col_def->type_len->len};
+                if (sv_col_def->auto_increment) {
+                    if (!auto_column.empty() || !is_integer_type(col_def.type))
+                        throw RMDBError("AUTO_INCREMENT requires one INT or BIGINT column");
+                    auto_column = col_def.name;
+                }
                 col_defs.push_back(col_def);
             } else {
                 throw InternalError("Unexpected field type");
             }
         }
-        plannerRoot = std::make_shared<DDLPlan>(T_CreateTable, x->tab_name, std::vector<std::string>(), col_defs);
+        auto tp = std::make_shared<DDLPlan>(T_CreateTable, x->tab_name, std::vector<std::string>(), col_defs);
+        tp->auto_column_ = std::move(auto_column);
+        plannerRoot = std::move(tp);
 
     } else if (auto x = std::dynamic_pointer_cast<ast::DropTable>(query->parse)) {
         // DROP TABLE：直接打包成删表计划
```

### `src/execution/executor_insert.h`

```diff
diff --git a/src/execution/executor_insert.h b/src/execution/executor_insert.h
--- a/src/execution/executor_insert.h
+++ b/src/execution/executor_insert.h
@@ -40,12 +40,26 @@
 
     // 检查并编码各列值，将记录写入数据文件并为已有索引插入键值。
     std::unique_ptr<RmRecord> Next() override {
+        auto& live = sm_manager_->db_.get_table(tab_name_);
+        auto high_water = live.auto_high_water;
         RmRecord rec(fh_->get_file_hdr().record_size);
         for (size_t i = 0; i < values_.size(); i++) {
             auto &col = tab_.cols[i];
             auto &val = values_[i];
+            if (val.generate_auto) {
+                const std::int64_t limit = col.type == TYPE_INT ? INT32_MAX : INT64_MAX;
+                if (high_water >= limit) throw BigIntOverflowError();
+                if (col.type == TYPE_INT) val.set_int(static_cast<int>(high_water + 1));
+                else val.set_bigint(high_water + 1);
+            }
             val.coerce_for_assignment(col.type);
             val.init_raw(col.len);
+            if (col.name == live.auto_column) {
+                std::int64_t key = 0;
+                if (col.type == TYPE_INT) { int v32; std::memcpy(&v32, val.raw->data, sizeof(v32)); key = v32; }
+                else std::memcpy(&key, val.raw->data, sizeof(key));
+                high_water = std::max(high_water, key);
+            }
             memcpy(rec.data + col.offset, val.raw->data, col.len);
         }
         Transaction* txn = context_ == nullptr ? nullptr : context_->txn_;
@@ -53,6 +67,7 @@
         LogManager* log_mgr = context_ == nullptr ? nullptr : context_->log_mgr_;
         sm_manager_->check_index_keys(tab_, rec.data, nullptr, txn, lock_mgr);
         // insert_record 会获取行级 X 锁并在解除页固定前写入 WAL Insert 日志。
+        if (high_water != live.auto_high_water) { live.auto_high_water = high_water; sm_manager_->flush_meta(); }
         rid_ = fh_->insert_record(rec.data, context_);
         if (txn != nullptr) {
             auto write = std::make_unique<WriteRecord>(WType::INSERT_TUPLE, tab_name_, rid_);
```

### `src/execution/execution_manager.cpp`

```diff
diff --git a/src/execution/execution_manager.cpp b/src/execution/execution_manager.cpp
--- a/src/execution/execution_manager.cpp
+++ b/src/execution/execution_manager.cpp
@@ -52,7 +52,7 @@
         switch(x->tag) {
             case T_CreateTable:
             {
-                sm_manager_->create_table(x->tab_name_, x->cols_, context);
+                sm_manager_->create_table(x->tab_name_, x->cols_, context, x->auto_column_);
                 break;
             }
             case T_DropTable:
```

## SQL 验证示例与输出

### 阶段 1：AUTO_INCREMENT 自动递增与显式值推进

```sql
create table newids(id int auto_increment, v int);
insert into newids(v) values(10);
insert into newids(v) values(20);
insert into newids values(8, 80);
insert into newids(v) values(90);
select id, v from newids order by id;
update newids set id = 3 where id = 8;
```

**结果核对（output.txt 增量）**

```text
--- 第 6 条 ---
| id | v |
| 1 | 10 |
| 2 | 20 |
| 8 | 80 |
| 9 | 90 |
--- 第 7 条 ---
failure
```

> **阶段说明**：正常停止（SIGINT）并刷盘退出，使用同一数据库目录重启 RMDB 后继续执行下一阶段。

### 阶段 2：重启后水位线持久化

```sql
insert into newids(v) values(100);
select id from newids where v = 100;
```

**结果核对（output.txt 增量）**

```text
--- 第 2 条 ---
| id |
| 10 |
```

> **预期失败**：以上 `update newids set id = 3 where id = 8;` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：35 CHECK 约束](./35_CHECK_约束.md) | [下一篇：37 FOREIGN KEY 外键约束 →](./37_FOREIGN_KEY_外键约束.md)
