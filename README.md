# RMDB — 关系型数据库管理系统（数据库系统能力大赛）

> **在线文档站点（GitHub Pages）**：https://hazelrosepine.github.io/RMDB/
> （收录全部 **7 大模块 · 78 个专题** 的独立实现说明、完整代码 `diff` 与 SQL 验收输出，点击上方链接或查看 [`docs/README.md`](docs/README.md) 浏览目录）

基于 RucBase / RMDB 框架的 C++17 单机关系型数据库管理系统，用于全国大学生计算机系统能力大赛数据库管理系统设计赛的日常开发、功能迭代与回归测试。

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

## 目录结构

```text
RMDB/
├── CMakeLists.txt              # 顶层 CMake 构建脚本（C++17，默认 -O2 -g）
├── LICENSE                     # Mulan PSL v2 开源许可
├── README.md                   # 项目说明与构建指南
├── rmdb_client/                # 交互式客户端（readline + TCP/Unix socket）
├── deps/                       # 第三方依赖（GoogleTest）
├── docs/                       # 架构说明与功能迭代记录
│   ├── README.md
│   └── architecture.md
└── src/
    ├── rmdb.cpp                # 服务端入口与连接/事务调度
    ├── portal.h                # 执行计划到算子树的转换入口
    ├── defs.h / errors.h       # 公共类型与异常定义
    ├── record_printer.h        # 查询结果表格打印
    ├── unit_test.cpp           # 存储/记录层单元测试
    ├── common/                 # 配置常量、执行上下文与基础值类型
    ├── storage/                # DiskManager、BufferPoolManager、Page
    ├── replacer/               # LRUReplacer 页面替换策略
    ├── record/                 # RmManager、RmFileHandle、RmScan、Bitmap
    ├── index/                  # IxManager、IxIndexHandle、IxScan（B+ 树）
    ├── system/                 # SmManager 与表/索引元数据管理
    ├── parser/                 # Flex/Bison 词法语法规则、AST 与 test_parser
    ├── analyze/                # 语义分析（表/列/类型/条件校验）
    ├── optimizer/              # Planner 与 Optimizer（逻辑/物理计划）
    ├── execution/              # 各类物理执行算子与 QlManager
    ├── transaction/            # 事务管理器与表级/行级并发锁控制
    ├── recovery/               # WAL 日志管理器与崩溃恢复
    └── test/                   # 性能测试数据（TPC-C 样例 CSV）
```

## 构建与运行

推荐环境：Ubuntu 22.04 LTS、GCC 11+、CMake 3.16+、Flex、Bison、`libreadline-dev`。

```bash
# 1. 配置并编译服务端与单元测试
cmake -S . -B build
cmake --build build -j$(nproc)

# 2. 启动服务端（数据目录为 ./testdb）
./build/bin/rmdb testdb

# 3. 另开终端构建并启动客户端
cmake -S rmdb_client -B rmdb_client/build
cmake --build rmdb_client/build -j$(nproc)
./rmdb_client/build/rmdb_client -h 127.0.0.1 -p 8765
```

### 运行测试

```bash
# 语法解析测试
./build/bin/test_parser

# 存储与记录层单元测试
./build/bin/unit_test
```

## 核心模块概览

| 模块 | 主要路径 | 说明 |
| --- | --- | --- |
| 存储与缓冲池 | `src/storage/`、`src/replacer/` | 4KB 页读写、缓冲池 Pin/Unpin/Flush 与 LRU 淘汰 |
| 记录管理 | `src/record/` | 定长记录槽位、位图管理与顺序扫描 |
| 索引管理 | `src/index/` | B+ 树插入、删除、分裂合并与范围扫描 |
| 解析与分析 | `src/parser/`、`src/analyze/` | SQL 词法/语法分析、AST 构建与语义检查 |
| 优化与规划 | `src/optimizer/` | 扫描/连接/排序/聚合等执行计划生成 |
| 查询执行 | `src/execution/` | 火山模型算子实现（Scan/Join/Project/Aggregate/DML） |
| 系统目录 | `src/system/` | 库/表/索引元数据持久化（`db.meta`）与 DDL |
| 事务与并发 | `src/transaction/` | 显式/隐式事务生命周期与 `LockManager` 锁管理 |
| 日志与恢复 | `src/recovery/` | WAL 日志记录、刷盘与崩溃恢复流程 |

## 设计文档与迭代记录

- 在线浏览（GitHub Pages）：https://hazelrosepine.github.io/RMDB/
- 78 篇独立专题总目录：[`docs/README.md`](docs/README.md)
- 系统整体架构文档：[`docs/architecture.md`](docs/architecture.md)

## 开源许可

本项目遵循 [Mulan PSL v2](LICENSE) 许可协议。
