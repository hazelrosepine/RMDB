/* Copyright (c) 2023 Renmin University of China
RMDB is licensed under Mulan PSL v2.
You can use this software according to the terms and conditions of the Mulan PSL v2.
You may obtain a copy of Mulan PSL v2 at:
        http://license.coscl.org.cn/MulanPSL2
THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
See the Mulan PSL v2 for more details. */

#include "rm_file_handle.h"

#include <limits>

/**
 * @description: 获取当前表中记录号为rid的记录
 * @param {Rid&} rid 记录号，指定记录的位置
 * @param {Context*} context
 * @return {unique_ptr<RmRecord>} rid对应的记录对象指针
 */
std::unique_ptr<RmRecord> RmFileHandle::get_record(const Rid& rid, Context* /*context*/) const {
    // Todo:
    // 1. 获取指定记录所在的page handle
    // 2. 初始化一个指向RmRecord的指针（赋值其内部的data和size）

    std::lock_guard<std::mutex> lock(latch_);
    // 先分配记录内存，避免分配失败时留下未释放的页固定。

    // 准备好了存放记录的空间，还没有读取实际的数据
    auto record = std::make_unique<RmRecord>(file_hdr_.record_size);
    // 获取记录所在的数据页
    auto page_handle = fetch_record_page(rid);
    
    // 复制记录数据
    char* data = page_handle.get_slot(rid.slot_no);
    // 执行器读到的是复制后的记录，后续投影或条件判断可独立使用这份缓存。
    record->SetData(data);

    // 记录已经复制到独立内存，解除数据页的固定时无需标脏。
    buffer_pool_manager_->unpin_page(PageId{fd_, rid.page_no}, false);
    return record;
}

/**
 * @description: 在当前表中插入一条记录，不指定插入位置
 * @param {char*} buf 要插入的记录的数据
 * @param {Context*} context
 * @return {Rid} 插入的记录的记录号（位置）
 */
Rid RmFileHandle::insert_record(char* buf, Context* context) {
    // 用表级锁保护空槽选择、写入和元数据更新；行锁避免并发事务抢占未提交删除留下的槽位。
    std::lock_guard<std::mutex> lock(latch_);
    auto* lock_mgr = (context != nullptr) ? context->lock_mgr_ : nullptr;
    auto* log_mgr = (context != nullptr) ? context->log_mgr_ : nullptr;
    auto* txn = (context != nullptr) ? context->txn_ : nullptr;

    auto write_wal = [&](const Rid& rid) {
        if (log_mgr != nullptr && txn != nullptr) {
            log_mgr->log_insert(txn->get_transaction_id(), disk_manager_->get_file_name(fd_),
                                rid, buf, file_hdr_.record_size, false);
        }
    };

    int page_no = file_hdr_.first_free_page_no;
    while (page_no != RM_NO_PAGE) {
        auto page_handle = fetch_page_handle(page_no);
        const PageId page_id = page_handle.page->get_page_id();
        const int next_page_no = page_handle.page_hdr->next_free_page_no;
        int slot_no = -1;
        while (true) {
            slot_no = Bitmap::next_bit(false, page_handle.bitmap, file_hdr_.num_records_per_page, slot_no);
            if (slot_no >= file_hdr_.num_records_per_page) {
                break;
            }
            const Rid candidate{page_no, slot_no};
            if (lock_mgr != nullptr && txn != nullptr) {
                bool locked = false;
                try {
                    locked = lock_mgr->try_lock_exclusive_on_record(txn, candidate, fd_);
                } catch (...) {
                    buffer_pool_manager_->unpin_page(page_id, false);
                    throw;
                }
                if (!locked) {
                    continue;
                }
            }
            // 先写 WAL，再标脏并解除固定，保证 Steal 淘汰前日志已经写入操作系统。
            write_wal(candidate);
            insert_into_page(page_handle, slot_no, buf);
            return candidate;
        }
        buffer_pool_manager_->unpin_page(page_id, false);
        page_no = next_page_no;
    }

    auto page_handle = create_new_page_handle();
    const PageId page_id = page_handle.page->get_page_id();
    const Rid candidate{page_id.page_no, 0};
    if (lock_mgr != nullptr && txn != nullptr) {
        bool locked = false;
        try {
            locked = lock_mgr->try_lock_exclusive_on_record(txn, candidate, fd_);
        } catch (...) {
            buffer_pool_manager_->unpin_page(page_id, false);
            throw;
        }
        if (!locked) {
            buffer_pool_manager_->unpin_page(page_id, false);
            throw TransactionAbortException(txn->get_transaction_id(), AbortReason::DEADLOCK_PREVENTION);
        }
    }
    write_wal(candidate);
    insert_into_page(page_handle, 0, buf);
    return candidate;
}

