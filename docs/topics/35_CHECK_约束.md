# 35 CHECK 约束

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：34 DEFAULT 默认值](./34_DEFAULT_默认值.md) | [下一篇：36 AUTO_INCREMENT 自增列 →](./36_AUTO_INCREMENT_自增列.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 3 章 · 数据类型和约束 |
| 补丁编号与难度 | `34.patch` （高频 · 中） |
| SQL 写法 | `CHECK (col > ...)` |
| 同构变体 | 列级及表级 UNIQUE |
| 验收记录 | 7 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：行修改完成后可以复用已有的字段比较逻辑。
- **代码变更**：存储表级单列字面量比较，在 INSERT 和 UPDATE 写入之前验证。
- **实现范围**：用表级 CHECK 声明字段和字面量之间的单项比较。

## 代码文件修改顺序

1. `src/parser/lex.l`。识别 `CHECK`，供表级约束语法使用。
2. `src/parser/yacc.y`。将列、比较运算符和字面量规约为一条表级检查规则。
3. `src/parser/ast.h`。定义存放检查谓词的字段节点，使它可以随建表语法树传递。
4. `src/analyze/analyze.h`。在查询分析结果中保存已绑定的检查规则，供建表规划使用。
5. `src/analyze/analyze.cpp`。按建表列定义绑定检查谓词，校验引用列和右值类型并编码规则。
6. `src/optimizer/plan.h`。扩展 DDL 计划以携带已绑定的检查规则。
7. `src/optimizer/planner.cpp`。在组装建表计划时区分约束节点与物理列定义，并将规则附到计划。
8. `src/execution/execution_manager.cpp`。执行建表时把约束规则传给目录，使后续写入能取得它们。
9. `src/execution/executor_abstract.h`。从表元数据构造可执行条件，复用已有谓词比较来校验一整行。
10. `src/execution/executor_insert.h`。在写入记录前使用待插入的完整记录检查约束。
11. `src/execution/executor_update.h`。在写入更新结果前检查候选记录，使检查读取更新后的字段值。
12. `src/system/sm_meta.h`。定义可持久化的检查规则及其元数据读写格式，使约束在重启后仍有效。
13. `src/system/sm_manager.h`。扩展建表接口，以便接收语义分析生成的规则。
14. `src/system/sm_manager.cpp`。将规则存入新表的元数据，供持久化和后续写入检查。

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
+"CHECK" { return CHECK; /* 指定操作对象是表。 */ }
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
+%token CHECK
 // 声明双字符比较符、输入状态以及其余关键字。
 %token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT
 
@@ -264,6 +265,10 @@
     {
         $$ = std::make_shared<ColDef>($1, $2);
     }
+    |   CHECK '(' col op value ')'
+    {
+        $$ = std::make_shared<CheckDef>(std::make_shared<BinaryExpr>($3, $4, $5));
+    }
     ;
 
 /* 把列类型和存储长度组装为 TypeLen。CHAR 使用用户给出的长度。 */
```

### `src/parser/ast.h`

```diff
diff --git a/src/parser/ast.h b/src/parser/ast.h
--- a/src/parser/ast.h
+++ b/src/parser/ast.h
@@ -111,6 +111,12 @@
             col_name(std::move(col_name_)), type_len(std::move(type_len_)) {}
 };
 
+struct BinaryExpr;
+struct CheckDef : public Field {
+    std::shared_ptr<BinaryExpr> predicate;
+    explicit CheckDef(std::shared_ptr<BinaryExpr> p) : predicate(std::move(p)) {}
+};
+
 // CREATE TABLE 语句节点。
 struct CreateTable : public TreeNode {
     std::string tab_name;  // 要创建的表名。
```

### `src/system/sm_meta.h`

```diff
diff --git a/src/system/sm_meta.h b/src/system/sm_meta.h
--- a/src/system/sm_meta.h
+++ b/src/system/sm_meta.h
@@ -19,6 +19,13 @@
 #include "errors.h"
 #include "sm_defs.h"
 
+struct CheckRule {
+    std::string column;
+    int op;
+    ColType right_type;
+    std::string right;
+};
+
 /* 字段元数据 */
 struct ColMeta {
     std::string tab_name;   // 字段所属表名称
@@ -82,6 +89,7 @@
     std::string name;                   // 表名称
     std::vector<ColMeta> cols;          // 表包含的字段
     std::vector<IndexMeta> indexes;     // 表上建立的索引
+    std::vector<CheckRule> checks;
 
     // 构造一个尚未填充表名和列定义的表元数据对象。
     TabMeta(){}
@@ -147,6 +155,12 @@
         for (auto &index : tab.indexes) {
             os << index << "\n";
         }
+        os << "CHECKS " << tab.checks.size() << "\n";
+        for (const auto& r : tab.checks) {
+            os << r.column << " " << r.op << " " << static_cast<int>(r.right_type) << " " << r.right.size();
+            for (unsigned char b : r.right) os << " " << static_cast<int>(b);
+            os << "\n";
+        }
         return os;
     }
 
@@ -174,6 +188,19 @@
             }
             tab.indexes.push_back(index);
         }
