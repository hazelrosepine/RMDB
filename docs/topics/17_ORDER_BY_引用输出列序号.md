# 17 ORDER BY 引用输出列序号

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：16 ORDER BY 引用列别名](./16_ORDER_BY_引用列别名.md) | [下一篇：18 LIMIT OFFSET 与 LIMIT 逗号写法 →](./18_LIMIT_OFFSET_与_LIMIT_逗号写法.md)

| 项目 | 内容 |
| --- | --- |
| 所属章节 | 第 2 章 · 聚合、排序和去重 |
| 补丁编号与难度 | `50.patch` （高频 · 易） |
| SQL 写法 | `ORDER BY 2 DESC` |
| 同构变体 | ORDER BY 列别名 |
| 验收记录 | 7 条 SQL 独立基线验收通过（含准备语句，测完已复原）。 |

## 背景与修改思路

- **原因**：序号引用选择列表中的位置，可能指向普通列、计算列或聚合列。
- **代码变更**：解析从 1 开始的序号，规划时校验上界，并按绑定后的输出位置排序。
- **实现范围**：支持与 ASC、DESC、多个排序键和 LIMIT 合用。

## 代码文件修改顺序

1. `src/parser/yacc.y`。接受正整数排序位置和可选方向，在解析时拒绝序号 0。
2. `src/parser/ast.h`。保留排序项的列序号，供计划器区分名称引用与位置引用。
3. `src/optimizer/plan.h`。允许排序键引用已绑定的字段或子算子的字段位置。
4. `src/optimizer/planner.cpp`。按投影顺序或聚合输出顺序查找序号，并检查是否超出范围。
5. `src/execution/execution_sort.h`。针对位置排序键直接使用子算子的对应列元数据，复用原排序算法。

## 完整代码 Diff