/**
 * @description: 在当前表中的指定位置插入一条记录
 * @param {Rid&} rid 要插入记录的位置
 * @param {char*} buf 要插入记录的数据
 */
void RmFileHandle::insert_record(const Rid& rid, char* buf) {
    std::lock_guard<std::mutex> lock(latch_);
    // 第 0 页是文件头。分配最大 int 页号会导致总页数溢出。
    if (rid.page_no < RM_FIRST_RECORD_PAGE || rid.page_no == std::numeric_limits<int>::max()) {
        throw PageNotExistError(disk_manager_->get_file_name(fd_), rid.page_no);
    }
    if (rid.slot_no < 0 || rid.slot_no >= file_hdr_.num_records_per_page) {
        throw RecordNotFoundError(rid.page_no, rid.slot_no);
    }

    // 重放可能遇到尚未分配的记录页，逐页初始化以保持页号连续。
    while (rid.page_no >= file_hdr_.num_pages) {
        auto new_page = create_new_page_handle();
        buffer_pool_manager_->unpin_page(new_page.page->get_page_id(), true);
    }

    auto page_handle = fetch_page_handle(rid.page_no);
    if (Bitmap::is_set(page_handle.bitmap, rid.slot_no)) {
        // 重复重放时覆盖原数据，保持记录数。
        std::memcpy(page_handle.get_slot(rid.slot_no), buf, file_hdr_.record_size);
        buffer_pool_manager_->unpin_page(PageId{fd_, rid.page_no}, true);
        return;
    }

    insert_into_page(page_handle, rid.slot_no, buf);
}

/**
 * @description: 删除记录文件中记录号为rid的记录
 * @param {Rid&} rid 要删除的记录的记录号（位置）
 * @param {Context*} context
 */
void RmFileHandle::delete_record(const Rid& rid, Context* /*context*/) {
    // Todo:
    // 1. 获取指定记录所在的page handle
    // 2. 更新page_handle.page_hdr中的数据结构
    // 注意考虑删除一条记录后页面未满的情况，需要调用release_page_handle()

    std::lock_guard<std::mutex> lock(latch_);
    auto page_handle = fetch_record_page(rid);
    // 只有从已满变为未满的页需要重新加入空闲链表。
    const bool was_full = page_handle.page_hdr->num_records == file_hdr_.num_records_per_page;
    // 删除通过位图释放槽位，后续 RmScan 会跳过该位置。
    Bitmap::reset(page_handle.bitmap, rid.slot_no);
    --page_handle.page_hdr->num_records;
    if (was_full) {
        release_page_handle(page_handle);
    }
    buffer_pool_manager_->unpin_page(PageId{fd_, rid.page_no}, true);
}

/**
 * @description: 更新记录文件中记录号为rid的记录
 * @param {Rid&} rid 要更新的记录的记录号（位置）
 * @param {char*} buf 新记录的数据
 * @param {Context*} context
 */
