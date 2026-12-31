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

#include "execution_defs.h"
#include "execution_manager.h"
#include "executor_abstract.h"
#include "index/ix.h"
#include "record/rm_scan.h"
#include "system/sm.h"

class SeqScanExecutor : public AbstractExecutor {
   private:
    std::string tab_name_;              // 表的名称
    std::vector<Condition> conds_;      // scan的条件
    RmFileHandle *fh_;                  // 表的数据文件句柄
    std::vector<ColMeta> cols_;         // scan后生成的记录的字段
    size_t len_;                        // scan后生成的每条记录的长度
    std::vector<Condition> fed_conds_;  // 同conds_，两个字段相同

    Rid rid_;
    std::unique_ptr<RecScan> scan_;     // table_iterator

    SmManager *sm_manager_;
    std::unique_ptr<RmRecord> current_record_;

    // 从当前 RID 开始顺序检查记录，把第一条满足 WHERE 的记录留给上层。
    void find_next_match() {
        current_record_.reset();
        while (!scan_->is_end()) {
            auto record = fh_->get_record(scan_->rid(), context_);
            if (matches_conditions(*record, cols_, fed_conds_)) {
                rid_ = scan_->rid();
                current_record_ = std::move(record);
                return;
            }
            scan_->next();
        }
        rid_ = scan_->rid();
    }

   public:
    // 加载表的记录文件和列布局，保存扫描时要判断的条件。
    SeqScanExecutor(SmManager *sm_manager, std::string tab_name, std::vector<Condition> conds, Context *context) {
        sm_manager_ = sm_manager;
        tab_name_ = std::move(tab_name);
        conds_ = std::move(conds);
        TabMeta &tab = sm_manager_->db_.get_table(tab_name_);
        fh_ = sm_manager_->fhs_.at(tab_name_).get();
        cols_ = tab.cols;
        len_ = fh_->get_file_hdr().record_size;

        context_ = context;

        fed_conds_ = conds_;
    }

    // 每次开始都重新创建 RmScan，连接算子可借此反复从头扫描右表。
    void beginTuple() override {
        scan_ = std::make_unique<RmScan>(fh_);
        find_next_match();
    }

    // 将底层记录游标前移，再寻找下一条满足筛选条件的记录。
    void nextTuple() override {
        if (!is_end()) {
            scan_->next();
            find_next_match();
        }
    }

    // 取当前匹配记录的副本。移动到下一条记录由 nextTuple 负责。
    std::unique_ptr<RmRecord> Next() override {
        if (is_end()) {
            return nullptr;
        }
        return std::make_unique<RmRecord>(*current_record_);
    }

    // 判断当前是否还有可输出的记录。
    bool is_end() const override { return current_record_ == nullptr; }

    // 返回表中一条定长记录占用的字节数。
    size_t tupleLen() const override { return len_; }

    // 返回扫描表的列元数据，供上层算子定位字段。
    const std::vector<ColMeta>& cols() const override { return cols_; }

    // 返回当前匹配记录在表文件中的 RID。
    Rid &rid() override { return rid_; }
};