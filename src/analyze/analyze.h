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

#include "parser/parser.h"
#include "system/sm.h"
#include "common/common.h"

// Query 是解析与计划之间的表示，保存绑定后的表列、谓词和赋值。
struct AggregateSpec {
    ast::AggregateKind kind;
    std::optional<TabCol> column;
    std::string name;
};

class Query{
    public:
    std::shared_ptr<ast::TreeNode> parse;
    // TODO jointree
    // where条件
    std::vector<Condition> conds;
    // 投影列
    std::vector<TabCol> cols;
    std::vector<AggregateSpec> aggregates;
    // 表名
    std::vector<std::string> tables;
    // update 的set 值
    std::vector<SetClause> set_clauses;
    //insert 的values值
    std::vector<Value> values;

    // 构造一个空的查询分析结果，供 Analyze 填充。
    Query(){}

};

class Analyze
{
private:
    SmManager *sm_manager_;
public:
    // 保存系统管理器，用于分析 SQL 时查找表和列。
    Analyze(SmManager *sm_manager) : sm_manager_(sm_manager){}
    // 析构分析器，释放自身成员。
    ~Analyze(){}

    // 将语法树转换成可规划的 Query，并根据当前表结构验证语句。
    std::shared_ptr<Query> do_analyze(std::shared_ptr<ast::TreeNode> root);

private:
    // 解析列引用，确认列存在且引用无歧义，并补齐省略的表名。
    TabCol check_column(const std::vector<ColMeta> &all_cols, TabCol target);
    // 收集指定表中可用于语义检查的列元数据。
    void get_all_cols(const std::vector<std::string> &tab_names, std::vector<ColMeta> &all_cols);
    // 将语法树里的比较条件转换为执行计划使用的统一结构。
    void get_clause(const std::vector<std::shared_ptr<ast::BinaryExpr>> &sv_conds, std::vector<Condition> &conds);
    // 解析条件中的列引用并检查比较两侧的数据类型。
    void check_clause(const std::vector<std::string> &tab_names, std::vector<Condition> &conds);
    // 将语法树中的 SQL 字面量转换为内部 Value。
    Value convert_sv_value(const std::shared_ptr<ast::Value> &sv_val);
    // 将语法树中的关系运算符转换为内部 CompOp。
    CompOp convert_sv_comp_op(ast::SvCompOp op);
};

