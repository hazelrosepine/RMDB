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

#include <limits>
#include "executor_abstract.h"
#include "index/ix.h"
#include "system/sm.h"

class IndexScanExecutor : public AbstractExecutor {
    RmFileHandle* file_;
    IxIndexHandle* index_;
    BufferPoolManager* buffer_pool_;
    std::vector<ColMeta> columns_;
    std::vector<Condition> conditions_;
    IndexMeta meta_;
    std::unique_ptr<IxScan> scan_;
    std::unique_ptr<RmRecord> current_;
    Rid current_rid_{};

    static void fill_extreme(char* dest, const ColMeta& column, bool maximum) {
        switch (column.type) {
            case TYPE_INT: {
                const int value = maximum ? std::numeric_limits<int>::max() : std::numeric_limits<int>::min();
                std::memcpy(dest, &value, sizeof(value));
                break;
            }
            case TYPE_FLOAT: {
                const float value = maximum ? std::numeric_limits<float>::infinity() : -std::numeric_limits<float>::infinity();
                std::memcpy(dest, &value, sizeof(value));
                break;
            }
            case TYPE_BIGINT:
            case TYPE_DATETIME: {
                const std::int64_t value = maximum ? INT64_MAX : INT64_MIN;
                std::memcpy(dest, &value, sizeof(value));
                break;
            }
            case TYPE_STRING:
                std::memset(dest, maximum ? 0xff : 0, column.len);
                break;
        }
    }

    void find_match() {
        current_.reset();
        while (!scan_->is_end()) {
            const Rid candidate = scan_->rid();
            auto record = file_->get_record(candidate, context_);
            if (matches_conditions(*record, columns_, conditions_)) {
                current_rid_ = candidate;
                current_ = std::move(record);
                return;
            }
            scan_->next();
        }
    }

public:
    IndexScanExecutor(SmManager* sm, const std::string& table, std::vector<Condition> conditions,
                      const std::vector<std::string>& index_columns, Context* context)
        : file_(sm->fhs_.at(table).get()),
          index_(sm->ihs_.at(sm->get_ix_manager()->get_index_name(table, index_columns)).get()),
          buffer_pool_(sm->get_bpm()), columns_(sm->db_.get_table(table).cols),
          conditions_(std::move(conditions)), meta_(*sm->db_.get_table(table).get_index_meta(index_columns)) {
        context_ = context;
    }

    void beginTuple() override {
        std::vector<char> low(meta_.col_tot_len), high(meta_.col_tot_len);
        std::vector<ColType> types;
        std::vector<int> lengths;
        int offset = 0;
        bool prefix = true, low_open = false, high_open = false;
        // 前缀中连续的等值条件固定键的各部分。第一个范围条件决定扫描的边界。
        for (const auto& col : meta_.cols) {
            types.push_back(col.type);
            lengths.push_back(col.len);
            fill_extreme(low.data() + offset, col, low_open);
            fill_extreme(high.data() + offset, col, !high_open);
            if (prefix) {
                const Condition* equal = nullptr;
                const Condition* lower = nullptr;
                const Condition* upper = nullptr;
                for (const auto& cond : conditions_) {
                    if (!cond.is_rhs_val || cond.lhs_col.tab_name != col.tab_name ||
                        cond.lhs_col.col_name != col.name || cond.rhs_val.type != col.type) {
                        continue;
                    }
                    if (cond.op == OP_EQ) {
                        equal = &cond;
                    } else if (cond.op == OP_GT || cond.op == OP_GE) {
                        const int cmp = lower == nullptr ? 1 : ix_compare(cond.rhs_val.raw->data, lower->rhs_val.raw->data, col.type, col.len);
                        if (cmp > 0 || (cmp == 0 && cond.op == OP_GT)) {
                            lower = &cond;
                        }
                    } else if (cond.op == OP_LT || cond.op == OP_LE) {
                        const int cmp = upper == nullptr ? -1 : ix_compare(cond.rhs_val.raw->data, upper->rhs_val.raw->data, col.type, col.len);
                        if (cmp < 0 || (cmp == 0 && cond.op == OP_LT)) {
                            upper = &cond;
                        }
                    }
                }
                if (equal != nullptr) {
                    std::memcpy(low.data() + offset, equal->rhs_val.raw->data, col.len);
                    std::memcpy(high.data() + offset, equal->rhs_val.raw->data, col.len);
                } else {
                    prefix = false;
                    if (lower != nullptr) {
                        std::memcpy(low.data() + offset, lower->rhs_val.raw->data, col.len);
                        low_open = lower->op == OP_GT;
                    }
                    if (upper != nullptr) {
                        std::memcpy(high.data() + offset, upper->rhs_val.raw->data, col.len);
                        high_open = upper->op == OP_LT;
                    }
                }
            }
            offset += col.len;
        }

        current_.reset();
        const int order = ix_compare(low.data(), high.data(), types, lengths);
        if (order > 0 || (order == 0 && (low_open || high_open))) {
            scan_.reset();
            return;
        }
        const Iid begin = low_open ? index_->upper_bound(low.data()) : index_->lower_bound(low.data());
        const Iid end = high_open ? index_->lower_bound(high.data()) : index_->upper_bound(high.data());
        scan_ = std::make_unique<IxScan>(index_, begin, end, buffer_pool_);
        find_match();
    }

    void nextTuple() override {
        if (current_ != nullptr) {
            scan_->next();
            find_match();
        }
    }

    bool is_end() const override { return current_ == nullptr; }
    size_t tupleLen() const override { return file_->get_file_hdr().record_size; }
    const std::vector<ColMeta>& cols() const override { return columns_; }
    std::unique_ptr<RmRecord> Next() override {
        return current_ == nullptr ? nullptr : std::make_unique<RmRecord>(*current_);
    }
    Rid &rid() override { return current_rid_; }
};
