/* Copyright (c) 2023 Renmin University of China
RMDB is licensed under Mulan PSL v2.
You can use this software according to the terms and conditions of the Mulan PSL v2.
You may obtain a copy of Mulan PSL v2 at:
        http://license.coscl.org.cn/MulanPSL2
THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
See the Mulan PSL v2 for more details. */

#include "buffer_pool_manager.h"

/**
 * @description: 从free_list或replacer中得到可淘汰帧页的 *frame_id
 * @return {bool} true: 可替换帧查找成功 , false: 可替换帧查找失败
 * @param {frame_id_t*} frame_id 帧页id指针,返回成功找到的可替换帧id
 */
bool BufferPoolManager::find_victim_page(frame_id_t* frame_id) {
    // Todo:
    // 1 使用BufferPoolManager::free_list_判断缓冲池是否已满需要淘汰页面
    // 1.1 未满获得frame
    // 1.2 已满使用lru_replacer中的方法选择淘汰页面

    // 调用者已持有 latch_。有空闲帧时，优先从空闲链表取出。
    if (!free_list_.empty()) {
        *frame_id = free_list_.front();
        free_list_.pop_front();
        return true;
    }

    // victim 会从 LRU 中移除选中的帧。没有可淘汰的帧时返回 false。
    return replacer_->victim(frame_id);
}

/**
 * @description: 更新页面数据, 如果为脏页则需写入磁盘，再更新为新页面，更新page元数据(data, is_dirty, page_id)和page table
 * @param {Page*} page 写回页指针
 * @param {PageId} new_page_id 新的page_id
 * @param {frame_id_t} new_frame_id 新的帧frame_id
 */
void BufferPoolManager::update_page(Page *page, PageId new_page_id, frame_id_t new_frame_id) {
    // Todo:
    // 1 如果是脏页，写回磁盘，并且把dirty置为false
    // 2 更新page table
    // 3 重置page的data，更新page id

    // 调用者已持有 latch_，且该帧的 pin_count_ 为 0。
    const bool has_old_page = page->id_.page_no != INVALID_PAGE_ID;
    if (has_old_page && page->is_dirty_) {
        // 旧页可能属于另一个文件，写回时要使用旧页的 fd 和页号。
        write_buffer_page(page);
        page->is_dirty_ = false;
    }

    // 添加新映射成功后再移除旧映射。无效页号表示释放该帧。
    if (new_page_id.page_no != INVALID_PAGE_ID) {
        if (!page_table_.emplace(new_page_id, new_frame_id).second) {
            throw InternalError("BufferPoolManager::update_page: duplicate page id");
        }
    }
    if (has_old_page) {
        page_table_.erase(page->id_);
    }

    page->reset_memory();
    page->id_ = new_page_id;
    page->is_dirty_ = false;
    page->pin_count_ = 0;
}

/**
 * @description: 从buffer pool获取需要的页。
 *              如果页表中存在page_id（说明该page在缓冲池中），并且pin_count++。
 *              如果页表不存在page_id（说明该page在磁盘中），则找缓冲池victim page，将其替换为磁盘中读取的page，pin_count置1。
 * @return {Page*} 若获得了需要的页则将其返回，否则返回nullptr
 * @param {PageId} page_id 需要获取的页的PageId
 * @throws RMDBError 磁盘读写失败时，恢复帧的可用状态后继续抛出异常
 */