void RmFileHandle::update_record(const Rid& rid, char* buf, Context* /*context*/) {
    // Todo:
    // 1. 获取指定记录所在的page handle
    // 2. 更新记录

    std::lock_guard<std::mutex> lock(latch_);
    auto page_handle = fetch_record_page(rid);
    // 原位覆盖定长记录，保留 RID、槽位占用状态和记录数。
    // 更新调用方传入的是已经应用 SET 的完整记录，记录层将它写回原位置。
    std::memcpy(page_handle.get_slot(rid.slot_no), buf, file_hdr_.record_size);
    buffer_pool_manager_->unpin_page(PageId{fd_, rid.page_no}, true);
}

/** 检查 RID 是否指向已占用的槽位。 */
bool RmFileHandle::is_record(const Rid& rid) const {
    std::lock_guard<std::mutex> lock(latch_);
    if (rid.page_no < RM_FIRST_RECORD_PAGE || rid.page_no >= file_hdr_.num_pages ||
        rid.slot_no < 0 || rid.slot_no >= file_hdr_.num_records_per_page) {
        return false;
    }

    auto page_handle = fetch_page_handle(rid.page_no);
    const bool occupied = Bitmap::is_set(page_handle.bitmap, rid.slot_no);  // page的slot_no位置上是否有record
    buffer_pool_manager_->unpin_page(PageId{fd_, rid.page_no}, false);
    return occupied;
}

/**
 * 以下函数为辅助函数，仅提供参考，可以选择完成如下函数，也可以删除如下函数，在单元测试中不涉及如下函数接口的直接调用
*/
/**
 * @description: 获取指定页面的页面句柄
 * @param {int} page_no 页面号
 * @return {RmPageHandle} 指定页面的句柄
 */
RmPageHandle RmFileHandle::fetch_page_handle(int page_no) const {
    // Todo:
    // 使用缓冲池获取指定页面，并生成page_handle返回给上层
    // if page_no is invalid, throw PageNotExistError exception

    if (page_no < RM_FIRST_RECORD_PAGE || page_no >= file_hdr_.num_pages) {
        throw PageNotExistError(disk_manager_->get_file_name(fd_), page_no);
    }
    // fetch_page 会固定页面，使用完句柄的调用方负责解除固定。
    Page* page = buffer_pool_manager_->fetch_page(PageId{fd_, page_no});
    if (page == nullptr) {
        throw InternalError("RmFileHandle::fetch_page_handle: no available buffer frame");
    }
    return RmPageHandle(&file_hdr_, page);
}

/** 获取指定记录所在页，并校验槽号和位图。 */
RmPageHandle RmFileHandle::fetch_record_page(const Rid& rid) const {
    auto page_handle = fetch_page_handle(rid.page_no);
    // 先检查槽号范围再访问位图。校验失败时解除已获取的固定。
    if (rid.slot_no < 0 || rid.slot_no >= file_hdr_.num_records_per_page ||
        !Bitmap::is_set(page_handle.bitmap, rid.slot_no)) {
        buffer_pool_manager_->unpin_page(PageId{fd_, rid.page_no}, false);
        throw RecordNotFoundError(rid.page_no, rid.slot_no);
    }
    return page_handle;
}

/**
 * @description: 创建一个新的page handle
 * @return {RmPageHandle} 新的PageHandle
 */
RmPageHandle RmFileHandle::create_new_page_handle() {
    // Todo:
    // 1.使用缓冲池来创建一个新page
    // 2.更新page handle中的相关信息
    // 3.更新file_hdr_

    if (file_hdr_.num_pages == std::numeric_limits<int>::max()) {
        throw InternalError("RmFileHandle::create_new_page_handle: page limit reached");
    }
    PageId page_id{fd_};
    Page* page;
    try {
        page = buffer_pool_manager_->new_page(&page_id);
    } catch (...) {
        // 若分配页号后换出失败，从文件头记录的下一页号重试。
        disk_manager_->set_fd2pageno(fd_, file_hdr_.num_pages);
        throw;
    }
    if (page == nullptr) {
        throw InternalError("RmFileHandle::create_new_page_handle: no available buffer frame");
    }

    // 初始化新页的占用信息，再更新页数并把新页加入空闲链表。
    RmPageHandle page_handle(&file_hdr_, page);
    page_handle.page_hdr->num_records = 0;
    Bitmap::init(page_handle.bitmap, file_hdr_.bitmap_size);
    ++file_hdr_.num_pages;
    release_page_handle(page_handle);
    return page_handle;
}

