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
#include <optional>
#include <unordered_map>
#include "executor_abstract.h"

class NestedLoopJoinExecutor : public AbstractExecutor {
    std::unique_ptr<AbstractExecutor> left_;
    std::unique_ptr<AbstractExecutor> right_;
    std::vector<Condition> conditions_;
    std::vector<ColMeta> columns_;
    size_t max_left_rows_;
    std::vector<std::unique_ptr<RmRecord>> block_;
    std::optional<std::pair<ColMeta, ColMeta>> equality_key_;
    std::unordered_map<std::string, std::vector<size_t>> candidates_;
    const std::vector<size_t>* right_matches_ = nullptr;
    size_t left_pos_ = 0;
    bool have_right_row_ = false;
    bool done_ = true;
    std::unique_ptr<RmRecord> joined_;

    static std::string key(const RmRecord& row, const ColMeta& column) {
        const char* value = row.data + column.offset;
        if (column.type == TYPE_STRING) {
            return std::string(value, strnlen(value, column.len));
        }
        if (column.type == TYPE_FLOAT) {
            float number;
            std::memcpy(&number, value, sizeof(number));
            if (number == 0.0F) {
                number = 0.0F;
            }
            return std::string(reinterpret_cast<const char*>(&number), sizeof(number));
        }
        return std::string(value, column.len);
    }

    void load_block() {
        block_.clear();
        candidates_.clear();
        right_matches_ = nullptr;
        have_right_row_ = false;
        while (!left_->is_end() && block_.size() < max_left_rows_) {
            auto row = left_->Next();
            if (equality_key_) {
                candidates_[key(*row, equality_key_->first)].push_back(block_.size());
            }
            block_.push_back(std::move(row));
            left_->nextTuple();
        }
        if (!block_.empty()) {
            right_->beginTuple();
        }
    }

    void find_match() {
        done_ = true;
        while (!block_.empty()) {
            for (; !right_->is_end(); right_->nextTuple()) {
                if (!have_right_row_) {
                    auto row = right_->Next();
                    std::memcpy(joined_->data + left_->tupleLen(), row->data, right_->tupleLen());
                    if (equality_key_) {
                        const auto found = candidates_.find(key(*row, equality_key_->second));
                        right_matches_ = found == candidates_.end() ? nullptr : &found->second;
                    }
                    left_pos_ = 0;
                    have_right_row_ = true;
                }

                // 一个左块只重扫一次右输入。等值键可用块内哈希过滤，其余谓词仍逐对检查。
                const size_t count = equality_key_ ? (right_matches_ ? right_matches_->size() : 0) : block_.size();
                while (left_pos_ < count) {
                    const size_t pos = equality_key_ ? (*right_matches_)[left_pos_++] : left_pos_++;
                    std::memcpy(joined_->data, block_[pos]->data, left_->tupleLen());
                    if (matches_conditions(*joined_, columns_, conditions_)) {
                        done_ = false;
                        return;
                    }
                }
                have_right_row_ = false;
            }
            load_block();
        }
    }

public:
    NestedLoopJoinExecutor(std::unique_ptr<AbstractExecutor> left, std::unique_ptr<AbstractExecutor> right,
                           std::vector<Condition> conditions, size_t block_bytes = 8 * 1024 * 1024)
        : left_(std::move(left)), right_(std::move(right)), conditions_(std::move(conditions)) {
        columns_ = left_->cols();
        for (auto column : right_->cols()) {
            column.offset += left_->tupleLen();
            columns_.push_back(std::move(column));
        }
        const auto find_column = [](const std::vector<ColMeta>& columns, const TabCol& name) {
            return std::find_if(columns.begin(), columns.end(), [&name](const ColMeta& c) {
                return c.tab_name == name.tab_name && c.name == name.col_name;
            });
        };
        for (const auto& condition : conditions_) {
            if (condition.is_rhs_val || condition.op != OP_EQ) {
                continue;
            }
            const auto& lc = left_->cols();
            const auto& rc = right_->cols();
            auto left_col = find_column(lc, condition.lhs_col);
            auto right_col = find_column(rc, condition.rhs_col);
            if (left_col == lc.end() || right_col == rc.end()) {
                left_col = find_column(lc, condition.rhs_col);
                right_col = find_column(rc, condition.lhs_col);
            }
            if (left_col != lc.end() && right_col != rc.end() && left_col->type == right_col->type) {
                equality_key_.emplace(*left_col, *right_col);
                break;
            }
        }

        const size_t key_bytes = equality_key_ ? equality_key_->first.len + 64 : 0;
        max_left_rows_ = std::max<size_t>(1, block_bytes / (left_->tupleLen() + key_bytes + sizeof(RmRecord) + sizeof(void*)));
    }

    void beginTuple() override {
        done_ = true;
        joined_.reset();
        left_->beginTuple();
        load_block();
        if (block_.empty() || right_->is_end()) {
            return;
        }
        joined_ = std::make_unique<RmRecord>(tupleLen());
        find_match();
    }

    void nextTuple() override {
        if (!done_) {
            find_match();
        }
    }

    bool is_end() const override { return done_; }
    size_t tupleLen() const override { return left_->tupleLen() + right_->tupleLen(); }
    const std::vector<ColMeta>& cols() const override { return columns_; }
    std::unique_ptr<RmRecord> Next() override {
        return done_ ? nullptr : std::make_unique<RmRecord>(*joined_);
    }
    Rid &rid() override { return _abstract_rid; }
};
