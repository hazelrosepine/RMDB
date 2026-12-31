/* Copyright (c) 2023 Renmin University of China
RMDB is licensed under Mulan PSL v2.
You can use this software according to the terms and conditions of the Mulan PSL v2.
You may obtain a copy of Mulan PSL v2 at:
        http://license.coscl.org.cn/MulanPSL2
THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
See the Mulan PSL v2 for more details. */

#include "lock_manager.h"

#include <algorithm>

bool LockManager::compatible(LockMode a, LockMode b) {
    // 顺序为 S、X、IS、IX、SIX。
    constexpr bool allowed[5][5] = {
        {true,  false, true,  false, false},
        {false, false, false, false, false},
        {true,  false, true,  true,  true},
        {false, false, true,  true,  false},
        {false, false, true,  false, false},
    };
    return allowed[static_cast<int>(a)][static_cast<int>(b)];
}

LockManager::LockMode LockManager::combine(LockMode held, LockMode requested) {
    if (held == requested || requested == LockMode::INTENTION_SHARED) {
        return held;
    }
    if (held == LockMode::INTENTION_SHARED) {
        return requested;
    }
    if (held == LockMode::EXLUCSIVE || requested == LockMode::EXLUCSIVE) {
        return LockMode::EXLUCSIVE;
    }
    return LockMode::S_IX;
}

void LockManager::refresh_group(LockRequestQueue& queue) {
    if (queue.request_queue_.empty()) {
        queue.group_lock_mode_ = GroupLockMode::NON_LOCK;
        return;
    }
    auto combined = LockMode::INTENTION_SHARED;
    for (const auto& request : queue.request_queue_) {
        combined = combine(combined, request.lock_mode_);
    }
    constexpr GroupLockMode modes[] = {GroupLockMode::S, GroupLockMode::X, GroupLockMode::IS,
                                       GroupLockMode::IX, GroupLockMode::SIX};
    queue.group_lock_mode_ = modes[static_cast<int>(combined)];
}

bool LockManager::acquire(Transaction* txn, const LockDataId& resource, LockMode requested) {
    const txn_id_t id = txn->get_transaction_id();
    const auto state = txn->get_state();
    if (state == TransactionState::ABORTED || state == TransactionState::COMMITTED) {
        return false;
    }
    if (state == TransactionState::SHRINKING) {
        throw TransactionAbortException(id, AbortReason::LOCK_ON_SHIRINKING);
    }

    std::lock_guard<std::mutex> lock(latch_);
    auto& queue = lock_table_[resource];
    auto own = std::find_if(queue.request_queue_.begin(), queue.request_queue_.end(),
                            [id](const auto& request) { return request.txn_id_ == id; });
    const auto mode = own == queue.request_queue_.end() ? requested : combine(own->lock_mode_, requested);
    // No-wait：只要与其他事务的已授予锁冲突，立即回滚当前事务。
    for (const auto& request : queue.request_queue_) {
        if (request.txn_id_ != id && !compatible(request.lock_mode_, mode)) {
            throw TransactionAbortException(id, AbortReason::DEADLOCK_PREVENTION);
        }
    }
    if (own == queue.request_queue_.end()) {
        queue.request_queue_.emplace_back(id, mode);
        queue.request_queue_.back().granted_ = true;
        txn->get_lock_set()->insert(resource);
    } else {
        own->lock_mode_ = mode;
    }
    refresh_group(queue);
    txn->set_state(TransactionState::GROWING);
    return true;
}

bool LockManager::lock_shared_on_record(Transaction* txn, const Rid& rid, int tab_fd) {
    return lock_IS_on_table(txn, tab_fd) && acquire(txn, {tab_fd, rid, LockDataType::RECORD}, LockMode::SHARED);
}

bool LockManager::lock_exclusive_on_record(Transaction* txn, const Rid& rid, int tab_fd) {
    return lock_IX_on_table(txn, tab_fd) && acquire(txn, {tab_fd, rid, LockDataType::RECORD}, LockMode::EXLUCSIVE);
}

