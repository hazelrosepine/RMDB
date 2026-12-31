#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include "errors.h"

// 用 YYYYMMDDhhmmss 的 64 位整数保存日期时间，数值次序就是时间次序。
inline std::int64_t parse_datetime(std::string_view text) {
    if (text.size() != 19) {
        throw InvalidDatetimeError();
    }

    int parts[6]{};
    size_t part = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        const char separator = i == 4 || i == 7 ? '-' : i == 10 ? ' ' : i == 13 || i == 16 ? ':' : '\0';
        if (separator != '\0') {
            if (text[i] != separator) {
                throw InvalidDatetimeError();
            }
            ++part;
        } else {
            if (text[i] < '0' || text[i] > '9') {
                throw InvalidDatetimeError();
            }
            parts[part] = parts[part] * 10 + text[i] - '0';
        }
    }

    const auto [year, month, day, hour, minute, second] = parts;
    constexpr int days_per_month[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (year < 1000 || month < 1 || month > 12 || day < 1 ||
        hour > 23 || minute > 59 || second > 59) {
        throw InvalidDatetimeError();
    }
    const bool leap_year = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
    const int max_day = days_per_month[month - 1] + (month == 2 && leap_year);
    if (day > max_day) {
        throw InvalidDatetimeError();
    }

    std::int64_t encoded = 0;
    for (const int value : parts) {
        encoded = encoded * 100 + value;
    }
    return encoded;
}

inline std::string format_datetime(std::int64_t value) {
    std::string digits = std::to_string(value);
    digits.insert(12, ":");
    digits.insert(10, ":");
    digits.insert(8, " ");
    digits.insert(6, "-");
    digits.insert(4, "-");
    return digits;
}
