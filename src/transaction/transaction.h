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

#include <atomic>
#include <deque>
#include <memory>
#include <string>
#include <thread>
#include <unordered_set>

#include "txn_defs.h"

class Transaction {
   public:
    // 创建事务，初始化事务状态、隔离级别、写集、锁集和索引页集合。
    explicit Transaction(txn_id_t txn_id, IsolationLevel isolation_level = IsolationLevel::SERIALIZABLE)
        : state_(TransactionState::DEFAULT), isolation_level_(isolation_level), txn_id_(txn_id) {
        write_set_ = std::make_shared<std::deque<WriteRecord *>>();
        lock_set_ = std::make_shared<std::unordered_set<LockDataId>>();
        index_latch_page_set_ = std::make_shared<std::deque<Page *>>();
        index_deleted_page_set_ = std::make_shared<std::deque<Page*>>();
        prev_lsn_ = INVALID_LSN;
        thread_id_ = std::this_thread::get_id();
    }

    // 析构事务对象并释放其持有的共享容器引用。
    ~Transaction() = default;

    // 返回事务 ID，供事务表和执行上下文标识该事务。
    inline txn_id_t get_transaction_id() { return txn_id_; }

    // 返回创建该事务的线程 ID。
    inline std::thread::id get_thread_id() { return thread_id_; }

    // 设置显式事务或单条 SQL 隐式事务的标记。
    inline void set_txn_mode(bool txn_mode) { txn_mode_ = txn_mode; }
    // 返回显式事务标记，供服务端判断是否自动提交。
    inline bool get_txn_mode() { return txn_mode_; }

    // 记录该事务的开始时间戳。
    inline void set_start_ts(timestamp_t start_ts) { start_ts_ = start_ts; }
    // 返回该事务的开始时间戳。
    inline timestamp_t get_start_ts() { return start_ts_; }

    // 返回创建事务时指定的隔离级别。
    inline IsolationLevel get_isolation_level() { return isolation_level_; }

    // 返回事务当前的状态。
    inline TransactionState get_state() { return state_; }
    // 设置事务状态，例如标记为已提交或已回滚。
    inline void set_state(TransactionState state) { state_ = state; }

    // 返回该事务上一条日志的序列号。
    inline lsn_t get_prev_lsn() { return prev_lsn_; }
    // 更新该事务上一条日志的序列号。
    inline void set_prev_lsn(lsn_t prev_lsn) { prev_lsn_ = prev_lsn; }

    // 返回事务写集，供提交时清理或回滚时撤销写入。
    inline std::shared_ptr<std::deque<WriteRecord *>> get_write_set() { return write_set_; }  
    // 写入按执行顺序进入队尾，abort 从队尾开始撤销。
    inline void append_write_record(WriteRecord* write_record) { write_set_->push_back(write_record); }

    // 返回记录索引删除页的集合。
    inline std::shared_ptr<std::deque<Page*>> get_index_deleted_page_set() { return index_deleted_page_set_; }
    // 将索引删除过程中记录的页追加到删除页集合。
    inline void append_index_deleted_page(Page* page) { index_deleted_page_set_->push_back(page); }

    // 返回记录索引操作期间加闩页面的集合。
    inline std::shared_ptr<std::deque<Page*>> get_index_latch_page_set() { return index_latch_page_set_; }
    // 将索引操作中加闩的页追加到集合。
    inline void append_index_latch_page_set(Page* page) { index_latch_page_set_->push_back(page); }

    // 返回该事务的锁资源标识集合，供释放锁时使用。
    inline std::shared_ptr<std::unordered_set<LockDataId>> get_lock_set() { return lock_set_; }

   private:
    bool txn_mode_;                   // 用于标识当前事务为显式事务还是单条SQL语句的隐式事务
    TransactionState state_;          // 事务状态
    IsolationLevel isolation_level_;  // 事务的隔离级别，默认隔离级别为可串行化
    std::thread::id thread_id_;       // 当前事务对应的线程id
    lsn_t prev_lsn_;                  // 当前事务执行的最后一条操作对应的lsn，用于系统故障恢复
    txn_id_t txn_id_;                 // 事务的ID，唯一标识符
    timestamp_t start_ts_;            // 事务的开始时间戳

    std::shared_ptr<std::deque<WriteRecord *>> write_set_;  // 事务包含的所有写操作
    std::shared_ptr<std::unordered_set<LockDataId>> lock_set_;  // 事务申请的所有锁
    std::shared_ptr<std::deque<Page*>> index_latch_page_set_;          // 维护事务执行过程中加锁的索引页面
    std::shared_ptr<std::deque<Page*>> index_deleted_page_set_;    // 维护事务执行过程中删除的索引页面
};
