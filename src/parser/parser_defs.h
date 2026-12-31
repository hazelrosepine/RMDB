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

#include "defs.h"

// 启动 Bison 解析器，解析当前输入缓冲区。
int yyparse();

typedef struct yy_buffer_state *YY_BUFFER_STATE;

// 为传入的 SQL 字符串创建 Flex 扫描缓冲区并切换到该缓冲区。
YY_BUFFER_STATE yy_scan_string(const char *str);

// 释放指定的 Flex 扫描缓冲区。
void yy_delete_buffer(YY_BUFFER_STATE buffer);
