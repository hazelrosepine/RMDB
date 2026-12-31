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

#include <iostream>
#include <map>

// 此处重载了<<操作符，在ColMeta中进行了调用
// 将枚举的底层整数值写入流，供列类型等元数据序列化。
template<typename T, typename = typename std::enable_if<std::is_enum<T>::value, T>::type>
std::ostream &operator<<(std::ostream &os, const T &enum_val) {
    os << static_cast<int>(enum_val);
    return os;
}

// 从输入流读取整数并转成指定的枚举类型。
template<typename T, typename = typename std::enable_if<std::is_enum<T>::value, T>::type>
std::istream &operator>>(std::istream &is, T &enum_val) {
    int int_val;
    is >> int_val;
    enum_val = static_cast<T>(int_val);
    return is;
}

// 记录在表文件里的位置由页号和页内槽号组成，UPDATE 和 DELETE 用它定位目标行。
struct Rid {
    int page_no;
    int slot_no;

    // 比较页号和槽号，判断两个 RID 是否指向同一位置。
    friend bool operator==(const Rid &x, const Rid &y) {
        return x.page_no == y.page_no && x.slot_no == y.slot_no;
    }

    // 判断两个 RID 是否指向不同的记录位置。
    friend bool operator!=(const Rid &x, const Rid &y) { return !(x == y); }
};

enum ColType {
    // 元数据保存枚举整数值，新增类型追加在末尾。
    TYPE_INT, TYPE_FLOAT, TYPE_STRING, TYPE_BIGINT, TYPE_DATETIME
};

inline bool is_integer_type(ColType type) {
    return type == TYPE_INT || type == TYPE_BIGINT;
}

// 将内部列类型转换成供命令输出和错误提示使用的名称。
inline std::string coltype2str(ColType type) {
    std::map<ColType, std::string> m = {
            {TYPE_INT,    "INT"},
            {TYPE_FLOAT,  "FLOAT"},
            {TYPE_STRING, "STRING"},
            {TYPE_BIGINT, "BIGINT"},
            {TYPE_DATETIME, "DATETIME"}
    };
    return m.at(type);
}

// 记录层游标接口按顺序提供有效 RID，由上层决定何时读取完整记录或过滤。
class RecScan {
public:
    // 支持通过 RecScan 基类指针安全析构具体的记录扫描器。
    virtual ~RecScan() = default;

    // 将扫描游标推进到下一条记录。
    virtual void next() = 0;

    // 判断扫描游标是否已经到达末尾。
    virtual bool is_end() const = 0;

    // 获取当前游标指向的记录位置。
    virtual Rid rid() const = 0;
};
