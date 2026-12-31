# 68 ALTER TABLE RENAME

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：67 CREATE UNIQUE INDEX 唯一索引](./67_CREATE_UNIQUE_INDEX_唯一索引.md) | [下一篇：69 ALTER TABLE ADD / DROP COLUMN 增删列 →](./69_ALTER_TABLE_ADD_DROP_COLUMN_增删列.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 6 章 · 表管理、数据写入和诊断 |
| 补丁编号与难度 | `42.patch` （中频 · 中） |
| SQL 写法 | `ALTER TABLE ... RENAME TO ...` |
| 验收记录 | 9 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：物理文件名、目录名及日志中的表名要一致。
- **代码变更**：在目录锁内处理表名变更，保持记录和索引可访问。
- **实现范围**：命令在独立事务中执行。专项验证覆盖执行完成后的重启。

## 代码文件修改顺序

1. `src/rmdb.cpp`。将改名限制在隐式事务，并获取目录排他锁以协调其他表操作。
2. `src/parser/lex.l`。识别 `ALTER` 和 `RENAME`，供表改名语法使用。
3. `src/parser/yacc.y`。解析旧表名和新表名，并生成独立的改名语法树节点。
4. `src/parser/ast.h`。定义改名节点，成对保存源名称与目标名称。
5. `src/optimizer/plan.h`。新增表改名的计划标记，以便 DDL 执行入口分派。
6. `src/optimizer/planner.cpp`。把旧名和新名装入改名 DDL 计划。
7. `src/execution/execution_manager.cpp`。处理改名计划标记，调用系统管理层更新表。
8. `src/system/sm_manager.h`。声明表改名接口，提供旧名、新名和事务上下文。
9. `src/system/sm_manager.cpp`。校验名称冲突并更新记录文件、索引文件和表目录，保持改名后的访问与恢复信息一致。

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
+"RENAME" { return RENAME; }
+"TO" { return TO; /* 指定操作对象是表。 */ }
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
+%token ALTER RENAME TO
 // 声明双字符比较符、输入状态以及其余关键字。
 %token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT
 
@@ -150,6 +151,8 @@
         // $3 是新表名，$5 是括号内的字段列表。
         $$ = std::make_shared<CreateTable>($3, $5);
     }
+    |   ALTER TABLE tbName RENAME TO tbName { $$ = std::make_shared<RenameTable>($3, $6);
+    }
     |   DROP TABLE tbName
     {
         // 记录待删除的表。
```

### `src/parser/ast.h`

```diff
diff --git a/src/parser/ast.h b/src/parser/ast.h
--- a/src/parser/ast.h
+++ b/src/parser/ast.h
@@ -121,6 +121,11 @@
             tab_name(std::move(tab_name_)), fields(std::move(fields_)) {}
 };
 
+struct RenameTable : public TreeNode {
+    std::string from, to;
+    RenameTable(std::string f, std::string t) : from(std::move(f)), to(std::move(t)) {}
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
@@ -99,6 +99,7 @@
 
     // 删除指定表的记录文件和索引文件，并更新数据库元数据。
     void drop_table(const std::string& tab_name, Context* context);
+    void rename_table(const std::string& from, const std::string& to, Context* context);
 
     // 按 col_names 给定的列顺序为指定表创建索引。当前实现待补充。
     void create_index(const std::string& tab_name, const std::vector<std::string>& col_names, Context* context);
```

### `src/system/sm_manager.cpp`

```diff
diff --git a/src/system/sm_manager.cpp b/src/system/sm_manager.cpp
--- a/src/system/sm_manager.cpp
+++ b/src/system/sm_manager.cpp
@@ -625,3 +625,38 @@
     // 2. 调用已经实现的删除索引函数
     drop_index(tab_name, col_names, context);
 }
+
+void SmManager::rename_table(const std::string& from, const std::string& to, Context* context) {
+    if (db_.is_table(to)) throw TableExistsError(to);
+    auto table = db_.get_table(from);
+    std::vector<std::pair<std::string, std::string>> paths{{from, to}};
+    for (const auto& idx : table.indexes)
+        paths.emplace_back(ix_manager_->get_index_name(from, idx.cols), ix_manager_->get_index_name(to, idx.cols));
+    for (const auto& [o, n] : paths) if (disk_manager_->is_file(n)) throw FileExistsError(n);
+    context->log_mgr_->flush_log_to_disk();
+    fhs_.at(from)->rebuild_free_list();
+    if (::fdatasync(fhs_.at(from)->fd()) != 0) throw UnixError();
+    for (size_t i = 1; i < paths.size(); ++i) {
+        auto& h = ihs_.at(paths[i].first);
+        ix_manager_->flush_index(h.get());
+        if (::fdatasync(h->fd()) != 0) throw UnixError();
+    }
+    context->log_mgr_->log_reset_table(to);
+    rm_manager_->close_file(fhs_.at(from).get()); fhs_.erase(from);
+    for (size_t i = 1; i < paths.size(); ++i) { ix_manager_->close_index(ihs_.at(paths[i].first).get()); ihs_.erase(paths[i].first); }
+    auto reopen = [&](const std::string& name, const TabMeta& m) {
+        fhs_.emplace(name, rm_manager_->open_file(name));
+        for (const auto& idx : m.indexes) ihs_.emplace(ix_manager_->get_index_name(name, idx.cols), ix_manager_->open_index(name, idx.cols));
+    };
+    for (size_t moved = 0; moved < paths.size(); ++moved) {
+        if (::rename(paths[moved].first.c_str(), paths[moved].second.c_str()) != 0) {
+            while (moved > 0) { --moved; ::rename(paths[moved].second.c_str(), paths[moved].first.c_str()); }
+            reopen(from, table); throw RMDBError("Cannot rename table files");
+        }
+    }
+    table.name = to;
+    for (auto& c : table.cols) c.tab_name = to;
+    for (auto& idx : table.indexes) { idx.tab_name = to; for (auto& c : idx.cols) c.tab_name = to; }
+    reopen(to, table); db_.tabs_.erase(from); db_.tabs_.emplace(to, std::move(table));
+    flush_meta();
+}
```

### `src/optimizer/plan.h`

```diff
diff --git a/src/optimizer/plan.h b/src/optimizer/plan.h
--- a/src/optimizer/plan.h
+++ b/src/optimizer/plan.h
@@ -29,6 +29,7 @@
     T_DescTable,
     T_CreateTable,
     T_DropTable,
