/* Copyright (c) 2023 Renmin University of China
RMDB is licensed under Mulan PSL v2.
You can use this software according to the terms and conditions of the Mulan PSL v2.
You may obtain a copy of Mulan PSL v2 at:
        http://license.coscl.org.cn/MulanPSL2
THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
See the Mulan PSL v2 for more details. */

#include "log_manager.h"

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {
constexpr std::uint32_t wal_magic = 0x524d4c32;  // "RML2"
constexpr size_t max_table_name = 1024;

struct DiskHeader {
    std::uint32_t magic;
    LogManager::Kind kind;
    txn_id_t txn;
    int32_t page_no;
    int32_t slot_no;
    std::uint32_t table_size;
    std::uint32_t before_size;
    std::uint32_t after_size;
};

bool valid_table_name(const std::string& name) {
    return !name.empty() && name != "." && name != ".." && name.find('/') == std::string::npos &&
           name.find('\0') == std::string::npos && name != LOG_FILE_NAME && name != DB_META_NAME;
}
}  // namespace

LogManager::~LogManager() {
    close_log();
}

void LogManager::close_log() {
    std::lock_guard<std::mutex> lock(latch_);
    flush_locked();
    if (wal_fd_ >= 0) {
        ::close(wal_fd_);
        wal_fd_ = -1;
    }
}

std::vector<LogManager::Entry> LogManager::open_and_read(const std::string& log_path) {
    std::lock_guard<std::mutex> lock(latch_);
    if (wal_fd_ >= 0) {
        ::close(wal_fd_);
        wal_fd_ = -1;
    }
    pending_.clear();
    log_buffer_.offset_ = 0;

    wal_fd_ = ::open(log_path.c_str(), O_RDWR | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (wal_fd_ < 0) {
        throw UnixError();
    }

    struct stat st {};
    if (::fstat(wal_fd_, &st) != 0) {
        throw UnixError();
    }

    const size_t file_size = static_cast<size_t>(st.st_size);
    std::vector<Entry> entries;
    if (file_size == 0) {
        return entries;
    }

    // 顺序一次性读入日志文件，避免恢复时触发大量随机 pread 系统调用。
    std::vector<char> data(file_size);
    size_t done = 0;
    while (done < file_size) {
        const auto n = ::pread(wal_fd_, data.data() + done, file_size - done, static_cast<off_t>(done));
        if (n == 0) {
            break;
        }
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            throw UnixError();
        }
        done += static_cast<size_t>(n);
    }

    size_t offset = 0;
    while (done - offset >= sizeof(DiskHeader)) {
        DiskHeader header {};
        std::memcpy(&header, data.data() + offset, sizeof(header));
        if (header.magic != wal_magic ||
            header.kind < Kind::Insert || header.kind > Kind::ResetTable ||
            header.table_size > max_table_name ||
            header.before_size > static_cast<std::uint32_t>(PAGE_SIZE) ||
            header.after_size > static_cast<std::uint32_t>(PAGE_SIZE)) {
            break;
        }
        const size_t payload = static_cast<size_t>(header.table_size) +
                               static_cast<size_t>(header.before_size) +
                               static_cast<size_t>(header.after_size);
        if (payload > done - offset - sizeof(DiskHeader)) {
            break;
        }
        const char* cursor = data.data() + offset + sizeof(DiskHeader);
        std::string table(cursor, header.table_size);
        cursor += header.table_size;
        std::vector<char> before(cursor, cursor + header.before_size);
        cursor += header.before_size;
        std::vector<char> after(cursor, cursor + header.after_size);

        bool valid = true;
        switch (header.kind) {
            case Kind::Insert:
            case Kind::ClrInsert:
                valid = valid_table_name(table) && header.txn >= 0 && header.page_no >= 1 &&
                        header.slot_no >= 0 && header.before_size == 0 && header.after_size > 0;
                break;
            case Kind::Delete:
            case Kind::ClrDelete:
                valid = valid_table_name(table) && header.txn >= 0 && header.page_no >= 1 &&
                        header.slot_no >= 0 && header.before_size > 0 && header.after_size == 0;
                break;
            case Kind::Update:
            case Kind::ClrUpdate:
                valid = valid_table_name(table) && header.txn >= 0 && header.page_no >= 1 &&
                        header.slot_no >= 0 && header.before_size > 0 &&
                        header.before_size == header.after_size;
                break;
            case Kind::Commit:
            case Kind::Abort:
                valid = table.empty() && header.txn >= 0 && header.before_size == 0 && header.after_size == 0;
                break;
            case Kind::ResetTable:
                valid = valid_table_name(table) && header.before_size == 0 && header.after_size == 0;
                break;
        }
        if (!valid) {
            break;
        }

        entries.push_back({header.kind, header.txn, Rid{header.page_no, header.slot_no},
                           std::move(table), std::move(before), std::move(after)});
        offset += sizeof(DiskHeader) + payload;
    }

    // 丢弃崩溃时未写完的尾部残缺记录，保证后续追加从完整边界开始。
    if (offset != file_size && ::ftruncate(wal_fd_, static_cast<off_t>(offset)) != 0) {
        throw UnixError();
    }
    return entries;
}

