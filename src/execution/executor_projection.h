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

#include "execution_defs.h"
#include "execution_manager.h"
#include "executor_abstract.h"
#include "index/ix.h"
#include "system/sm.h"

class ProjectionExecutor : public AbstractExecutor {
   private:
    std::unique_ptr<AbstractExecutor> prev_;        // 投影节点的儿子节点
    std::vector<ColMeta> cols_;                     // 需要投影的字段
    size_t len_;                                    // 字段总长度
    std::vector<size_t> sel_idxs_;                  

   public:
    // 接收子算子，解析所选列的输入下标并计算投影结果的偏移及长度。
    ProjectionExecutor(std::unique_ptr<AbstractExecutor> prev, const std::vector<TabCol> &sel_cols) {
        prev_ = std::move(prev);

        // 按 SELECT 列表保存子记录的列下标，并为输出记录重新计算字段偏移。
        size_t curr_offset = 0;
        auto &prev_cols = prev_->cols();
        for (auto &sel_col : sel_cols) {
            auto pos = get_col(prev_cols, sel_col);
            sel_idxs_.push_back(pos - prev_cols.begin());
            auto col = *pos;
            col.offset = curr_offset;
            curr_offset += col.len;
            cols_.push_back(col);
        }
        len_ = curr_offset;
    }

    // 投影跟随子算子的游标，当前行是否有效也由子算子决定。
    void beginTuple() override { prev_->beginTuple(); }

    // 让子算子游标前进到下一条输入，以更新当前投影行。
    void nextTuple() override { prev_->nextTuple(); }

    // 从当前输入记录中按 SELECT 的列顺序复制字段，生成投影记录。
    std::unique_ptr<RmRecord> Next() override {
        auto input = prev_->Next();
        if (input == nullptr) {
            return nullptr;
        }

        auto output = std::make_unique<RmRecord>(len_);
        // 按原字段偏移读取字节，再按投影后的字段偏移写入新记录。
        const auto& input_columns = prev_->cols();
        for (size_t i = 0; i < cols_.size(); ++i) {
            const auto& source = input_columns[sel_idxs_[i]];
            const auto& target = cols_[i];
            std::memcpy(output->data + target.offset, input->data + source.offset, target.len);
        }
        return output;
    }

    // 根据子算子的游标状态判断投影结果是否结束。
    bool is_end() const override { return prev_->is_end(); }

    // 返回所选字段组成的输出记录长度。
    size_t tupleLen() const override { return len_; }

    // 返回投影后的列元数据及重新计算的偏移。
    const std::vector<ColMeta>& cols() const override { return cols_; }

    // 将记录位置的查询转交给子算子。
    Rid &rid() override { return prev_->rid(); }
};