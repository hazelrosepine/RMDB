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

#include <cstring>
#include <string_view>

#include "execution_defs.h"
#include "common/common.h"
#include "index/ix.h"
#include "system/sm.h"

class AbstractExecutor {
   public:
    Rid _abstract_rid;

    Context *context_;

    // 支持通过 AbstractExecutor 基类指针安全析构具体算子。
    virtual ~AbstractExecutor() = default;

    // 返回输出记录的字节长度，基类默认返回零。
    virtual size_t tupleLen() const { return 0; };

    // 扫描、连接和投影各自提供输出列的布局，供父算子定位字段。
    virtual const std::vector<ColMeta> &cols() const {
        throw InternalError("Executor column metadata is unavailable");
    };

    // 返回算子的类型名称，基类使用 AbstractExecutor。
    virtual std::string getType() { return "AbstractExecutor"; };

    // 初始化算子的输出游标，基类默认无操作。
    virtual void beginTuple(){};

    // 推进输出游标，基类默认无操作。
    virtual void nextTuple(){};

    // 判断输出游标是否结束，基类默认没有输出行。
    virtual bool is_end() const { return true; };
    virtual bool is_null(size_t /*column*/) const { return false; }

    // 提供当前记录位置的接口，由具体算子实现。
    virtual Rid &rid() = 0;

    // 提供获取当前行或执行写入操作的入口，由具体算子实现。
    virtual std::unique_ptr<RmRecord> Next() = 0;

    // 提供按列引用查询输出布局的接口，基类返回默认构造的列元数据。
    virtual ColMeta get_col_offset(const TabCol &target) { return ColMeta();};

    // 按表名和列名查找输出列，找不到时抛出列不存在异常。
    std::vector<ColMeta>::const_iterator get_col(const std::vector<ColMeta> &rec_cols, const TabCol &target) {
        // 用表名和列名同时匹配，避免把不同表的同名列视作同一列。
        auto pos = std::find_if(rec_cols.begin(), rec_cols.end(), [&](const ColMeta &col) {
            return col.tab_name == target.tab_name && col.name == target.col_name;
        });
        if (pos == rec_cols.end()) {
            throw ColumnNotFoundError(target.tab_name + '.' + target.col_name);
        }
        return pos;
    }

   protected:
    // 顺序扫描和连接共用条件判断。记录必须满足所有与 AND 对应的条件。
    bool matches_conditions(const RmRecord& record, const std::vector<ColMeta>& columns,
                            const std::vector<Condition>& conditions) {
        for (const auto& condition : conditions) {
            const auto& lhs = *get_col(columns, condition.lhs_col);
            const char* lhs_data = record.data + lhs.offset;
            const char* rhs_data;
            ColType rhs_type;
            size_t rhs_len;
            // 比较右侧可以是分析阶段编码好的常量，也可以是当前记录中的另一列。
            if (condition.is_rhs_val) {
                rhs_data = condition.rhs_val.raw->data;
                rhs_type = condition.rhs_val.type;
                rhs_len = condition.rhs_val.raw->size;
            } else {
                const auto& rhs = *get_col(columns, condition.rhs_col);
                rhs_data = record.data + rhs.offset;
                rhs_type = rhs.type;
                rhs_len = rhs.len;
            }

            if (lhs.type == TYPE_STRING) {
                if (!compare(string_at(lhs_data, lhs.len), string_at(rhs_data, rhs_len), condition.op)) {
                    return false;
                }
            } else if (lhs.type == TYPE_DATETIME ||
                       (is_integer_type(lhs.type) && is_integer_type(rhs_type))) {
                // double 无法区分所有相邻的 64 位整数，整型条件统一用 int64_t 比较。
                if (!compare(integer_at(lhs_data, lhs.type), integer_at(rhs_data, rhs_type), condition.op)) {
                    return false;
                }
            } else if (!compare(number_at(lhs_data, lhs.type), number_at(rhs_data, rhs_type), condition.op)) {
                return false;
            }
        }
        return true;
    }

   private:
    // 按 CompOp 对两个值执行相等、大小等比较，未知操作符会抛出异常。
    template <typename T>
    static bool compare(const T& lhs, const T& rhs, CompOp op) {
        switch (op) {
            case OP_EQ: return lhs == rhs;
            case OP_NE: return lhs != rhs;
            case OP_LT: return lhs < rhs;
            case OP_GT: return lhs > rhs;
            case OP_LE: return lhs <= rhs;
            case OP_GE: return lhs >= rhs;
        }
        throw InternalError("Unexpected comparison operator");
    }

    // 记录按列长连续排列，字段地址可能未对齐。
    static std::int64_t integer_at(const char* data, ColType type) {
        if (type == TYPE_BIGINT || type == TYPE_DATETIME) {
            std::int64_t value;
            std::memcpy(&value, data, sizeof(value));
            return value;
        }
        int value;
        std::memcpy(&value, data, sizeof(value));
        return value;
    }

    // 保留原有 INT 与 FLOAT 的比较规则。
    static double number_at(const char* data, ColType type) {
        if (type == TYPE_INT) {
            return static_cast<double>(integer_at(data, type));
        }
        float value;
        std::memcpy(&value, data, sizeof(value));
        return value;
    }

    // CHAR 的字段长度固定，比较时只读取字段内的有效字符，跳过末尾的零填充。
    static std::string_view string_at(const char* data, size_t length) {
        std::string_view value(data, length);
        return value.substr(0, value.find('\0'));
    }
};