+        std::string marker;
+        auto pos = is.tellg();
+        if (is >> marker && marker == "CHECKS") {
+            size_t cn = 0; is >> cn;
+            for (size_t i = 0; i < cn; ++i) {
+                CheckRule r; int rt = 0; size_t sz = 0;
+                is >> r.column >> r.op >> rt >> sz;
+                r.right_type = static_cast<ColType>(rt);
+                r.right.resize(sz);
+                for (size_t j = 0; j < sz; ++j) { int v = 0; is >> v; r.right[j] = static_cast<char>(v); }
+                tab.checks.push_back(std::move(r));
+            }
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
+                      const std::vector<CheckRule>& checks = {});
 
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
+                             const std::vector<CheckRule>& checks) {
     if (db_.is_table(tab_name)) {
         throw TableExistsError(tab_name);
     }
@@ -276,6 +277,7 @@
     int curr_offset = 0;
     TabMeta tab;
     tab.name = tab_name;
+    tab.checks = checks;
     for (auto &col_def : col_defs) {
         ColMeta col = {.tab_name = tab_name,
                        .name = col_def.name,
```

### `src/analyze/analyze.h`

```diff
diff --git a/src/analyze/analyze.h b/src/analyze/analyze.h
--- a/src/analyze/analyze.h
+++ b/src/analyze/analyze.h
@@ -42,6 +42,7 @@
     std::vector<SetClause> set_clauses;
     //insert 的values值
     std::vector<Value> values;
+    std::vector<CheckRule> checks;
 
     // 构造一个空的查询分析结果，供 Analyze 填充。
     Query(){}
```

### `src/analyze/analyze.cpp`

```diff
diff --git a/src/analyze/analyze.cpp b/src/analyze/analyze.cpp
--- a/src/analyze/analyze.cpp
+++ b/src/analyze/analyze.cpp
@@ -94,6 +94,32 @@
         //处理where条件
         get_clause(x->conds, query->conds);
         check_clause({x->tab_name}, query->conds);        
+    } else if (auto x = std::dynamic_pointer_cast<ast::CreateTable>(parse)) {
+        static const std::map<ast::SvType, ColType> types = {
+            {ast::SV_TYPE_INT, TYPE_INT}, {ast::SV_TYPE_FLOAT, TYPE_FLOAT},
+            {ast::SV_TYPE_STRING, TYPE_STRING}, {ast::SV_TYPE_BIGINT, TYPE_BIGINT},
+            {ast::SV_TYPE_DATETIME, TYPE_DATETIME}};
+        std::vector<ColMeta> schema;
+        for (const auto& field : x->fields) {
+            if (auto col = std::dynamic_pointer_cast<ast::ColDef>(field)) {
+                schema.push_back({x->tab_name, col->col_name, types.at(col->type_len->type), col->type_len->len, 0, false});
+            }
+        }
+        for (const auto& field : x->fields) {
+            auto chk = std::dynamic_pointer_cast<ast::CheckDef>(field);
+            if (!chk) continue;
+            auto col = check_column(schema, {chk->predicate->lhs->tab_name, chk->predicate->lhs->col_name});
+            auto meta = std::find_if(schema.begin(), schema.end(), [&](const ColMeta& c){ return c.name == col.col_name; });
+            auto rhs = convert_sv_value(std::dynamic_pointer_cast<ast::Value>(chk->predicate->rhs));
+            if ((meta->type == TYPE_DATETIME && rhs.type == TYPE_STRING) || (meta->type == TYPE_BIGINT && rhs.type == TYPE_INT))
+                rhs.coerce_for_assignment(meta->type);
+            if (meta->type != rhs.type && !(is_integer_type(meta->type) && is_integer_type(rhs.type)) &&
+                !(meta->type == TYPE_INT && rhs.type == TYPE_FLOAT) && !(meta->type == TYPE_FLOAT && rhs.type == TYPE_INT))
+                throw IncompatibleTypeError(coltype2str(meta->type), coltype2str(rhs.type));
+            int rlen = rhs.type == TYPE_INT ? sizeof(int) : rhs.type == TYPE_BIGINT ? sizeof(std::int64_t) : rhs.type == TYPE_FLOAT ? sizeof(float) : meta->len;
+            rhs.init_raw(rlen);
+            query->checks.push_back({col.col_name, static_cast<int>(convert_sv_comp_op(chk->predicate->op)), rhs.type, std::string(rhs.raw->data, rhs.raw->size)});
+        }
     } else if (auto x = std::dynamic_pointer_cast<ast::InsertStmt>(parse)) {
         // 处理insert 的values值
         for (auto &sv_val : x->vals) {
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
+        std::vector<CheckRule> checks_;
         std::vector<ColDef> cols_;
 };
```

### `src/optimizer/planner.cpp`

```diff
diff --git a/src/optimizer/planner.cpp b/src/optimizer/planner.cpp
--- a/src/optimizer/planner.cpp
+++ b/src/optimizer/planner.cpp
@@ -354,11 +354,13 @@
                                   .type = interp_sv_type(sv_col_def->type_len->type),
                                   .len = sv_col_def->type_len->len};
                 col_defs.push_back(col_def);
-            } else {
+            } else if (!std::dynamic_pointer_cast<ast::CheckDef>(field)) {
                 throw InternalError("Unexpected field type");
             }
         }
