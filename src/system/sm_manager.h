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

#include "index/ix.h"
#include "record/rm_file_handle.h"
#include "sm_defs.h"
#include "sm_meta.h"
#include "common/context.h"

class Context;

// 建表时传入的列定义。创建表时根据各列长度计算记录布局。
struct ColDef {
    std::string name;  // Column name
    ColType type;      // Type of column
    int len;           // Length of column，字段在一条记录中占用的字节数
};

/* 系统管理器，负责元数据管理和DDL语句的执行 */
class SmManager {
   public:
    DbMeta db_;             // 当前打开的数据库的元数据
    // SmManager 持有已打开的文件句柄。表文件以表名为键，索引以索引文件名为键。
    std::unordered_map<std::string, std::unique_ptr<RmFileHandle>> fhs_;    // file name -> record file handle, 当前数据库中每张表的数据文件
    std::unordered_map<std::string, std::unique_ptr<IxIndexHandle>> ihs_;   // file name -> index file handle, 当前数据库中每个索引的文件
   private:
    DiskManager* disk_manager_;                 // 管理磁盘文件和日志文件
    BufferPoolManager* buffer_pool_manager_;    // 管理表页和索引页的缓存与写回
    RmManager* rm_manager_;                     // 创建、打开、关闭和删除表的记录文件
    IxManager* ix_manager_;                     // 创建、打开、关闭和删除索引文件
    // 保存进入数据库目录之前的目录描述符，供 close_db 恢复。
    int parent_dir_fd_ = -1;

   public:
    // 接收上层提供的各模块管理器，由上层负责管理这些对象的生命周期。
    SmManager(DiskManager* disk_manager, BufferPoolManager* buffer_pool_manager, RmManager* rm_manager,
              IxManager* ix_manager)
        : disk_manager_(disk_manager),
          buffer_pool_manager_(buffer_pool_manager),
          rm_manager_(rm_manager),
          ix_manager_(ix_manager) {}

    // 析构系统管理器，并清理它持有的父目录描述符。
    ~SmManager();

    // 向调用方提供系统管理器使用的缓冲池、记录管理器和索引管理器。
    BufferPoolManager* get_bpm() { return buffer_pool_manager_; }

    // 返回当前系统管理器使用的记录管理器。
    RmManager* get_rm_manager() { return rm_manager_; }  

    // 返回当前系统管理器使用的索引管理器。
    IxManager* get_ix_manager() { return ix_manager_; }  

    // 检查 db_name 对应的路径是否存在且为目录。
    bool is_dir(const std::string& db_name);

    // 创建数据库目录，并在其中初始化元数据文件和日志文件。
    void create_db(const std::string& db_name);

    // 删除指定数据库的目录及其中的文件。
    void drop_db(const std::string& db_name);

    // 打开数据库，加载元数据并打开相关文件。当前实现待补充。
    void open_db(const std::string& db_name);

    // 关闭当前数据库并将数据落盘。当前实现待补充。
    void close_db();

    // 将内存中的 db_ 写入当前数据库的元数据文件。
    void flush_meta();

    // 输出当前数据库的表名列表，并将结果追加到 output.txt。
    void show_tables(Context* context);
    void show_indexes(const std::string& table, Context* context);

    static std::string index_key(const IndexMeta& index, const char* record);
    IxIndexHandle& index_handle(const IndexMeta& index);
    void check_index_keys(const TabMeta& table, const char* record, const Rid* self, Transaction* txn,
                          LockManager* lock_mgr = nullptr);
    void insert_index_keys(const TabMeta& table, const char* record, const Rid& rid, Transaction* txn);
    void erase_index_keys(const TabMeta& table, const char* record, Transaction* txn);
    void rebuild_indexes(const std::string& tab_name);

    // 通过 context 输出指定表的字段名、类型和索引标记。
    void desc_table(const std::string& tab_name, Context* context);

    // 根据列定义计算每列的偏移量，创建并打开记录文件，然后保存表元数据。
    void create_table(const std::string& tab_name, const std::vector<ColDef>& col_defs, Context* context);

    // 删除指定表的记录文件和索引文件，并更新数据库元数据。
    void drop_table(const std::string& tab_name, Context* context);

    // 按 col_names 给定的列顺序为指定表创建索引。当前实现待补充。
    void create_index(const std::string& tab_name, const std::vector<std::string>& col_names, Context* context);

    // 根据有序的列名列表定位并删除索引。当前实现待补充。
    void drop_index(const std::string& tab_name, const std::vector<std::string>& col_names, Context* context);
    
    // 根据列元数据定位并删除索引。当前实现待补充。
    void drop_index(const std::string& tab_name, const std::vector<ColMeta>& col_names, Context* context);
};
