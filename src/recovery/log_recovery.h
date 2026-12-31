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

#include "log_manager.h"
#include "storage/buffer_pool_manager.h"
#include "storage/disk_manager.h"

class SmManager;

class RecoveryManager {
    DiskManager* disk_manager_;
    BufferPoolManager* buffer_pool_manager_;
    SmManager* sm_manager_;
    LogManager* log_manager_;

public:
    RecoveryManager(DiskManager* disk_manager, BufferPoolManager* buffer_pool_manager,
                    SmManager* sm_manager, LogManager* log_manager)
        : disk_manager_(disk_manager),
          buffer_pool_manager_(buffer_pool_manager),
          sm_manager_(sm_manager),
          log_manager_(log_manager) {}

    // 在 sm_manager->open_db() 之后从头重放并撤销未提交事务，返回新的事务编号起点。
    txn_id_t recover();
};