-        plannerRoot = std::make_shared<DDLPlan>(T_CreateTable, x->tab_name, std::vector<std::string>(), col_defs);
+        auto tp = std::make_shared<DDLPlan>(T_CreateTable, x->tab_name, std::vector<std::string>(), col_defs);
+        tp->checks_ = std::move(query->checks);
+        plannerRoot = std::move(tp);
 
     } else if (auto x = std::dynamic_pointer_cast<ast::DropTable>(query->parse)) {
         // DROP TABLE：直接打包成删表计划
```

### `src/execution/executor_abstract.h`

```diff
diff --git a/src/execution/executor_abstract.h b/src/execution/executor_abstract.h
--- a/src/execution/executor_abstract.h
+++ b/src/execution/executor_abstract.h
@@ -70,6 +70,15 @@
     }
 
    protected:
+    void enforce_checks(const TabMeta& table, const RmRecord& row) {
+        for (const auto& rule : table.checks) {
+            Condition c{}; c.lhs_col = {table.name, rule.column}; c.op = static_cast<CompOp>(rule.op);
+            c.is_rhs_val = true; c.rhs_val.type = rule.right_type;
+            c.rhs_val.raw = std::make_shared<RmRecord>(rule.right.size());
+            std::memcpy(c.rhs_val.raw->data, rule.right.data(), rule.right.size());
+            if (!matches_conditions(row, table.cols, {c})) throw RMDBError("CHECK failed on " + rule.column);
+        }
+    }
     // 顺序扫描和连接共用条件判断。记录必须满足所有与 AND 对应的条件。
     bool matches_conditions(const RmRecord& record, const std::vector<ColMeta>& columns,
                             const std::vector<Condition>& conditions) {
```

### `src/execution/executor_insert.h`

```diff
diff --git a/src/execution/executor_insert.h b/src/execution/executor_insert.h
--- a/src/execution/executor_insert.h
+++ b/src/execution/executor_insert.h
@@ -48,6 +48,7 @@
             val.init_raw(col.len);
             memcpy(rec.data + col.offset, val.raw->data, col.len);
         }
+        enforce_checks(tab_, rec);
         Transaction* txn = context_ == nullptr ? nullptr : context_->txn_;
         LockManager* lock_mgr = context_ == nullptr ? nullptr : context_->lock_mgr_;
         LogManager* log_mgr = context_ == nullptr ? nullptr : context_->log_mgr_;
```

### `src/execution/executor_update.h`

```diff
diff --git a/src/execution/executor_update.h b/src/execution/executor_update.h
--- a/src/execution/executor_update.h
+++ b/src/execution/executor_update.h
@@ -71,6 +71,7 @@
                 const auto col = tab_.get_col(assignment.lhs.col_name);
                 std::memcpy(after.data + col->offset, assignment.rhs.raw->data, col->len);
             }
+            enforce_checks(tab_, after);
             sm_manager_->check_index_keys(tab_, after.data, &rid, txn, lock_mgr);
             for (size_t i = 0; i < tab_.indexes.size(); ++i) {
                 if (!statement_keys[i].insert(SmManager::index_key(tab_.indexes[i], after.data)).second) {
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
+                sm_manager_->create_table(x->tab_name_, x->cols_, context, x->checks_);
                 break;
             }
             case T_DropTable:
```

## SQL 验证示例与输出

### 阶段 1：建表与 CHECK 校验

```sql
create table guarded(id int, v int, check(v >= 0));
insert into guarded values(1, 5);
insert into guarded values(2, -1);
update guarded set v = -1;
select v from guarded;
```

**结果核对（output.txt 增量）**

```text
--- 第 3 条 ---
failure
--- 第 4 条 ---
failure
--- 第 5 条 ---
| v |
| 5 |
```

> **阶段说明**：正常停止（SIGINT）并刷盘退出，使用同一数据库目录重启 RMDB 后继续执行下一阶段。

### 阶段 2：重启后 CHECK 仍生效

```sql
insert into guarded values(2, -1);
select count(*) from guarded;
```

**结果核对（output.txt 增量）**

```text
--- 第 1 条 ---
failure
--- 第 2 条 ---
| COUNT(*) |
| 1 |
```

> **预期失败**：以上 `insert into guarded values(2, -1);`、`update guarded set v = -1;`、`insert into guarded values(2, -1);` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：34 DEFAULT 默认值](./34_DEFAULT_默认值.md) | [下一篇：36 AUTO_INCREMENT 自增列 →](./36_AUTO_INCREMENT_自增列.md)