+    T_RenameTable,
     T_CreateIndex,
     T_DropIndex,
     T_Insert,
```

### `src/optimizer/planner.cpp`

```diff
diff --git a/src/optimizer/planner.cpp b/src/optimizer/planner.cpp
--- a/src/optimizer/planner.cpp
+++ b/src/optimizer/planner.cpp
@@ -360,6 +360,8 @@
         }
         plannerRoot = std::make_shared<DDLPlan>(T_CreateTable, x->tab_name, std::vector<std::string>(), col_defs);
 
+    } else if (auto x = std::dynamic_pointer_cast<ast::RenameTable>(query->parse)) {
+        plannerRoot = std::make_shared<DDLPlan>(T_RenameTable, x->from, std::vector<std::string>{x->to}, std::vector<ColDef>{});
     } else if (auto x = std::dynamic_pointer_cast<ast::DropTable>(query->parse)) {
         // DROP TABLE：直接打包成删表计划
         plannerRoot = std::make_shared<DDLPlan>(T_DropTable, x->tab_name, std::vector<std::string>(), std::vector<ColDef>());
```

### `src/execution/execution_manager.cpp`

```diff
diff --git a/src/execution/execution_manager.cpp b/src/execution/execution_manager.cpp
--- a/src/execution/execution_manager.cpp
+++ b/src/execution/execution_manager.cpp
@@ -55,6 +55,8 @@
                 sm_manager_->create_table(x->tab_name_, x->cols_, context);
                 break;
             }
+            case T_RenameTable:
+                sm_manager_->rename_table(x->tab_name_, x->tab_col_names_.at(0), context); break;
             case T_DropTable:
             {
                 sm_manager_->drop_table(x->tab_name_, context);
```

### `src/rmdb.cpp`

```diff
diff --git a/src/rmdb.cpp b/src/rmdb.cpp
--- a/src/rmdb.cpp
+++ b/src/rmdb.cpp
@@ -94,6 +94,10 @@
         return;
     }
 
+    if (dynamic_cast<const ast::RenameTable*>(&statement)) {
+        if (txn->get_txn_mode()) throw RMDBError("RENAME requires an implicit transaction");
+        lock_manager->lock_exclusive_on_table(txn, catalog_fd); return;
+    }
     if (dynamic_cast<const ast::CreateTable*>(&statement) || dynamic_cast<const ast::DropTable*>(&statement) ||
         dynamic_cast<const ast::CreateIndex*>(&statement) || dynamic_cast<const ast::DropIndex*>(&statement)) {
         lock_manager->lock_exclusive_on_table(txn, catalog_fd);
```

## SQL 验证示例与输出

### 阶段 1：重命名表及索引

```sql
create table t(id int, b bigint, x float, s char(8));
insert into t values(1, 3000000000, 1.0, 'abc');
insert into t values(3, -3000000001, 3.0, 'a_c');
insert into t values(5, 0, 3.0, 'zz');
create index t(id);
alter table t rename to renamed;
select s from renamed where id = 3;
select * from t;
```

**结果核对（output.txt 增量）**

```text
--- 第 7 条 ---
| s |
| a_c |
--- 第 8 条 ---
failure
```

> **阶段说明**：正常停止（SIGINT）并刷盘退出，使用同一数据库目录重启 RMDB 后继续执行下一阶段。

### 阶段 2：重启后验证元数据与索引

```sql
select id from renamed where id >= 3 order by id;
```

**结果核对（output.txt 增量）**

```text
--- 第 1 条 ---
| id |
| 3 |
| 5 |
```

> **预期失败**：以上 `select * from t;` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：67 CREATE UNIQUE INDEX 唯一索引](./67_CREATE_UNIQUE_INDEX_唯一索引.md) | [下一篇：69 ALTER TABLE ADD / DROP COLUMN 增删列 →](./69_ALTER_TABLE_ADD_DROP_COLUMN_增删列.md)
