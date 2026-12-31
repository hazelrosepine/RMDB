/* Copyright (c) 2023 Renmin University of China
RMDB is licensed under Mulan PSL v2.
You can use this software according to the terms and conditions of the Mulan PSL v2.
You may obtain a copy of Mulan PSL v2 at:
        http://license.coscl.org.cn/MulanPSL2
THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
See the Mulan PSL v2 for more details. */

#include "sm_manager.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <fstream>

#include "index/ix.h"
#include "record/rm.h"
#include "record_printer.h"

// 如仍持有数据库父目录的描述符，恢复工作目录后关闭该描述符。
SmManager::~SmManager() {
    if (parent_dir_fd_ != -1) {
        ::fchdir(parent_dir_fd_);
        ::close(parent_dir_fd_);
    }
}

/**
 * @description: 判断是否为一个文件夹
 * @return {bool} 返回是否为一个文件夹
 * @param {string&} db_name 数据库文件名称，与文件夹同名
 */
bool SmManager::is_dir(const std::string& db_name) {
    struct stat st;
    return stat(db_name.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

/**
 * @description: 创建数据库，所有的数据库相关文件都放在数据库同名文件夹下
 * @param {string&} db_name 数据库名称
 */
void SmManager::create_db(const std::string& db_name) {
    if (is_dir(db_name)) {
        throw DatabaseExistsError(db_name);
    }
    //为数据库创建一个子目录
    std::string cmd = "mkdir " + db_name;
    if (system(cmd.c_str()) < 0) {  // 创建一个名为db_name的目录
        throw UnixError();
    }
    if (chdir(db_name.c_str()) < 0) {  // 进入名为db_name的目录
        throw UnixError();
    }
    //创建系统目录
    DbMeta *new_db = new DbMeta();
    new_db->name_ = db_name;

    // 注意，此处ofstream会在当前目录创建(如果没有此文件先创建)和打开一个名为DB_META_NAME的文件
    std::ofstream ofs(DB_META_NAME);

    // 将new_db中的信息，按照定义好的operator<<操作符，写入到ofs打开的DB_META_NAME文件中
    ofs << *new_db;  // 注意：此处重载了操作符<<

    delete new_db;

    // 创建日志文件
    disk_manager_->create_file(LOG_FILE_NAME);

    // 回到根目录
    if (chdir("..") < 0) {
        throw UnixError();
    }
}

/**
 * @description: 删除数据库，同时需要清空相关文件以及数据库同名文件夹
 * @param {string&} db_name 数据库名称，与文件夹同名
 */
void SmManager::drop_db(const std::string& db_name) {
    if (!is_dir(db_name)) {
        throw DatabaseNotFoundError(db_name);
    }
    std::string cmd = "rm -r " + db_name;
    if (system(cmd.c_str()) < 0) {
        throw UnixError();
    }
}

/**
 * @description: 打开数据库，找到数据库对应的文件夹，并加载数据库元数据和相关文件
 * @param {string&} db_name 数据库名称，与文件夹同名
 */
void SmManager::open_db(const std::string& db_name) {
    if (parent_dir_fd_ != -1) {
        throw InternalError("A database is already open");
    }
    if (!is_dir(db_name)) {
        throw DatabaseNotFoundError(db_name);
    }

    // 保存服务端启动目录，以便关闭数据库或打开失败时恢复工作目录。
    const int parent_dir_fd = ::open(".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (parent_dir_fd == -1) {
        throw UnixError();
    }

    std::vector<int> opened_fds;
    try {
        // 进入数据库目录，表文件、db.meta 和相对路径 output.txt 都在这里读写。
        if (::chdir(db_name.c_str()) == -1) {
            throw UnixError();
        }

        // 先加载现有表和索引的元数据，再据此打开对应文件句柄。
        std::ifstream input(DB_META_NAME);
        DbMeta metadata;
        if (!(input >> metadata)) {
            throw InternalError("Cannot read metadata for database: " + db_name);
        }

        // 立即登记成功打开的描述符，句柄构造或后续打开失败时可统一清理。
        auto open_file = [&](const std::string& filename) {
            auto& fd = opened_fds.emplace_back(-1);
            fd = disk_manager_->open_file(filename);
            return fd;
        };
        decltype(fhs_) tables;
        decltype(ihs_) indexes;
        for (const auto& [table_name, table] : metadata.tabs_) {
            const int fd = open_file(table_name);
            tables.emplace(table_name, std::make_unique<RmFileHandle>(disk_manager_, buffer_pool_manager_, fd));
            for (const auto& index : table.indexes) {
                const auto index_name = ix_manager_->get_index_name(table_name, index.cols);
                const int index_fd = open_file(index_name);
                indexes.emplace(index_name,
                                std::make_unique<IxIndexHandle>(disk_manager_, buffer_pool_manager_, index_fd));
            }
        }

        // 所有句柄就绪后，再把临时状态交给当前数据库。
        db_ = std::move(metadata);
        fhs_.swap(tables);
        ihs_.swap(indexes);
        parent_dir_fd_ = parent_dir_fd;
    } catch (...) {
        for (int fd : opened_fds) {
            if (fd != -1) {
                try {
                    disk_manager_->close_file(fd);
                } catch (const RMDBError&) {
                }
            }
        }
        ::fchdir(parent_dir_fd);
        ::close(parent_dir_fd);
        throw;
    }
}

/**
 * @description: 把数据库相关的元数据刷入磁盘中
 */
void SmManager::flush_meta() {
    // 默认清空文件
    std::ofstream ofs(DB_META_NAME);
    ofs << db_;
    // 检查关闭流时的状态，捕获缓冲写入失败。
    ofs.close();
    if (!ofs) {
        throw InternalError("Cannot write database metadata");
    }
}

/**
 * @description: 关闭数据库并把数据落盘
 */
void SmManager::close_db() {
    if (parent_dir_fd_ == -1) {
        return;
    }

    flush_meta();

    // 关闭表和索引前，先写回并移除对应缓存页，防止描述符复用时读到旧页。
    for (auto it = ihs_.begin(); it != ihs_.end();) {
        const int fd = disk_manager_->get_file_fd(it->first);
        if (!buffer_pool_manager_->delete_file_pages(fd)) {
            throw InternalError("Cannot close index with pinned pages: " + it->first);
        }
        ix_manager_->close_index(it->second.get());
        it = ihs_.erase(it);
    }

    for (auto it = fhs_.begin(); it != fhs_.end();) {
        if (!buffer_pool_manager_->delete_file_pages(it->second->GetFd())) {
            throw InternalError("Cannot close table with pinned pages: " + it->first);
        }
        rm_manager_->close_file(it->second.get());
        it = fhs_.erase(it);
    }

    const int log_fd = disk_manager_->GetLogFd();
    if (log_fd != -1) {
        disk_manager_->close_file(log_fd);
        disk_manager_->SetLogFd(-1);
    }

    if (::fchdir(parent_dir_fd_) == -1) {
        throw UnixError();
    }
    ::close(parent_dir_fd_);
    parent_dir_fd_ = -1;
    db_ = DbMeta{};
}

/**
 * @description: 显示所有的表,通过测试需要将其结果写入到output.txt,详情看题目文档
 * @param {Context*} context 
 */
void SmManager::show_tables(Context* context) {
    std::fstream outfile;
    // SHOW TABLES 在当前数据库目录追加评测输出，同时通过 Context 返回客户端显示。
    outfile.open("output.txt", std::ios::out | std::ios::app);
    outfile << "| Tables |\n";
    RecordPrinter printer(1);
    printer.print_separator(context);
    printer.print_record({"Tables"}, context);
    printer.print_separator(context);
    for (auto &entry : db_.tabs_) {
        auto &tab = entry.second;
        printer.print_record({tab.name}, context);
        outfile << "| " << tab.name << " |\n";
    }
    printer.print_separator(context);
    outfile.close();
}

/**
 * @description: 显示表的元数据
 * @param {string&} tab_name 表名称
 * @param {Context*} context 
 */
void SmManager::desc_table(const std::string& tab_name, Context* context) {
    TabMeta &tab = db_.get_table(tab_name);

    std::vector<std::string> captions = {"Field", "Type", "Index"};
    RecordPrinter printer(captions.size());
    // Print header
    printer.print_separator(context);
    printer.print_record(captions, context);
    printer.print_separator(context);
    // Print fields
    for (auto &col : tab.cols) {
        std::vector<std::string> field_info = {col.name, coltype2str(col.type), col.index ? "YES" : "NO"};
        printer.print_record(field_info, context);
    }
    // Print footer
    printer.print_separator(context);
}

/**
 * @description: 创建表
 * @param {string&} tab_name 表的名称
 * @param {vector<ColDef>&} col_defs 表的字段
 * @param {Context*} context 
 */
void SmManager::create_table(const std::string& tab_name, const std::vector<ColDef>& col_defs, Context* context) {
    if (db_.is_table(tab_name)) {
        throw TableExistsError(tab_name);
    }
    // Create table meta
    // 定长记录按声明顺序连续存放各列，偏移在建表时计算并写入元数据。
    int curr_offset = 0;
    TabMeta tab;
    tab.name = tab_name;
    for (auto &col_def : col_defs) {
        ColMeta col = {.tab_name = tab_name,
                       .name = col_def.name,
                       .type = col_def.type,
                       .len = col_def.len,
                       .offset = curr_offset,
                       .index = false};
        curr_offset += col_def.len;
        tab.cols.push_back(col);
    }
    // Create & open record file
    int record_size = curr_offset;  // record_size就是col meta所占的大小（表的元数据也是以记录的形式进行存储的）
    if (context != nullptr && context->log_mgr_ != nullptr) {
        context->log_mgr_->log_reset_table(tab_name);
    }
    rm_manager_->create_file(tab_name, record_size);
    db_.tabs_[tab_name] = tab;
    // fhs_[tab_name] = rm_manager_->open_file(tab_name);
    fhs_.emplace(tab_name, rm_manager_->open_file(tab_name));

    flush_meta();
}

/**
 * @description: 删除表
 * @param {string&} tab_name 表的名称
 * @param {Context*} context
 */
void SmManager::drop_table(const std::string& tab_name, Context* /*context*/) {
    TabMeta &tab = db_.get_table(tab_name);
    const std::string table_name = tab.name;
    auto table_file = fhs_.find(table_name);

    // 关闭文件前先移出缓存页，避免文件描述符被复用后命中旧表或旧索引的页。
    // 在删除磁盘文件前检查全部文件，有页仍被固定时可以直接退出。
    if (table_file != fhs_.end() && !buffer_pool_manager_->delete_file_pages(table_file->second->GetFd())) {
        throw InternalError("Cannot drop table with pinned pages: " + table_name);
    }
    for (const auto &index : tab.indexes) {
        const auto index_name = ix_manager_->get_index_name(table_name, index.cols);
        if (ihs_.count(index_name) != 0 &&
            !buffer_pool_manager_->delete_file_pages(disk_manager_->get_file_fd(index_name))) {
            throw InternalError("Cannot drop index with pinned pages: " + index_name);
        }
    }

    // 删表涉及表文件和索引文件，先逐个完成文件清理，最后更新表目录。
    const auto index_count = tab.indexes.size();
    try {
        // 先关闭并删除索引文件，再从表元数据中移除已删除的索引。
        while (!tab.indexes.empty()) {
            const auto &index = tab.indexes.back();
            const auto index_name = ix_manager_->get_index_name(table_name, index.cols);
            auto index_file = ihs_.find(index_name);
            if (index_file != ihs_.end()) {
                ix_manager_->close_index(index_file->second.get());
                ihs_.erase(index_file);
            }
            ix_manager_->destroy_index(table_name, index.cols);
            tab.indexes.pop_back();
        }

        // 文件关闭成功后移除内存句柄，删除失败时可以从尚存的文件继续重试。
        if (table_file != fhs_.end()) {
            rm_manager_->close_file(table_file->second.get());
            fhs_.erase(table_file);
        }
        rm_manager_->destroy_file(table_name);
    } catch (...) {
        // 如果只删除了部分索引，也要把已完成的变更同步到数据库元数据。
        if (tab.indexes.size() != index_count) {
            flush_meta();
        }
        throw;
    }

    // 所有文件删除成功后，将表从内存目录和磁盘元数据中移除。
    db_.tabs_.erase(table_name);
    flush_meta();
}

/**
 * @description: 创建索引
 * @param {string&} tab_name 表的名称
 * @param {vector<string>&} col_names 索引包含的字段名称
 * @param {Context*} context
 */
void SmManager::show_indexes(const std::string& table, Context* context) {
    const auto& indexes = db_.get_table(table).indexes;
    std::ofstream output("output.txt", std::ios::app);
    for (const auto& index : indexes) {
        std::string line = "| " + table + " | unique | (";
        for (size_t i = 0; i < index.cols.size(); ++i) {
            if (i != 0) {
                line += ',';
            }
            line += index.cols[i].name;
        }
        line += ") |\n";
        output << line;
        if (*context->offset_ + line.size() < BUFFER_LENGTH) {
            std::memcpy(context->data_send_ + *context->offset_, line.data(), line.size());
            *context->offset_ += line.size();
        }
    }
}

std::string SmManager::index_key(const IndexMeta& index, const char* record) {
    std::string key;
    key.reserve(index.col_tot_len);
    for (const auto& col : index.cols) {
        if (col.type == TYPE_FLOAT) {
            float value;
            std::memcpy(&value, record + col.offset, sizeof(value));
            if (value == 0.0F) {
                value = 0.0F;
            }
            key.append(reinterpret_cast<const char*>(&value), sizeof(value));
        } else {
            key.append(record + col.offset, col.len);
        }
    }
    return key;
}

IxIndexHandle& SmManager::index_handle(const IndexMeta& index) {
    return *ihs_.at(ix_manager_->get_index_name(index.tab_name, index.cols));
}

void SmManager::check_index_keys(const TabMeta& table, const char* record, const Rid* self,
                                 Transaction* txn, LockManager* lock_mgr) {
    for (const auto& index : table.indexes) {
        std::vector<Rid> found;
        if (index_handle(index).get_value(index_key(index, record).data(), &found, txn) &&
            (self == nullptr || !(found.front() == *self))) {
            // 若冲突键属于其他未提交事务持有的行锁，按并发冲突回滚而非暴露未提交唯一键错误。
            if (lock_mgr != nullptr && txn != nullptr &&
                lock_mgr->is_record_locked_by_other(found.front(), fhs_.at(table.name)->fd(),
                                                    txn->get_transaction_id())) {
                throw TransactionAbortException(txn->get_transaction_id(), AbortReason::DEADLOCK_PREVENTION);
            }
            throw DuplicateIndexKeyError();
        }
    }
}

void SmManager::insert_index_keys(const TabMeta& table, const char* record, const Rid& rid, Transaction* txn) {
    size_t inserted = 0;
    try {
        for (; inserted < table.indexes.size(); ++inserted) {
            const auto& index = table.indexes[inserted];
            index_handle(index).insert_entry(index_key(index, record).data(), rid, txn);
        }
    } catch (...) {
        while (inserted > 0) {
            --inserted;
            const auto& index = table.indexes[inserted];
            index_handle(index).delete_entry(index_key(index, record).data(), txn);
        }
        throw;
    }
}

void SmManager::erase_index_keys(const TabMeta& table, const char* record, Transaction* txn) {
    for (const auto& index : table.indexes) {
        index_handle(index).delete_entry(index_key(index, record).data(), txn);
    }
}

void SmManager::rebuild_indexes(const std::string& tab_name) {
    auto& tab = db_.get_table(tab_name);
    if (tab.indexes.empty()) {
        return;
    }
    auto* fh = fhs_.at(tab_name).get();
    for (const auto& index : tab.indexes) {
        const auto index_name = ix_manager_->get_index_name(tab_name, index.cols);
        auto it = ihs_.find(index_name);
        if (it != ihs_.end()) {
            // 不调用 close_index，避免把崩溃前可能损坏的旧索引页写回磁盘。
            const int fd = it->second->fd();
            if (!buffer_pool_manager_->delete_file_pages(fd)) {
                throw InternalError("Cannot rebuild index with pinned pages: " + index_name);
            }
            ihs_.erase(it);
            disk_manager_->close_file(fd);
        }
        if (disk_manager_->is_file(index_name)) {
            ix_manager_->destroy_index(tab_name, index.cols);
        }
        ix_manager_->create_index(tab_name, index.cols);
        auto ih = ix_manager_->open_index(tab_name, index.cols);
        for (RmScan scan(fh); !scan.is_end(); scan.next()) {
            const Rid rid = scan.rid();
            auto record = fh->get_record(rid, nullptr);
            ih->insert_entry(index_key(index, record->data).data(), rid, nullptr);
        }
        ix_manager_->flush_index(ih.get());
        ihs_.emplace(index_name, std::move(ih));
    }
}

void SmManager::create_index(const std::string& tab_name,
                             const std::vector<std::string>& col_names,
                             Context* context) {
    // 1. 获取表的元数据
    TabMeta &tab = db_.get_table(tab_name);

    // 2. 判断索引是否已经存在
    if (tab.is_index(col_names)) {
        throw IndexExistsError(tab_name, col_names);
    }

    // 3. 构建索引元数据
    IndexMeta index{};
    index.tab_name = tab_name;
    index.col_num = static_cast<int>(col_names.size());
    index.col_tot_len = 0;

    for (const auto &col_name : col_names) {
        auto col = tab.get_col(col_name);

        index.col_tot_len += col->len;
        index.cols.push_back(*col);
    }

    // 4. 在磁盘上创建索引文件
    ix_manager_->create_index(tab_name, index.cols);

    // 5. 打开索引文件，获取索引文件句柄
    auto ih = ix_manager_->open_index(tab_name, index.cols);

    auto *fh = fhs_.at(tab_name).get();
    try {
        for (RmScan scan(fh); !scan.is_end(); scan.next()) {
            const Rid rid = scan.rid();
            auto record = fh->get_record(rid, context);
            ih->insert_entry(index_key(index, record->data).data(), rid, context ? context->txn_ : nullptr);
        }
    } catch (...) {
        ix_manager_->close_index(ih.get());
        ix_manager_->destroy_index(tab_name, index.cols);
        throw;
    }
    // 索引定义发布到元数据前，先持久化新建树的文件头和节点。
    ix_manager_->flush_index(ih.get());
    ihs_.emplace(ix_manager_->get_index_name(tab_name, index.cols), std::move(ih));

    // 13. 更新字段的索引标记
    for (const auto &col_name : col_names) {
        tab.get_col(col_name)->index = true;
    }

    // 14. 更新表的索引元数据
    tab.indexes.push_back(index);

    // 15. 持久化数据库元数据
    flush_meta();
}

/**
 * @description: 删除索引
 * @param {string&} tab_name 表名称
 * @param {vector<string>&} col_names 索引包含的字段名称
 * @param {Context*} context
 */
void SmManager::drop_index(const std::string& tab_name,
                           const std::vector<std::string>& col_names,
                           Context* /*context*/) {
    // 1. 获取表的元数据
    TabMeta &tab = db_.get_table(tab_name);

    // 2. 判断索引是否存在
    if (!tab.is_index(col_names)) {
        throw IndexNotFoundError(tab_name, col_names);
    }

    // 3. 获取索引元数据迭代器和索引文件名
    auto index_meta = tab.get_index_meta(col_names);
    auto index_name = ix_manager_->get_index_name(tab_name, col_names);

    // 4. 查找索引文件句柄
    auto it = ihs_.find(index_name);

    if (it != ihs_.end()) {
        // 5. 获取索引文件描述符
        int fd = disk_manager_->get_file_fd(index_name);

        // 6. 清除 Buffer Pool 中的索引页
        if (!buffer_pool_manager_->delete_file_pages(fd)) {
            throw InternalError("索引页清除失败");
        }

        // 7. 关闭索引文件
        ix_manager_->close_index(it->second.get());

        // 8. 移除索引文件句柄
        ihs_.erase(it);
    }

    // 9. 删除磁盘上的索引文件
    ix_manager_->destroy_index(tab_name, col_names);

    // 10. 删除表中的索引元数据
    tab.indexes.erase(index_meta);

    // 11. 更新字段的索引标记
    for (const auto &col_name : col_names) {
        auto col = tab.get_col(col_name);
        col->index = false;

        // 检查该字段是否还参与其他索引
        for (const auto &index : tab.indexes) {
            for (const auto &index_col : index.cols) {
                if (index_col.name == col_name) {
                    col->index = true;
                    break;
                }
            }

            if (col->index) {
                break;
            }
        }
    }

    // 12. 持久化数据库元数据
    flush_meta();
}

/**
 * @description: 删除索引
 * @param {string&} tab_name 表名称
 * @param {vector<ColMeta>&} 索引包含的字段元数据
 * @param {Context*} context
 */
void SmManager::drop_index(const std::string& tab_name,
                           const std::vector<ColMeta>& cols,
                           Context* context) {
    // 1. 提取索引字段名称
    std::vector<std::string> col_names;

    for (const auto &col : cols) {
        col_names.push_back(col.name);
    }

    // 2. 调用已经实现的删除索引函数
    drop_index(tab_name, col_names, context);
}
