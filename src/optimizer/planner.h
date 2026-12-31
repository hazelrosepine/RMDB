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

#include <cassert>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "execution/execution_defs.h"
#include "execution/execution_manager.h"
#include "record/rm.h"
#include "system/sm.h"
#include "common/context.h"
#include "plan.h"
#include "parser/parser.h"
#include "common/common.h"
#include "analyze/analyze.h"

class Planner {
   private:
    SmManager *sm_manager_;

   public:
    // 保存系统管理器，供规划时查询表、列和索引信息。
    Planner(SmManager *sm_manager) : sm_manager_(sm_manager) {}


    // 根据 SQL 的语法树类型生成查询、写入或结构变更计划。
    std::shared_ptr<Plan> do_planner(std::shared_ptr<Query> query, Context *context);

   private:
    // 预留逻辑改写入口，当前将原查询交给下一阶段。
    std::shared_ptr<Query> logical_optimization(std::shared_ptr<Query> query, Context *context);
    // 生成扫描和连接计划，并按语句需要附加排序计划。
    std::shared_ptr<Plan> physical_optimization(std::shared_ptr<Query> query, Context *context);

    // 为各输入表生成扫描计划，多张表时再按谓词构建连接计划。
    std::shared_ptr<Plan> make_one_rel(std::shared_ptr<Query> query);

    // 依据 SELECT 的 ORDER BY 信息决定是否加入排序节点。
    std::shared_ptr<Plan> generate_sort_plan(std::shared_ptr<Query> query, std::shared_ptr<Plan> plan);
    
    // 构造 SELECT 的数据读取计划，最外层投影负责决定输出列及其顺序。
    std::shared_ptr<Plan> generate_select_plan(std::shared_ptr<Query> query, Context *context);


    // int get_indexNo(std::string tab_name, std::vector<Condition> curr_conds);
    // 检查当前条件能否匹配已有索引，并返回匹配的索引列。
    bool get_index_cols(std::string tab_name, std::vector<Condition> curr_conds, std::vector<std::string>& index_col_names);

    // 将解析器识别的列类型转换成存储层的列类型枚举。
    ColType interp_sv_type(ast::SvType sv_type) {
        std::map<ast::SvType, ColType> m = {
            {ast::SV_TYPE_INT, TYPE_INT}, {ast::SV_TYPE_FLOAT, TYPE_FLOAT},
            {ast::SV_TYPE_STRING, TYPE_STRING}, {ast::SV_TYPE_BIGINT, TYPE_BIGINT},
            {ast::SV_TYPE_DATETIME, TYPE_DATETIME}};
        return m.at(sv_type);
    }
};
