# RMDB 实现 AVG 平均值

## 步骤 1：解析 AVG 函数

- **为什么这样做**：现有聚合语法已经支持列参数和 `AS` 别名。把 `AVG` 加入聚合函数分支，同时允许它出现在名称位置，可继续使用已有的同名表、列和别名。
- **修改文件**：`src/parser/ast.h` 的 `AggregateKind`（第 244 行），`src/parser/lex.l` 的关键字规则（第 81 至 85 行），`src/parser/yacc.y` 的记号声明、`aggregateFunction`、`optAlias`、`tbName` 和 `colName`。
- **代码变更**：**修改**枚举，在末尾追加 `Avg`。

  ```cpp
  enum class AggregateKind { Count, Min, Max, Sum, Avg };
  ```

  **新增**词法规则，放在 `SUM` 规则之后。

  ```text
  "AVG" { yylval->sv_str = yytext; return AVG; }
  ```

  **新增**下面的记号声明和 `aggregateFunction` 分支。**修改** `optAlias`、`tbName` 和 `colName`。

  ```text
  %token <sv_str> AVG

      |   AVG { $$ = AggregateKind::Avg; }

  optAlias:
          %empty { $$ = {}; }
      |   AS colName { $$ = $2; }
      ;

  tbName: IDENTIFIER | AVG;

  colName: IDENTIFIER | AVG;
  ```

  构建时，`src/parser/CMakeLists.txt` 的 `bison_target` 和 `flex_target` 会根据语法和词法源文件重新生成解析器。

## 步骤 2：绑定参数列并生成列名

- **为什么这样做**：`Analyze::do_analyze` 已通过 `check_column` 解析参数列，并用仅 `COUNT` 可接收星号的规则拒绝 `AVG(*)`。默认列名数组按枚举序号索引，因此要在对应位置补上 `AVG`。
- **修改文件**：`src/analyze/analyze.cpp` 的 `Analyze::do_analyze`（第 37 至 52 行）。
- **代码变更**：**修改**默认名称数组。核对已有分支在 `spec.name` 为空时生成 `AVG(列名)`，并使用显式指定的别名。

  ```cpp
  const char* names[] = {"COUNT", "MIN", "MAX", "SUM", "AVG"};
  ```

## 步骤 3：校验输入并定义结果类型

- **为什么这样做**：`AVG` 接受 `INT`、`BIGINT` 和 `FLOAT`，结果使用项目已有的 `FLOAT` 类型来保留小数。保存子算子中的列序号，可以同时定位字段元数据和查询当前值的空值标记。
- **修改文件**：`src/execution/executor_aggregate.h` 的 `AggregateExecutor::inputs_` 和构造函数（第 26 行、第 34 至 55 行）。
- **代码变更**：**修改** `inputs_` 的元素类型，并替换构造函数中 `using ast::AggregateKind;` 之后的循环。第 4 步同步更新对 `inputs_` 的读取。

  ```cpp
  std::vector<std::optional<size_t>> inputs_;
  ```

  ```cpp
  const auto& child_cols = child_->cols();
  for (const auto& spec : specs_) {
      std::optional<size_t> input_index;
      if (spec.column) {
          const auto pos = get_col(child_cols, *spec.column);
          input_index = static_cast<size_t>(pos - child_cols.begin());
      }
      inputs_.push_back(input_index);

      ColType type = TYPE_BIGINT;
      size_t width = sizeof(std::int64_t);
      if (spec.kind != AggregateKind::Count) {
          const auto& input = child_cols[input_index.value()];
          if (spec.kind == AggregateKind::Avg) {
              if (!is_integer_type(input.type) && input.type != TYPE_FLOAT) {
                  throw IncompatibleTypeError("AVG", coltype2str(input.type));
              }
              type = TYPE_FLOAT;
              width = sizeof(float);
          } else {
              if (spec.kind == AggregateKind::Sum &&
                  input.type != TYPE_INT && input.type != TYPE_FLOAT) {
                  throw IncompatibleTypeError("SUM", coltype2str(input.type));
              }
              if (spec.kind != AggregateKind::Sum || input.type == TYPE_FLOAT) {
                  type = input.type;
                  width = input.len;
              }
          }
      }
      outputs_.push_back({"", spec.name, type, static_cast<int>(width),
                          static_cast<int>(length_), false});
      length_ += width;
  }
  ```

