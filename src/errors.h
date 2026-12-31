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

#include <cerrno>
#include <cstring>
#include <string>
#include <vector>

// RMDB 异常的基类，为错误消息统一添加前缀。
class RMDBError : public std::exception {
   public:
    RMDBError() : _msg("Error: ") {}

    RMDBError(const std::string &msg) : _msg("Error: " + msg) {}

    const char *what() const noexcept override { return _msg.c_str(); }

    int get_msg_len() { return _msg.length(); }

    std::string _msg;
};

// 数据库内部遇到意外状态或不支持的代码路径时抛出。
class InternalError : public RMDBError {
   public:
    InternalError(const std::string &msg) : RMDBError(msg) {}
};

// PF errors
// 系统调用失败时抛出，使用当前 errno 生成错误消息。
class UnixError : public RMDBError {
   public:
    UnixError() : RMDBError(strerror(errno)) {}
};

// 文件描述符未登记在已打开的文件列表中时抛出。
class FileNotOpenError : public RMDBError {
   public:
    FileNotOpenError(int fd) : RMDBError("Invalid file descriptor: " + std::to_string(fd)) {}
};

// 文件仍处于打开状态，无法执行要求文件已关闭的操作时抛出。
class FileNotClosedError : public RMDBError {
   public:
    FileNotClosedError(const std::string &filename) : RMDBError("File is opened: " + filename) {}
};

// 创建文件时，目标路径已存在。
class FileExistsError : public RMDBError {
   public:
    FileExistsError(const std::string &filename) : RMDBError("File already exists: " + filename) {}
};

// 文件操作所需的目标路径不存在。
class FileNotFoundError : public RMDBError {
   public:
    FileNotFoundError(const std::string &filename) : RMDBError("File not found: " + filename) {}
};

// RM errors
// 指定页号和槽号对应的记录不存在。
class RecordNotFoundError : public RMDBError {
   public:
    RecordNotFoundError(int page_no, int slot_no)
        : RMDBError("Record not found: (" + std::to_string(page_no) + "," + std::to_string(slot_no) + ")") {}
};

// 记录大小超出了记录管理器允许的范围。
class InvalidRecordSizeError : public RMDBError {
   public:
    InvalidRecordSizeError(int record_size) : RMDBError("Invalid record size: " + std::to_string(record_size)) {}
};

// IX errors
// 索引列的总长度超过索引支持的上限。
class InvalidColLengthError : public RMDBError {
   public:
    InvalidColLengthError(int col_len) : RMDBError("Invalid column length: " + std::to_string(col_len)) {}
};

// 索引中找不到要操作的索引条目。
class DuplicateIndexKeyError : public RMDBError {
public:
    DuplicateIndexKeyError() : RMDBError("Duplicate key in unique index") {}
};

class IndexEntryNotFoundError : public RMDBError {
   public:
    IndexEntryNotFoundError() : RMDBError("Index entry not found") {}
};

// SM errors
// 指定名称的数据库不存在。
class DatabaseNotFoundError : public RMDBError {
   public:
    DatabaseNotFoundError(const std::string &db_name) : RMDBError("Database not found: " + db_name) {}
};

// 创建数据库时，同名数据库已存在。
class DatabaseExistsError : public RMDBError {
   public:
    DatabaseExistsError(const std::string &db_name) : RMDBError("Database already exists: " + db_name) {}
};

// 当前数据库中找不到指定的表。
class TableNotFoundError : public RMDBError {
   public:
    TableNotFoundError(const std::string &tab_name) : RMDBError("Table not found: " + tab_name) {}
};

// 创建表时，当前数据库中已有同名表。
class TableExistsError : public RMDBError {
   public:
    TableExistsError(const std::string &tab_name) : RMDBError("Table already exists: " + tab_name) {}
};

// 在指定表或当前查询范围内找不到引用的列。
class ColumnNotFoundError : public RMDBError {
   public:
    ColumnNotFoundError(const std::string &col_name) : RMDBError("Column not found: " + col_name) {}
};

// 指定表及列组合对应的索引不存在。
class IndexNotFoundError : public RMDBError {
   public:
    IndexNotFoundError(const std::string &tab_name, const std::vector<std::string> &col_names) {
        _msg += "Index not found: " + tab_name + ".(";
        for(size_t i = 0; i < col_names.size(); ++i) {
            if(i > 0) _msg += ", ";
            _msg += col_names[i];
        }
        _msg += ")";
    }
};

// 创建索引时，指定表及列组合对应的索引已存在。
class IndexExistsError : public RMDBError {
   public:
    IndexExistsError(const std::string &tab_name, const std::vector<std::string> &col_names) {
        _msg += "Index already exists: " + tab_name + ".(";
        for(size_t i = 0; i < col_names.size(); ++i) {
            if(i > 0) _msg += ", ";
            _msg += col_names[i];
        }
        _msg += ")";
    }
};

// QL errors
// INSERT 提供的值的数量与目标表的列数不一致。
class InvalidValueCountError : public RMDBError {
   public:
    InvalidValueCountError() : RMDBError("Invalid value count") {}
};

// 字符串的字节数超过目标字段允许的长度。
class StringOverflowError : public RMDBError {
   public:
    StringOverflowError() : RMDBError("String is too long") {}
};

class InvalidDatetimeError : public RMDBError {
public:
    InvalidDatetimeError() : RMDBError("Invalid DATETIME value") {}
};

class BigIntOverflowError : public RMDBError {
public:
    BigIntOverflowError() : RMDBError("BIGINT value out of range") {}
};

// 参与比较或写入的值与对应操作数或列的类型不兼容。
class IncompatibleTypeError : public RMDBError {
   public:
    IncompatibleTypeError(const std::string &lhs, const std::string &rhs)
        : RMDBError("Incompatible type error: lhs " + lhs + ", rhs " + rhs) {}
};

// 未限定表名的列引用在当前查询中匹配了多个列。
class AmbiguousColumnError : public RMDBError {
   public:
    AmbiguousColumnError(const std::string &col_name) : RMDBError("Ambiguous column: " + col_name) {}
};

// 指定表的数据文件中不存在所请求的页号。
class PageNotExistError : public RMDBError {
   public:
    PageNotExistError(const std::string &table_name, int page_no)
        : RMDBError("Page " + std::to_string(page_no) + " in table " + table_name + "not exits") {}
};