Page* BufferPoolManager::fetch_page(PageId page_id) {
    //Todo:
    // 1.     从page_table_中搜寻目标页
    // 1.1    若目标页有被page_table_记录，则将其所在frame固定(pin)，并返回目标页。
    // 1.2    否则，尝试调用find_victim_page获得一个可用的frame，若失败则返回nullptr
    // 2.     若获得的可用frame存储的为dirty page，则须调用updata_page将page写回到磁盘
    // 3.     调用disk_manager_的read_page读取目标页到frame
    // 4.     固定目标页，更新pin_count_
    // 5.     返回目标页

    std::lock_guard<std::mutex> lock(latch_);
    if (page_id.page_no < 0 || page_id.fd < 0) {
        return nullptr;
    }

    auto it = page_table_.find(page_id);
    if (it != page_table_.end()) {
        // 命中时复用已经驻留的页面，并增加一次固定。
        const frame_id_t frame_id = it->second;
        Page *page = &pages_[frame_id];
        replacer_->pin(frame_id);
        ++page->pin_count_;
        return page;
    }

    frame_id_t frame_id;
    if (!find_victim_page(&frame_id)) {
        return nullptr;
    }

    Page *page = &pages_[frame_id];
    try {
        // 先写回旧脏页并更新页表映射，再把目标页读入清空后的帧。
        update_page(page, page_id, frame_id);
        disk_manager_->read_page(page_id.fd, page_id.page_no, page->get_data(), PAGE_SIZE);
    } catch (...) {
        // 新页读取失败时，移除新映射并清空可能只读入了一部分数据的帧。
        if (page->id_ == page_id) {
            update_page(page, PageId{-1, INVALID_PAGE_ID}, frame_id);
        }
        // 按帧原来的状态归还给空闲链表或 LRU，再抛出异常。
        if (page->id_.page_no == INVALID_PAGE_ID) {
            free_list_.push_front(frame_id);
        } else {
            replacer_->unpin(frame_id);
        }
        throw;
    }

    // 目标页读完整后，把本次获取计为一次固定。
    replacer_->pin(frame_id);
    page->pin_count_ = 1;
    return page;
}

/**
 * @description: 取消固定pin_count>0的在缓冲池中的page
 * @return {bool} 如果目标页的pin_count<=0则返回false，否则返回true
 * @param {PageId} page_id 目标page的page_id
 * @param {bool} is_dirty 若目标page应该被标记为dirty则为true，否则为false
 */
bool BufferPoolManager::unpin_page(PageId page_id, bool is_dirty) {
    // Todo:
    // 0. lock latch
    // 1. 尝试在page_table_中搜寻page_id对应的页P
    // 1.1 P在页表中不存在 return false
    // 1.2 P在页表中存在，获取其pin_count_
    // 2.1 若pin_count_已经等于0，则返回false
    // 2.2 若pin_count_大于0，则pin_count_自减一
    // 2.2.1 若自减后等于0，则调用replacer_的Unpin
    // 3 根据参数is_dirty，更改P的is_dirty_

    std::lock_guard<std::mutex> lock(latch_);
    auto it = page_table_.find(page_id);
    if (it == page_table_.end()) {
        return false;
    }

    const frame_id_t frame_id = it->second;
    Page *page = &pages_[frame_id];
    if (page->pin_count_ == 0) {
        return false;
    }

    --page->pin_count_;
    // 只有释放最后一次固定时，该帧才进入 LRU。
    if (page->pin_count_ == 0) {
        try {
            replacer_->unpin(frame_id);
        } catch (...) {
            // 加入 LRU 失败时撤回这次减计数操作。
            ++page->pin_count_;
            throw;
        }
    }
    // 本次操作未修改页面时，保留先前的脏标记。
    if (is_dirty) {
        page->is_dirty_ = true;
    }
    return true;
}

/**
 * @description: 将目标页写回磁盘，不考虑当前页面是否正在被使用
 * @return {bool} 成功则返回true，否则返回false(只有page_table_中没有目标页时)
 * @param {PageId} page_id 目标页的page_id，不能为INVALID_PAGE_ID
 */
bool BufferPoolManager::flush_page(PageId page_id) {
    // Todo:
    // 0. lock latch
    // 1. 查找页表,尝试获取目标页P
    // 1.1 目标页P没有被page_table_记录 ，返回false
    // 2. 无论P是否为脏都将其写回磁盘。
    // 3. 更新P的is_dirty_

    std::lock_guard<std::mutex> lock(latch_);
    auto it = page_table_.find(page_id);
    if (it == page_table_.end()) {
        return false;
    }

    // 强制写回整页，写入成功后再清除脏标记。
    Page *page = &pages_[it->second];
    write_buffer_page(page);
    page->is_dirty_ = false;
    return true;
}

/**
 * @description: 创建一个新的page，即从磁盘中移动一个新建的空page到缓冲池某个位置。
 * @return {Page*} 返回新创建的page，若创建失败则返回nullptr
 * @param {PageId*} page_id 当成功创建一个新的page时存储其page_id
 * @throws RMDBError 置换旧页时写盘失败，恢复帧的可用状态后继续抛出异常
 */
