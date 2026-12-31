# RMDB 系统架构说明

本文档概述仓库中现有各核心模块的职责与关键入口文件。

## 整体架构

```text
+-------------------------------------------------------------------+
|                        rmdb_client (TCP / Unix)                   |
+---------------------------------+---------------------------------+
                                  | SQL (null-terminated)
+---------------------------------v---------------------------------+
|   词法与语法解析  src/parser/ (Flex / Bison -> AST)                |
+---------------------------------v---------------------------------+
|   语义分析与检查  src/analyze/ (Analyze)                           |
+---------------------------------v---------------------------------+
|   查询优化与规划  src/optimizer/ (Optimizer / Planner)             |
+---------------------------------v---------------------------------+
|   执行器与算子    src/execution/ (Portal / QlManager / Executors)  |
+--------+-----------------+-----------------+----------------------+
         |                 |                 |
+--------v------+ +--------v------+ +--------v----------------------+
| 系统目录管理   | | 记录管理       | | B+ 树索引管理                  |
| src/system/   | | src/record/   | | src/index/                    |
+--------+------+ +--------+------+ +--------+----------------------+
         |                 |                 |
+--------v-----------------v-----------------v----------------------+
|   事务与并发控制  src/transaction/ (LockManager / TransactionMgr)  |
|   日志与崩溃恢复  src/recovery/    (LogManager / RecoveryManager)  |
+---------------------------------v---------------------------------+
|   缓冲池与替换策略  src/storage/ + src/replacer/ (LRUReplacer)     |
+---------------------------------v---------------------------------+
|   磁盘页管理        src/storage/disk_manager.*                     |
+-------------------------------------------------------------------+
```

## 1. 服务端与客户端

- `src/rmdb.cpp`：全局管理器初始化、TCP 监听（默认端口 `8765`）、连接线程管理与 `SetTransaction` / `lock_statement` 调度。
- `rmdb_client/main.cpp`：基于 `readline` 的交互式客户端，支持 TCP 与 Unix 域套接字连接，请求与响应以 `\0` 结尾。

## 2. 存储层与替换策略

- `src/storage/disk_manager.*`：数据库文件创建、打开、关闭、按页读写与页号分配。
- `src/storage/buffer_pool_manager.*`：定长缓冲池帧管理、`fetch_page` / `unpin_page` / `new_page` / `delete_page` / `flush_page`。
- `src/storage/page.h`：页结构定义与页级读写锁封装。
- `src/replacer/lru_replacer.*`：基于双向链表与哈希表的 LRU 替换策略。

## 3. 记录与索引层

- `src/record/rm_manager.h`、`rm_file_handle.*`、`rm_scan.*`、`bitmap.h`：定长堆表文件、页内位图、记录增删改查与顺序扫描。
- `src/index/ix_manager.h`、`ix_index_handle.*`、`ix_scan.*`、`ix_defs.h`：B+ 树索引文件、节点查找/分裂/合并/重分布与范围扫描。

## 4. 系统目录管理

- `src/system/sm_manager.*`、`sm_meta.h`、`sm_defs.h`：库、表、列与索引的元数据管理及 DDL 操作（`CREATE`/`DROP`/`SHOW`/`DESC` 等）。

## 5. SQL 编译流水线

- `src/parser/lex.l`、`yacc.y`、`ast.h`、`ast.cpp`：词法与语法解析生成 AST（构建时由 Flex/Bison 生成 `lex.yy.cpp` 与 `yacc.tab.cpp`）。
- `src/analyze/analyze.*`：语义分析，完成表/列存在性检查、类型检查、条件规范化与目标列解析。
- `src/optimizer/planner.*`、`optimizer.h`、`plan.h`：将 `Query` 转换为扫描、连接、排序、投影、聚合及 DML 物理计划。

## 6. 查询执行

- `src/portal.h`：将优化器生成的计划树实例化为算子树。
- `src/execution/execution_manager.*`：`QlManager` 执行入口及结果输出（`RecordPrinter`）。
- `src/execution/executor_*.h`：包括顺序扫描（`executor_seq_scan.h`）、索引扫描（`executor_index_scan.h`）、嵌套循环连接（`executor_nestedloop_join.h`）、投影（`executor_projection.h`）、排序（`execution_sort.h`）、聚合（`executor_aggregate.h`）以及 `insert` / `update` / `delete` 执行器。

## 7. 事务、并发与恢复

- `src/transaction/transaction.h`、`transaction_manager.*`、`txn_defs.h`：事务状态、写集与提交/回滚管理。
- `src/transaction/concurrency/lock_manager.*`：表级与行级锁管理（配合 `lock_statement` 防止并发冲突）。
- `src/recovery/log_defs.h`、`log_manager.*`、`log_recovery.*`：预写日志格式、日志缓冲区与崩溃恢复框架。
