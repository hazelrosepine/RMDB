/* Copyright (c) 2023 Renmin University of China
RMDB is licensed under Mulan PSL v2.
You can use this software according to the terms and conditions of the Mulan PSL v2.
You may obtain a copy of Mulan PSL v2 at:
        http://license.coscl.org.cn/MulanPSL2
THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
See the Mulan PSL v2 for more details. */

#include "rm_scan.h"
#include "rm_file_handle.h"

/**
 * @brief 初始化file_handle和rid
 * @param file_handle
 */
RmScan::RmScan(const RmFileHandle *file_handle)
    : file_handle_(file_handle), rid_{RM_FIRST_RECORD_PAGE, -1} {
    // Todo:
    // 初始化file_handle和rid（指向第一个存放了记录的位置）
    // next_bit 从当前槽的下一位找起，初始槽号 -1 让扫描从槽 0 开始。
    // 构造时先移动到第一条有效记录，调用方可立即读取当前 RID。
    next();
}

/**
 * @brief 找到文件中下一个存放了记录的位置
 */
void RmScan::next() {
    // Todo:
    // 找到文件中下一个存放了记录的非空闲位置，用rid_来指向这个位置

    if (is_end()) {
        return;
    }

    // 持有表级锁期间读取文件头和位图，避免与同一表的记录写入交叉。
    std::lock_guard<std::mutex> lock(file_handle_->latch_);
    const auto& file_hdr = file_handle_->file_hdr_;
    int slot_no = rid_.slot_no;
    for (int page_no = rid_.page_no; page_no < file_hdr.num_pages; ++page_no) {
        auto page_handle = file_handle_->fetch_page_handle(page_no);
        // true 表示查找已占用的槽位。找不到时返回每页槽位总数。
        // 扫描阶段只找占用槽。SeqScanExecutor 拿到候选 RID 后才取记录并计算 WHERE。
        slot_no = Bitmap::next_bit(true, page_handle.bitmap, file_hdr.num_records_per_page, slot_no);
        // 读取位图后只保存槽号，立即解除页面固定。
        file_handle_->buffer_pool_manager_->unpin_page(PageId{file_handle_->fd_, page_no}, false);
        if (slot_no < file_hdr.num_records_per_page) {
            rid_ = Rid{page_no, slot_no};
            return;
        }
        // 当前页没有更多记录，从下一页的第一个槽位重新查找。
        slot_no = -1;
    }
    // 空表或所有数据页扫描完毕时，用 RM_NO_PAGE 表示末尾。
    rid_ = Rid{RM_NO_PAGE, -1};
}

/**
 * @brief ​ 判断是否到达文件末尾
 */
bool RmScan::is_end() const {
    // Todo: 修改返回值
    return rid_.page_no == RM_NO_PAGE;
}

/**
 * @brief RmScan内部存放的rid
 */
Rid RmScan::rid() const {
    return rid_;
}