Page* BufferPoolManager::new_page(PageId* page_id) {
    // 1.   获得一个可用的frame，若无法获得则返回nullptr
    // 2.   在fd对应的文件分配一个新的page_id
    // 3.   将frame的数据写回磁盘
    // 4.   固定frame，更新pin_count_
    // 5.   返回获得的page

    std::lock_guard<std::mutex> lock(latch_);
    // 调用者通过 page_id->fd 指定文件，此处只在成功后写回完整的页号。
    if (page_id == nullptr || page_id->fd < 0 || page_id->fd >= DiskManager::MAX_FD) {
        return nullptr;
    }

    frame_id_t frame_id;
    if (!find_victim_page(&frame_id)) {
        return nullptr;
    }

    Page *page = &pages_[frame_id];
    try {
        const int fd = page_id->fd;
        const PageId new_id{fd, disk_manager_->allocate_page(fd)};
        // 写回选中帧的旧脏页，并把帧清零作为新页。
        update_page(page, new_id, frame_id);
    } catch (...) {
        // 置换失败时，帧仍保存原来的页号，可以归还给原来的容器。
        if (page->id_.page_no == INVALID_PAGE_ID) {
            free_list_.push_front(frame_id);
        } else {
            replacer_->unpin(frame_id);
        }
        throw;
    }

    replacer_->pin(frame_id);
    page->pin_count_ = 1;
    // allocate_page 只分配页号。新页的全零数据也需要在淘汰前写回。
    page->is_dirty_ = false;
    *page_id = page->id_;
    return page;
}

/**
 * @description: 从buffer_pool删除目标页
 * @return {bool} 如果目标页不存在于buffer_pool或者成功被删除则返回true，若其存在于buffer_pool但无法删除则返回false
 * @param {PageId} page_id 目标页
 * @throws RMDBError 磁盘写回失败时，保留缓存中的页面并继续抛出异常
 */
bool BufferPoolManager::delete_page(PageId page_id) {
    // 1.   在page_table_中查找目标页，若不存在返回true
    // 2.   若目标页的pin_count不为0，则返回false
    // 3.   将目标页数据写回磁盘，从页表中删除目标页，重置其元数据，将其加入free_list_，返回true

    std::lock_guard<std::mutex> lock(latch_);
    auto it = page_table_.find(page_id);
    if (it == page_table_.end()) {
        return true;
    }

    const frame_id_t frame_id = it->second;
    Page *page = &pages_[frame_id];
    if (page->pin_count_ != 0) {
        return false;
    }

    delete_frame(frame_id);
    return true;
}

/** 写回并移出指定文件的缓存页，供关闭文件描述符前调用。 */
bool BufferPoolManager::delete_file_pages(int fd) {
    std::lock_guard<std::mutex> lock(latch_);
    std::vector<frame_id_t> frames;
    // 先检查该文件的所有帧。只要还有页被固定，就保留这个文件的缓存页。
    for (const auto &[page_id, frame_id] : page_table_) {
        if (page_id.fd != fd) {
            continue;
        }
        if (pages_[frame_id].pin_count_ != 0) {
            return false;
        }
        frames.push_back(frame_id);
    }

    for (frame_id_t frame_id : frames) {
        delete_frame(frame_id);
    }
    return true;
}

/** 写回并回收一个未固定的帧。调用方已持有 latch_。 */
void BufferPoolManager::delete_frame(frame_id_t frame_id) {
    Page *page = &pages_[frame_id];
    // 预先分配链表节点，成功删除后再移入空闲链表。
    std::list<frame_id_t> released_frame{frame_id};
    // 干净页已在磁盘上，无需在关闭或删除文件时重复写入。
    if (page->is_dirty_) {
        write_buffer_page(page);
    }
    update_page(page, PageId{-1, INVALID_PAGE_ID}, frame_id);

    // 归还给空闲链表的帧需要从 LRU 移除。
    replacer_->pin(frame_id);
    free_list_.splice(free_list_.end(), released_frame);
}

/**
 * @description: 将buffer_pool中的所有页写回到磁盘
 * @param {int} fd 文件句柄
 */
void BufferPoolManager::flush_all_pages(int fd) {
    std::lock_guard<std::mutex> lock(latch_);
    for (const auto& [id, frame] : page_table_) {
        if (id.fd == fd) {
            write_buffer_page(&pages_[frame]);
        }
    }
}

void BufferPoolManager::write_buffer_page(Page* page) {
    if (page->is_dirty_ && before_write_dirty_) {
        before_write_dirty_();
    }
    const auto id = page->id_;
    disk_manager_->write_page(id.fd, id.page_no, page->get_data(), PAGE_SIZE);
    page->is_dirty_ = false;
}
