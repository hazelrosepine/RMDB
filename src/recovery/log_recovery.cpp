/* Copyright (c) 2023 Renmin University of China
RMDB is licensed under Mulan PSL v2.
You can use this software according to the terms and conditions of the Mulan PSL v2.
You may obtain a copy of Mulan PSL v2 at:
        http://license.coscl.org.cn/MulanPSL2
THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
See the Mulan PSL v2 for more details. */

#include "log_recovery.h"

#include <algorithm>
#include <limits>
#include <unordered_map>
#include <unordered_set>

#include "system/sm_manager.h"

txn_id_t RecoveryManager::recover() {
    using Kind = LogManager::Kind;
    const auto entries = log_manager_->open_and_read(LOG_FILE_NAME);
    if (entries.empty()) {
        return 0;
    }

    std::unordered_map<std::string, size_t> latest_reset;
    std::unordered_set<txn_id_t> finished;
    txn_id_t highest = INVALID_TXN_ID;
    for (size_t i = 0; i < entries.size(); ++i) {
        const auto& entry = entries[i];
        highest = std::max(highest, entry.txn);
        if (entry.kind == Kind::ResetTable) {
            latest_reset[entry.table] = i;
        } else if (entry.kind == Kind::Commit || entry.kind == Kind::Abort) {
            finished.insert(entry.txn);
        }
    }

    const auto current_generation = [&latest_reset](const std::string& table, size_t pos) {
        const auto it = latest_reset.find(table);
        return it == latest_reset.end() || pos > it->second;
    };

    // REDO 阶段：正向重放当前表代际的全部数据日志（含 CLR）。
    std::unordered_set<std::string> touched_tables;
    for (size_t i = 0; i < entries.size(); ++i) {
        const auto& entry = entries[i];
        if (!entry.is_data() || !current_generation(entry.table, i)) {
            continue;
        }
        auto fh_it = sm_manager_->fhs_.find(entry.table);
        if (fh_it == sm_manager_->fhs_.end()) {
            continue;
        }
        auto* fh = fh_it->second.get();
        touched_tables.insert(entry.table);
        switch (entry.kind) {
            case Kind::Insert:
            case Kind::ClrInsert:
                if (static_cast<int>(entry.after.size()) == fh->get_file_hdr().record_size) {
                    fh->recover_insert_record(entry.rid, entry.after.data());
                }
                break;
            case Kind::Delete:
            case Kind::ClrDelete:
                fh->recover_delete_record(entry.rid);
                break;
            case Kind::Update:
            case Kind::ClrUpdate:
                if (static_cast<int>(entry.after.size()) == fh->get_file_hdr().record_size) {
                    fh->recover_update_record(entry.rid, entry.after.data());
                }
                break;
            default:
                break;
        }
    }

    // UNDO 阶段：逆序撤销崩溃时仍未提交事务的原始操作，并追加 CLR。
    std::unordered_set<txn_id_t> rolled_back;
    for (size_t i = entries.size(); i > 0; --i) {
        const auto& entry = entries[i - 1];
        if (!entry.is_data() || entry.is_clr() || finished.count(entry.txn) != 0 ||
            !current_generation(entry.table, i - 1)) {
            continue;
        }
        auto fh_it = sm_manager_->fhs_.find(entry.table);
        if (fh_it == sm_manager_->fhs_.end()) {
            continue;
        }
        auto* fh = fh_it->second.get();
        switch (entry.kind) {
            case Kind::Insert:
                fh->recover_delete_record(entry.rid);
                log_manager_->log_delete(entry.txn, entry.table, entry.rid,
                                         entry.after.data(), static_cast<int>(entry.after.size()), true);
                rolled_back.insert(entry.txn);
                break;
            case Kind::Delete:
                if (static_cast<int>(entry.before.size()) == fh->get_file_hdr().record_size) {
                    fh->recover_insert_record(entry.rid, entry.before.data());
                    log_manager_->log_insert(entry.txn, entry.table, entry.rid,
                                             entry.before.data(), static_cast<int>(entry.before.size()), true);
                    rolled_back.insert(entry.txn);
                }
                break;
            case Kind::Update:
                if (static_cast<int>(entry.before.size()) == fh->get_file_hdr().record_size) {
                    fh->recover_update_record(entry.rid, entry.before.data());
                    log_manager_->log_update(entry.txn, entry.table, entry.rid,
                                             entry.after.data(), entry.before.data(),
                                             static_cast<int>(entry.before.size()), true);
                    rolled_back.insert(entry.txn);
                }
                break;
            default:
                break;
        }
    }

    // 重建被触及表的空闲页链表与全部 B+ 树索引，确保堆文件与索引完全一致。
    for (const auto& table : touched_tables) {
        sm_manager_->fhs_.at(table)->rebuild_free_list();
        sm_manager_->rebuild_indexes(table);
    }

    for (const auto id : rolled_back) {
        log_manager_->log_abort(id);
    }
    log_manager_->flush_log_to_disk();

    if (highest == std::numeric_limits<txn_id_t>::max()) {
        throw InternalError("WAL transaction ID limit reached");
    }
    return highest + 1;
}
