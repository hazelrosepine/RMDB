# 69 ALTER TABLE ADD / DROP COLUMN 增删列

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：68 ALTER TABLE RENAME](./68_ALTER_TABLE_RENAME.md) | [下一篇：70 CREATE / DROP VIEW →](./70_CREATE_DROP_VIEW.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 6 章 · 表管理、数据写入和诊断 |
| 补丁编号与难度 | `63.patch` （中频 · 中） |
| SQL 写法 | `ALTER TABLE t ADD/DROP COLUMN c` |
| 同构变体 | ALTER TABLE RENAME |
| 验收记录 | 11 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：模式演进考题常要求动态增删表列并同步重写既有定长记录文件。
- **代码变更**：在 SmManager 实现 alter_add_column / alter_drop_column，重建记录文件、重算偏移、重建索引并刷新 db.meta。
- **实现范围**：已独立于基线实现并验收（禁止删除唯一列或索引列）。

## 代码文件修改顺序

1. `src/parser/lex.l`。在词法分析中识别新增关键字或操作符记号。
2. `src/parser/yacc.y`。在语法规则中接纳新语句或子句并构造 AST 节点。
3. `src/parser/ast.h`。扩充语法树节点、枚举或语义值字段。
4. `src/system/sm_manager.h`。声明新增的系统管理接口或内存状态。
5. `src/system/sm_manager.cpp`。实现建表、删表、索引、元数据或 DDL 管理逻辑。
6. `src/optimizer/plan.h`。新增计划节点标签与 Plan 子类。
7. `src/optimizer/planner.cpp`。将 Query 转化为对应的扫描、过滤、连接、排序或 DDL 计划。
8. `src/execution/execution_manager.cpp`。分派新增 DDL/工具命令或调整结果输出。
9. `src/rmdb.cpp`。调整表锁范围或请求级执行流程。

## 完整代码 Diff

### `src/parser/lex.l`

```diff
diff --git a/src/parser/lex.l b/src/parser/lex.l
--- a/src/parser/lex.l
+++ b/src/parser/lex.l
@@ -83,7 +83,10 @@
 "ROLLBACK" { return TXN_ROLLBACK; /* 回滚事务。 */ }
 "TABLES" { return TABLES; /* 配合 SHOW 列出表。 */ }
 "CREATE" { return CREATE; /* 创建表或索引。 */ }
-"TABLE" { return TABLE; /* 指定操作对象是表。 */ }
+"TABLE" { return TABLE; }
+"ALTER" { return ALTER; }
+"ADD" { return ADD; }
+"COLUMN" { return COLUMN; /* 指定操作对象是表。 */ }
 "DROP" { return DROP; /* 删除表或索引。 */ }
 "DESC" { return DESC; /* 查看表结构，或在 ORDER BY 中表示降序。 */ }
 "INSERT" { return INSERT; /* 插入记录。 */ }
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
+%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT ALTER ADD COLUMN
 
 // 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。
 %token <sv_str> IDENTIFIER VALUE_STRING
@@ -155,6 +155,14 @@
         // 记录待删除的表。
         $$ = std::make_shared<DropTable>($3);
     }
+    |   ALTER TABLE tbName ADD opt_column colName type
+    {
+        $$ = std::make_shared<AlterAddCol>($3, std::make_shared<ColDef>($6, $7));
+    }
+    |   ALTER TABLE tbName DROP opt_column colName
+    {
+        $$ = std::make_shared<AlterDropCol>($3, $6);
+    }
     |   DESC tbName
     {
         // 记录要查看结构的表。
@@ -500,6 +508,7 @@
         $$ = std::make_shared<OrderBy>($1, $2);
     }
     ;   
+opt_column: %empty | COLUMN ;
 
 /* 识别升序、降序或省略方向，计划器把省略方向当作升序。 */
 opt_asc_desc:
```

### `src/parser/ast.h`

```diff
diff --git a/src/parser/ast.h b/src/parser/ast.h
--- a/src/parser/ast.h
+++ b/src/parser/ast.h
@@ -121,6 +121,18 @@
             tab_name(std::move(tab_name_)), fields(std::move(fields_)) {}
 };
 
+struct AlterAddCol : public TreeNode {
+    std::string tab_name;
+    std::shared_ptr<ColDef> col;
+    AlterAddCol(std::string t, std::shared_ptr<ColDef> c) : tab_name(std::move(t)), col(std::move(c)) {}
+};
+
+struct AlterDropCol : public TreeNode {
+    std::string tab_name;
+    std::string col_name;
+    AlterDropCol(std::string t, std::string c) : tab_name(std::move(t)), col_name(std::move(c)) {}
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
@@ -99,6 +99,8 @@
 
     // 删除指定表的记录文件和索引文件，并更新数据库元数据。
     void drop_table(const std::string& tab_name, Context* context);
+    void alter_add_column(const std::string& tab_name, const ColDef& col_def, Context* context);
+    void alter_drop_column(const std::string& tab_name, const std::string& col_name, Context* context);
 
     // 按 col_names 给定的列顺序为指定表创建索引。当前实现待补充。
     void create_index(const std::string& tab_name, const std::vector<std::string>& col_names, Context* context);
```

### `src/system/sm_manager.cpp`

```diff
diff --git a/src/system/sm_manager.cpp b/src/system/sm_manager.cpp
--- a/src/system/sm_manager.cpp
+++ b/src/system/sm_manager.cpp
@@ -304,6 +304,98 @@
  * @param {string&} tab_name 表的名称
  * @param {Context*} context
  */
+void SmManager::alter_add_column(const std::string& tab_name, const ColDef& col_def, Context* context) {
+    TabMeta& tab = db_.get_table(tab_name);
+    if (tab.is_col(col_def.name)) {
+        throw InternalError("Column already exists: " + col_def.name);
+    }
+    auto* old_fh = fhs_.at(tab_name).get();
+    const int old_size = old_fh->get_file_hdr().record_size;
+    std::vector<std::unique_ptr<RmRecord>> rows;
+    for (RmScan scan(old_fh); !scan.is_end(); scan.next()) {
+        rows.push_back(old_fh->get_record(scan.rid(), context));
+    }
+    if (!buffer_pool_manager_->delete_file_pages(old_fh->GetFd())) {
+        throw InternalError("Cannot alter table with pinned pages: " + tab_name);
+    }
+    rm_manager_->close_file(old_fh);
+    fhs_.erase(tab_name);
+    rm_manager_->destroy_file(tab_name);
+
+    const int new_size = old_size + col_def.len;
+    ColMeta new_col{tab_name, col_def.name, col_def.type, col_def.len, old_size, false};
+    tab.cols.push_back(new_col);
+    rm_manager_->create_file(tab_name, new_size);
+    auto new_fh = rm_manager_->open_file(tab_name);
+    for (const auto& r : rows) {
+        RmRecord nr(new_size);
+        std::memset(nr.data, 0, new_size);
+        std::memcpy(nr.data, r->data, old_size);
+        new_fh->insert_record(nr.data, nullptr);
+    }
+    fhs_.emplace(tab_name, std::move(new_fh));
+    rebuild_indexes(tab_name);
+    flush_meta();
+}
+
+void SmManager::alter_drop_column(const std::string& tab_name, const std::string& col_name, Context* context) {
+    TabMeta& tab = db_.get_table(tab_name);
+    if (!tab.is_col(col_name)) {
+        throw ColumnNotFoundError(col_name);
+    }
+    if (tab.cols.size() <= 1) {
+        throw InternalError("Cannot drop the only column in table: " + tab_name);
+    }
+    for (const auto& idx : tab.indexes) {
+        for (const auto& ic : idx.cols) {
+            if (ic.name == col_name) {
+                throw InternalError("Cannot drop indexed column: " + col_name);
+            }
+        }
+    }
+    auto drop_it = tab.get_col(col_name);
+    const ColMeta dropped = *drop_it;
+    auto* old_fh = fhs_.at(tab_name).get();
+    std::vector<std::unique_ptr<RmRecord>> rows;
+    for (RmScan scan(old_fh); !scan.is_end(); scan.next()) {
+        rows.push_back(old_fh->get_record(scan.rid(), context));
+    }
+    if (!buffer_pool_manager_->delete_file_pages(old_fh->GetFd())) {
+        throw InternalError("Cannot alter table with pinned pages: " + tab_name);
+    }
+    rm_manager_->close_file(old_fh);
+    fhs_.erase(tab_name);
+    rm_manager_->destroy_file(tab_name);
+
+    std::vector<ColMeta> old_cols = tab.cols;
+    tab.cols.erase(drop_it);
+    int new_off = 0;
+    for (auto& c : tab.cols) {
+        c.offset = new_off;
+        new_off += c.len;
+    }
+    for (auto& idx : tab.indexes) {
+        for (auto& ic : idx.cols) {
+            ic.offset = tab.get_col(ic.name)->offset;
+        }
+    }
+    rm_manager_->create_file(tab_name, new_off);
+    auto new_fh = rm_manager_->open_file(tab_name);
+    for (const auto& r : rows) {
+        RmRecord nr(new_off);
+        std::memset(nr.data, 0, new_off);
+        for (const auto& nc : tab.cols) {
+            auto oit = std::find_if(old_cols.begin(), old_cols.end(),
+                                    [&](const ColMeta& c) { return c.name == nc.name; });
+            std::memcpy(nr.data + nc.offset, r->data + oit->offset, nc.len);
+        }
+        new_fh->insert_record(nr.data, nullptr);
+    }
+    fhs_.emplace(tab_name, std::move(new_fh));
+    rebuild_indexes(tab_name);
+    flush_meta();
+}
+
 void SmManager::drop_table(const std::string& tab_name, Context* /*context*/) {
     TabMeta &tab = db_.get_table(tab_name);
     const std::string table_name = tab.name;
```

### `src/optimizer/plan.h`

```diff
diff --git a/src/optimizer/plan.h b/src/optimizer/plan.h
--- a/src/optimizer/plan.h
+++ b/src/optimizer/plan.h
@@ -31,6 +31,8 @@
     T_DropTable,
     T_CreateIndex,
     T_DropIndex,
+    T_AlterAddCol,
+    T_AlterDropCol,
     T_Insert,
     T_Update,
     T_Delete,
```

### `src/optimizer/planner.cpp`

```diff
diff --git a/src/optimizer/planner.cpp b/src/optimizer/planner.cpp
--- a/src/optimizer/planner.cpp
+++ b/src/optimizer/planner.cpp
@@ -368,6 +368,11 @@
         // CREATE INDEX：打包成建索引计划（传入表名和索引列列表）
         plannerRoot = std::make_shared<DDLPlan>(T_CreateIndex, x->tab_name, x->col_names, std::vector<ColDef>());
 
+    } else if (auto x = std::dynamic_pointer_cast<ast::AlterAddCol>(query->parse)) {
+        ColDef cd{x->col->col_name, interp_sv_type(x->col->type_len->type), x->col->type_len->len};
+        plannerRoot = std::make_shared<DDLPlan>(T_AlterAddCol, x->tab_name, std::vector<std::string>(), std::vector<ColDef>{cd});
+    } else if (auto x = std::dynamic_pointer_cast<ast::AlterDropCol>(query->parse)) {
+        plannerRoot = std::make_shared<DDLPlan>(T_AlterDropCol, x->tab_name, std::vector<std::string>{x->col_name}, std::vector<ColDef>());
     } else if (auto x = std::dynamic_pointer_cast<ast::DropIndex>(query->parse)) {
         // DROP INDEX：打包成删索引计划
         plannerRoot = std::make_shared<DDLPlan>(T_DropIndex, x->tab_name, x->col_names, std::vector<ColDef>());
```

### `src/execution/execution_manager.cpp`

```diff
diff --git a/src/execution/execution_manager.cpp b/src/execution/execution_manager.cpp
--- a/src/execution/execution_manager.cpp
+++ b/src/execution/execution_manager.cpp
@@ -70,6 +70,16 @@
                 sm_manager_->drop_index(x->tab_name_, x->tab_col_names_, context);
                 break;
             }
+            case T_AlterAddCol:
+            {
+                sm_manager_->alter_add_column(x->tab_name_, x->cols_.at(0), context);
+                break;
+            }
+            case T_AlterDropCol:
+            {
+                sm_manager_->alter_drop_column(x->tab_name_, x->tab_col_names_.at(0), context);
+                break;
+            }
             default:
                 throw InternalError("Unexpected field type");
                 break;
```

### `src/rmdb.cpp`

```diff
diff --git a/src/rmdb.cpp b/src/rmdb.cpp
--- a/src/rmdb.cpp
+++ b/src/rmdb.cpp
@@ -95,7 +95,8 @@
     }
 
     if (dynamic_cast<const ast::CreateTable*>(&statement) || dynamic_cast<const ast::DropTable*>(&statement) ||
-        dynamic_cast<const ast::CreateIndex*>(&statement) || dynamic_cast<const ast::DropIndex*>(&statement)) {
+        dynamic_cast<const ast::CreateIndex*>(&statement) || dynamic_cast<const ast::DropIndex*>(&statement) ||
+        dynamic_cast<const ast::AlterAddCol*>(&statement) || dynamic_cast<const ast::AlterDropCol*>(&statement)) {
         lock_manager->lock_exclusive_on_table(txn, catalog_fd);
         return;
     }
```

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table t(id int, a int);
insert into t values(1, 10);
insert into t values(2, 20);
alter table t add column b int;
select id, a, b from t order by id;
update t set b = 99 where id = 2;
insert into t values(3, 30, 300);
alter table t add column a int;
alter table t drop column a;
select id, b from t order by id;
alter table t drop column missing;
```

**结果核对（output.txt 增量）**

```text
--- 第 5 条 ---
| id | a | b |
| 1 | 10 | 0 |
| 2 | 20 | 0 |
--- 第 8 条 ---
failure
--- 第 10 条 ---
| id | b |
| 1 | 0 |
| 2 | 99 |
| 3 | 300 |
--- 第 11 条 ---
failure
```

> **预期失败**：以上 `alter table t add column a int;`、`alter table t drop column missing;` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：68 ALTER TABLE RENAME](./68_ALTER_TABLE_RENAME.md) | [下一篇：70 CREATE / DROP VIEW →](./70_CREATE_DROP_VIEW.md)
