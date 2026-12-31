# 34 DEFAULT 默认值

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：33 列级及表级 UNIQUE 约束](./33_列级及表级_UNIQUE_约束.md) | [下一篇：35 CHECK 约束 →](./35_CHECK_约束.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 3 章 · 数据类型和约束 |
| 补丁编号与难度 | `28.patch` （高频 · 中） |
| SQL 写法 | `col INT DEFAULT ...` |
| 同构变体 | 列级及表级 UNIQUE |
| 验收记录 | 7 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：指定列插入时可能省略已有字段。
- **代码变更**：建表时校验并持久化默认值字节，插入时按目标字段顺序补齐。

## 代码文件修改顺序

1. `src/parser/lex.l`。识别 `DEFAULT`，使默认值可以出现在列定义中。
2. `src/parser/yacc.y`。在列定义后读取默认字面量，并把它挂在相应的列节点上。
3. `src/parser/ast.h`。在列定义中保存可选的默认值节点，供分析阶段读取。
4. `src/analyze/analyze.h`。提供按列名存放默认值编码的查询字段，供建表计划使用。
5. `src/analyze/analyze.cpp`。建表时校验默认值的类型和宽度，指定列插入时从表元数据补齐省略字段。
6. `src/optimizer/plan.h`。让 DDL 计划携带已经编码的默认值，便于建表时直接保存。
7. `src/optimizer/planner.cpp`。把分析产生的默认值映射移交给建表计划。
8. `src/execution/execution_manager.cpp`。执行建表时，将默认值映射传入系统管理层。
9. `src/execution/executor_insert.h`。允许插入算子直接写入已经编码的默认值，使补齐字段可复用正常写入逻辑。
10. `src/system/sm_meta.h`。在表元数据中保存默认值映射，并支持其读写，使表重开后能恢复相同默认值。
11. `src/system/sm_manager.h`。扩展建表接口，让目录能够接收按列编码的默认值。
12. `src/system/sm_manager.cpp`。将传入的默认值写入新表元数据，交给目录保存。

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
+"DEFAULT" { return DEFAULT; /* 指定操作对象是表。 */ }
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
+%token DEFAULT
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
+    |   colName type DEFAULT value
+    {
+        auto col = std::make_shared<ColDef>($1, $2);
+        col->default_value = std::move($4);
+        $$ = std::move(col);
     }
     ;
```

### `src/parser/ast.h`

```diff
diff --git a/src/parser/ast.h b/src/parser/ast.h
--- a/src/parser/ast.h
+++ b/src/parser/ast.h
@@ -98,11 +98,14 @@
 };
 
 // 表字段定义的基类。建表语句将各字段统一存为 Field 指针。