bool LockManager::try_lock_exclusive_on_record(Transaction* txn, const Rid& rid, int tab_fd) {
    if (!lock_IX_on_table(txn, tab_fd)) {
        return false;
    }
    const txn_id_t id = txn->get_transaction_id();
    const auto state = txn->get_state();
    if (state == TransactionState::ABORTED || state == TransactionState::COMMITTED) {
        return false;
    }
    if (state == TransactionState::SHRINKING) {
        throw TransactionAbortException(id, AbortReason::LOCK_ON_SHIRINKING);
    }

    const LockDataId resource{tab_fd, rid, LockDataType::RECORD};
    std::lock_guard<std::mutex> lock(latch_);
    auto& queue = lock_table_[resource];
    auto own = std::find_if(queue.request_queue_.begin(), queue.request_queue_.end(),
                            [id](const auto& request) { return request.txn_id_ == id; });
    const auto mode = own == queue.request_queue_.end() ? LockMode::EXLUCSIVE : combine(own->lock_mode_, LockMode::EXLUCSIVE);
    for (const auto& request : queue.request_queue_) {
        if (request.txn_id_ != id && !compatible(request.lock_mode_, mode)) {
            return false;
        }
    }
    if (own == queue.request_queue_.end()) {
        queue.request_queue_.emplace_back(id, mode);
        queue.request_queue_.back().granted_ = true;
        txn->get_lock_set()->insert(resource);
    } else {
        own->lock_mode_ = mode;
    }
    refresh_group(queue);
    txn->set_state(TransactionState::GROWING);
    return true;
}

bool LockManager::is_record_locked_by_other(const Rid& rid, int tab_fd, txn_id_t self_txn) {
    const LockDataId resource{tab_fd, rid, LockDataType::RECORD};
    std::lock_guard<std::mutex> lock(latch_);
    const auto entry = lock_table_.find(resource);
    if (entry == lock_table_.end()) {
        return false;
    }
    for (const auto& request : entry->second.request_queue_) {
        if (request.txn_id_ != self_txn) {
            return true;
        }
    }
    return false;
}

bool LockManager::lock_shared_on_table(Transaction* txn, int tab_fd) {
    return acquire(txn, {tab_fd, LockDataType::TABLE}, LockMode::SHARED);
}

bool LockManager::lock_exclusive_on_table(Transaction* txn, int tab_fd) {
    return acquire(txn, {tab_fd, LockDataType::TABLE}, LockMode::EXLUCSIVE);
}

bool LockManager::lock_IS_on_table(Transaction* txn, int tab_fd) {
    return acquire(txn, {tab_fd, LockDataType::TABLE}, LockMode::INTENTION_SHARED);
}

bool LockManager::lock_IX_on_table(Transaction* txn, int tab_fd) {
    return acquire(txn, {tab_fd, LockDataType::TABLE}, LockMode::INTENTION_EXCLUSIVE);
}

bool LockManager::unlock(Transaction* txn, LockDataId resource) {
    std::lock_guard<std::mutex> lock(latch_);
    auto entry = lock_table_.find(resource);
    if (entry == lock_table_.end()) {
        return false;
    }
    auto& queue = entry->second;
    const auto id = txn->get_transaction_id();
    auto own = std::find_if(queue.request_queue_.begin(), queue.request_queue_.end(),
                            [id](const auto& request) { return request.txn_id_ == id; });
    if (own == queue.request_queue_.end()) {
        return false;
    }
    queue.request_queue_.erase(own);
    if (queue.request_queue_.empty()) {
        lock_table_.erase(entry);
    } else {
        refresh_group(queue);
    }
    txn->get_lock_set()->erase(resource);
    if (txn->get_state() == TransactionState::GROWING) {
        txn->set_state(TransactionState::SHRINKING);
    }
    return true;
}