/**
 * @brief 创建或获取一个空闲的page handle
 *
 * @return RmPageHandle 返回生成的空闲page handle
 * @note pin the page, remember to unpin it outside!
 */
RmPageHandle RmFileHandle::create_page_handle() {
    // Todo:
    // 1. 判断file_hdr_中是否还有空闲页
    //     1.1 没有空闲页：使用缓冲池来创建一个新page；可直接调用create_new_page_handle()
    //     1.2 有空闲页：直接获取第一个空闲页
    // 2. 生成page handle并返回给上层

    if (file_hdr_.first_free_page_no == RM_NO_PAGE) {
        return create_new_page_handle();
    }
    return fetch_page_handle(file_hdr_.first_free_page_no);
}

/**
 * @description: 当一个页面从没有空闲空间的状态变为有空闲空间状态时，更新文件头和页头中空闲页面相关的元数据
 */
void RmFileHandle::release_page_handle(RmPageHandle& page_handle) {
    // Todo:
    // 当page从已满变成未满，考虑如何更新：
    // 1. page_handle.page_hdr->next_free_page_no
    // 2. file_hdr_.first_free_page_no

    // 新加入的页先连到原链表头，再将文件头指向该页。
    page_handle.page_hdr->next_free_page_no = file_hdr_.first_free_page_no;
    file_hdr_.first_free_page_no = page_handle.page->get_page_id().page_no;
}

/** 写入空槽并释放页固定。填入最后一个空槽前，先从空闲链表摘除该页。 */
void RmFileHandle::insert_into_page(RmPageHandle& page_handle, int slot_no, const char* buf) {
    const PageId page_id = page_handle.page->get_page_id();
    if (page_handle.page_hdr->num_records == file_hdr_.num_records_per_page - 1) {
        try {
            remove_free_page(page_handle);
        } catch (...) {
            // 此时还未写入槽位，解除固定时无需标脏。
            buffer_pool_manager_->unpin_page(page_id, false);
            throw;
        }
    }

    std::memcpy(page_handle.get_slot(slot_no), buf, file_hdr_.record_size);
    Bitmap::set(page_handle.bitmap, slot_no);
    ++page_handle.page_hdr->num_records;
    buffer_pool_manager_->unpin_page(page_id, true);
}

/** 从空闲链表摘除即将填满的页面。指定 RID 插入可能需要修改前驱页。 */
void RmFileHandle::remove_free_page(RmPageHandle& page_handle) {
    const int page_no = page_handle.page->get_page_id().page_no;
    const int next_page_no = page_handle.page_hdr->next_free_page_no;
    if (file_hdr_.first_free_page_no == page_no) {
        file_hdr_.first_free_page_no = next_page_no;
    } else {
        // 找到指向目标页的前驱，让它直接连到目标页的后继。
        int prev_page_no = file_hdr_.first_free_page_no;
        while (prev_page_no != RM_NO_PAGE) {
            auto prev_page = fetch_page_handle(prev_page_no);
            const int successor = prev_page.page_hdr->next_free_page_no;
            const bool is_predecessor = successor == page_no;
            if (is_predecessor) {
                prev_page.page_hdr->next_free_page_no = next_page_no;
            }
            // 本次只有修改了链表指针的前驱页需要标脏。
            buffer_pool_manager_->unpin_page(PageId{fd_, prev_page_no}, is_predecessor);
            if (is_predecessor) {
                page_handle.page_hdr->next_free_page_no = RM_NO_PAGE;
                return;
            }
            prev_page_no = successor;
        }
        throw InternalError("RmFileHandle::remove_free_page: page is missing from free list");
    }
    page_handle.page_hdr->next_free_page_no = RM_NO_PAGE;
}

