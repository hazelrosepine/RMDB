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

#include <assert.h>

#include <memory>
#include <mutex>

#include "bitmap.h"
#include "common/context.h"
#include "rm_defs.h"

class RmManager;

/* 对表数据文件中的页面进行封装 */
struct RmPageHandle {
    const RmFileHdr *file_hdr;  // 当前页面所在文件的文件头指针
    Page *page;                 // 页面的实际数据，包括页面存储的数据、元信息等
    RmPageHdr *page_hdr;        // page->data的第一部分，存储页面元信息，指针指向首地址，长度为sizeof(RmPageHdr)
    char *bitmap;               // page->data的第二部分，存储页面的bitmap，指针指向首地址，长度为file_hdr->bitmap_size
    char *slots;                // page->data的第三部分，存储表的记录，指针指向首地址，每个slot的长度为file_hdr->record_size

    // 根据文件头记录的布局定位页头、位图和槽位区域。
    RmPageHandle(const RmFileHdr *fhdr_, Page *page_) : file_hdr(fhdr_), page(page_) {
        page_hdr = reinterpret_cast<RmPageHdr *>(page->get_data() + page->OFFSET_PAGE_HDR);
        bitmap = page->get_data() + sizeof(RmPageHdr) + page->OFFSET_PAGE_HDR;
        slots = bitmap + file_hdr->bitmap_size;
    }

    // 返回指定slot_no的slot存储收地址
    char* get_slot(int slot_no) const {
        return slots + slot_no * file_hdr->record_size;  // slots的首地址 + slot个数 * 每个slot的大小(每个record的大小)
    }
};

/* 每个RmFileHandle对应一个表的数据文件，里面有多个page，每个page的数据封装在RmPageHandle中 */
class RmFileHandle {      
    friend class RmScan;    
    friend class RmManager;

   private:
    DiskManager *disk_manager_;
    BufferPoolManager *buffer_pool_manager_;
    int fd_;        // 打开文件后产生的文件句柄
    RmFileHdr file_hdr_;    // 文件头，维护当前表文件的元数据
    mutable std::mutex latch_;  // 保护记录页和文件元数据

   public:
    int fd() const { return fd_; }
    // 从磁盘加载已打开表文件的文件头，并初始化后续可分配的页号。
    RmFileHandle(DiskManager *disk_manager, BufferPoolManager *buffer_pool_manager, int fd)
        : disk_manager_(disk_manager), buffer_pool_manager_(buffer_pool_manager), fd_(fd) {
        // 注意：这里从磁盘中读出文件描述符为fd的文件的file_hdr，读到内存中
        // 这里实际就是初始化file_hdr，只不过是从磁盘中读出进行初始化
        // init file_hdr_
        disk_manager_->read_page(fd, RM_FILE_HDR_PAGE, (char *)&file_hdr_, sizeof(file_hdr_));
        // disk_manager管理的fd对应的文件中，设置从file_hdr_.num_pages开始分配page_no
        disk_manager_->set_fd2pageno(fd, file_hdr_.num_pages);
    }

    // 持锁复制文件头，把本次读取的元数据值返回给调用方。
    RmFileHdr get_file_hdr() {
        std::lock_guard<std::mutex> lock(latch_);
        return file_hdr_;
    }
    // 返回表数据文件的描述符。
    int GetFd() { return fd_; }

    /* 判断指定位置上是否已经存在一条记录，通过Bitmap来判断 */
    bool is_record(const Rid &rid) const;

    // 返回记录的独立副本，执行器在缓冲页解除固定后仍可读取这些字节。
    std::unique_ptr<RmRecord> get_record(const Rid &rid, Context *context) const;

    // 写入一个可用槽位，并返回新记录的 RID。
    Rid insert_record(char *buf, Context *context);

    // 将记录写入指定的空槽位，供回滚等需要保留原 RID 的操作使用。
    void insert_record(const Rid &rid, char *buf);

    // 由执行器传入已经筛选的 RID，记录层负责修改槽位及页内数据。
    void delete_record(const Rid &rid, Context *context);

    // 用传入的定长数据覆盖指定 RID 的记录。
    void update_record(const Rid &rid, char *buf, Context *context);

    // 故障恢复辅助接口：不加锁、不写 WAL、不维护空闲页链表。
    void recover_insert_record(const Rid &rid, const char *buf);
    void recover_delete_record(const Rid &rid);
    void recover_update_record(const Rid &rid, const char *buf);
    // 故障恢复结束后重建记录数、空闲页链表并刷写表文件头。
    void rebuild_free_list();

    // 页级辅助接口返回已固定的页，由调用方负责同步和解除固定。
    RmPageHandle create_new_page_handle();

    // 将指定页固定在缓冲池，并返回该页的记录布局视图。
    RmPageHandle fetch_page_handle(int page_no) const;

   private:
    // 获取一个有空槽的已固定页面，必要时分配新页。
    RmPageHandle create_page_handle();

    // 通过 RID 获取已固定的记录页，并检查指定槽位是否有效且被占用。
    RmPageHandle fetch_record_page(const Rid &rid) const;

    // 将重新出现空槽的页面接到文件的空闲页链表头部。
    void release_page_handle(RmPageHandle &page_handle);
    // 将即将填满的页面从文件的空闲页链表摘除。
    void remove_free_page(RmPageHandle &page_handle);
    // 写入指定空槽，更新位图与记录数，并将页标脏和解除固定。
    void insert_into_page(RmPageHandle &page_handle, int slot_no, const char *buf);
};