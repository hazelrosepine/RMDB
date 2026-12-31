/* Copyright (c) 2023 Renmin University of China
RMDB is licensed under Mulan PSL v2.
You can use this software according to the terms and conditions of the Mulan PSL v2.
You may obtain a copy of Mulan PSL v2 at:
        http://license.coscl.org.cn/MulanPSL2
THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
See the Mulan PSL v2 for more details. */

#include "transaction_manager.h"
#include "record/rm_file_handle.h"
#include "system/sm_manager.h"

namespace {

    // 调用者已完成事务 WAL 记录写入，此处按先记录锁后表锁的顺序释放。
    void unlock_transaction(Transaction* txn, LockManager* lock_manager) {
        auto lock_set = txn->get_lock_set();
        const auto held_locks = *lock_set;

        for (auto type : {LockDataType::RECORD, LockDataType::TABLE}) {
            for (const auto& lock_id : held_locks) {
                if (lock_id.type_ == type) {
                    if (!lock_manager->unlock(txn, lock_id)) {
                        throw InternalError("Cannot release transaction lock");
                    }
                    lock_set->erase(lock_id);
                }
            }
        }
    }

}

std::unordered_map<txn_id_t, Transaction *> TransactionManager::txn_map = {};

/**
 * @description: 事务的开始方法
 */
Transaction * TransactionManager::begin(Transaction* txn, LogManager* /*log_manager*/) {
    if (txn == nullptr) {
        txn = new Transaction(next_txn_id_++);
    }

    std::lock_guard<std::mutex> lock(latch_);
    txn_map[txn->get_transaction_id()] = txn;
    return txn;
}

/**
 * @description: 事务的提交方法
 */
void TransactionManager::commit(Transaction* txn, LogManager* log_manager) {
    if (txn == nullptr || txn->get_state() == TransactionState::COMMITTED ||
        txn->get_state() == TransactionState::ABORTED) {
        return;
    }

    // No-Force：只将 Commit 标记写入 OS 页缓存中的 WAL，不再强刷数据页或 fdatasync。
    if (log_manager != nullptr) {
        log_manager->log_commit(txn->get_transaction_id());
    }
    unlock_transaction(txn, lock_manager_);

    auto write_set = txn->get_write_set();
    for (auto* write : *write_set) {
        delete write;
    }
    write_set->clear();

    txn->set_state(TransactionState::COMMITTED);
}

/**
 * @description: 事务的终止（回滚）方法
 */
void TransactionManager::abort(Transaction * txn, LogManager *log_manager) {
    if (txn == nullptr || txn->get_state() == TransactionState::COMMITTED) {
        return;
    }

    const txn_id_t txn_id = txn->get_transaction_id();
    auto write_set = txn->get_write_set();

    while (!write_set->empty()) {
        // 最后一次修改最先撤销，先写 CLR 再修改物理页。
        auto* write = write_set->back();
        const auto& table_name = write->GetTableName();
        const auto& table = sm_manager_->db_.get_table(table_name);
        auto& file = *sm_manager_->fhs_.at(table_name);
        const auto& rid = write->GetRid();

        switch (write->GetWriteType()) {
            case WType::INSERT_TUPLE: {
                auto current = file.get_record(rid, nullptr);
                if (log_manager != nullptr) {
                    log_manager->log_delete(txn_id, table_name, rid, current->data, current->size, true);
                }
                sm_manager_->erase_index_keys(table, current->data, txn);
                file.delete_record(rid, nullptr);
                break;
            }

            case WType::DELETE_TUPLE: {
                if (log_manager != nullptr) {
                    log_manager->log_insert(txn_id, table_name, rid,
                                            write->GetRecord().data, write->GetRecord().size, true);
                }
                file.insert_record(rid, write->GetRecord().data);
                sm_manager_->insert_index_keys(table, write->GetRecord().data, rid, txn);
                break;
            }

            case WType::UPDATE_TUPLE: {
                auto current = file.get_record(rid, nullptr);
                if (log_manager != nullptr) {
                    log_manager->log_update(txn_id, table_name, rid,
                                            current->data, write->GetRecord().data,
                                            write->GetRecord().size, true);
                }
                sm_manager_->erase_index_keys(table, current->data, txn);
                file.update_record(rid, write->GetRecord().data, nullptr);
                sm_manager_->insert_index_keys(table, write->GetRecord().data, rid, txn);
                break;
            }
        }

        write_set->pop_back();
        delete write;
    }

    if (log_manager != nullptr) {
        log_manager->log_abort(txn_id);
    }
    unlock_transaction(txn, lock_manager_);
    txn->set_state(TransactionState::ABORTED);
}
