# 编译、运行与 SQL 测试指南

> [← 返回手记首页](../index.md) | [目录](../README.md) | [系统架构梳理](../architecture.md)

## 1. 编译服务端（Debug 模式）

在仓库根目录进入 `build/` 后使用 CMake 配置并编译 `rmdb` 目标：

```bash
mkdir -p build
cd build
cmake -DCMAKE_BUILD_TYPE=DEBUG ..
make rmdb -j4
```

> **常见踩坑**：
> - 如果之前用 `git apply` 应用了补丁，**务必回到仓库根目录执行 `git apply`**，不要在 `build/` 子目录里执行，否则 `src/` 下的改动会被静默跳过。
> - 编译过程中 `src/system/sm_meta.h` 出现的 `-Wsign-compare` 属于框架原有普通警告，不是错误，只要没有 `error:` 即表示编译成功。

## 2. 编译与启动客户端

仅修改服务端源码时，**无需重新编译客户端**；首次使用时构建一次即可：

```bash
mkdir -p rmdb_client/build
cd rmdb_client/build
cmake ..
make -j4
./rmdb_client -h 127.0.0.1 -p 8765
```

## 3. 启动服务端与清空数据库

在 `build/` 目录下启动服务端（数据、索引、元数据和 `output.txt` 均保存在指定目录中）：

```bash
# 启动服务端（数据目录为 ./build/testdb）
./bin/rmdb testdb

# 彻底清空数据库并重启
pkill -x rmdb
rm -rf testdb && ./bin/rmdb testdb
```

不重启服务端时，也可在客户端内查看或清空单表：

```sql
SHOW TABLES;
DESC t;
SELECT * FROM t;
DROP TABLE t;
```

## 4. SQL 测试方法

### 方式 A：交互式执行 / 多行粘贴

直接运行 `./rmdb_client` 进入 `Rucbase> ` 提示符逐条输入。若在 VS Code / Ubuntu 终端里粘贴多行 SQL 没有输出，通常是 Readline 括号粘贴把多行拼成了一条语句，关闭后重开客户端即可：

```bash
echo 'set enable-bracketed-paste off' >> ~/.inputrc
```

### 方式 B：用 `.sql` 文件重定向测试

客户端逐行读取标准输入并发送，因此 `.sql` 文件需**每行一条完整 SQL（以 `;` 结尾）、不包含 `--` 注释且使用 LF 换行**；如果文件里带有注释或 Windows `\r\n` 换行，先过滤再送入：

```bash
# 标准执行
./rmdb_client < test.sql

# 兼容 Windows 换行与 -- 注释行
sed 's/\r$//' test.sql | grep -v '^[[:space:]]*--' | ./rmdb_client

# 查看服务端落盘的评测输出
cat build/testdb/output.txt
```

### 方式 C：临时库一键脚本测试

```bash
rm -rf /tmp/qtest && ./build/bin/rmdb /tmp/qtest >/tmp/qtest.log 2>&1 &
PID=$!; sleep 0.5
./rmdb_client/build/rmdb_client < test.sql
cat /tmp/qtest/output.txt
kill $PID 2>/dev/null; wait $PID 2>/dev/null
```

## 5. 单元测试与语法解析测试

```bash
cd build
make unit_test test_parser -j4

# 语法解析测试
./bin/test_parser

# 存储与记录层单元测试
./bin/unit_test
```

---

> [← 返回手记首页](../index.md) | [目录](../README.md) | [系统架构梳理](../architecture.md)