+struct Value;
+
 struct Field : public TreeNode {
 };
 
 // CREATE TABLE 中的一项列定义。
 struct ColDef : public Field {
+    std::shared_ptr<Value> default_value;
     std::string col_name;  // 新列的名称。
     std::shared_ptr<TypeLen> type_len;  // 列的数据类型及存储长度。
 
@@ -241,11 +244,13 @@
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

### `src/system/sm_meta.h`

```diff
diff --git a/src/system/sm_meta.h b/src/system/sm_meta.h
--- a/src/system/sm_meta.h
+++ b/src/system/sm_meta.h
@@ -82,6 +82,7 @@
     std::string name;                   // 表名称
     std::vector<ColMeta> cols;          // 表包含的字段
     std::vector<IndexMeta> indexes;     // 表上建立的索引
+    std::map<std::string, std::string> defaults; // 列名 -> 定长默认字节
 
     // 构造一个尚未填充表名和列定义的表元数据对象。
     TabMeta(){}
@@ -147,6 +148,12 @@
         for (auto &index : tab.indexes) {
             os << index << "\n";
         }
+        os << "DEFAULTS " << tab.defaults.size() << "\n";
+        for (const auto& [col, bytes] : tab.defaults) {
+            os << col << " " << bytes.size();
+            for (unsigned char b : bytes) os << " " << static_cast<int>(b);
+            os << "\n";
+        }
         return os;
     }
 
@@ -174,6 +181,17 @@
             }
             tab.indexes.push_back(index);
         }
+        std::string marker;
+        auto pos = is.tellg();
+        if (is >> marker && marker == "DEFAULTS") {
+            size_t dn = 0; is >> dn;
+            for (size_t i = 0; i < dn; ++i) {
+                std::string cname; size_t sz = 0; is >> cname >> sz;
+                std::string bytes(sz, '\0');
+                for (size_t j = 0; j < sz; ++j) { int v = 0; is >> v; bytes[j] = static_cast<char>(v); }
+                tab.defaults.emplace(std::move(cname), std::move(bytes));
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
+                      const std::map<std::string, std::string>& defaults = {});
 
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
+                             const std::map<std::string, std::string>& defaults) {
     if (db_.is_table(tab_name)) {
         throw TableExistsError(tab_name);
     }
@@ -276,6 +277,7 @@
     int curr_offset = 0;
     TabMeta tab;
     tab.name = tab_name;
+    tab.defaults = defaults;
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
+    std::map<std::string, std::string> column_defaults;
 
     // 构造一个空的查询分析结果，供 Analyze 填充。
     Query(){}
```

### `src/analyze/analyze.cpp`

```diff
diff --git a/src/analyze/analyze.cpp b/src/analyze/analyze.cpp
--- a/src/analyze/analyze.cpp
+++ b/src/analyze/analyze.cpp
@@ -94,10 +94,45 @@
         //处理where条件
         get_clause(x->conds, query->conds);
         check_clause({x->tab_name}, query->conds);        
+    } else if (auto x = std::dynamic_pointer_cast<ast::CreateTable>(parse)) {
+        static const std::map<ast::SvType, ColType> types = {
+            {ast::SV_TYPE_INT, TYPE_INT}, {ast::SV_TYPE_FLOAT, TYPE_FLOAT},
+            {ast::SV_TYPE_STRING, TYPE_STRING}, {ast::SV_TYPE_BIGINT, TYPE_BIGINT},
+            {ast::SV_TYPE_DATETIME, TYPE_DATETIME}};
+        for (const auto& field : x->fields) {
+            auto col = std::dynamic_pointer_cast<ast::ColDef>(field);
+            if (!col || !col->default_value) continue;
+            auto val = convert_sv_value(col->default_value);
+            val.coerce_for_assignment(types.at(col->type_len->type));
+            val.init_raw(col->type_len->len);
+            query->column_defaults.emplace(col->col_name, std::string(val.raw->data, val.raw->size));
+        }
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
+                auto it = tab.get_col(name);
+                size_t idx = std::distance(tab.cols.begin(), it);
+                if (std::find(order.begin(), order.end(), idx) != order.end()) throw RMDBError("Duplicate column in INSERT");
+                order.push_back(idx);
+            }
+        }
+            query->values.resize(tab.cols.size());
+        for (size_t i = 0; i < order.size(); ++i) query->values[order[i]] = convert_sv_value(x->vals[i]);
+        for (size_t i = 0; i < tab.cols.size(); ++i) {
+            if (std::find(order.begin(), order.end(), i) != order.end()) continue;
+            const auto& col = tab.cols[i];
+            auto it = tab.defaults.find(col.name);
+            if (it == tab.defaults.end()) throw InvalidValueCountError();
+            query->values[i].type = col.type;
+            query->values[i].raw = std::make_shared<RmRecord>(col.len);
+            std::memcpy(query->values[i].raw->data, it->second.data(), col.len);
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
+        std::map<std::string, std::string> column_defaults_;
         std::vector<ColDef> cols_;
 };
```

### `src/optimizer/planner.cpp`

```diff
diff --git a/src/optimizer/planner.cpp b/src/optimizer/planner.cpp
--- a/src/optimizer/planner.cpp
+++ b/src/optimizer/planner.cpp
@@ -358,7 +358,9 @@
                 throw InternalError("Unexpected field type");
             }
         }
-        plannerRoot = std::make_shared<DDLPlan>(T_CreateTable, x->tab_name, std::vector<std::string>(), col_defs);
+        auto tp = std::make_shared<DDLPlan>(T_CreateTable, x->tab_name, std::vector<std::string>(), col_defs);
+        tp->column_defaults_ = std::move(query->column_defaults);
+        plannerRoot = std::move(tp);
 
     } else if (auto x = std::dynamic_pointer_cast<ast::DropTable>(query->parse)) {
         // DROP TABLE：直接打包成删表计划
```

### `src/execution/executor_insert.h`

```diff
diff --git a/src/execution/executor_insert.h b/src/execution/executor_insert.h
--- a/src/execution/executor_insert.h
+++ b/src/execution/executor_insert.h
@@ -44,8 +44,7 @@
         for (size_t i = 0; i < values_.size(); i++) {
             auto &col = tab_.cols[i];
             auto &val = values_[i];
-            val.coerce_for_assignment(col.type);
-            val.init_raw(col.len);
+            if (!val.raw) { val.coerce_for_assignment(col.type); val.init_raw(col.len); }
             memcpy(rec.data + col.offset, val.raw->data, col.len);
         }
         Transaction* txn = context_ == nullptr ? nullptr : context_->txn_;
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
+                sm_manager_->create_table(x->tab_name_, x->cols_, context, x->column_defaults_);
                 break;
             }
             case T_DropTable:
```

## SQL 验证示例与输出

### 阶段 1：建表与默认值插入

```sql
create table ins(id int, s char(8) default 'a b', v int default 5);
insert into ins(id) values(1);
insert into ins(id, v) values(2, 6);
select id, s, v from ins order by id;
insert into ins(v) values(9);
```

**结果核对（output.txt 增量）**

```text
--- 第 4 条 ---
| id | s | v |
| 1 | a b | 5 |
| 2 | a b | 6 |
--- 第 5 条 ---
failure
```

> **阶段说明**：正常停止（SIGINT）并刷盘退出，使用同一数据库目录重启 RMDB 后继续执行下一阶段。

### 阶段 2：重启后验证默认值元数据持久化

```sql
insert into ins(id) values(3);
select s, v from ins where id = 3;
```

**结果核对（output.txt 增量）**

```text
--- 第 2 条 ---
| s | v |
| a b | 5 |
```

> **预期失败**：以上 `insert into ins(v) values(9);` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：33 列级及表级 UNIQUE 约束](./33_列级及表级_UNIQUE_约束.md) | [下一篇：35 CHECK 约束 →](./35_CHECK_约束.md)
