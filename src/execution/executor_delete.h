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
#include "system/sm.h"

class DeleteExecutor : public AbstractExecutor {
   private:
    TabMeta tab_;                   // 表的元数据
    std::vector<Condition> conds_;  // delete的条件
    RmFileHandle *fh_;              // 表的数据文件句柄
    std::vector<Rid> rids_;         // 需要删除的记录的位置
    std::string tab_name_;          // 表名称
    SmManager *sm_manager_;

   public:
    // 保存目标表、记录文件句柄、待删除的 RID 和执行上下文。
    DeleteExecutor(SmManager *sm_manager, const std::string &tab_name, std::vector<Condition> conds,
                   std::vector<Rid> rids, Context *context) {
        sm_manager_ = sm_manager;
        tab_name_ = tab_name;
        tab_ = sm_manager_->db_.get_table(tab_name);
        fh_ = sm_manager_->fhs_.at(tab_name).get();
        conds_ = conds;
        rids_ = std::move(rids);
        context_ = context;
    }

    // Portal 已经用 WHERE 收集了匹配记录的 RID，先获取行级排他锁再写入 WAL 与删除。
    std::unique_ptr<RmRecord> Next() override {
        Transaction* txn = context_ == nullptr ? nullptr : context_->txn_;
        LockManager* lock_mgr = context_ == nullptr ? nullptr : context_->lock_mgr_;
        LogManager* log_mgr = context_ == nullptr ? nullptr : context_->log_mgr_;
        if (txn != nullptr && lock_mgr != nullptr) {
            for (const auto& rid : rids_) {
                lock_mgr->lock_exclusive_on_record(txn, rid, fh_->fd());
            }
        }
        for (const auto& rid : rids_) {
            if (!fh_->is_record(rid)) {
                continue;
            }
            auto record = fh_->get_record(rid, context_);
            if (txn != nullptr) {
                auto write = std::make_unique<WriteRecord>(WType::DELETE_TUPLE, tab_name_, rid, *record);
                txn->append_write_record(write.get());
                write.release();
            }
            if (log_mgr != nullptr && txn != nullptr) {
                log_mgr->log_delete(txn->get_transaction_id(), tab_name_, rid, record->data, record->size, false);
            }
            sm_manager_->erase_index_keys(tab_, record->data, txn);
            fh_->delete_record(rid, context_);
        }
        return nullptr;
    }

    // 返回继承的占位 RID，待删除位置保存在内部列表中。
    Rid &rid() override { return _abstract_rid; }
};
