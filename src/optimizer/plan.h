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
#include "analyze/analyze.h"
#include "parser/ast.h"

#include "parser/parser.h"

typedef enum PlanTag{
    T_Invalid = 1,
    T_Help,
    T_ShowTable,
    T_ShowIndex,
    T_Aggregate,
    T_DescTable,
    T_CreateTable,
    T_DropTable,
    T_CreateIndex,
    T_DropIndex,
    T_Insert,
    T_Update,
    T_Delete,
    T_select,
    T_Transaction_begin,
    T_Transaction_commit,
    T_Transaction_abort,
    T_Transaction_rollback,
    T_SeqScan,
    T_IndexScan,
    T_NestLoop,
    T_Sort,
    T_Projection
} PlanTag;

// 查询执行计划
class Plan
{
public:
    PlanTag tag;
    // 支持通过 Plan 基类指针安全析构具体的计划节点。
    virtual ~Plan() = default;
};

// 描述对一张表的访问方式，以及可以在读取该表时判断的条件。
class ScanPlan : public Plan
{
    public:
        // 初始化表扫描节点，保存列布局、扫描条件和索引列。
        ScanPlan(PlanTag tag, SmManager *sm_manager, std::string tab_name, std::vector<Condition> conds, std::vector<std::string> index_col_names)
        {
            Plan::tag = tag;
            tab_name_ = std::move(tab_name);
            conds_ = std::move(conds);
            TabMeta &tab = sm_manager->db_.get_table(tab_name_);
            cols_ = tab.cols;
            len_ = cols_.back().offset + cols_.back().len;
            fed_conds_ = conds_;
            index_col_names_ = index_col_names;
        
        }
        // 析构扫描节点并销毁保存的列、条件与索引列列表。
        ~ScanPlan(){}
        // 以下变量同ScanExecutor中的变量
        std::string tab_name_;                     
        std::vector<ColMeta> cols_;                
        std::vector<Condition> conds_;             
        size_t len_;                               
        std::vector<Condition> fed_conds_;
        std::vector<std::string> index_col_names_;
    
};

// 保存左右子计划和跨表连接条件，交给 Portal 构造执行算子。
class JoinPlan : public Plan
{
    public:
        // 保存连接的左右输入计划和关联条件。
        JoinPlan(PlanTag tag, std::shared_ptr<Plan> left, std::shared_ptr<Plan> right, std::vector<Condition> conds)
        {
            Plan::tag = tag;
            left_ = std::move(left);
            right_ = std::move(right);
            conds_ = std::move(conds);
            type = INNER_JOIN;
        }
        // 析构连接节点并释放它对左右输入计划的引用。
        ~JoinPlan(){}
        // 左节点
        std::shared_ptr<Plan> left_;
        // 右节点
        std::shared_ptr<Plan> right_;
        // 连接条件
        std::vector<Condition> conds_;
        // future TODO: 后续可以支持的连接类型
        JoinType type;
        
};

// 保存子计划和最终列顺序，执行时根据子记录布局取字段。
class ProjectionPlan : public Plan
{
    public:
        // 保存输入计划和投影列列表，投影列的顺序决定输出顺序。
        ProjectionPlan(PlanTag tag, std::shared_ptr<Plan> subplan, std::vector<TabCol> sel_cols)
        {
            Plan::tag = tag;
            subplan_ = std::move(subplan);
            sel_cols_ = std::move(sel_cols);
        }
        // 析构投影节点并释放它对输入计划的引用。
        ~ProjectionPlan(){}
        std::shared_ptr<Plan> subplan_;
        std::vector<TabCol> sel_cols_;
        
};

class AggregatePlan : public Plan {
public:
    std::shared_ptr<Plan> subplan_;
    std::vector<AggregateSpec> aggregates_;

    AggregatePlan(std::shared_ptr<Plan> subplan, std::vector<AggregateSpec> aggregates)
        : subplan_(std::move(subplan)), aggregates_(std::move(aggregates)) {
        tag = T_Aggregate;
    }
};

using SortKey = std::pair<TabCol, bool>;

class SortPlan : public Plan {
public:
    std::shared_ptr<Plan> subplan_;
    std::vector<SortKey> keys_;
    std::optional<size_t> limit_;

    SortPlan(std::shared_ptr<Plan> subplan, std::vector<SortKey> keys, std::optional<size_t> limit)
        : subplan_(std::move(subplan)), keys_(std::move(keys)), limit_(limit) {
        tag = T_Sort;
    }
};

// dml语句，包括insert; delete; update; select语句　
// UPDATE 和 DELETE 的子计划用来查找目标 RID；INSERT 直接携带 VALUES。
class DMLPlan : public Plan
{
    public:
        // 保存操作类型、输入计划、目标表以及插入、筛选或赋值所需的参数。
        DMLPlan(PlanTag tag, std::shared_ptr<Plan> subplan,std::string tab_name,
                std::vector<Value> values, std::vector<Condition> conds,
                std::vector<SetClause> set_clauses)
        {
            Plan::tag = tag;
            subplan_ = std::move(subplan);
            tab_name_ = std::move(tab_name);
            values_ = std::move(values);
            conds_ = std::move(conds);
            set_clauses_ = std::move(set_clauses);
        }
        // 析构 DML 计划并释放它持有的子计划引用和语句参数。
        ~DMLPlan(){}
        std::shared_ptr<Plan> subplan_;
        std::string tab_name_;
        std::vector<Value> values_;
        std::vector<Condition> conds_;
        std::vector<SetClause> set_clauses_;
};

// ddl语句, 包括create/drop table; create/drop index;
// 为系统管理器保存表名、列定义或索引列名。
class DDLPlan : public Plan
{
    public:
        // 保存结构变更类型、目标表名和相关列定义或索引列名。
        DDLPlan(PlanTag tag, std::string tab_name, std::vector<std::string> col_names, std::vector<ColDef> cols)
        {
            Plan::tag = tag;
            tab_name_ = std::move(tab_name);
            cols_ = std::move(cols);
            tab_col_names_ = std::move(col_names);
        }
        // 析构 DDL 计划并销毁所保存的表名和列定义。
        ~DDLPlan(){}
        std::string tab_name_;
        std::vector<std::string> tab_col_names_;
        std::vector<ColDef> cols_;
};

// help; show tables; desc tables; begin; abort; commit; rollback语句对应的plan
class OtherPlan : public Plan
{
    public:
        // 保存管理命令的类型以及命令涉及的表名。
        OtherPlan(PlanTag tag, std::string tab_name)
        {
            Plan::tag = tag;
            tab_name_ = std::move(tab_name);            
        }
        // 析构管理命令计划并销毁它持有的表名。
        ~OtherPlan(){}
        std::string tab_name_;
};

class plannerInfo{
    public:
    std::shared_ptr<ast::SelectStmt> parse;
    std::vector<Condition> where_conds;
    std::vector<TabCol> sel_cols;
    std::shared_ptr<Plan> plan;
    std::vector<std::shared_ptr<Plan>> table_scan_executors;
    std::vector<SetClause> set_clauses;
    // 初始化规划时使用的辅助对象，接管 SELECT 语法树引用。
    plannerInfo(std::shared_ptr<ast::SelectStmt> parse_):parse(std::move(parse_)){}

};
