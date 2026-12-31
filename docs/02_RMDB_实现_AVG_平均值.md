# RMDB 实现 AVG 平均值

## 步骤 1：接入 AVG 解析

- **为什么这样做**：现有聚合语法已经支持列参数和 `AS` 别名。让 `AVG` 同时出现在函数和名称位置，可以继续使用名为 `avg` 的表、列和别名。
- **修改文件**：`src/parser/ast.h` 第 244 行的 `AggregateKind`，`src/parser/lex.l` 第 84 行附近的关键字规则，`src/parser/yacc.y` 的记号声明、`aggregateFunction`、`optAlias`、`tbName` 和 `colName`。
- **代码变更**：**修改** `AggregateKind`，在末尾追加 `Avg`。

  ```cpp
  enum class AggregateKind { Count, Min, Max, Sum, Avg };
  ```

  **新增**词法规则，保留名称位置所需的原始拼写。

  ```cpp
  "MIN" { return MIN; }
  "MAX" { return MAX; }
  "SUM" { return SUM; }
      /*
      // --- 新增开始 ---
      */
  "AVG" { yylval->sv_str = yytext; return AVG; }
      /*
      // --- 新增结束 ---
      */
  "AS" { return AS; }
  "LIMIT" { return LIMIT; }
  "INT" { return INT; }
  ```

  **修改** `yacc.y` 中对应的记号声明及名称规则。

  ```cpp
  %token <sv_str> IDENTIFIER VALUE_STRING AVG
  ```

  ```cpp
  optAlias:
          %empty { $$ = {}; }
      |   AS colName { $$ = $2; }
      ;
  ```

  ```cpp
  tbName: IDENTIFIER | AVG;

  colName: IDENTIFIER | AVG;
  ```

  **新增** `aggregateFunction` 的 `AVG` 分支。`src/parser/CMakeLists.txt` 已配置 `bison_target` 和 `flex_target`，构建时会重新生成解析器。

  ```cpp
      |   MIN { $$ = AggregateKind::Min; }
      |   MAX { $$ = AggregateKind::Max; }
      |   SUM { $$ = AggregateKind::Sum; }
      /*
      // --- 新增开始 ---
      */
      |   AVG { $$ = AggregateKind::Avg; }
      /*
      // --- 新增结束 ---
      */
      ;

  aggregateArg:
          '*' { $$ = nullptr; }
  ```

## 步骤 2：绑定参数并生成列名

- **为什么这样做**：现有 `check_column` 已检查列是否存在及是否有歧义，现有星号校验会拒绝 `AVG(*)`。默认列名数组按枚举序号索引，需要在末尾补上 `AVG`。
- **修改文件**：`src/analyze/analyze.cpp` 第 37 至 52 行的 `Analyze::do_analyze`。
- **代码变更**：**修改**默认名称数组。核对现有逻辑会保留显式别名，在省略别名时根据参数生成默认列名，例如 `AVG(score)`。

  ```cpp
  const char* names[] = {"COUNT", "MIN", "MAX", "SUM", "AVG"};
  ```

## 步骤 3：校验输入并设置输出类型

- **为什么这样做**：`AVG` 接受 `INT`、`BIGINT` 和 `FLOAT`，结果使用项目已有的 `FLOAT` 类型保留小数。保存子算子的列序号，执行时即可定位字段并检查空值标记。
- **修改文件**：`src/execution/executor_aggregate.h` 第 26 行的 `AggregateExecutor::inputs_` 和第 34 至 55 行的构造函数。
- **代码变更**：**修改** `inputs_` 的类型，并替换构造函数中 `using ast::AggregateKind;` 之后的循环。第 4 步同步调整 `inputs_` 的读取。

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

## 步骤 4：累加非空值并计算平均值

- **为什么这样做**：每个 `AVG` 表达式独立累加非空值和计数，最后执行浮点除法并转换为 `FLOAT`。有效值为零时，全局聚合仍返回一行，由 `nulls_` 将该列标记为 `NULL`。
- **修改文件**：`src/execution/executor_aggregate.h` 第 18 至 22 行的 `AggregateExecutor::State` 和第 57 至 111 行的 `AggregateExecutor::beginTuple`。
- **代码变更**：**新增** `State` 的两个成员，并在遍历输入前取得子算子的列元数据。

  ```cpp
      struct State {
          std::int64_t integer = 0;
          double real = 0;
          // --- 新增开始 ---
          long double avg_sum = 0;
          std::uint64_t avg_count = 0;
          // --- 新增结束 ---
          bool seen = false;
      };
  ```

  ```cpp
          result_ = std::make_unique<RmRecord>(length_);
          std::memset(result_->data, 0, length_);
          std::fill(nulls_.begin(), nulls_.end(), false);
          // --- 新增开始 ---
          const auto& child_cols = child_->cols();
          // --- 新增结束 ---
          // 聚合器只保留每个表达式的累加状态，输入可以流式读取。
          for (child_->beginTuple(); !child_->is_end(); child_->nextTuple()) {
              auto row = child_->Next();
  ```

  **修改**内层循环中的 `const auto& input = inputs_[i].value();`，按列序号读取元数据。

  ```cpp
  const size_t input_index = inputs_[i].value();
  const auto& input = child_cols[input_index];
  ```

  **新增**逐行累加分支，放在取得 `data` 和 `dest` 之后。

  ```cpp
                  const char* data = row->data + input.offset;
                  char* dest = result_->data + outputs_[i].offset;
                  // --- 新增开始 ---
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
                  // --- 新增结束 ---
                  if (kind == AggregateKind::Sum && input.type == TYPE_INT) {
                      int value;
                      std::memcpy(&value, data, sizeof(value));
  ```

  **新增**结果写回分支，放在结果循环获取 `state` 之后。

  ```cpp
              char* dest = result_->data + outputs_[i].offset;
              const auto kind = specs_[i].kind;
              const auto& state = states[i];
              // --- 新增开始 ---
              if (kind == AggregateKind::Avg) {
                  nulls_[i] = state.avg_count == 0;
                  if (!nulls_[i]) {
                      const float value = static_cast<float>(state.avg_sum / state.avg_count);
                      std::memcpy(dest, &value, sizeof(value));
                  }
                  continue;
              }
              // --- 新增结束 ---
              if (kind == AggregateKind::Count || (kind == AggregateKind::Sum && outputs_[i].type == TYPE_BIGINT)) {
                  std::memcpy(dest, &state.integer, sizeof(state.integer));
              } else if (kind == AggregateKind::Sum) {
  ```

## 步骤 5：核对执行链路和结果

- **为什么这样做**：现有计划器把聚合放在输入计划之上，所以 `WHERE` 先筛选、`AVG` 再计算。现有结果输出支持 `FLOAT` 和 `NULL`。
- **修改文件**：仅核对 `src/optimizer/planner.cpp` 的 `Planner::generate_select_plan`，`src/portal.h` 的 `Portal::convert_plan_executor`，以及 `src/execution/execution_manager.cpp` 的 `QlManager::select_from`。
- **代码变更**：复用现有计划构造、算子转换和结果输出。本次仅做源码核对，以下是实现后的验收 SQL 和预期结果。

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

  -- Each query reports an error.
  SELECT AVG(s) FROM avg_demo;
  SELECT AVG(*) FROM avg_demo;
  ```
