# 64 指定列 INSERT

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：63 多行 INSERT VALUES](./63_多行_INSERT_VALUES.md) | [下一篇：65 EXPLAIN 查询计划 →](./65_EXPLAIN_查询计划.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 6 章 · 表管理、数据写入和诊断 |
| 补丁编号与难度 | `27.patch` （高频 · 易） |
| SQL 写法 | `INSERT INTO t(col, ...) VALUES (...)` |
| 验收记录 | 5 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：VALUES 的位置由显式的目标列列表决定。
- **代码变更**：绑定和校验列名，然后将各列值重新排到物理字段位置。

## 代码文件修改顺序

1. `src/parser/yacc.y`。读取 VALUES 之前的目标列列表，使分析阶段知道每个值对应的字段。
2. `src/analyze/analyze.cpp`。校验列名和输入数量，按显式列顺序建立到物理字段的映射并重排每行。

## 完整代码 Diff

### `src/parser/yacc.y`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -179,6 +179,10 @@</div>
<div class="sbs-row sbs-ctx">        // 保留待插入的表名及一行的值列表。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;InsertStmt&gt;($3, $6);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    |   DELETE FROM tbName optWhereClause</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 保留目标表名和可选的筛选条件。</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -179,6 +179,10 @@</div>
<div class="sbs-row sbs-ctx">        // 保留待插入的表名及一行的值列表。</div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;InsertStmt&gt;($3, $6);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    |   INSERT INTO tbName '(' colNameList ')' VALUES '(' valueList ')'</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        auto s = std::make_shared&lt;InsertStmt&gt;($3, $9); s-&gt;columns = std::move($5); $$ = std::move(s);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">    |   DELETE FROM tbName optWhereClause</div>
<div class="sbs-row sbs-ctx">    {</div>
<div class="sbs-row sbs-ctx">        // 保留目标表名和可选的筛选条件。</div>
</div></div>
</div>
</div>

### `src/parser/ast.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -241,6 +241,7 @@</div>
<div class="sbs-row sbs-ctx">// INSERT 语句节点。</div>
<div class="sbs-row sbs-ctx">struct InsertStmt : public TreeNode {</div>
<div class="sbs-row sbs-ctx">    std::string tab_name;  // 接收新行的表名。</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;Value&gt;&gt; vals;  // VALUES 括号内按输入顺序排列的字面量。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保存 INSERT 的目标表名及按顺序排列的待插入值。</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -241,6 +241,7 @@</div>
<div class="sbs-row sbs-ctx">// INSERT 语句节点。</div>
<div class="sbs-row sbs-ctx">struct InsertStmt : public TreeNode {</div>
<div class="sbs-row sbs-ctx">    std::string tab_name;  // 接收新行的表名。</div>
<div class="sbs-row sbs-add">    std::vector&lt;std::string&gt; columns;</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;std::shared_ptr&lt;Value&gt;&gt; vals;  // VALUES 括号内按输入顺序排列的字面量。</div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保存 INSERT 的目标表名及按顺序排列的待插入值。</div>
</div></div>
</div>
</div>

### `src/analyze/analyze.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/analyze/analyze.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -95,10 +95,21 @@</div>
<div class="sbs-row sbs-ctx">        get_clause(x-&gt;conds, query-&gt;conds);</div>
<div class="sbs-row sbs-ctx">        check_clause({x-&gt;tab_name}, query-&gt;conds);        </div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::InsertStmt&gt;(parse)) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        // 处理insert 的values值</div>
<div class="sbs-row sbs-del">        for (auto &amp;sv_val : x-&gt;vals) {</div>
<div class="sbs-row sbs-del">            query-&gt;values.push_back(convert_sv_value(sv_val));</div>
<div class="sbs-row sbs-del">        }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    } else {</div>
<div class="sbs-row sbs-ctx">        // do nothing</div>
<div class="sbs-row sbs-ctx">    }</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/analyze/analyze.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -95,10 +95,21 @@</div>
<div class="sbs-row sbs-ctx">        get_clause(x-&gt;conds, query-&gt;conds);</div>
<div class="sbs-row sbs-ctx">        check_clause({x-&gt;tab_name}, query-&gt;conds);        </div>
<div class="sbs-row sbs-ctx">    } else if (auto x = std::dynamic_pointer_cast&lt;ast::InsertStmt&gt;(parse)) {</div>
<div class="sbs-row sbs-add">        auto&amp; tab = sm_manager_-&gt;db_.get_table(x-&gt;tab_name);</div>
<div class="sbs-row sbs-add">        std::vector&lt;size_t&gt; order;</div>
<div class="sbs-row sbs-add">        if (x-&gt;columns.empty()) {</div>
<div class="sbs-row sbs-ctx">        // 处理insert 的values值</div>
<div class="sbs-row sbs-add">        for (size_t i = 0; i &lt; tab.cols.size(); ++i) order.push_back(i);</div>
<div class="sbs-row sbs-add">        } else {</div>
<div class="sbs-row sbs-add">            for (const auto &amp;c : x-&gt;columns) {</div>
<div class="sbs-row sbs-add">                size_t idx = tab.get_col(c) - tab.cols.begin();</div>
<div class="sbs-row sbs-add">                if (std::find(order.begin(), order.end(), idx) != order.end()) throw RMDBError("Duplicate target column: " + c);</div>
<div class="sbs-row sbs-add">                order.push_back(idx);</div>
<div class="sbs-row sbs-add">            }</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-add">        if (order.size() != tab.cols.size() || x-&gt;vals.size() != order.size()) throw InvalidValueCountError();</div>
<div class="sbs-row sbs-add">            query-&gt;values.resize(tab.cols.size());</div>
<div class="sbs-row sbs-add">        for (size_t i = 0; i &lt; order.size(); ++i) query-&gt;values[order[i]] = convert_sv_value(x-&gt;vals[i]);</div>
<div class="sbs-row sbs-ctx">    } else {</div>
<div class="sbs-row sbs-ctx">        // do nothing</div>
<div class="sbs-row sbs-ctx">    }</div>
</div></div>
</div>
</div>

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table n(id int, s char(8), x float);
insert into n(s, x, id) values('hi', 2.5, 7);
select id, s, x from n;
insert into n(id, id, s) values(1, 2, 'a');
insert into n(id) values(1);
```

**结果核对（output.txt 增量）**

```text
--- 第 3 条 ---
| id | s | x |
| 7 | hi | 2.500000 |
--- 第 4 条 ---
failure
--- 第 5 条 ---
failure
```

> **预期失败**：以上 `insert into n(id, id, s) values(1, 2, 'a');`、`insert into n(id) values(1);` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：63 多行 INSERT VALUES](./63_多行_INSERT_VALUES.md) | [下一篇：65 EXPLAIN 查询计划 →](./65_EXPLAIN_查询计划.md)
