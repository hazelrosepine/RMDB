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

#include "rm_defs.h"

class RmFileHandle;

// 根据记录页的槽位位图遍历某张表，为顺序扫描算子提供有效 RID。
class RmScan : public RecScan {
    const RmFileHandle *file_handle_;
    Rid rid_;
public:
    // 把扫描游标定位到指定表文件的第一条记录。
    RmScan(const RmFileHandle *file_handle);

    // 利用各页的占用位图查找下一个记录位置。
    void next() override;

    // 判断扫描游标是否已遍历完表文件。
    bool is_end() const override;

    // 返回当前已占用槽位的 RID。
    Rid rid() const override;
};