### `src/parser/yacc.y`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -499,6 +499,11 @@</div>
<div class="sbs-row sbs-ctx">    { </div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;OrderBy&gt;($1, $2);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    ;   </div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 识别升序、降序或省略方向，计划器把省略方向当作升序。 */</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/yacc.y</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -499,6 +499,11 @@</div>
<div class="sbs-row sbs-ctx">    { </div>
<div class="sbs-row sbs-ctx">        $$ = std::make_shared&lt;OrderBy&gt;($1, $2);</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-add">    | VALUE_INT opt_asc_desc</div>
<div class="sbs-row sbs-add">    {</div>
<div class="sbs-row sbs-add">        if ($1 &lt;= 0) { YYERROR; }</div>
<div class="sbs-row sbs-add">        $$ = std::make_shared&lt;OrderBy&gt;(static_cast&lt;size_t&gt;($1), $2);</div>
<div class="sbs-row sbs-add">    }</div>
<div class="sbs-row sbs-ctx">    ;   </div>
<div class="sbs-row sbs-ctx">&nbsp;</div>
<div class="sbs-row sbs-ctx">/* 识别升序、降序或省略方向，计划器把省略方向当作升序。 */</div>
</div></div>
</div>
</div>

### `src/parser/ast.h`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -233,6 +233,8 @@</div>
<div class="sbs-row sbs-ctx">{</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Col&gt; cols;  // 参与这一项排序的单个列。</div>
<div class="sbs-row sbs-ctx">    OrderByDir orderby_dir;  // 这一排序键的方向，也记录是否省略方向。</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">    // 保存 ORDER BY 的列引用以及排序方向。</div>
<div class="sbs-row sbs-ctx">    OrderBy( std::shared_ptr&lt;Col&gt; cols_, OrderByDir orderby_dir_) :</div>
<div class="sbs-row sbs-ctx">       cols(std::move(cols_)), orderby_dir(std::move(orderby_dir_)) {}</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/parser/ast.h</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -233,6 +233,8 @@</div>
<div class="sbs-row sbs-ctx">{</div>
<div class="sbs-row sbs-ctx">    std::shared_ptr&lt;Col&gt; cols;  // 参与这一项排序的单个列。</div>
<div class="sbs-row sbs-ctx">    OrderByDir orderby_dir;  // 这一排序键的方向，也记录是否省略方向。</div>
<div class="sbs-row sbs-add">    std::optional&lt;size_t&gt; ordinal;</div>
<div class="sbs-row sbs-add">    OrderBy(size_t position, OrderByDir dir) : orderby_dir(dir), ordinal(position) {}</div>
<div class="sbs-row sbs-ctx">    // 保存 ORDER BY 的列引用以及排序方向。</div>
<div class="sbs-row sbs-ctx">    OrderBy( std::shared_ptr&lt;Col&gt; cols_, OrderByDir orderby_dir_) :</div>
<div class="sbs-row sbs-ctx">       cols(std::move(cols_)), orderby_dir(std::move(orderby_dir_)) {}</div>
</div></div>
</div>
</div>

### `src/optimizer/planner.cpp`

<div class="sbs-diff">
<div class="sbs-pane sbs-left">
<div class="sbs-head">修改前 <code>src/optimizer/planner.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -289,6 +289,11 @@</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;SortKey&gt; keys;</div>
<div class="sbs-row sbs-ctx">    for (const auto&amp; order : stmt-&gt;order) {</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-empty">&nbsp;</div>
<div class="sbs-row sbs-ctx">        std::optional&lt;TabCol&gt; match;</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; table : query-&gt;tables) {</div>
<div class="sbs-row sbs-ctx">            if (!order-&gt;cols-&gt;tab_name.empty() &amp;&amp; table != order-&gt;cols-&gt;tab_name) {</div>
</div></div>
</div>
<div class="sbs-pane sbs-right">
<div class="sbs-head">修改后 <code>src/optimizer/planner.cpp</code></div>
<div class="sbs-body"><div class="sbs-lines">
<div class="sbs-hunk">@@ -289,6 +289,11 @@</div>
<div class="sbs-row sbs-ctx">    }</div>
<div class="sbs-row sbs-ctx">    std::vector&lt;SortKey&gt; keys;</div>
<div class="sbs-row sbs-ctx">    for (const auto&amp; order : stmt-&gt;order) {</div>
<div class="sbs-row sbs-add">        if (order-&gt;ordinal) {</div>
<div class="sbs-row sbs-add">            if (*order-&gt;ordinal &gt; query-&gt;cols.size()) throw RMDBError("ORDER BY position out of range");</div>
<div class="sbs-row sbs-add">            keys.emplace_back(query-&gt;cols[*order-&gt;ordinal - 1], order-&gt;orderby_dir == ast::OrderBy_DESC);</div>
<div class="sbs-row sbs-add">            continue;</div>
<div class="sbs-row sbs-add">        }</div>
<div class="sbs-row sbs-ctx">        std::optional&lt;TabCol&gt; match;</div>
<div class="sbs-row sbs-ctx">        for (const auto&amp; table : query-&gt;tables) {</div>
<div class="sbs-row sbs-ctx">            if (!order-&gt;cols-&gt;tab_name.empty() &amp;&amp; table != order-&gt;cols-&gt;tab_name) {</div>
</div></div>
</div>
</div>

## SQL 验证示例与输出

### 从空数据库开始，逐行执行

```sql
create table t(id int, b bigint, x float, s char(8));
insert into t values(1, 3000000000, 1.0, 'abc');
insert into t values(3, -3000000001, 3.0, 'a_c');
insert into t values(5, 0, 3.0, 'zz');
select id, s from t order by 2 desc, 1 asc;
select id, s from t order by 1 desc;
select id from t order by 2;
```

**结果核对（output.txt 增量）**

```text
--- 第 5 条 ---
| id | s |
| 5 | zz |
| 1 | abc |
| 3 | a_c |
--- 第 6 条 ---
| id | s |
| 5 | zz |
| 3 | a_c |
| 1 | abc |
--- 第 7 条 ---
failure
```

> **预期失败**：以上 `select id from t order by 2;` 均按预期返回 `failure` 或 `abort`。

---

[← 返回站点首页](../index.md) | [GitHub 目录](../README.md) | [← 上一篇：16 ORDER BY 引用列别名](./16_ORDER_BY_引用列别名.md) | [下一篇：18 LIMIT OFFSET 与 LIMIT 逗号写法 →](./18_LIMIT_OFFSET_与_LIMIT_逗号写法.md)
