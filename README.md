# RMDB — 关系型数据库管理系统（数据库系统能力大赛）

> **备赛开发手记站点（GitHub Pages）**：https://hazelrosepine.github.io/RMDB/
> （分享备赛期间的 **7 个模块 · 82 篇功能实现笔记**，含实现思路、左右对照代码 `diff` 与本地 SQL 实测输出，也可直接浏览 [`docs/README.md`](docs/README.md)）

基于 RucBase / RMDB 框架的 C++17 单机关系型数据库管理系统，用于全国大学生计算机系统能力大赛数据库管理系统设计赛的日常开发、功能迭代与回归测试。

## 编译与测试

推荐环境：Ubuntu 22.04 LTS、GCC 11+、CMake 3.16+、Flex、Bison、`libreadline-dev`。

```bash
# 1. 编译服务端（Debug 模式；若用 git apply 打补丁，务必先回到仓库根目录执行）
mkdir -p build
cd build
cmake -DCMAKE_BUILD_TYPE=DEBUG ..
make rmdb -j4

# 2. 启动服务端（数据目录为 ./build/testdb；清空旧库可执行 pkill -x rmdb && rm -rf testdb）
./bin/rmdb testdb

# 3. 另开终端构建并启动客户端（仅改服务端代码时无需重编客户端）
mkdir -p rmdb_client/build
cd rmdb_client/build
cmake ..
make -j4
./rmdb_client -h 127.0.0.1 -p 8765
```

### 运行 SQL 与单元测试

```bash
# 用 .sql 文件测试（每行一条完整 SQL 以 ; 结尾，过滤 Windows 换行与 -- 注释）
sed 's/\r$//' test.sql | grep -v '^[[:space:]]*--' | ./rmdb_client
cat build/testdb/output.txt

# 语法解析与存储/记录层单元测试
cd build
make unit_test test_parser -j4
./bin/test_parser
./bin/unit_test
```

完整说明（交互式多行粘贴、临时库一键脚本、常见警告与踩坑）见 [`docs/topics/build_and_test.md`](docs/topics/build_and_test.md)。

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

## 开发手记与文档

- 备赛开发手记站点：https://hazelrosepine.github.io/RMDB/
- 笔记目录索引：[`docs/README.md`](docs/README.md)
- 系统架构梳理：[`docs/architecture.md`](docs/architecture.md)

## 开源许可

本项目遵循 [Mulan PSL v2](LICENSE) 许可协议。
