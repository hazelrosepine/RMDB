# 04 LIKE 与 NOT LIKE

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：03 NOT BETWEEN 否定闭区间](./03_NOT_BETWEEN_否定闭区间.md) | [下一篇：05 IN 与 NOT IN 字面量列表 →](./05_IN_与_NOT_IN_字面量列表.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 1 章 · 比较运算与 WHERE |
| 补丁编号与难度 | `05.patch` （高频 · 中） |
| SQL 写法 | `... LIKE .../... NOT LIKE ...` |
| 验收记录 | 9 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：模式比较的右侧长度和列宽相互独立。
- **代码变更**：绑定字符列后执行通配符匹配，百分号可匹配空串，下划线匹配一个字符。

## 代码文件修改顺序

1. `src/parser/lex.l`。识别 `LIKE` 和 `NOT`，让语法层能区分正向与否定的模式匹配。
2. `src/parser/yacc.y`。把列与模式字符串规约为比较节点，并在节点中区分 `LIKE` 和 `NOT LIKE`。
3. `src/parser/ast.h`。为两种模式比较增加运算符枚举，让语法树能保留各自的语义。
4. `src/parser/ast_printer.h`。补齐新运算符的显示名称，便于在语法树输出中辨认两种条件。
5. `src/common/common.h`。为执行用的比较运算增加对应枚举，供绑定后的条件使用。
6. `src/analyze/analyze.cpp`。将语法运算符映射到执行运算符，校验左侧为字符列，并按模式自身长度保留右值。
7. `src/optimizer/planner.cpp`。仅将有序大小比较识别为索引范围条件，避免把模式匹配误判为范围扫描。
8. `src/execution/executor_abstract.h`。实现百分号和下划线的通配规则，并根据比较运算选择返回匹配结果或其反值。

## 完整代码 Diff

### `src/parser/lex.l`

```diff
diff --git a/src/parser/lex.l b/src/parser/lex.l
--- a/src/parser/lex.l
+++ b/src/parser/lex.l
@@ -96,6 +96,8 @@
 "SET" { return SET; /* 引出 UPDATE 的赋值项。 */ }
 "SELECT" { return SELECT; /* 查询数据。 */ }
 "COUNT" { return COUNT; /* 计数聚合函数。 */ }
+"LIKE" { return LIKE; }
+"NOT" { return NOT; }
 "MIN" { return MIN; /* 最小值聚合函数。 */ }
 "MAX" { return MAX; /* 最大值聚合函数。 */ }
 "SUM" { return SUM; /* 求和聚合函数。 */ }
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
+%token LIKE NOT
 // 声明双字符比较符、输入状态以及其余关键字。
 %token LEQ NEQ GEQ T_EOF INVALID_INPUT BIGINT DATETIME COUNT MIN MAX SUM AS LIMIT
 
@@ -331,6 +332,14 @@
     {
         $$ = std::make_shared<BinaryExpr>($1, $2, $3);
     }
+    |   col LIKE VALUE_STRING
+    {
+        $$ = std::make_shared<BinaryExpr>($1, SV_OP_LIKE, std::make_shared<StringLit>($3));
+    }
+    |   col NOT LIKE VALUE_STRING
+    {
+        $$ = std::make_shared<BinaryExpr>($1, SV_OP_NOT_LIKE, std::make_shared<StringLit>($4));
+    }
     ;
 
 /* 允许省略 WHERE，也可返回 WHERE 后的条件列表。 */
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
+    SV_OP_GE, SV_OP_LIKE, SV_OP_NOT_LIKE  // 大于等于（>=）。
 };
 
 // ORDER BY 中一项排序键的方向。
```

### `src/common/common.h`

```diff
diff --git a/src/common/common.h b/src/common/common.h
--- a/src/common/common.h
+++ b/src/common/common.h
@@ -106,7 +106,7 @@
     }
 };
 
-enum CompOp { OP_EQ, OP_NE, OP_LT, OP_GT, OP_LE, OP_GE };
+enum CompOp { OP_EQ, OP_NE, OP_LT, OP_GT, OP_LE, OP_GE, OP_LIKE, OP_NOT_LIKE };
 
 // 分析后的谓词绑定了参与比较的列，右侧可以是常量或另一列。
 struct Condition {
```

### `src/analyze/analyze.cpp`

```diff
diff --git a/src/analyze/analyze.cpp b/src/analyze/analyze.cpp
--- a/src/analyze/analyze.cpp
+++ b/src/analyze/analyze.cpp
@@ -194,6 +194,11 @@
         TabMeta &lhs_tab = sm_manager_->db_.get_table(cond.lhs_col.tab_name);
         auto lhs_col = lhs_tab.get_col(cond.lhs_col.col_name);
         ColType lhs_type = lhs_col->type;
+        if (cond.op == OP_LIKE || cond.op == OP_NOT_LIKE) {
+            if (lhs_type != TYPE_STRING) throw IncompatibleTypeError("LIKE", coltype2str(lhs_type));
+            cond.rhs_val.init_raw(std::max<size_t>(1, cond.rhs_val.str_val.size()));
+            continue;
+        }
         ColType rhs_type;
         if (cond.is_rhs_val) {
             // 带引号的日期字面量保留字符串形式，直到知道目标列是 DATETIME。
@@ -255,6 +260,7 @@
     std::map<ast::SvCompOp, CompOp> m = {
         {ast::SV_OP_EQ, OP_EQ}, {ast::SV_OP_NE, OP_NE}, {ast::SV_OP_LT, OP_LT},
         {ast::SV_OP_GT, OP_GT}, {ast::SV_OP_LE, OP_LE}, {ast::SV_OP_GE, OP_GE},
+        {ast::SV_OP_LIKE, OP_LIKE}, {ast::SV_OP_NOT_LIKE, OP_NOT_LIKE},
     };
     return m.at(op);
 }
```

### `src/optimizer/planner.cpp`

```diff
diff --git a/src/optimizer/planner.cpp b/src/optimizer/planner.cpp
--- a/src/optimizer/planner.cpp
+++ b/src/optimizer/planner.cpp
@@ -39,7 +39,7 @@
                     continue;
                 }
                 equal |= cond.op == OP_EQ;
-                range |= cond.op != OP_NE && cond.op != OP_EQ;
+                range |= cond.op == OP_GT || cond.op == OP_GE || cond.op == OP_LT || cond.op == OP_LE;
             }
             matched += equal || range;
             if (!equal) {
```

### `src/execution/executor_abstract.h`

```diff
diff --git a/src/execution/executor_abstract.h b/src/execution/executor_abstract.h
--- a/src/execution/executor_abstract.h
+++ b/src/execution/executor_abstract.h
@@ -91,7 +91,10 @@
                 rhs_len = rhs.len;
             }
 
-            if (lhs.type == TYPE_STRING) {
+            if (condition.op == OP_LIKE || condition.op == OP_NOT_LIKE) {
+                const bool match = like_match(string_at(lhs_data, lhs.len), condition.rhs_val.str_val);
+                if (match != (condition.op == OP_LIKE)) return false;
+            } else if (lhs.type == TYPE_STRING) {
                 if (!compare(string_at(lhs_data, lhs.len), string_at(rhs_data, rhs_len), condition.op)) {
                     return false;
                 }
@@ -109,6 +112,18 @@
     }
 
    private:
+    static bool like_match(std::string_view text, std::string_view pattern) {
+        size_t i = 0, j = 0, star = std::string_view::npos, restart = 0;
+        while (i < text.size()) {
+            if (j < pattern.size() && pattern[j] == '%') { star = j++; restart = i; }
+            else if (j < pattern.size() && (pattern[j] == '_' || pattern[j] == text[i])) { ++i; ++j; }
+            else if (star != std::string_view::npos) { j = star + 1; i = ++restart; }
+            else return false;
+        }
+        while (j < pattern.size() && pattern[j] == '%') ++j;
+        return j == pattern.size();
+    }
+
     // 按 CompOp 对两个值执行相等、大小等比较，未知操作符会抛出异常。
     template <typename T>
     static bool compare(const T& lhs, const T& rhs, CompOp op) {
@@ -119,6 +134,7 @@
             case OP_GT: return lhs > rhs;
             case OP_LE: return lhs <= rhs;
             case OP_GE: return lhs >= rhs;
+            default: break;
         }
         throw InternalError("Unexpected comparison operator");
     }
```

### `src/parser/ast_printer.h`

```diff
diff --git a/src/parser/ast_printer.h b/src/parser/ast_printer.h
--- a/src/parser/ast_printer.h
+++ b/src/parser/ast_printer.h
@@ -60,6 +60,7 @@
                 {SV_OP_GT, ">"},
                 {SV_OP_LE, "<="},
                 {SV_OP_GE, ">="},
+                {SV_OP_LIKE, "LIKE"}, {SV_OP_NOT_LIKE, "NOT LIKE"},
         };
         return m.at(op);
     }
```

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table t(id int, b bigint, x float, s char(8));
insert into t values(1, 3000000000, 1.0, 'abc');
insert into t values(3, -3000000001, 3.0, 'a_c');
insert into t values(5, 0, 3.0, 'zz');
select id from t where s like 'a%' order by id;
select id from t where s like 'a_c' order by id;
select id from t where s not like 'a%' order by id;
select id from t where s like '%z' order by id;
select id from t where id like '1%';
```

**结果核对（output.txt 增量）**

```text
--- 第 5 条 ---
| id |
| 1 |
| 3 |
--- 第 6 条 ---
| id |
| 1 |
| 3 |
--- 第 7 条 ---
| id |
| 5 |
--- 第 8 条 ---
| id |
| 5 |
--- 第 9 条 ---
failure
```

> **预期失败**：以上 `select id from t where id like '1%';` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：03 NOT BETWEEN 否定闭区间](./03_NOT_BETWEEN_否定闭区间.md) | [下一篇：05 IN 与 NOT IN 字面量列表 →](./05_IN_与_NOT_IN_字面量列表.md)
