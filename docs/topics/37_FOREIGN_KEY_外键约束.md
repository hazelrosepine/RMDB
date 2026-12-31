# 37 FOREIGN KEY 外键约束

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：36 AUTO_INCREMENT 自增列](./36_AUTO_INCREMENT_自增列.md) | [下一篇：38 TINYINT 与 SMALLINT 短整型 →](./38_TINYINT_与_SMALLINT_短整型.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 3 章 · 数据类型和约束 |
| 补丁编号与难度 | `60.patch` （中频 · 难） |
| SQL 写法 | `FOREIGN KEY (c) REFERENCES p(k)` |
| 同构变体 | PRIMARY KEY / CHECK |
| 验收记录 | 14 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：参照完整性要求子表写入时校验父键存在，父表删除/改键/删表时阻止破坏引用。
- **代码变更**：在 TabMeta 持久化 ForeignKeyMeta 列表，在 INSERT/UPDATE/DELETE 与 DROP TABLE 路径执行扫描校验。
- **实现范围**：已独立于基线实现并验收（支持列级与表级声明）。

## 代码文件修改顺序

1. `src/parser/lex.l`。在词法分析中识别新增关键字或操作符记号。
2. `src/parser/yacc.y`。在语法规则中接纳新语句或子句并构造 AST 节点。
3. `src/parser/ast.h`。扩充语法树节点、枚举或语义值字段。
4. `src/system/sm_meta.h`。扩充元数据字段及其 db.meta 序列化逻辑。
5. `src/system/sm_manager.h`。声明新增的系统管理接口或内存状态。
6. `src/system/sm_manager.cpp`。实现建表、删表、索引、元数据或 DDL 管理逻辑。
7. `src/optimizer/plan.h`。新增计划节点标签与 Plan 子类。
8. `src/optimizer/planner.cpp`。将 Query 转化为对应的扫描、过滤、连接、排序或 DDL 计划。
9. `src/execution/executor_insert.h`。在插入路径执行值编码、空值或约束检查。
10. `src/execution/executor_update.h`。在更新路径执行值写入、空值或约束检查。
11. `src/execution/executor_delete.h`。在删除路径执行级联/约束检查。
12. `src/execution/execution_manager.cpp`。分派新增 DDL/工具命令或调整结果输出。

## 完整代码 Diff

### `src/parser/lex.l`

```diff
diff --git a/src/parser/lex.l b/src/parser/lex.l
--- a/src/parser/lex.l
+++ b/src/parser/lex.l
@@ -107,6 +107,9 @@
 "CHAR" { return CHAR; /* 指定长度的字符列类型。 */ }
 "FLOAT" { return FLOAT; /* 浮点列类型。 */ }
 "INDEX" { return INDEX; /* 指定操作对象是索引。 */ }
+"FOREIGN" { return FOREIGN; }
+"KEY" { return KEY; }
+"REFERENCES" { return REFERENCES; }
 "AND" { return AND; /* 连接多个比较条件。 */ }
 "JOIN" {return JOIN; /* 引入另一张参与查询的表。 */}
 "EXIT" { return EXIT; /* 退出命令。 */ }
```

### `src/parser/yacc.y`

```diff
diff --git a/src/parser/yacc.y b/src/parser/yacc.y
--- a/src/parser/yacc.y
+++ b/src/parser/yacc.y
@@ -33,7 +33,7 @@
 %token SHOW TABLES CREATE TABLE DROP DESC INSERT INTO VALUES DELETE FROM ASC ORDER BY
 WHERE UPDATE SET SELECT INT CHAR FLOAT INDEX AND JOIN EXIT HELP TXN_BEGIN TXN_COMMIT TXN_ABORT TXN_ROLLBACK ORDER_BY
 // 声明双字符比较符、输入状态以及其余关键字。
-%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT
+%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT FOREIGN KEY REFERENCES
 
 // 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。
 %token <sv_str> IDENTIFIER VALUE_STRING
@@ -264,6 +264,14 @@
     {
         $$ = std::make_shared<ColDef>($1, $2);
     }
+    |   colName type REFERENCES tbName '(' colName ')'
+    {
+        $$ = std::make_shared<ColDef>($1, $2, $4, $6);
+    }
+    |   FOREIGN KEY '(' colName ')' REFERENCES tbName '(' colName ')'
+    {
+        $$ = std::make_shared<ForeignKeyDef>($4, $7, $9);
+    }
     ;
 
 /* 把列类型和存储长度组装为 TypeLen。CHAR 使用用户给出的长度。 */
```

### `src/parser/ast.h`

```diff
diff --git a/src/parser/ast.h b/src/parser/ast.h
--- a/src/parser/ast.h
+++ b/src/parser/ast.h
@@ -105,10 +105,23 @@
 struct ColDef : public Field {
     std::string col_name;  // 新列的名称。
     std::shared_ptr<TypeLen> type_len;  // 列的数据类型及存储长度。
+    std::string ref_tab;
+    std::string ref_col;
 
     // 保存列名及其类型定义，供建表节点使用。
-    ColDef(std::string col_name_, std::shared_ptr<TypeLen> type_len_) :
-            col_name(std::move(col_name_)), type_len(std::move(type_len_)) {}
+    ColDef(std::string col_name_, std::shared_ptr<TypeLen> type_len_,
+           std::string ref_tab_ = {}, std::string ref_col_ = {}) :
+            col_name(std::move(col_name_)), type_len(std::move(type_len_)),
+            ref_tab(std::move(ref_tab_)), ref_col(std::move(ref_col_)) {}
+};
+
+struct ForeignKeyDef : public Field {
+    std::string col_name;
+    std::string ref_tab;
+    std::string ref_col;
+
+    ForeignKeyDef(std::string col_name_, std::string ref_tab_, std::string ref_col_) :
+            col_name(std::move(col_name_)), ref_tab(std::move(ref_tab_)), ref_col(std::move(ref_col_)) {}
 };
 
 // CREATE TABLE 语句节点。
```

### `src/system/sm_meta.h`

```diff
diff --git a/src/system/sm_meta.h b/src/system/sm_meta.h
--- a/src/system/sm_meta.h
+++ b/src/system/sm_meta.h
@@ -77,11 +77,26 @@
     }
 };
 
+/* 外键元数据 */
+struct ForeignKeyMeta {
+    std::string col_name;
+    std::string ref_tab;
+    std::string ref_col;
+
+    friend std::ostream &operator<<(std::ostream &os, const ForeignKeyMeta &fk) {
+        return os << fk.col_name << ' ' << fk.ref_tab << ' ' << fk.ref_col;
+    }
+    friend std::istream &operator>>(std::istream &is, ForeignKeyMeta &fk) {
+        return is >> fk.col_name >> fk.ref_tab >> fk.ref_col;
+    }
+};
+
 /* 表元数据 */
 struct TabMeta {
     std::string name;                   // 表名称
     std::vector<ColMeta> cols;          // 表包含的字段
     std::vector<IndexMeta> indexes;     // 表上建立的索引
+    std::vector<ForeignKeyMeta> foreign_keys;
 
     // 构造一个尚未填充表名和列定义的表元数据对象。
     TabMeta(){}
@@ -147,6 +162,10 @@
         for (auto &index : tab.indexes) {
             os << index << "\n";
         }
+        os << tab.foreign_keys.size() << "\n";
+        for (auto &fk : tab.foreign_keys) {
+            os << fk << "\n";
+        }
         return os;
     }
 
@@ -174,6 +193,15 @@
             }
             tab.indexes.push_back(index);
         }
+        if (is >> n) {
+            for (size_t i = 0; i < n; ++i) {
+                ForeignKeyMeta fk;
+                if (!(is >> fk)) {
+                    return is;
+                }
+                tab.foreign_keys.push_back(fk);
+            }
+        }
         return is;
     }
 };
@@ -199,6 +227,8 @@
     }
 
     /* 获取指定名称表的元数据 */
+    const std::map<std::string, TabMeta> &all_tables() const { return tabs_; }
+
     TabMeta &get_table(const std::string &tab_name) {
         auto pos = tabs_.find(tab_name);
         if (pos == tabs_.end()) {
```

### `src/system/sm_manager.h`

```diff
diff --git a/src/system/sm_manager.h b/src/system/sm_manager.h
--- a/src/system/sm_manager.h
+++ b/src/system/sm_manager.h
@@ -94,8 +94,13 @@
     // 通过 context 输出指定表的字段名、类型和索引标记。
     void desc_table(const std::string& tab_name, Context* context);
 
+    void check_foreign_keys_on_write(const TabMeta& table, const char* record, Context* context);
+    void check_foreign_keys_on_parent_change(const std::string& parent_tab, const char* old_record,
+                                             const char* new_record, Context* context);
+
     // 根据列定义计算每列的偏移量，创建并打开记录文件，然后保存表元数据。
-    void create_table(const std::string& tab_name, const std::vector<ColDef>& col_defs, Context* context);
+    void create_table(const std::string& tab_name, const std::vector<ColDef>& col_defs, Context* context,
+                      const std::vector<ForeignKeyMeta>& fks = {});
 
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
+                             const std::vector<ForeignKeyMeta>& fks) {
     if (db_.is_table(tab_name)) {
         throw TableExistsError(tab_name);
     }
@@ -286,6 +287,16 @@
         curr_offset += col_def.len;
         tab.cols.push_back(col);
     }
+    // 校验外键引用的子列、父表、父列及类型匹配
+    for (const auto& fk : fks) {
+        auto child_col = tab.get_col(fk.col_name);
+        auto& parent_tab = db_.get_table(fk.ref_tab);
+        auto parent_col = parent_tab.get_col(fk.ref_col);
+        if (child_col->type != parent_col->type || child_col->len != parent_col->len) {
+            throw IncompatibleTypeError(coltype2str(child_col->type), coltype2str(parent_col->type));
+        }
+        tab.foreign_keys.push_back(fk);
+    }
     // Create & open record file
     int record_size = curr_offset;  // record_size就是col meta所占的大小（表的元数据也是以记录的形式进行存储的）
     if (context != nullptr && context->log_mgr_ != nullptr) {
@@ -304,8 +315,63 @@
  * @param {string&} tab_name 表的名称
  * @param {Context*} context
  */
+void SmManager::check_foreign_keys_on_write(const TabMeta& table, const char* record, Context* context) {
+    for (const auto& fk : table.foreign_keys) {
+        const auto child_col = std::find_if(table.cols.begin(), table.cols.end(),
+                                            [&](const ColMeta& c) { return c.name == fk.col_name; });
+        auto& parent_tab = db_.get_table(fk.ref_tab);
+        auto parent_col = parent_tab.get_col(fk.ref_col);
+        auto* parent_fh = fhs_.at(fk.ref_tab).get();
+        bool found = false;
+        for (RmScan scan(parent_fh); !scan.is_end(); scan.next()) {
+            auto prec = parent_fh->get_record(scan.rid(), context);
+            if (ix_compare(record + child_col->offset, prec->data + parent_col->offset,
+                           child_col->type, child_col->len) == 0) {
+                found = true;
+                break;
+            }
+        }
+        if (!found) {
+            throw InternalError("Foreign key constraint violation: " + table.name + "." + fk.col_name);
+        }
+    }
+}
+
+void SmManager::check_foreign_keys_on_parent_change(const std::string& parent_tab, const char* old_record,
+                                                     const char* new_record, Context* context) {
+    auto& ptab = db_.get_table(parent_tab);
+    for (const auto& [child_name, child_tab] : db_.all_tables()) {
+        if (child_name == parent_tab) continue;
+        for (const auto& fk : child_tab.foreign_keys) {
+            if (fk.ref_tab != parent_tab) continue;
+            auto pcol = ptab.get_col(fk.ref_col);
+            if (new_record != nullptr &&
+                ix_compare(old_record + pcol->offset, new_record + pcol->offset, pcol->type, pcol->len) == 0) {
+                continue;
+            }
+            auto ccol = std::find_if(child_tab.cols.begin(), child_tab.cols.end(),
+                                     [&](const ColMeta& c) { return c.name == fk.col_name; });
+            auto* child_fh = fhs_.at(child_name).get();
+            for (RmScan scan(child_fh); !scan.is_end(); scan.next()) {
+                auto crec = child_fh->get_record(scan.rid(), context);
+                if (ix_compare(crec->data + ccol->offset, old_record + pcol->offset, pcol->type, pcol->len) == 0) {
+                    throw InternalError("Foreign key constraint violation: referenced by " + child_name + "." + fk.col_name);
+                }
+            }
+        }
+    }
+}
+
 void SmManager::drop_table(const std::string& tab_name, Context* /*context*/) {
     TabMeta &tab = db_.get_table(tab_name);
+    for (const auto& [other_name, other_tab] : db_.all_tables()) {
+        if (other_name == tab_name) continue;
+        for (const auto& fk : other_tab.foreign_keys) {
+            if (fk.ref_tab == tab_name) {
+                throw InternalError("Cannot drop table referenced by foreign key in " + other_name);
+            }
+        }
+    }
     const std::string table_name = tab.name;
     auto table_file = fhs_.find(table_name);
```

### `src/optimizer/plan.h`

```diff
diff --git a/src/optimizer/plan.h b/src/optimizer/plan.h
--- a/src/optimizer/plan.h
+++ b/src/optimizer/plan.h
@@ -197,6 +197,7 @@
         std::string tab_name_;
         std::vector<std::string> tab_col_names_;
         std::vector<ColDef> cols_;
+        std::vector<ForeignKeyMeta> fks_;
 };
 
 // help; show tables; desc tables; begin; abort; commit; rollback语句对应的plan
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
+        std::vector<ForeignKeyMeta> fks;
         for (auto &field : x->fields) {
             if (auto sv_col_def = std::dynamic_pointer_cast<ast::ColDef>(field)) {
-                ColDef col_def = {.name = sv_col_def->col_name,
-                                  .type = interp_sv_type(sv_col_def->type_len->type),
-                                  .len = sv_col_def->type_len->len};
+                ColDef col_def = { sv_col_def->col_name,
+                                   interp_sv_type(sv_col_def->type_len->type),
+                                   sv_col_def->type_len->len};
                 col_defs.push_back(col_def);
+                if (!sv_col_def->ref_tab.empty()) {
+                    fks.push_back({sv_col_def->col_name, sv_col_def->ref_tab, sv_col_def->ref_col});
+                }
+            } else if (auto sv_fk = std::dynamic_pointer_cast<ast::ForeignKeyDef>(field)) {
+                fks.push_back({sv_fk->col_name, sv_fk->ref_tab, sv_fk->ref_col});
             } else {
                 throw InternalError("Unexpected field type");
             }
         }
-        plannerRoot = std::make_shared<DDLPlan>(T_CreateTable, x->tab_name, std::vector<std::string>(), col_defs);
+        auto ddl = std::make_shared<DDLPlan>(T_CreateTable, x->tab_name, std::vector<std::string>(), col_defs);
+        ddl->fks_ = std::move(fks);
+        plannerRoot = ddl;
 
     } else if (auto x = std::dynamic_pointer_cast<ast::DropTable>(query->parse)) {
         // DROP TABLE：直接打包成删表计划
```

### `src/execution/executor_insert.h`

```diff
diff --git a/src/execution/executor_insert.h b/src/execution/executor_insert.h
--- a/src/execution/executor_insert.h
+++ b/src/execution/executor_insert.h
@@ -51,6 +51,7 @@
         Transaction* txn = context_ == nullptr ? nullptr : context_->txn_;
         LockManager* lock_mgr = context_ == nullptr ? nullptr : context_->lock_mgr_;
         LogManager* log_mgr = context_ == nullptr ? nullptr : context_->log_mgr_;
+        sm_manager_->check_foreign_keys_on_write(tab_, rec.data, context_);
         sm_manager_->check_index_keys(tab_, rec.data, nullptr, txn, lock_mgr);
         // insert_record 会获取行级 X 锁并在解除页固定前写入 WAL Insert 日志。
         rid_ = fh_->insert_record(rec.data, context_);
```

### `src/execution/executor_update.h`

```diff
diff --git a/src/execution/executor_update.h b/src/execution/executor_update.h
--- a/src/execution/executor_update.h
+++ b/src/execution/executor_update.h
@@ -71,6 +71,8 @@
                 const auto col = tab_.get_col(assignment.lhs.col_name);
                 std::memcpy(after.data + col->offset, assignment.rhs.raw->data, col->len);
             }
+            sm_manager_->check_foreign_keys_on_write(tab_, after.data, context_);
+            sm_manager_->check_foreign_keys_on_parent_change(tab_name_, before->data, after.data, context_);
             sm_manager_->check_index_keys(tab_, after.data, &rid, txn, lock_mgr);
             for (size_t i = 0; i < tab_.indexes.size(); ++i) {
                 if (!statement_keys[i].insert(SmManager::index_key(tab_.indexes[i], after.data)).second) {
```

### `src/execution/executor_delete.h`

```diff
diff --git a/src/execution/executor_delete.h b/src/execution/executor_delete.h
--- a/src/execution/executor_delete.h
+++ b/src/execution/executor_delete.h
@@ -48,6 +48,11 @@
             }
         }
         for (const auto& rid : rids_) {
+            if (!fh_->is_record(rid)) continue;
+            auto rec = fh_->get_record(rid, context_);
+            sm_manager_->check_foreign_keys_on_parent_change(tab_name_, rec->data, nullptr, context_);
+        }
+        for (const auto& rid : rids_) {
             if (!fh_->is_record(rid)) {
                 continue;
             }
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
+                sm_manager_->create_table(x->tab_name_, x->cols_, context, x->fks_);
                 break;
             }
             case T_DropTable:
```

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table p(id int, name char(8));
create table c(id int, pid int, foreign key (pid) references p(id));
insert into p values(1, 'd1');
insert into p values(2, 'd2');
insert into c values(10, 1);
insert into c values(11, 99);
update c set pid = 99 where id = 10;
delete from p where id = 1;
delete from p where id = 2;
update p set id = 3 where id = 1;
drop table p;
delete from c where id = 10;
delete from p where id = 1;
select id from p;
```

**结果核对（output.txt 增量）**

```text
--- 第 6 条 ---
failure
--- 第 7 条 ---
failure
--- 第 8 条 ---
failure
--- 第 10 条 ---
failure
--- 第 11 条 ---
failure
--- 第 14 条 ---
| id |
```

> **预期失败**：以上 `insert into c values(11, 99);`、`update c set pid = 99 where id = 10;`、`delete from p where id = 1;`、`update p set id = 3 where id = 1;` 等 5 条 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：36 AUTO_INCREMENT 自增列](./36_AUTO_INCREMENT_自增列.md) | [下一篇：38 TINYINT 与 SMALLINT 短整型 →](./38_TINYINT_与_SMALLINT_短整型.md)
