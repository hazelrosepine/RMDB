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
#include "analyze/analyze.h"
#include "executor_abstract.h"

class AggregateExecutor : public AbstractExecutor {
    struct State {
        std::int64_t integer = 0;
        double real = 0;
        bool seen = false;
    };

    std::unique_ptr<AbstractExecutor> child_;
    std::vector<AggregateSpec> specs_;
    std::vector<std::optional<ColMeta>> inputs_;
    std::vector<ColMeta> outputs_;
    std::vector<bool> nulls_;
    size_t length_ = 0;
    std::unique_ptr<RmRecord> result_;
    bool done_ = true;

public:
    AggregateExecutor(std::unique_ptr<AbstractExecutor> child, std::vector<AggregateSpec> specs)
        : child_(std::move(child)), specs_(std::move(specs)), nulls_(specs_.size(), false) {
        using ast::AggregateKind;
        for (const auto& spec : specs_) {
            inputs_.push_back(spec.column ? std::optional<ColMeta>(*get_col(child_->cols(), *spec.column))
                                          : std::nullopt);
            ColType type = TYPE_BIGINT;
            size_t width = sizeof(std::int64_t);
            if (spec.kind != AggregateKind::Count) {
                const auto& input = inputs_.back().value();
                if (spec.kind == AggregateKind::Sum && input.type != TYPE_INT && input.type != TYPE_FLOAT) {
                    throw IncompatibleTypeError("SUM", coltype2str(input.type));
                }
                if (spec.kind != AggregateKind::Sum || input.type == TYPE_FLOAT) {
                    type = input.type;
                    width = input.len;
                }
            }
            outputs_.push_back({"", spec.name, type, static_cast<int>(width), static_cast<int>(length_), false});
            length_ += width;
        }
    }

    void beginTuple() override {
        using ast::AggregateKind;
        std::vector<State> states(specs_.size());
        result_ = std::make_unique<RmRecord>(length_);
        std::memset(result_->data, 0, length_);
        std::fill(nulls_.begin(), nulls_.end(), false);
        // 聚合器只保留每个表达式的累加状态，输入可以流式读取。
        for (child_->beginTuple(); !child_->is_end(); child_->nextTuple()) {
            auto row = child_->Next();
            for (size_t i = 0; i < specs_.size(); ++i) {
                const auto kind = specs_[i].kind;
                auto& state = states[i];
                if (kind == AggregateKind::Count) {
                    ++state.integer;
                    continue;
                }
                const auto& input = inputs_[i].value();
                const char* data = row->data + input.offset;
                char* dest = result_->data + outputs_[i].offset;
                if (kind == AggregateKind::Sum && input.type == TYPE_INT) {
                    int value;
                    std::memcpy(&value, data, sizeof(value));
                    if ((value > 0 && state.integer > INT64_MAX - value) ||
                        (value < 0 && state.integer < INT64_MIN - value)) {
                        throw BigIntOverflowError();
                    }
                    state.integer += value;
                } else if (kind == AggregateKind::Sum) {
                    float value;
                    std::memcpy(&value, data, sizeof(value));
                    state.real += value;
                } else {
                    const int order = state.seen ? ix_compare(data, dest, input.type, input.len) : 0;
                    if (!state.seen || (kind == AggregateKind::Min && order < 0) ||
                        (kind == AggregateKind::Max && order > 0)) {
                        std::memcpy(dest, data, input.len);
                    }
                }
                state.seen = true;
            }
        }
        for (size_t i = 0; i < specs_.size(); ++i) {
            char* dest = result_->data + outputs_[i].offset;
            const auto kind = specs_[i].kind;
            const auto& state = states[i];
            if (kind == AggregateKind::Count || (kind == AggregateKind::Sum && outputs_[i].type == TYPE_BIGINT)) {
                std::memcpy(dest, &state.integer, sizeof(state.integer));
            } else if (kind == AggregateKind::Sum) {
                const float value = static_cast<float>(state.real);
                std::memcpy(dest, &value, sizeof(value));
            }
            nulls_[i] = kind != AggregateKind::Count && !state.seen;
        }
        done_ = false;
    }

    void nextTuple() override { done_ = true; }
    bool is_end() const override { return done_; }
    bool is_null(size_t column) const override { return nulls_.at(column); }
    size_t tupleLen() const override { return length_; }
    const std::vector<ColMeta>& cols() const override { return outputs_; }
    std::unique_ptr<RmRecord> Next() override {
        return done_ ? nullptr : std::make_unique<RmRecord>(*result_);
    }
    Rid &rid() override { return _abstract_rid; }
};