void RmFileHandle::recover_insert_record(const Rid& rid, const char* buf) {
    if (rid.page_no < RM_FIRST_RECORD_PAGE || rid.page_no == std::numeric_limits<int>::max()) {
        return;
    }
    if (rid.slot_no < 0 || rid.slot_no >= file_hdr_.num_records_per_page) {
        return;
    }
    while (rid.page_no >= file_hdr_.num_pages) {
        PageId page_id{fd_, INVALID_PAGE_ID};
        Page* page = buffer_pool_manager_->new_page(&page_id);
        if (page == nullptr) {
            throw InternalError("RmFileHandle::recover_insert_record: no available buffer frame");
        }
        RmPageHandle ph(&file_hdr_, page);
        ph.page_hdr->num_records = 0;
        ph.page_hdr->next_free_page_no = RM_NO_PAGE;
        Bitmap::init(ph.bitmap, file_hdr_.bitmap_size);
        ++file_hdr_.num_pages;
        buffer_pool_manager_->unpin_page(page_id, true);
    }
    auto page_handle = fetch_page_handle(rid.page_no);
    if (!Bitmap::is_set(page_handle.bitmap, rid.slot_no)) {
        Bitmap::set(page_handle.bitmap, rid.slot_no);
        ++page_handle.page_hdr->num_records;
    }
    std::memcpy(page_handle.get_slot(rid.slot_no), buf, file_hdr_.record_size);
    buffer_pool_manager_->unpin_page(PageId{fd_, rid.page_no}, true);
}

void RmFileHandle::recover_delete_record(const Rid& rid) {
    if (rid.page_no < RM_FIRST_RECORD_PAGE || rid.page_no >= file_hdr_.num_pages ||
        rid.slot_no < 0 || rid.slot_no >= file_hdr_.num_records_per_page) {
        return;
    }
    auto page_handle = fetch_page_handle(rid.page_no);
    if (Bitmap::is_set(page_handle.bitmap, rid.slot_no)) {
        Bitmap::reset(page_handle.bitmap, rid.slot_no);
        if (page_handle.page_hdr->num_records > 0) {
            --page_handle.page_hdr->num_records;
        }
        buffer_pool_manager_->unpin_page(PageId{fd_, rid.page_no}, true);
    } else {
        buffer_pool_manager_->unpin_page(PageId{fd_, rid.page_no}, false);
    }
}

void RmFileHandle::recover_update_record(const Rid& rid, const char* buf) {
    recover_insert_record(rid, buf);
}

void RmFileHandle::rebuild_free_list() {
    file_hdr_.first_free_page_no = RM_NO_PAGE;
    for (int page_no = file_hdr_.num_pages - 1; page_no >= RM_FIRST_RECORD_PAGE; --page_no) {
        auto page_handle = fetch_page_handle(page_no);
        int count = 0;
        for (int slot = 0; slot < file_hdr_.num_records_per_page; ++slot) {
            if (Bitmap::is_set(page_handle.bitmap, slot)) {
                ++count;
            }
        }
        page_handle.page_hdr->num_records = count;
        if (count < file_hdr_.num_records_per_page) {
            page_handle.page_hdr->next_free_page_no = file_hdr_.first_free_page_no;
            file_hdr_.first_free_page_no = page_no;
        } else {
            page_handle.page_hdr->next_free_page_no = RM_NO_PAGE;
        }
        buffer_pool_manager_->unpin_page(PageId{fd_, page_no}, true);
    }
    disk_manager_->set_fd2pageno(fd_, file_hdr_.num_pages);
    buffer_pool_manager_->flush_all_pages(fd_);
    disk_manager_->write_page(fd_, RM_FILE_HDR_PAGE, reinterpret_cast<char*>(&file_hdr_), sizeof(file_hdr_));
}
