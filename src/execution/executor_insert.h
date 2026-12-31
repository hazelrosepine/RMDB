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

class InsertExecutor : public AbstractExecutor {
   private:
    TabMeta tab_;                   // 表的元数据
    std::vector<Value> values_;     // 需要插入的数据
    RmFileHandle *fh_;              // 表的数据文件句柄
    std::string tab_name_;          // 表名称
    Rid rid_;                       // 插入的位置，由于系统默认插入时不指定位置，因此当前rid_在插入后才赋值
    SmManager *sm_manager_;

   public:
    // 加载目标表和记录文件句柄，检查 VALUES 的个数是否与列数一致。
    InsertExecutor(SmManager *sm_manager, const std::string &tab_name, std::vector<Value> values, Context *context) {
        sm_manager_ = sm_manager;
        tab_ = sm_manager_->db_.get_table(tab_name);
        values_ = values;
        tab_name_ = tab_name;
        if (values.size() != tab_.cols.size()) {
            throw InvalidValueCountError();
        }
        fh_ = sm_manager_->fhs_.at(tab_name).get();
        context_ = context;
    };

    // 检查并编码各列值，将记录写入数据文件并为已有索引插入键值。
    std::unique_ptr<RmRecord> Next() override {
        RmRecord rec(fh_->get_file_hdr().record_size);
        for (size_t i = 0; i < values_.size(); i++) {
            auto &col = tab_.cols[i];
            auto &val = values_[i];
            val.coerce_for_assignment(col.type);
            val.init_raw(col.len);
            memcpy(rec.data + col.offset, val.raw->data, col.len);
        }
        Transaction* txn = context_ == nullptr ? nullptr : context_->txn_;
        LockManager* lock_mgr = context_ == nullptr ? nullptr : context_->lock_mgr_;
        LogManager* log_mgr = context_ == nullptr ? nullptr : context_->log_mgr_;
        sm_manager_->check_index_keys(tab_, rec.data, nullptr, txn, lock_mgr);
        // insert_record 会获取行级 X 锁并在解除页固定前写入 WAL Insert 日志。
        rid_ = fh_->insert_record(rec.data, context_);
        if (txn != nullptr) {
            auto write = std::make_unique<WriteRecord>(WType::INSERT_TUPLE, tab_name_, rid_);
            txn->append_write_record(write.get());
            write.release();
        }
        try {
            sm_manager_->insert_index_keys(tab_, rec.data, rid_, txn);
        } catch (...) {
            // 并发插入命中唯一键冲突时，撤销本条已写入堆文件的记录并记录 CLR。
            if (log_mgr != nullptr && txn != nullptr) {
                log_mgr->log_delete(txn->get_transaction_id(), tab_name_, rid_, rec.data, rec.size, true);
            }
            fh_->delete_record(rid_, nullptr);
            if (txn != nullptr) {
                auto write_set = txn->get_write_set();
                if (!write_set->empty() && write_set->back()->GetRid() == rid_ &&
                    write_set->back()->GetWriteType() == WType::INSERT_TUPLE) {
                    delete write_set->back();
                    write_set->pop_back();
                }
            }
            if (lock_mgr != nullptr && txn != nullptr) {
                // 重新检查冲突键是否属于其他未提交事务。
                sm_manager_->check_index_keys(tab_, rec.data, nullptr, txn, lock_mgr);
            }
            throw;
        }
        return nullptr;
    }
    // 返回最近一次插入取得的 RID。
    Rid &rid() override { return rid_; }
};
