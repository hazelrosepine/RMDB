# AVG 平均值聚合

## 步骤 1：识别 AVG 聚合表达式

- **为什么这样做**：将 `AVG(列名)` 接入现有聚合语法。词法规则保留原始拼写，已有的同名表、列和别名仍可使用。
- **修改文件**：`src/parser/lex.l`（词法规则）、`src/parser/ast.h`（`AggregateKind`）、`src/parser/yacc.y`（`aggregateFunction`、`identifier`、`tbName`、`colName`、`optAlias`）。
- **代码变更**：新增 `AVG` 词法规则，修改聚合枚举与语法规则。

  ```lex
  "AVG" { yylval->sv_str = yytext; return AVG; }
  ```

  ```cpp
  enum class AggregateKind { Count, Min, Max, Sum, Avg };
  ```

  ```yacc
  %token <sv_str> IDENTIFIER VALUE_STRING AVG
  %type <sv_str> tbName colName identifier

  aggregateFunction:
          COUNT { $$ = AggregateKind::Count; }
      |   MIN { $$ = AggregateKind::Min; }
      |   MAX { $$ = AggregateKind::Max; }
      |   SUM { $$ = AggregateKind::Sum; }
      |   AVG { $$ = AggregateKind::Avg; }
      ;

  optAlias:
          %empty { $$ = {}; }
      |   AS identifier { $$ = $2; }
      ;

  tbName: identifier;
  colName: identifier;

  identifier:
          IDENTIFIER
      |   AVG
      ;
  ```

## 步骤 2：生成 AVG 结果列名

- **为什么这样做**：复用现有聚合列解析与别名处理。省略 `AS` 时生成 `AVG(列名)`，现有参数检查会拒绝 `AVG(*)`。
- **修改文件**：`src/analyze/analyze.cpp`（`Analyze::do_analyze`）。
- **代码变更**：修改默认聚合名称表，在 `Sum` 对应的名称之后追加 `AVG`。

  ```cpp
  const char* names[] = {"COUNT", "MIN", "MAX", "SUM", "AVG"};
  ```

## 步骤 3：校验输入并声明结果类型

- **为什么这样做**：`AVG` 接受 `INT`、`BIGINT` 和 `FLOAT`，统一返回现有的 `FLOAT` 类型以保留小数。复用基类的数值读取函数，确保可以读取未对齐的记录字段。
- **修改文件**：`src/execution/executor_abstract.h`（`AbstractExecutor::integer_at`、`AbstractExecutor::number_at`、`AbstractExecutor::string_at`）、`src/execution/executor_aggregate.h`（`AggregateExecutor` 构造函数）。
- **代码变更**：修改访问控制，在 `integer_at` 前插入 `protected:`，在 `string_at` 前插入 `private:`。在构造函数获取 `input` 后新增 `AVG` 分支，并将原有类型判断接为 `else if`。

  ```cpp
  if (spec.kind == AggregateKind::Avg) {
      if (!is_integer_type(input.type) && input.type != TYPE_FLOAT) {
          throw IncompatibleTypeError("AVG", coltype2str(input.type));
      }
      type = TYPE_FLOAT;
      width = sizeof(float);
  } else if (spec.kind == AggregateKind::Sum && input.type != TYPE_INT && input.type != TYPE_FLOAT) {
      throw IncompatibleTypeError("SUM", coltype2str(input.type));
  } else if (spec.kind != AggregateKind::Sum || input.type == TYPE_FLOAT) {
      type = input.type;
      width = input.len;
  }
  ```

## 步骤 4：累加并计算平均值

- **为什么这样做**：扫描时为每个 `AVG` 表达式累加总和并统计行数，输出时执行浮点除法。空输入沿用现有的 `NULL` 标记，避免除以零。
- **修改文件**：`src/execution/executor_aggregate.h`（`AggregateExecutor::State`、`AggregateExecutor::beginTuple`）。
- **代码变更**：新增 `avg_sum`，复用 `integer` 记录行数。在扫描循环的 `SUM(INT)` 分支前加入 `AVG` 累加，在结果写回的 `SUM` 分支后加入 `AVG` 除法。

  ```cpp
  struct State {
      std::int64_t integer = 0;  // COUNT/AVG row count or SUM(INT) total
      double real = 0;
      long double avg_sum = 0;
      bool seen = false;
  };
  ```

  ```cpp
  if (kind == AggregateKind::Avg) {
      state.avg_sum += is_integer_type(input.type)
          ? static_cast<long double>(integer_at(data, input.type))
          : static_cast<long double>(number_at(data, input.type));
      ++state.integer;
  }
  ```

  ```cpp
  } else if (kind == AggregateKind::Avg && state.seen) {
      const float value = static_cast<float>(state.avg_sum / state.integer);
      std::memcpy(dest, &value, sizeof(value));
  }
  nulls_[i] = kind != AggregateKind::Count && !state.seen;
  ```

  `vm_verify.py` 编译和 SQL 验证通过。筛选后的 `INT`、`FLOAT`、`BIGINT` 平均值分别为 `11.500000`、`2.750000`、`-0.500000`。空表和无匹配行均返回 `NULL`，星号、字符列和日期时间列均按预期报错。