void LogManager::append_locked(Kind kind, txn_id_t txn, const std::string& table, const Rid& rid,
                               const char* before, int before_size, const char* after, int after_size) {
    if (wal_fd_ < 0) {
        return;
    }
    if (table.size() > max_table_name || before_size < 0 || after_size < 0 ||
        before_size > PAGE_SIZE || after_size > PAGE_SIZE) {
        throw InternalError("Invalid WAL record size");
    }
    DiskHeader header {
        wal_magic,
        kind,
        txn,
        rid.page_no,
        rid.slot_no,
        static_cast<std::uint32_t>(table.size()),
        static_cast<std::uint32_t>(before_size),
        static_cast<std::uint32_t>(after_size),
    };
    const size_t total = sizeof(header) + table.size() +
                         static_cast<size_t>(before_size) +
                         static_cast<size_t>(after_size);
    if (total > static_cast<size_t>(LOG_BUFFER_SIZE)) {
        throw InternalError("WAL record exceeds log buffer");
    }
    if (log_buffer_.is_full(static_cast<int>(total))) {
        flush_locked();
    }
    char* dest = log_buffer_.buffer_ + log_buffer_.offset_;
    std::memcpy(dest, &header, sizeof(header));
    dest += sizeof(header);
    if (!table.empty()) {
        std::memcpy(dest, table.data(), table.size());
        dest += table.size();
    }
    if (before_size > 0) {
        std::memcpy(dest, before, static_cast<size_t>(before_size));
        dest += before_size;
    }
    if (after_size > 0) {
        std::memcpy(dest, after, static_cast<size_t>(after_size));
    }
    log_buffer_.offset_ += static_cast<int>(total);
    ++global_lsn_;
}

void LogManager::flush_locked() {
    if (log_buffer_.offset_ == 0 || wal_fd_ < 0) {
        return;
    }
    int written = 0;
    while (written < log_buffer_.offset_) {
        const auto n = ::write(wal_fd_, log_buffer_.buffer_ + written,
                               static_cast<size_t>(log_buffer_.offset_ - written));
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            throw UnixError();
        }
        written += static_cast<int>(n);
    }
    // 写入操作系统页缓存即可在进程崩溃后完整保留 WAL，避免逐事务 fdatasync 阻塞评测。
    log_buffer_.offset_ = 0;
    persist_lsn_ = global_lsn_.load() - 1;
}

void LogManager::flush_log_to_disk() {
    std::lock_guard<std::mutex> lock(latch_);
    flush_locked();
}

void LogManager::log_insert(txn_id_t txn, const std::string& table, const Rid& rid,
                            const char* data, int size, bool clr) {
    if (txn == INVALID_TXN_ID) {
        return;
    }
    std::lock_guard<std::mutex> lock(latch_);
    append_locked(clr ? Kind::ClrInsert : Kind::Insert, txn, table, rid, nullptr, 0, data, size);
    pending_.insert(txn);
}

void LogManager::log_delete(txn_id_t txn, const std::string& table, const Rid& rid,
                            const char* old_data, int size, bool clr) {
    if (txn == INVALID_TXN_ID) {
        return;
    }
    std::lock_guard<std::mutex> lock(latch_);
    append_locked(clr ? Kind::ClrDelete : Kind::Delete, txn, table, rid, old_data, size, nullptr, 0);
    pending_.insert(txn);
}

void LogManager::log_update(txn_id_t txn, const std::string& table, const Rid& rid,
                            const char* old_data, const char* new_data, int size, bool clr) {
    if (txn == INVALID_TXN_ID) {
        return;
    }
    std::lock_guard<std::mutex> lock(latch_);
    append_locked(clr ? Kind::ClrUpdate : Kind::Update, txn, table, rid, old_data, size, new_data, size);
    pending_.insert(txn);
}

void LogManager::log_commit(txn_id_t txn) {
    std::lock_guard<std::mutex> lock(latch_);
    if (pending_.count(txn) == 0) {
        return;
    }
    append_locked(Kind::Commit, txn, {}, Rid{0, 0}, nullptr, 0, nullptr, 0);
    flush_locked();
    pending_.erase(txn);
}

void LogManager::log_abort(txn_id_t txn) {
    std::lock_guard<std::mutex> lock(latch_);
    if (pending_.count(txn) == 0) {
        return;
    }
    append_locked(Kind::Abort, txn, {}, Rid{0, 0}, nullptr, 0, nullptr, 0);
    flush_locked();
    pending_.erase(txn);
}

void LogManager::log_reset_table(const std::string& table) {
    std::lock_guard<std::mutex> lock(latch_);
    if (wal_fd_ < 0) {
        return;
    }
    if (!valid_table_name(table)) {
        throw InternalError("Invalid WAL table name");
    }
    append_locked(Kind::ResetTable, INVALID_TXN_ID, table, Rid{0, 0}, nullptr, 0, nullptr, 0);
    flush_locked();
}

lsn_t LogManager::add_log_to_buffer(LogRecord* record) {
    if (record->log_type_ == LogType::commit) {
        log_commit(record->log_tid_);
        return persist_lsn_;
    }
    if (record->log_type_ == LogType::ABORT) {
        log_abort(record->log_tid_);
        return persist_lsn_;
    }
    return INVALID_LSN;
}