## 步骤 4：逐行累加并计算平均值

- **为什么这样做**：每个 `AVG` 表达式独立累加非空值并记录数量，最后执行浮点除法，再转换为 `FLOAT`。没有有效输入时，现有全局聚合仍返回一行，该列通过 `nulls_` 标记为 `NULL`。
- **修改文件**：`src/execution/executor_aggregate.h` 的 `AggregateExecutor::State` 和 `AggregateExecutor::beginTuple`（第 18 至 22 行、第 57 至 111 行）。
- **代码变更**：**新增** `State` 的两个成员，并在 `beginTuple` 的子算子遍历前保存列元数据引用。

  ```cpp
  long double avg_sum = 0;
  std::uint64_t avg_count = 0;
  ```

  ```cpp
  const auto& child_cols = child_->cols();
  ```

  **修改**内层循环中获取 `input` 和 `data` 的两行，并在计算 `dest` 之前插入 `AVG` 分支。该分支处理完当前值后直接进入下一个聚合表达式。

  ```cpp
  const size_t input_index = inputs_[i].value();
  const auto& input = child_cols[input_index];
  const char* data = row->data + input.offset;
  if (kind == AggregateKind::Avg) {
      if (child_->is_null(input_index)) {
          continue;
      }
      switch (input.type) {
          case TYPE_INT: {
              int value;
              std::memcpy(&value, data, sizeof(value));
              state.avg_sum += value;
              break;
          }
          case TYPE_BIGINT: {
              std::int64_t value;
              std::memcpy(&value, data, sizeof(value));
              state.avg_sum += value;
              break;
          }
          case TYPE_FLOAT: {
              float value;
              std::memcpy(&value, data, sizeof(value));
              state.avg_sum += value;
              break;
          }
          default:
              throw InternalError("Unexpected AVG input type");
      }
      ++state.avg_count;
      continue;
  }
  ```

  **新增**结果写回分支，放在结果循环的 `const auto& state = states[i];` 之后。

  ```cpp
  if (kind == AggregateKind::Avg) {
      nulls_[i] = state.avg_count == 0;
      if (!nulls_[i]) {
          const float value = static_cast<float>(state.avg_sum / state.avg_count);
          std::memcpy(dest, &value, sizeof(value));
      }
      continue;
  }
  ```

## 步骤 5：核对执行链路与 SQL 结果

- **为什么这样做**：现有计划器将聚合放在带 `WHERE` 条件的输入计划之上，结果输出已支持 `FLOAT` 和 `NULL`。用同一张表可验证过滤、多个聚合共存、整数小数结果、空输入和非法参数。
- **修改文件**：仅核对 `src/optimizer/planner.cpp` 的 `Planner::generate_select_plan`（第 321 至 334 行），`src/portal.h` 的 `Portal::convert_plan_executor`（第 166 至 172 行），以及 `src/execution/execution_manager.cpp` 的 `QlManager::select_from`（第 163 至 190 行）。
- **代码变更**：现有计划、算子构造和输出逻辑可直接复用。本次仅做源码核对，以下是实现后的 SQL 验收用例。

  ```sql
  CREATE TABLE avg_demo (avg INT, b BIGINT, f FLOAT, s CHAR(4));
  INSERT INTO avg_demo VALUES (1, -3000000000, 1.5, 'a');
  INSERT INTO avg_demo VALUES (2, 3000000001, 2.5, 'b');
  INSERT INTO avg_demo VALUES (10, 3000000000, 9.0, 'c');

  -- AVG(avg), mean_b, mean_f, COUNT(*): 1.500000, 0.500000, 2.000000, 2
  SELECT avg(avg), AVG(b) AS mean_b, AVG(f) AS mean_f, COUNT(*)
  FROM avg_demo WHERE avg < 3;

  -- One row: NULL, 0
  SELECT AVG(avg) AS avg, COUNT(*) FROM avg_demo WHERE avg < 0;

  -- Each query must report an error.
  SELECT AVG(s) FROM avg_demo;
  SELECT AVG(*) FROM avg_demo;
  ```
