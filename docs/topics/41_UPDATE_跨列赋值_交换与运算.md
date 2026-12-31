# 41 UPDATE 跨列赋值、交换与运算

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：40 SELECT 与 WHERE 算术表达式](./40_SELECT_与_WHERE_算术表达式.md) | [下一篇：42 CASE WHEN、THEN、ELSE →](./42_CASE_WHEN_THEN_ELSE.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 4 章 · 标量表达式 |
| 补丁编号与难度 | `33.patch` （高频 · 中） |
| SQL 写法 | `UPDATE ... SET a = b, b = a/SET a = a + ...` |
| 验收记录 | 7 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：同一行所有右值都应读取更新前的记录。
- **代码变更**：从旧记录取值并先计算全部新行，检查除零和溢出后再写入。

## 代码文件修改顺序

1. `src/parser/lex.l`。识别新增的算术符号并保留数值的显式符号信息，供赋值表达式区分符号与运算。
2. `src/parser/yacc.y`。允许 SET 右侧引用列和使用四则运算，使跨列赋值与交换进入同一语法。
3. `src/parser/ast.h`。定义算术表达式节点，并为 SET 子句保存通用表达式。
4. `src/common/common.h`。为已绑定赋值增加列或字面量操作数，使执行器能读取正确的输入。
5. `src/analyze/analyze.cpp`。绑定 SET 右侧的列和值，并将算术符号和操作数写进执行用赋值结构。
6. `src/execution/executor_update.h`。从旧记录计算所有右值，先检查除零和溢出及候选行，再执行写入。

## 完整代码 Diff

### `src/parser/lex.l`

```diff
diff --git a/src/parser/lex.l b/src/parser/lex.l
--- a/src/parser/lex.l
+++ b/src/parser/lex.l
@@ -58,7 +58,7 @@
     /* 匹配一对单引号及中间内容，按首个结束单引号截断。 */
 value_string '[^']*'
     /* 以字符本身作为记号编号的分隔符、通配符和运算符。 */
-single_op ";"|"("|")"|","|"*"|"="|">"|"<"|"."
+single_op "+"|"-"|"/"|";"|"("|")"|","|"*"|"="|">"|"<"|"."
 
     /* 块注释的独占状态，进入后只运行标有 STATE_COMMENT 的规则。 */
 %x STATE_COMMENT
```

### `src/parser/yacc.y`

```diff
diff --git a/src/parser/yacc.y b/src/parser/yacc.y
--- a/src/parser/yacc.y
+++ b/src/parser/yacc.y
@@ -47,7 +47,7 @@
 %type <sv_fields> fieldList
 %type <sv_type_len> type
 %type <sv_comp_op> op
-%type <sv_expr> expr
+%type <sv_expr> expr assignmentExpr
 %type <sv_val> value
 %type <sv_vals> valueList
 %type <sv_str> tbName colName
@@ -433,9 +433,18 @@
 
 /* 从目标列名及等号右边的字面量生成一项赋值。 */
 setClause:
-        colName '=' value
+        colName '=' assignmentExpr
     {
         $$ = std::make_shared<SetClause>($1, $3);
+    }
+    ;
+
+assignmentExpr:
+        expr
+    |   col '+' expr { $$ = std::make_shared<Arithmetic>($1, '+', $3); }
+    |   col '-' expr { $$ = std::make_shared<Arithmetic>($1, '-', $3); }
+    |   col '*' expr { $$ = std::make_shared<Arithmetic>($1, '*', $3); }
+    |   col '/' expr { $$ = std::make_shared<Arithmetic>($1, '/', $3);
     }
     ;
```

### `src/parser/ast.h`

```diff
diff --git a/src/parser/ast.h b/src/parser/ast.h
--- a/src/parser/ast.h
+++ b/src/parser/ast.h
@@ -208,12 +208,17 @@
 };
 
 // UPDATE 中的一项赋值，列和值的类型匹配在 Analyze 阶段处理。
+struct Arithmetic : public Expr {
+    std::shared_ptr<Expr> lhs, rhs; char op;
+    Arithmetic(std::shared_ptr<Expr> l, char o, std::shared_ptr<Expr> r) : lhs(std::move(l)), rhs(std::move(r)), op(o) {}
+};
+
 struct SetClause : public TreeNode {
     std::string col_name;  // 要修改的列名。
-    std::shared_ptr<Value> val;  // 等号右侧要写入的字面量。
+    std::shared_ptr<Expr> val;  // 等号右侧要写入的字面量。
 
     // 保存 UPDATE 的一项 SET 赋值，包括目标列名和值。
-    SetClause(std::string col_name_, std::shared_ptr<Value> val_) :
+    SetClause(std::string col_name_, std::shared_ptr<Expr> val_) :
             col_name(std::move(col_name_)), val(std::move(val_)) {}
 };
```

### `src/defs.h`

```diff
diff --git a/src/defs.h b/src/defs.h
--- a/src/defs.h
+++ b/src/defs.h
@@ -46,7 +46,7 @@
 
 enum ColType {
     // 元数据保存枚举整数值，新增类型追加在末尾。
-    TYPE_INT, TYPE_FLOAT, TYPE_STRING, TYPE_BIGINT, TYPE_DATETIME
+    TYPE_INT, TYPE_FLOAT, TYPE_STRING, TYPE_BIGINT, TYPE_DATETIME, TYPE_DOUBLE
 };
 
 inline bool is_integer_type(ColType type) {
@@ -58,6 +58,7 @@
     std::map<ColType, std::string> m = {
             {TYPE_INT,    "INT"},
             {TYPE_FLOAT,  "FLOAT"},
+            {TYPE_DOUBLE, "DOUBLE"},
             {TYPE_STRING, "STRING"},
             {TYPE_BIGINT, "BIGINT"},
             {TYPE_DATETIME, "DATETIME"}
```

### `src/common/common.h`

```diff
diff --git a/src/common/common.h b/src/common/common.h
--- a/src/common/common.h
+++ b/src/common/common.h
@@ -56,9 +56,11 @@
     }
 
     // 将 Value 标记为 FLOAT，并保存浮点值。
-    void set_float(float float_val_) {
+    double precise_real = 0;
+    void set_float(double float_val_) {
         type = TYPE_FLOAT;
-        float_val = float_val_;
+        precise_real = float_val_;
+        float_val = static_cast<float>(float_val_);
     }
 
     // 将 Value 标记为字符串，并接收字符串内容。
@@ -69,7 +71,11 @@
 
     // INSERT 和 UPDATE 共用写入检查。普通整数字面量可无损扩宽到 BIGINT。
     void coerce_for_assignment(ColType column_type) {
-        if (column_type == TYPE_BIGINT && type == TYPE_INT) {
+        if (column_type == TYPE_DOUBLE && (type == TYPE_FLOAT || is_integer_type(type))) {
+            if (type == TYPE_INT) precise_real = int_val;
+            if (type == TYPE_BIGINT) precise_real = static_cast<double>(bigint_val);
+            type = TYPE_DOUBLE;
+        } else if (column_type == TYPE_BIGINT && type == TYPE_INT) {
             set_bigint(int_val);
         } else if (column_type == TYPE_DATETIME && type == TYPE_STRING) {
             datetime_val = parse_datetime(str_val);
@@ -93,6 +99,9 @@
         } else if (type == TYPE_DATETIME) {
             assert(len == sizeof(datetime_val));
             std::memcpy(raw->data, &datetime_val, sizeof(datetime_val));
+        } else if (type == TYPE_DOUBLE) {
+            assert(len == sizeof(precise_real));
+            std::memcpy(raw->data, &precise_real, sizeof(precise_real));
         } else if (type == TYPE_FLOAT) {
             assert(len == sizeof(float));
             *(float *)(raw->data) = float_val;
@@ -118,7 +127,12 @@
 };
 
 // 执行层通过绑定后的目标列和编码值来更新记录的指定字段。
+struct AssignmentOperand { std::optional<TabCol> column; Value literal{}; };
+
 struct SetClause {
     TabCol lhs;
     Value rhs;
+    std::optional<AssignmentOperand> source;
+    std::optional<AssignmentOperand> other;
+    char arithmetic = '\0';
 };
```

### `src/analyze/analyze.cpp`

```diff
diff --git a/src/analyze/analyze.cpp b/src/analyze/analyze.cpp
--- a/src/analyze/analyze.cpp
+++ b/src/analyze/analyze.cpp
@@ -78,7 +78,22 @@
         query->set_clauses.reserve(x->set_clauses.size());
         for (const auto& assignment : x->set_clauses) {
             const auto column = table.get_col(assignment->col_name);
-            Value value = convert_sv_value(assignment->val);
+            const auto bind_op = [&](const std::shared_ptr<ast::Expr>& e) {
+                AssignmentOperand op;
+                if (auto c = std::dynamic_pointer_cast<ast::Col>(e)) op.column = check_column(table.cols, {c->tab_name, c->col_name});
+                else op.literal = convert_sv_value(std::dynamic_pointer_cast<ast::Value>(e));
+                return op;
+            };
+            TabCol lhs{x->tab_name, assignment->col_name};
+            if (auto ar = std::dynamic_pointer_cast<ast::Arithmetic>(assignment->val)) {
+                SetClause item{lhs, {}}; item.source = bind_op(ar->lhs); item.other = bind_op(ar->rhs); item.arithmetic = ar->op;
+                query->set_clauses.push_back(std::move(item)); continue;
+            }
+            if (std::dynamic_pointer_cast<ast::Col>(assignment->val)) {
+                SetClause item{lhs, {}}; item.source = bind_op(assignment->val);
+                query->set_clauses.push_back(std::move(item)); continue;
+            }
+            Value value = convert_sv_value(std::dynamic_pointer_cast<ast::Value>(assignment->val));
             // 浮点列接受整数字面量，例如 SET score = 0。
             if (column->type == TYPE_FLOAT && value.type == TYPE_INT) {
                 value.set_float(static_cast<float>(value.int_val));
@@ -208,7 +223,10 @@
             rhs_type = rhs_col->type;
         }
         // 允许 INT 与 BIGINT 比较。右侧常量保留自己的类型和字节宽度。
+        const auto is_dbl_in = [](ColType t) { return t == TYPE_FLOAT || is_integer_type(t); };
         const bool mixed_numeric =
+            (lhs_type == TYPE_DOUBLE && is_dbl_in(rhs_type)) ||
+            (rhs_type == TYPE_DOUBLE && is_dbl_in(lhs_type)) ||
             (is_integer_type(lhs_type) && is_integer_type(rhs_type)) ||
             (lhs_type == TYPE_INT && rhs_type == TYPE_FLOAT) ||
             (lhs_type == TYPE_FLOAT && rhs_type == TYPE_INT);
@@ -221,6 +239,8 @@
                 raw_len = sizeof(int);
             } else if (rhs_type == TYPE_BIGINT) {
                 raw_len = sizeof(std::int64_t);
+            } else if (rhs_type == TYPE_DOUBLE) {
+                raw_len = sizeof(double);
             } else if (rhs_type == TYPE_FLOAT) {
                 raw_len = sizeof(float);
             }
```

### `src/execution/executor_abstract.h`

```diff
diff --git a/src/execution/executor_abstract.h b/src/execution/executor_abstract.h
--- a/src/execution/executor_abstract.h
+++ b/src/execution/executor_abstract.h
@@ -137,9 +137,8 @@
 
     // 保留原有 INT 与 FLOAT 的比较规则。
     static double number_at(const char* data, ColType type) {
-        if (type == TYPE_INT) {
-            return static_cast<double>(integer_at(data, type));
-        }
+        if (is_integer_type(type)) return static_cast<double>(integer_at(data, type));
+        if (type == TYPE_DOUBLE) { double v; std::memcpy(&v, data, sizeof(v)); return v; }
         float value;
         std::memcpy(&value, data, sizeof(value));
         return value;
```

### `src/execution/executor_update.h`

```diff
diff --git a/src/execution/executor_update.h b/src/execution/executor_update.h
--- a/src/execution/executor_update.h
+++ b/src/execution/executor_update.h
@@ -12,6 +12,8 @@
 
 #include <cstring>
 #include <unordered_set>
+#include <cmath>
+#include <limits>
 
 #include "execution_defs.h"
 #include "execution_manager.h"
@@ -29,7 +31,54 @@
     std::vector<SetClause> set_clauses_;
     SmManager *sm_manager_;
 
+    Value read_operand(const AssignmentOperand& op, const RmRecord& row) {
+        if (!op.column) return op.literal;
+        const auto col = tab_.get_col(op.column->col_name);
+        const char* f = row.data + col->offset;
+        Value r{}; r.type = col->type;
+        if (col->type == TYPE_INT) std::memcpy(&r.int_val, f, sizeof(r.int_val));
+        else if (col->type == TYPE_BIGINT) std::memcpy(&r.bigint_val, f, sizeof(r.bigint_val));
+        else if (col->type == TYPE_DOUBLE) std::memcpy(&r.precise_real, f, sizeof(r.precise_real));
+        else if (col->type == TYPE_FLOAT) { std::memcpy(&r.float_val, f, sizeof(r.float_val)); r.precise_real = r.float_val; }
+        else if (col->type == TYPE_STRING) { std::string_view t(f, col->len); r.str_val = t.substr(0, t.find('\0')); }
+        else std::memcpy(&r.datetime_val, f, sizeof(r.datetime_val));
+        return r;
+    }
+
    public:
+    static Value arithmetic(Value left, char op, const Value& right, ColType target) {
+        const auto integer = [](const Value& v) -> std::int64_t {
+            if (v.type == TYPE_BIGINT) return v.bigint_val;
+            if (v.type == TYPE_INT) return v.int_val;
+            throw RMDBError("Integer arithmetic requires integer inputs");
+        };
+        if (is_integer_type(target)) {
+            const __int128 a = integer(left), b = integer(right);
+            if ((op == '/' || op == '%') && b == 0) throw RMDBError("Division by zero");
+            const __int128 r = op == '%' ? a % b : op == '+' ? a + b : op == '-' ? a - b : op == '*' ? a * b : a / b;
+            if (target == TYPE_INT) {
+                if (r < INT32_MIN || r > INT32_MAX) throw BigIntOverflowError();
+                left.set_int(static_cast<int>(r));
+            } else {
+                if (r < INT64_MIN || r > INT64_MAX) throw BigIntOverflowError();
+                left.set_bigint(static_cast<std::int64_t>(r));
+            }
+            return left;
+        }
+        if (target != TYPE_FLOAT && target != TYPE_DOUBLE) throw RMDBError("Arithmetic target must be numeric");
+        const auto real = [&](const Value& v) -> long double {
+            if (v.type == TYPE_FLOAT || v.type == TYPE_DOUBLE) return v.precise_real;
+            return integer(v);
+        };
+        const auto a = real(left), b = real(right);
+        if ((op == '/' || op == '%') && b == 0) throw RMDBError("Division by zero");
+        const auto r = op == '%' ? std::fmod(a, b) : op == '+' ? a + b : op == '-' ? a - b : op == '*' ? a * b : a / b;
+        if (!std::isfinite(r) || std::abs(r) > (target == TYPE_FLOAT ? std::numeric_limits<float>::max() : std::numeric_limits<double>::max()))
+            throw RMDBError("Arithmetic result out of range");
+        left.set_float(static_cast<double>(r));
+        return left;
+    }
+
     // 保存目标表、记录文件句柄、SET 赋值和待更新的 RID 列表。
     UpdateExecutor(SmManager *sm_manager, const std::string &tab_name, std::vector<SetClause> set_clauses,
                    std::vector<Condition> conds, std::vector<Rid> rids, Context *context) {
@@ -69,7 +118,12 @@
             RmRecord after(*before);
             for (const auto& assignment : set_clauses_) {
                 const auto col = tab_.get_col(assignment.lhs.col_name);
-                std::memcpy(after.data + col->offset, assignment.rhs.raw->data, col->len);
+                if (!assignment.source) { std::memcpy(after.data + col->offset, assignment.rhs.raw->data, col->len); continue; }
+                auto value = read_operand(*assignment.source, *before);
+                if (assignment.other) value = arithmetic(std::move(value), assignment.arithmetic, read_operand(*assignment.other, *before), col->type);
+                if (col->type == TYPE_FLOAT && value.type == TYPE_INT) value.set_float(value.int_val);
+                value.coerce_for_assignment(col->type); value.init_raw(col->len);
+                std::memcpy(after.data + col->offset, value.raw->data, col->len);
             }
             sm_manager_->check_index_keys(tab_, after.data, &rid, txn, lock_mgr);
             for (size_t i = 0; i < tab_.indexes.size(); ++i) {
```

### `src/execution/execution_manager.cpp`

```diff
diff --git a/src/execution/execution_manager.cpp b/src/execution/execution_manager.cpp
--- a/src/execution/execution_manager.cpp
+++ b/src/execution/execution_manager.cpp
@@ -184,6 +184,9 @@
                 std::int64_t value;
                 std::memcpy(&value, rec_buf, sizeof(value));
                 col_str = format_datetime(value);
+            } else if (col.type == TYPE_DOUBLE) {
+                double value; std::memcpy(&value, rec_buf, sizeof(value));
+                col_str = std::to_string(value);
             } else if (col.type == TYPE_FLOAT) {
                 float value;
                 std::memcpy(&value, rec_buf, sizeof(value));
```

### `src/index/ix_index_handle.h`

```diff
diff --git a/src/index/ix_index_handle.h b/src/index/ix_index_handle.h
--- a/src/index/ix_index_handle.h
+++ b/src/index/ix_index_handle.h
@@ -34,6 +34,10 @@
             std::int64_t rhs;
             std::memcpy(&lhs, a, sizeof(lhs));
             std::memcpy(&rhs, b, sizeof(rhs));
+            return (lhs > rhs) - (lhs < rhs);
+        }
+        case TYPE_DOUBLE: {
+            double lhs, rhs; std::memcpy(&lhs, a, sizeof(lhs)); std::memcpy(&rhs, b, sizeof(rhs));
             return (lhs > rhs) - (lhs < rhs);
         }
         case TYPE_FLOAT: {
```

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table p(id int, a int, b int);
insert into p values(1, 10, 20);
update p set a = b, b = a where id = 1;
select a, b from p where id = 1;
update p set a = a + 5, b = b * 2 where id = 1;
select a, b from p where id = 1;
update p set a = a / 0 where id = 1;
```

**结果核对（output.txt 增量）**

```text
--- 第 4 条 ---
| a | b |
| 20 | 10 |
--- 第 6 条 ---
| a | b |
| 25 | 20 |
--- 第 7 条 ---
failure
```

> **预期失败**：以上 `update p set a = a / 0 where id = 1;` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：40 SELECT 与 WHERE 算术表达式](./40_SELECT_与_WHERE_算术表达式.md) | [下一篇：42 CASE WHEN、THEN、ELSE →](./42_CASE_WHEN_THEN_ELSE.md)
