# 31 NOT NULL 非空约束

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：30 DATE 与 TIME](./30_DATE_与_TIME.md) | [下一篇：32 PRIMARY KEY 主键 →](./32_PRIMARY_KEY_主键.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 3 章 · 数据类型和约束 |
| 补丁编号与难度 | `59.patch` （高频 · 中） |
| SQL 写法 | `col INT NOT NULL` |
| 同构变体 | PRIMARY KEY / UNIQUE |
| 验收记录 | 8 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：数据完整性考题高频要求建表声明非空并在写入 NULL 时报错拒绝。
- **代码变更**：在 ColMeta 持久化 not_null 标记并附带末尾 NULL 位图，在 INSERT/UPDATE 阶段拦截向非空列写入 NULL。
- **实现范围**：已独立于基线实现并验收（可空列正常存储并打印 NULL）。

## 代码文件修改顺序

1. `src/parser/lex.l`。在词法分析中识别新增关键字或操作符记号。
2. `src/parser/yacc.y`。在语法规则中接纳新语句或子句并构造 AST 节点。
3. `src/parser/ast.h`。扩充语法树节点、枚举或语义值字段。
4. `src/common/common.h`。扩充 Value / CompOp / Condition 等内部数据结构。
5. `src/system/sm_meta.h`。扩充元数据字段及其 db.meta 序列化逻辑。
6. `src/system/sm_manager.h`。声明新增的系统管理接口或内存状态。
7. `src/system/sm_manager.cpp`。实现建表、删表、索引、元数据或 DDL 管理逻辑。
8. `src/analyze/analyze.cpp`。完成语义校验、列解析、类型检查与 AST 转换。
9. `src/optimizer/planner.cpp`。将 Query 转化为对应的扫描、过滤、连接、排序或 DDL 计划。
10. `src/execution/executor_abstract.h`。调整公共谓词求值或空值接口。
11. `src/execution/executor_insert.h`。在插入路径执行值编码、空值或约束检查。
12. `src/execution/executor_update.h`。在更新路径执行值写入、空值或约束检查。
13. `src/execution/executor_seq_scan.h`。在顺序扫描中读取空值位图并求值谓词。
14. `src/execution/executor_index_scan.h`。在索引扫描中保持空值位图与残余谓词一致。
15. `src/execution/executor_projection.h`。在投影算子中传递列布局与空值标记。
16. `src/execution/execution_sort.h`。在排序算子中维护排序键、NULL 顺序与 Rid。

## 完整代码 Diff

### `src/parser/lex.l`

```diff
diff --git a/src/parser/lex.l b/src/parser/lex.l
--- a/src/parser/lex.l
+++ b/src/parser/lex.l
@@ -100,6 +100,9 @@
 "MAX" { return MAX; /* 最大值聚合函数。 */ }
 "SUM" { return SUM; /* 求和聚合函数。 */ }
 "AS" { return AS; /* 引出聚合结果的别名。 */ }
+"IS" { return IS; }
+"NOT" { return NOT; }
+"NULL" { return SQL_NULL; }
 "LIMIT" { return LIMIT; /* 引出查询返回行数的上限。 */ }
 "INT" { return INT; /* 整数列类型。 */ }
 "BIGINT" { return BIGINT; /* 64 位整数列类型。 */ }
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
+%token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT IS NOT SQL_NULL
 
 // 尖括号内是 ast::SemValue 的字段名，给带有实际值的记号指定存放位置。
 %token <sv_str> IDENTIFIER VALUE_STRING
@@ -262,7 +262,15 @@
 field:
         colName type
     {
-        $$ = std::make_shared<ColDef>($1, $2);
+        $$ = std::make_shared<ColDef>($1, $2, false);
+    }
+    |   colName type NOT SQL_NULL
+    {
+        $$ = std::make_shared<ColDef>($1, $2, true);
+    }
+    |   colName type SQL_NULL
+    {
+        $$ = std::make_shared<ColDef>($1, $2, false);
     }
     ;
 
@@ -323,6 +331,10 @@
     {
         $$ = std::make_shared<StringLit>($1);
     }
+    |   SQL_NULL
+    {
+        $$ = std::make_shared<NullLit>();
+    }
     ;
 
 /* 组装一次比较，包括左侧列、运算符及右侧表达式。 */
@@ -330,6 +342,14 @@
         col op expr
     {
         $$ = std::make_shared<BinaryExpr>($1, $2, $3);
+    }
+    |   col IS SQL_NULL
+    {
+        $$ = std::make_shared<BinaryExpr>($1, SV_OP_IS_NULL, std::make_shared<NullLit>());
+    }
+    |   col IS NOT SQL_NULL
+    {
+        $$ = std::make_shared<BinaryExpr>($1, SV_OP_IS_NOT_NULL, std::make_shared<NullLit>());
     }
     ;
```

### `src/parser/ast.h`

```diff
diff --git a/src/parser/ast.h b/src/parser/ast.h
--- a/src/parser/ast.h
+++ b/src/parser/ast.h
@@ -40,7 +40,7 @@
     SV_OP_LT,  // 小于（<）。
     SV_OP_GT,  // 大于（>）。
     SV_OP_LE,  // 小于等于（<=）。
-    SV_OP_GE  // 大于等于（>=）。
+    SV_OP_GE, SV_OP_IS_NULL, SV_OP_IS_NOT_NULL  // 大于等于（>=）。
 };
 
 // ORDER BY 中一项排序键的方向。
@@ -105,10 +105,11 @@
 struct ColDef : public Field {
     std::string col_name;  // 新列的名称。
     std::shared_ptr<TypeLen> type_len;  // 列的数据类型及存储长度。
+    bool not_null = false;
 
     // 保存列名及其类型定义，供建表节点使用。
-    ColDef(std::string col_name_, std::shared_ptr<TypeLen> type_len_) :
-            col_name(std::move(col_name_)), type_len(std::move(type_len_)) {}
+    ColDef(std::string col_name_, std::shared_ptr<TypeLen> type_len_, bool not_null_ = false) :
+            col_name(std::move(col_name_)), type_len(std::move(type_len_)), not_null(not_null_) {}
 };
 
 // CREATE TABLE 语句节点。
@@ -163,6 +164,9 @@
 
 // 字面量节点的基类，供 INSERT、SET 和比较条件统一接收。
 struct Value : public Expr {
+};
+
+struct NullLit : public Value {
 };
 
 // 整数字面量节点。
```

### `src/common/common.h`

```diff
diff --git a/src/common/common.h b/src/common/common.h
--- a/src/common/common.h
+++ b/src/common/common.h
@@ -34,6 +34,7 @@
 // 在字面量的 C++ 值和记录里的定长字节之间传递数据。
 struct Value {
     ColType type;  // type of value
+    bool is_null = false;
     union {
         int int_val;      // int value
         std::int64_t bigint_val;
@@ -84,6 +85,10 @@
     void init_raw(int len) {
         assert(raw == nullptr);
         raw = std::make_shared<RmRecord>(len);
+        if (is_null) {
+            std::memset(raw->data, 0, len);
+            return;
+        }
         if (type == TYPE_INT) {
             assert(len == sizeof(int));
             *(int *)(raw->data) = int_val;
@@ -106,7 +111,7 @@
     }
 };
 
-enum CompOp { OP_EQ, OP_NE, OP_LT, OP_GT, OP_LE, OP_GE };
+enum CompOp { OP_EQ, OP_NE, OP_LT, OP_GT, OP_LE, OP_GE, OP_IS_NULL, OP_IS_NOT_NULL };
 
 // 分析后的谓词绑定了参与比较的列，右侧可以是常量或另一列。
 struct Condition {
```

### `src/system/sm_meta.h`

```diff
diff --git a/src/system/sm_meta.h b/src/system/sm_meta.h
--- a/src/system/sm_meta.h
+++ b/src/system/sm_meta.h
@@ -27,16 +27,16 @@
     int len;                // 字段长度
     int offset;             // 字段位于记录中的偏移量
     bool index;             /** unused */
+    bool not_null = false;
 
     friend std::ostream &operator<<(std::ostream &os, const ColMeta &col) {
-        // ColMeta中有各个基本类型的变量，然后调用重载的这些变量的操作符<<（具体实现逻辑在defs.h）
         return os << col.tab_name << ' ' << col.name << ' ' << col.type << ' ' << col.len << ' ' << col.offset << ' '
-                  << col.index;
-    }
-
-    // 按序从流中读取列所属的表名、列名、类型、长度、偏移和索引标记。
+                  << col.index << ' ' << col.not_null;
+    }
+
+    // 按序从流中读取列所属的表名、列名、类型、长度、偏移、索引标记和非空标记。
     friend std::istream &operator>>(std::istream &is, ColMeta &col) {
-        return is >> col.tab_name >> col.name >> col.type >> col.len >> col.offset >> col.index;
+        return is >> col.tab_name >> col.name >> col.type >> col.len >> col.offset >> col.index >> col.not_null;
     }
 };
 
@@ -178,6 +178,32 @@
     }
 };
 
+/* NULL 位图辅助函数：位图紧跟定长列数据末尾，每列占 1 bit。 */
+inline int null_bitmap_bytes(size_t col_count) {
+    return static_cast<int>((col_count + 7) / 8);
+}
+
+inline int null_bitmap_offset(const TabMeta &tab) {
+    return tab.cols.empty() ? 0 : tab.cols.back().offset + tab.cols.back().len;
+}
+
+inline int null_bitmap_offset(const std::vector<ColMeta> &cols) {
+    return cols.empty() ? 0 : cols.back().offset + cols.back().len;
+}
+
+inline bool record_is_null(const char *data, int bm_off, size_t idx) {
+    return ((static_cast<unsigned char>(data[bm_off + idx / 8]) >> (idx % 8)) & 1u) != 0;
+}
+
+inline void record_set_null(char *data, int bm_off, size_t idx, bool is_null) {
+    auto &byte = reinterpret_cast<unsigned char &>(data[bm_off + idx / 8]);
+    if (is_null) {
+        byte |= static_cast<unsigned char>(1u << (idx % 8));
+    } else {
+        byte &= static_cast<unsigned char>(~(1u << (idx % 8)));
+    }
+}
+
 // 注意重载了操作符 << 和 >>，这需要更底层同样重载TabMeta、ColMeta的操作符 << 和 >>
 /* 数据库元数据 */
 class DbMeta {
```

### `src/system/sm_manager.h`

```diff
diff --git a/src/system/sm_manager.h b/src/system/sm_manager.h
--- a/src/system/sm_manager.h
+++ b/src/system/sm_manager.h
@@ -23,6 +23,7 @@
     std::string name;  // Column name
     ColType type;      // Type of column
     int len;           // Length of column，字段在一条记录中占用的字节数
+    bool not_null = false;
 };
 
 /* 系统管理器，负责元数据管理和DDL语句的执行 */
```

### `src/system/sm_manager.cpp`

```diff
diff --git a/src/system/sm_manager.cpp b/src/system/sm_manager.cpp
--- a/src/system/sm_manager.cpp
+++ b/src/system/sm_manager.cpp
@@ -277,17 +277,12 @@
     TabMeta tab;
     tab.name = tab_name;
     for (auto &col_def : col_defs) {
-        ColMeta col = {.tab_name = tab_name,
-                       .name = col_def.name,
-                       .type = col_def.type,
-                       .len = col_def.len,
-                       .offset = curr_offset,
-                       .index = false};
+        ColMeta col = {tab_name, col_def.name, col_def.type, col_def.len, curr_offset, false, col_def.not_null};
         curr_offset += col_def.len;
         tab.cols.push_back(col);
     }
     // Create & open record file
-    int record_size = curr_offset;  // record_size就是col meta所占的大小（表的元数据也是以记录的形式进行存储的）
+    int record_size = curr_offset + null_bitmap_bytes(tab.cols.size());
     if (context != nullptr && context->log_mgr_ != nullptr) {
         context->log_mgr_->log_reset_table(tab_name);
     }
```

### `src/analyze/analyze.cpp`

```diff
diff --git a/src/analyze/analyze.cpp b/src/analyze/analyze.cpp
--- a/src/analyze/analyze.cpp
+++ b/src/analyze/analyze.cpp
@@ -80,10 +80,18 @@
             const auto column = table.get_col(assignment->col_name);
             Value value = convert_sv_value(assignment->val);
             // 浮点列接受整数字面量，例如 SET score = 0。
-            if (column->type == TYPE_FLOAT && value.type == TYPE_INT) {
+            if (value.is_null) {
+                if (column->not_null) {
+                    throw InternalError("Column " + column->name + " cannot be NULL");
+                }
+                value.type = column->type;
+            } else {
+                // 浮点列接受整数字面量，例如 SET score = 0。
+                if (column->type == TYPE_FLOAT && value.type == TYPE_INT) {
                 value.set_float(static_cast<float>(value.int_val));
             }
             value.coerce_for_assignment(column->type);
+            }
             value.init_raw(column->len);
             query->set_clauses.push_back(SetClause{TabCol{x->tab_name, assignment->col_name}, std::move(value)});
         }
@@ -188,11 +196,21 @@
     for (auto &cond : conds) {
         // Infer table name from column name
         cond.lhs_col = check_column(all_cols, cond.lhs_col);
+        if (cond.op == OP_IS_NULL || cond.op == OP_IS_NOT_NULL) {
+            cond.is_rhs_val = true;
+            cond.rhs_val.is_null = true;
+            continue;
+        }
         if (!cond.is_rhs_val) {
             cond.rhs_col = check_column(all_cols, cond.rhs_col);
         }
         TabMeta &lhs_tab = sm_manager_->db_.get_table(cond.lhs_col.tab_name);
         auto lhs_col = lhs_tab.get_col(cond.lhs_col.col_name);
+        if (cond.is_rhs_val && cond.rhs_val.is_null) {
+            cond.rhs_val.type = lhs_col->type;
+            cond.rhs_val.init_raw(lhs_col->len);
+            continue;
+        }
         ColType lhs_type = lhs_col->type;
         ColType rhs_type;
         if (cond.is_rhs_val) {
@@ -244,6 +262,9 @@
         val.set_float(float_lit->val);
     } else if (auto str_lit = std::dynamic_pointer_cast<ast::StringLit>(sv_val)) {
         val.set_str(str_lit->val);
+    } else if (std::dynamic_pointer_cast<ast::NullLit>(sv_val)) {
+        val.type = TYPE_INT;
+        val.is_null = true;
     } else {
         throw InternalError("Unexpected sv value type");
     }
@@ -255,6 +276,7 @@
     std::map<ast::SvCompOp, CompOp> m = {
         {ast::SV_OP_EQ, OP_EQ}, {ast::SV_OP_NE, OP_NE}, {ast::SV_OP_LT, OP_LT},
         {ast::SV_OP_GT, OP_GT}, {ast::SV_OP_LE, OP_LE}, {ast::SV_OP_GE, OP_GE},
+        {ast::SV_OP_IS_NULL, OP_IS_NULL}, {ast::SV_OP_IS_NOT_NULL, OP_IS_NOT_NULL},
     };
     return m.at(op);
 }
```

### `src/optimizer/planner.cpp`

```diff
diff --git a/src/optimizer/planner.cpp b/src/optimizer/planner.cpp
--- a/src/optimizer/planner.cpp
+++ b/src/optimizer/planner.cpp
@@ -34,7 +34,8 @@
             bool equal = false;
             bool range = false;
             for (const auto& cond : curr_conds) {
-                if (!cond.is_rhs_val || cond.lhs_col.tab_name != tab_name ||
+                if (!cond.is_rhs_val || cond.rhs_val.is_null ||
+                    cond.op == OP_IS_NULL || cond.op == OP_IS_NOT_NULL || cond.lhs_col.tab_name != tab_name ||
                     cond.lhs_col.col_name != column.name || cond.rhs_val.type != column.type) {
                     continue;
                 }
@@ -350,9 +351,10 @@
         std::vector<ColDef> col_defs;
         for (auto &field : x->fields) {
             if (auto sv_col_def = std::dynamic_pointer_cast<ast::ColDef>(field)) {
-                ColDef col_def = {.name = sv_col_def->col_name,
-                                  .type = interp_sv_type(sv_col_def->type_len->type),
-                                  .len = sv_col_def->type_len->len};
+                ColDef col_def = { sv_col_def->col_name,
+                                   interp_sv_type(sv_col_def->type_len->type),
+                                   sv_col_def->type_len->len,
+                                  sv_col_def->not_null};
                 col_defs.push_back(col_def);
             } else {
                 throw InternalError("Unexpected field type");
```

### `src/execution/executor_abstract.h`

```diff
diff --git a/src/execution/executor_abstract.h b/src/execution/executor_abstract.h
--- a/src/execution/executor_abstract.h
+++ b/src/execution/executor_abstract.h
@@ -72,20 +72,38 @@
    protected:
     // 顺序扫描和连接共用条件判断。记录必须满足所有与 AND 对应的条件。
     bool matches_conditions(const RmRecord& record, const std::vector<ColMeta>& columns,
-                            const std::vector<Condition>& conditions) {
+                            const std::vector<Condition>& conditions, int null_bm_off = -1) {
         for (const auto& condition : conditions) {
-            const auto& lhs = *get_col(columns, condition.lhs_col);
+            const auto lhs_it = get_col(columns, condition.lhs_col);
+            const size_t lhs_idx = static_cast<size_t>(lhs_it - columns.begin());
+            const bool lhs_null = null_bm_off >= 0 && record_is_null(record.data, null_bm_off, lhs_idx);
+            if (condition.op == OP_IS_NULL) {
+                if (!lhs_null) return false;
+                continue;
+            }
+            if (condition.op == OP_IS_NOT_NULL) {
+                if (lhs_null) return false;
+                continue;
+            }
+            if (lhs_null) {
+                return false;
+            }
+            const auto& lhs = *lhs_it;
             const char* lhs_data = record.data + lhs.offset;
             const char* rhs_data;
             ColType rhs_type;
             size_t rhs_len;
             // 比较右侧可以是分析阶段编码好的常量，也可以是当前记录中的另一列。
             if (condition.is_rhs_val) {
+                if (condition.rhs_val.is_null) return false;
                 rhs_data = condition.rhs_val.raw->data;
                 rhs_type = condition.rhs_val.type;
                 rhs_len = condition.rhs_val.raw->size;
             } else {
-                const auto& rhs = *get_col(columns, condition.rhs_col);
+                const auto rhs_it = get_col(columns, condition.rhs_col);
+                const size_t rhs_idx = static_cast<size_t>(rhs_it - columns.begin());
+                if (null_bm_off >= 0 && record_is_null(record.data, null_bm_off, rhs_idx)) return false;
+                const auto& rhs = *rhs_it;
                 rhs_data = record.data + rhs.offset;
                 rhs_type = rhs.type;
                 rhs_len = rhs.len;
@@ -119,6 +137,8 @@
             case OP_GT: return lhs > rhs;
             case OP_LE: return lhs <= rhs;
             case OP_GE: return lhs >= rhs;
+            case OP_IS_NULL:
+            case OP_IS_NOT_NULL: return false;
         }
         throw InternalError("Unexpected comparison operator");
     }
```

### `src/execution/executor_insert.h`

```diff
diff --git a/src/execution/executor_insert.h b/src/execution/executor_insert.h
--- a/src/execution/executor_insert.h
+++ b/src/execution/executor_insert.h
@@ -41,12 +41,22 @@
     // 检查并编码各列值，将记录写入数据文件并为已有索引插入键值。
     std::unique_ptr<RmRecord> Next() override {
         RmRecord rec(fh_->get_file_hdr().record_size);
+        std::memset(rec.data, 0, rec.size);
+        const int bm_off = null_bitmap_offset(tab_);
         for (size_t i = 0; i < values_.size(); i++) {
             auto &col = tab_.cols[i];
             auto &val = values_[i];
+            if (val.is_null) {
+                if (col.not_null) {
+                    throw InternalError("Column " + col.name + " cannot be NULL");
+                }
+                record_set_null(rec.data, bm_off, i, true);
+                continue;
+            }
             val.coerce_for_assignment(col.type);
             val.init_raw(col.len);
             memcpy(rec.data + col.offset, val.raw->data, col.len);
+            record_set_null(rec.data, bm_off, i, false);
         }
         Transaction* txn = context_ == nullptr ? nullptr : context_->txn_;
         LockManager* lock_mgr = context_ == nullptr ? nullptr : context_->lock_mgr_;
```

### `src/execution/executor_update.h`

```diff
diff --git a/src/execution/executor_update.h b/src/execution/executor_update.h
--- a/src/execution/executor_update.h
+++ b/src/execution/executor_update.h
@@ -67,8 +67,14 @@
             }
             auto before = fh_->get_record(rid, context_);
             RmRecord after(*before);
+            const int bm_off = null_bitmap_offset(tab_);
             for (const auto& assignment : set_clauses_) {
                 const auto col = tab_.get_col(assignment.lhs.col_name);
+                const size_t col_idx = static_cast<size_t>(col - tab_.cols.begin());
+                if (col->not_null && assignment.rhs.is_null) {
+                    throw InternalError("Column " + col->name + " cannot be NULL");
+                }
+                record_set_null(after.data, bm_off, col_idx, assignment.rhs.is_null);
                 std::memcpy(after.data + col->offset, assignment.rhs.raw->data, col->len);
             }
             sm_manager_->check_index_keys(tab_, after.data, &rid, txn, lock_mgr);
```

### `src/execution/executor_seq_scan.h`

```diff
diff --git a/src/execution/executor_seq_scan.h b/src/execution/executor_seq_scan.h
--- a/src/execution/executor_seq_scan.h
+++ b/src/execution/executor_seq_scan.h
@@ -37,7 +37,7 @@
         current_record_.reset();
         while (!scan_->is_end()) {
             auto record = fh_->get_record(scan_->rid(), context_);
-            if (matches_conditions(*record, cols_, fed_conds_)) {
+            if (matches_conditions(*record, cols_, fed_conds_, null_bitmap_offset(cols_))) {
                 rid_ = scan_->rid();
                 current_record_ = std::move(record);
                 return;
@@ -87,6 +87,9 @@
 
     // 判断当前是否还有可输出的记录。
     bool is_end() const override { return current_record_ == nullptr; }
+    bool is_null(size_t column) const override {
+        return current_record_ != nullptr && record_is_null(current_record_->data, null_bitmap_offset(cols_), column);
+    }
 
     // 返回表中一条定长记录占用的字节数。
     size_t tupleLen() const override { return len_; }
```

### `src/execution/executor_index_scan.h`

```diff
diff --git a/src/execution/executor_index_scan.h b/src/execution/executor_index_scan.h
--- a/src/execution/executor_index_scan.h
+++ b/src/execution/executor_index_scan.h
@@ -55,7 +55,7 @@
         while (!scan_->is_end()) {
             const Rid candidate = scan_->rid();
             auto record = file_->get_record(candidate, context_);
-            if (matches_conditions(*record, columns_, conditions_)) {
+            if (matches_conditions(*record, columns_, conditions_, null_bitmap_offset(columns_))) {
                 current_rid_ = candidate;
                 current_ = std::move(record);
                 return;
@@ -147,6 +147,9 @@
     }
 
     bool is_end() const override { return current_ == nullptr; }
+    bool is_null(size_t column) const override {
+        return current_ != nullptr && record_is_null(current_->data, null_bitmap_offset(columns_), column);
+    }
     size_t tupleLen() const override { return file_->get_file_hdr().record_size; }
     const std::vector<ColMeta>& cols() const override { return columns_; }
     std::unique_ptr<RmRecord> Next() override {
```

### `src/execution/executor_projection.h`

```diff
diff --git a/src/execution/executor_projection.h b/src/execution/executor_projection.h
--- a/src/execution/executor_projection.h
+++ b/src/execution/executor_projection.h
@@ -70,6 +70,7 @@
 
     // 根据子算子的游标状态判断投影结果是否结束。
     bool is_end() const override { return prev_->is_end(); }
+    bool is_null(size_t column) const override { return prev_->is_null(sel_idxs_[column]); }
 
     // 返回所选字段组成的输出记录长度。
     size_t tupleLen() const override { return len_; }
```

### `src/execution/execution_sort.h`

```diff
diff --git a/src/execution/execution_sort.h b/src/execution/execution_sort.h
--- a/src/execution/execution_sort.h
+++ b/src/execution/execution_sort.h
@@ -18,30 +18,54 @@
 class SortExecutor : public AbstractExecutor {
     using File = std::unique_ptr<std::FILE, decltype(&std::fclose)>;
 
+    struct SortEntry {
+        std::shared_ptr<RmRecord> row;
+        std::vector<bool> nulls;
+    };
+
     struct RunRow {
         size_t run;
-        std::shared_ptr<RmRecord> row;
+        SortEntry entry;
     };
 
     struct MergeOrder {
         const SortExecutor* owner;
         bool operator()(const RunRow& a, const RunRow& b) const {
-            const int order = owner->compare(*a.row, *b.row);
+            const int order = owner->compare(a.entry, b.entry);
             return order == 0 ? a.run > b.run : order > 0;
         }
     };
 
     std::unique_ptr<AbstractExecutor> child_;
-    std::vector<std::pair<ColMeta, bool>> keys_;
+    std::vector<std::pair<std::pair<ColMeta, size_t>, bool>> keys_;
     std::optional<size_t> limit_;
     size_t emitted_ = 0;
-    std::vector<std::unique_ptr<RmRecord>> memory_;
+    std::vector<SortEntry> memory_;
     std::vector<File> runs_;
     std::priority_queue<RunRow, std::vector<RunRow>, MergeOrder> merge_{MergeOrder{this}};
 
-    int compare(const RmRecord& lhs, const RmRecord& rhs) const {
-        for (const auto& [column, descending] : keys_) {
-            const auto result = ix_compare(lhs.data + column.offset, rhs.data + column.offset, column.type, column.len);
+    size_t null_bytes() const { return (child_->cols().size() + 7) / 8; }
+
+    std::vector<bool> capture_nulls() const {
+        std::vector<bool> flags(child_->cols().size(), false);
+        for (size_t i = 0; i < flags.size(); ++i) {
+            flags[i] = child_->is_null(i);
+        }
+        return flags;
+    }
+
+    int compare(const SortEntry& lhs, const SortEntry& rhs) const {
+        for (const auto& [col_pair, descending] : keys_) {
+            const auto& column = col_pair.first;
+            const size_t idx = col_pair.second;
+            const bool ln = idx < lhs.nulls.size() && lhs.nulls[idx];
+            const bool rn = idx < rhs.nulls.size() && rhs.nulls[idx];
+            if (ln != rn) {
+                const int null_order = ln ? -1 : 1;
+                return descending ? -null_order : null_order;
+            }
+            if (ln && rn) continue;
+            const auto result = ix_compare(lhs.row->data + column.offset, rhs.row->data + column.offset, column.type, column.len);
             if (result != 0) {
                 if (!descending) {
                     return result;
@@ -60,16 +84,37 @@
         return file;
     }
 
-    void write_row(std::FILE* file, const RmRecord& row) {
-        if (std::fwrite(row.data, tupleLen(), 1, file) != 1) {
+    void write_row(std::FILE* file, const SortEntry& entry) {
+        if (std::fwrite(entry.row->data, tupleLen(), 1, file) != 1) {
             throw UnixError();
+        }
+        const size_t nb = null_bytes();
+        if (nb > 0) {
+            std::vector<unsigned char> bm(nb, 0);
+            for (size_t i = 0; i < entry.nulls.size(); ++i) {
+                if (entry.nulls[i]) bm[i / 8] |= static_cast<unsigned char>(1u << (i % 8));
+            }
+            if (std::fwrite(bm.data(), nb, 1, file) != 1) {
+                throw UnixError();
+            }
         }
     }
 
     void read_head(size_t i) {
         auto row = std::make_shared<RmRecord>(tupleLen());
         if (std::fread(row->data, tupleLen(), 1, runs_[i].get()) == 1) {
-            merge_.push({i, std::move(row)});
+            const size_t nb = null_bytes();
+            std::vector<bool> flags(child_->cols().size(), false);
+            if (nb > 0) {
+                std::vector<unsigned char> bm(nb, 0);
+                if (std::fread(bm.data(), nb, 1, runs_[i].get()) != 1) {
+                    throw UnixError();
+                }
+                for (size_t c = 0; c < flags.size(); ++c) {
+                    flags[c] = ((bm[c / 8] >> (c % 8)) & 1u) != 0;
+                }
+            }
+            merge_.push({i, {std::move(row), std::move(flags)}});
         } else if (std::ferror(runs_[i].get())) {
             throw UnixError();
         }
@@ -88,7 +133,7 @@
         while (!merge_.empty()) {
             const auto row = merge_.top();
             merge_.pop();
-            write_row(output.get(), *row.row);
+            write_row(output.get(), row.entry);
             read_head(row.run);
         }
         runs_.clear();
@@ -97,7 +142,7 @@
 
     void sort_memory() {
         std::stable_sort(memory_.begin(), memory_.end(), [this](const auto& a, const auto& b) {
-            return compare(*a, *b) < 0;
+            return compare(a, b) < 0;
         });
     }
 
@@ -105,7 +150,7 @@
         sort_memory();
         auto run = temp_run();
         for (const auto& row : memory_) {
-            write_row(run.get(), *row);
+            write_row(run.get(), row);
         }
         memory_.clear();
         runs_.push_back(std::move(run));
@@ -118,7 +163,8 @@
     SortExecutor(std::unique_ptr<AbstractExecutor> child, const std::vector<SortKey>& keys,
                  std::optional<size_t> limit) : child_(std::move(child)), limit_(limit) {
         for (const auto& [column, descending] : keys) {
-            keys_.emplace_back(*get_col(child_->cols(), column), descending);
+            auto pos = get_col(child_->cols(), column);
+            keys_.emplace_back(std::make_pair(*pos, static_cast<size_t>(pos - child_->cols().begin())), descending);
         }
     }
 
@@ -139,7 +185,7 @@
         // 结果超过内存预算时生成磁盘归并段，输出时每段只保留一行。
         const size_t max_rows = std::max<size_t>(1, 8 * 1024 * 1024 / (tupleLen() + sizeof(RmRecord) + sizeof(void*)));
         for (; !child_->is_end(); child_->nextTuple()) {
-            memory_.push_back(child_->Next());
+            memory_.push_back({std::shared_ptr<RmRecord>(child_->Next().release()), capture_nulls()});
             if (memory_.size() == max_rows) {
                 spill();
             }
@@ -187,10 +233,15 @@
         if (keys_.empty()) {
             return child_->Next();
         }
-        return std::make_unique<RmRecord>(runs_.empty() ? *memory_[emitted_] : *merge_.top().row);
-    }
-
-    bool is_null(size_t column) const override { return keys_.empty() && child_->is_null(column); }
+        return std::make_unique<RmRecord>(runs_.empty() ? *memory_[emitted_].row : *merge_.top().entry.row);
+    }
+
+    bool is_null(size_t column) const override {
+        if (is_end()) return false;
+        if (keys_.empty()) return child_->is_null(column);
+        const auto& flags = runs_.empty() ? memory_[emitted_].nulls : merge_.top().entry.nulls;
+        return column < flags.size() && flags[column];
+    }
     size_t tupleLen() const override { return child_->tupleLen(); }
     const std::vector<ColMeta>& cols() const override { return child_->cols(); }
     Rid &rid() override { return _abstract_rid; }
```

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table u(id int not null, name char(8));
insert into u values(1, 'alice');
insert into u values(2, NULL);
select id, name from u order by id;
insert into u values(NULL, 'bob');
update u set id = NULL where id = 1;
update u set name = NULL where id = 1;
select id, name from u where id = 1;
```

**结果核对（output.txt 增量）**

```text
--- 第 4 条 ---
| id | name |
| 1 | alice |
| 2 | NULL |
--- 第 5 条 ---
failure
--- 第 6 条 ---
failure
--- 第 8 条 ---
| id | name |
| 1 | NULL |
```

> **预期失败**：以上 `insert into u values(NULL, 'bob');`、`update u set id = NULL where id = 1;` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：30 DATE 与 TIME](./30_DATE_与_TIME.md) | [下一篇：32 PRIMARY KEY 主键 →](./32_PRIMARY_KEY_主键.md)
