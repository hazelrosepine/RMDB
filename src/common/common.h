/* Copyright (c) 2023 Renmin University of China
RMDB is licensed under Mulan PSL v2.
You can use this software according to the terms and conditions of the Mulan PSL v2.
You may obtain a copy of Mulan PSL v2 at:
        http://license.coscl.org.cn/MulanPSL2
THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
See the Mulan PSL v2 for more details. */

#pragma once

#include <cassert>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>
#include "common/datetime.h"
#include "defs.h"
#include "record/rm_defs.h"


struct TabCol {
    std::string tab_name;
    std::string col_name;

    // 先按表名、再按列名比较两个列引用，以便在有序容器中使用。
    friend bool operator<(const TabCol &x, const TabCol &y) {
        return std::make_pair(x.tab_name, x.col_name) < std::make_pair(y.tab_name, y.col_name);
    }
};

// 在字面量的 C++ 值和记录里的定长字节之间传递数据。
struct Value {
    ColType type;  // type of value
    union {
        int int_val;      // int value
        std::int64_t bigint_val;
        std::int64_t datetime_val;
        float float_val;  // float value
    };
    std::string str_val;  // string value

    std::shared_ptr<RmRecord> raw;  // raw record buffer

    // 将 Value 标记为 INT，并保存整型值。
    void set_int(int int_val_) {
        type = TYPE_INT;
        int_val = int_val_;
    }

    void set_bigint(std::int64_t bigint) {
        type = TYPE_BIGINT;
        bigint_val = bigint;
    }

    // 将 Value 标记为 FLOAT，并保存浮点值。
    void set_float(float float_val_) {
        type = TYPE_FLOAT;
        float_val = float_val_;
    }

    // 将 Value 标记为字符串，并接收字符串内容。
    void set_str(std::string str_val_) {
        type = TYPE_STRING;
        str_val = std::move(str_val_);
    }

    // INSERT 和 UPDATE 共用写入检查。普通整数字面量可无损扩宽到 BIGINT。
    void coerce_for_assignment(ColType column_type) {
        if (column_type == TYPE_BIGINT && type == TYPE_INT) {
            set_bigint(int_val);
        } else if (column_type == TYPE_DATETIME && type == TYPE_STRING) {
            datetime_val = parse_datetime(str_val);
            type = TYPE_DATETIME;
        }
        if (type != column_type) {
            throw IncompatibleTypeError(coltype2str(column_type), coltype2str(type));
        }
    }

    // 按照字段宽度编码原始值，CHAR 字段用零字节补足。
    void init_raw(int len) {
        assert(raw == nullptr);
        raw = std::make_shared<RmRecord>(len);
        if (type == TYPE_INT) {
            assert(len == sizeof(int));
            *(int *)(raw->data) = int_val;
        } else if (type == TYPE_BIGINT) {
            assert(len == sizeof(bigint_val));
            std::memcpy(raw->data, &bigint_val, sizeof(bigint_val));
        } else if (type == TYPE_DATETIME) {
            assert(len == sizeof(datetime_val));
            std::memcpy(raw->data, &datetime_val, sizeof(datetime_val));
        } else if (type == TYPE_FLOAT) {
            assert(len == sizeof(float));
            *(float *)(raw->data) = float_val;
        } else if (type == TYPE_STRING) {
            if (len < (int)str_val.size()) {
                throw StringOverflowError();
            }
            memset(raw->data, 0, len);
            memcpy(raw->data, str_val.c_str(), str_val.size());
        }
    }
};

enum CompOp { OP_EQ, OP_NE, OP_LT, OP_GT, OP_LE, OP_GE };

// 分析后的谓词绑定了参与比较的列，右侧可以是常量或另一列。
struct Condition {
    TabCol lhs_col;   // left-hand side column
    CompOp op;        // comparison operator
    bool is_rhs_val;  // true if right-hand side is a value (not a column)
    TabCol rhs_col;   // right-hand side column
    Value rhs_val;    // right-hand side value
};

// 执行层通过绑定后的目标列和编码值来更新记录的指定字段。
struct SetClause {
    TabCol lhs;
    Value rhs;
};