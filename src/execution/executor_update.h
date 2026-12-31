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
#include <unordered_set>

#include "execution_defs.h"
#include "execution_manager.h"
#include "executor_abstract.h"
#include "index/ix.h"
#include "system/sm.h"

class UpdateExecutor : public AbstractExecutor {
   private:
    TabMeta tab_;
    std::vector<Condition> conds_;
    RmFileHandle *fh_;
    std::vector<Rid> rids_;
    std::string tab_name_;
    std::vector<SetClause> set_clauses_;
    SmManager *sm_manager_;

   public:
    // 保存目标表、记录文件句柄、SET 赋值和待更新的 RID 列表。
    UpdateExecutor(SmManager *sm_manager, const std::string &tab_name, std::vector<SetClause> set_clauses,
                   std::vector<Condition> conds, std::vector<Rid> rids, Context *context) {
        sm_manager_ = sm_manager;
        tab_name_ = tab_name;
        set_clauses_ = std::move(set_clauses);
        tab_ = sm_manager_->db_.get_table(tab_name);
        fh_ = sm_manager_->fhs_.at(tab_name).get();
        conds_ = conds;
        rids_ = std::move(rids);
        context_ = context;
    }
    // Portal 已经用 WHERE 筛出了要更新的 RID。先获取行级排他锁，校验唯一性后再写 WAL 和数据。
    std::unique_ptr<RmRecord> Next() override {
        Transaction* txn = context_ == nullptr ? nullptr : context_->txn_;
        LockManager* lock_mgr = context_ == nullptr ? nullptr : context_->lock_mgr_;
        LogManager* log_mgr = context_ == nullptr ? nullptr : context_->log_mgr_;
        if (txn != nullptr && lock_mgr != nullptr) {
            for (const auto& rid : rids_) {
                lock_mgr->lock_exclusive_on_record(txn, rid, fh_->fd());
            }
        }
        struct Change {
            Rid rid;
            std::unique_ptr<RmRecord> before;
            RmRecord after;
        };
        std::vector<Change> changes;
        changes.reserve(rids_.size());
        std::vector<std::unordered_set<std::string>> statement_keys(tab_.indexes.size());
        // 检查整条语句的唯一性，再写入任何一行。
        for (const auto& rid : rids_) {
            if (!fh_->is_record(rid)) {
                continue;
            }
            auto before = fh_->get_record(rid, context_);
            RmRecord after(*before);
            for (const auto& assignment : set_clauses_) {
                const auto col = tab_.get_col(assignment.lhs.col_name);
                std::memcpy(after.data + col->offset, assignment.rhs.raw->data, col->len);
            }
            sm_manager_->check_index_keys(tab_, after.data, &rid, txn, lock_mgr);
            for (size_t i = 0; i < tab_.indexes.size(); ++i) {
                if (!statement_keys[i].insert(SmManager::index_key(tab_.indexes[i], after.data)).second) {
                    throw DuplicateIndexKeyError();
                }
            }
            changes.push_back({rid, std::move(before), std::move(after)});
        }

        for (auto& change : changes) {
            if (txn != nullptr) {
                auto write = std::make_unique<WriteRecord>(WType::UPDATE_TUPLE, tab_name_, change.rid, *change.before);
                txn->append_write_record(write.get());
                write.release();
            }
            if (log_mgr != nullptr && txn != nullptr) {
                log_mgr->log_update(txn->get_transaction_id(), tab_name_, change.rid,
                                    change.before->data, change.after.data, change.after.size, false);
            }
            sm_manager_->erase_index_keys(tab_, change.before->data, txn);
            fh_->update_record(change.rid, change.after.data, context_);
            sm_manager_->insert_index_keys(tab_, change.after.data, change.rid, txn);
        }
        return nullptr;
    }

    // 返回继承的占位 RID，待更新位置保存在内部列表中。
    Rid &rid() override { return _abstract_rid; }
};
