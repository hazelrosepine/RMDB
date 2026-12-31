# Git 用法与常用命令

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：78 静态检查点](./78_静态检查点.md)

先进入项目目录 `cd /home/rmdb/RMDB/rmdb/rmdb`。

## 常用 Git 命令

| 操作 | 命令 |
| --- | --- |
| 查看当前状态 | `git status` |
| 查看未暂存或已暂存的修改 | `git diff` / `git diff --staged` |
| 查看最近 10 次提交 | `git log --oneline -10` |
| 暂存指定文件 | `git add -- <文件路径>` |
| 取消暂存 | `git restore --staged -- <文件路径>` |
| 提交已暂存的修改 | `git commit -m "说明"` |
| 创建并切换到新分支 | `git switch -c <分支名>` |
| 切回主分支 | `git switch main` |
| 丢弃指定文件的未暂存修改 | `git restore -- <文件路径>` |

## 恢复到首次提交

以下命令会丢弃指定范围内已暂存和未暂存的修改。

```bash
git restore --source=a5d92fa --staged --worktree -- src rmdb_client deps CMakeLists.txt
```

## 补丁应用与撤销

在 `~/RMDB/rmdb/rmdb` 中执行。把 `38` 换成要测试的功能编号（见[功能开发笔记目录](../index.md)），每次应用一个补丁。

```bash
# 应用
git apply ~/rmdb-tex-patches/patches/38.patch

# 测完撤销
git apply -R ~/rmdb-tex-patches/patches/38.patch
```

---

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：78 静态检查点](./78_静态检查点.md)
