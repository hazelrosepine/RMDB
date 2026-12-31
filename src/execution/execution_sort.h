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

#include <cstdio>
#include <queue>
#include "executor_abstract.h"
#include "optimizer/plan.h"

class SortExecutor : public AbstractExecutor {
    using File = std::unique_ptr<std::FILE, decltype(&std::fclose)>;

    struct RunRow {
        size_t run;
        std::shared_ptr<RmRecord> row;
    };

    struct MergeOrder {
        const SortExecutor* owner;
        bool operator()(const RunRow& a, const RunRow& b) const {
            const int order = owner->compare(*a.row, *b.row);
            return order == 0 ? a.run > b.run : order > 0;
        }
    };

    std::unique_ptr<AbstractExecutor> child_;
    std::vector<std::pair<ColMeta, bool>> keys_;
    std::optional<size_t> limit_;
    size_t emitted_ = 0;
    std::vector<std::unique_ptr<RmRecord>> memory_;
    std::vector<File> runs_;
    std::priority_queue<RunRow, std::vector<RunRow>, MergeOrder> merge_{MergeOrder{this}};

    int compare(const RmRecord& lhs, const RmRecord& rhs) const {
        for (const auto& [column, descending] : keys_) {
            const auto result = ix_compare(lhs.data + column.offset, rhs.data + column.offset, column.type, column.len);
            if (result != 0) {
                if (!descending) {
                    return result;
                }
                return result > 0 ? -1 : 1;
            }
        }
        return 0;
    }

    static File temp_run() {
        File file(std::tmpfile(), &std::fclose);
        if (file == nullptr) {
            throw UnixError();
        }
        return file;
    }

    void write_row(std::FILE* file, const RmRecord& row) {
        if (std::fwrite(row.data, tupleLen(), 1, file) != 1) {
            throw UnixError();
        }
    }

    void read_head(size_t i) {
        auto row = std::make_shared<RmRecord>(tupleLen());
        if (std::fread(row->data, tupleLen(), 1, runs_[i].get()) == 1) {
            merge_.push({i, std::move(row)});
        } else if (std::ferror(runs_[i].get())) {
            throw UnixError();
        }
    }

    void initialize_merge() {
        for (size_t i = 0; i < runs_.size(); ++i) {
            std::rewind(runs_[i].get());
            read_head(i);
        }
    }

    void merge_runs() {
        auto output = temp_run();
        initialize_merge();
        while (!merge_.empty()) {
            const auto row = merge_.top();
            merge_.pop();
            write_row(output.get(), *row.row);
            read_head(row.run);
        }
        runs_.clear();
        runs_.push_back(std::move(output));
    }

    void sort_memory() {
        std::stable_sort(memory_.begin(), memory_.end(), [this](const auto& a, const auto& b) {
            return compare(*a, *b) < 0;
        });
    }

    void spill() {
        sort_memory();
        auto run = temp_run();
        for (const auto& row : memory_) {
            write_row(run.get(), *row);
        }
        memory_.clear();
        runs_.push_back(std::move(run));
        if (runs_.size() == 64) {
            merge_runs();
        }
    }

public:
    SortExecutor(std::unique_ptr<AbstractExecutor> child, const std::vector<SortKey>& keys,
                 std::optional<size_t> limit) : child_(std::move(child)), limit_(limit) {
        for (const auto& [column, descending] : keys) {
            keys_.emplace_back(*get_col(child_->cols(), column), descending);
        }
    }

    void beginTuple() override {
        emitted_ = 0;
        memory_.clear();
        while (!merge_.empty()) {
            merge_.pop();
        }
        runs_.clear();
        if (limit_ && *limit_ == 0) {
            return;
        }
        child_->beginTuple();
        if (keys_.empty()) {
            return;
        }
        // 结果超过内存预算时生成磁盘归并段，输出时每段只保留一行。
        const size_t max_rows = std::max<size_t>(1, 8 * 1024 * 1024 / (tupleLen() + sizeof(RmRecord) + sizeof(void*)));
        for (; !child_->is_end(); child_->nextTuple()) {
            memory_.push_back(child_->Next());
            if (memory_.size() == max_rows) {
                spill();
            }
        }
        if (runs_.empty()) {
            sort_memory();
        } else {
            if (!memory_.empty()) {
                spill();
            }
            initialize_merge();
        }
    }

    bool is_end() const override {
        if (limit_ && emitted_ >= *limit_) {
            return true;
        }
        if (keys_.empty()) {
            return child_->is_end();
        }
        return runs_.empty() ? emitted_ >= memory_.size() : merge_.empty();
    }

    void nextTuple() override {
        if (is_end()) {
            return;
        }
        ++emitted_;
        if (keys_.empty()) {
            child_->nextTuple();
        } else if (!runs_.empty()) {
            const size_t run = merge_.top().run;
            merge_.pop();
            if (!limit_ || emitted_ < *limit_) {
                read_head(run);
            }
        }
    }

    std::unique_ptr<RmRecord> Next() override {
        if (is_end()) {
            return nullptr;
        }
        if (keys_.empty()) {
            return child_->Next();
        }
        return std::make_unique<RmRecord>(runs_.empty() ? *memory_[emitted_] : *merge_.top().row);
    }

    bool is_null(size_t column) const override { return keys_.empty() && child_->is_null(column); }
    size_t tupleLen() const override { return child_->tupleLen(); }
    const std::vector<ColMeta>& cols() const override { return child_->cols(); }
    Rid &rid() override { return _abstract_rid; }
};
