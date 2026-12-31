# 开发环境 Git 工作流与补丁回滚记录

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：78 静态检查点](./78_静态检查点.md)

开发和调试各个内核特性时，为了避免不同改动互相干扰，我习惯在本地仓库 `/home/rmdb/RMDB/rmdb/rmdb` 里用分支和补丁做隔离回归。这里随手记下平时最常用的一组命令，方便切环境或复测时直接对照。

## 日常状态检查与分支切换

在项目目录 `cd /home/rmdb/RMDB/rmdb/rmdb` 下执行：

| 场景 | 常用命令 |
| --- | --- |
| 查看当前工作区状态 | `git status` |
| 查看未暂存或已暂存的修改 | `git diff` / `git diff --staged` |
| 查看最近 10 次提交 | `git log --oneline -10` |
| 暂存指定文件 | `git add -- <文件路径>` |
| 取消暂存 | `git restore --staged -- <文件路径>` |
| 提交已暂存的修改 | `git commit -m "说明"` |
| 创建并切换到新分支 | `git switch -c <分支名>` |
| 切回主分支 | `git switch main` |
| 丢弃指定文件的未暂存修改 | `git restore -- <文件路径>` |

## 回到初始提交基线

有时候做完一轮实验想彻底回到干净的初始版本重跑验证，可以直接用下面这条命令重置对应目录（注意会丢弃指定范围内已暂存和未暂存的修改）：

```bash
git restore --source=a5d92fa --staged --worktree -- src rmdb_client deps CMakeLists.txt
```

## 单特性补丁（Patch）隔离复测

我把各个特性的改动分别导出到了本地 `~/rmdb-tex-patches/patches/` 下，便于每次只合入一个特性做独立回归。在 `~/RMDB/rmdb/rmdb` 中执行，把示例里的 `38` 换成对应的功能编号即可（见[功能开发笔记目录](../index.md)），每次建议只应用一个补丁：

```bash
# 应用单个特性改动
git apply ~/rmdb-tex-patches/patches/38.patch

# 回归测完后回滚还原
git apply -R ~/rmdb-tex-patches/patches/38.patch
```

---

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：78 静态检查点](./78_静态检查点.md)
