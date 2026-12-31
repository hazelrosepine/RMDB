# git常用指令

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：78 静态检查点](./78_静态检查点.md)

开发和调试各个内核特性时，为了避免不同改动互相干扰，我习惯在本地仓库 `/home/rmdb/RMDB/rmdb/rmdb` 里用分支、Stash 和补丁做隔离回归。这里把平时最常用的一组 Git 指令按场景整理在一起，方便随时速查。

## 1. 日常状态检查与提交

先进入项目目录 `cd /home/rmdb/RMDB/rmdb/rmdb`：

| 场景 | 常用命令 |
| --- | --- |
| 查看当前工作区状态 | `git status` |
| 查看未暂存或已暂存的修改 | `git diff` / `git diff --staged` |
| 查看最近 10 次提交 | `git log --oneline -10` |
| 查看某次提交的详细改动 | `git show <commit>` |
| 暂存指定文件 | `git add -- <文件路径>` |
| 交互式按代码片段暂存 | `git add -p` |
| 取消暂存 | `git restore --staged -- <文件路径>` |
| 提交已暂存的修改 | `git commit -m "说明"` |
| 将暂存改动追加到上一次提交（不改说明） | `git commit --amend --no-edit` |
| 丢弃指定文件的未暂存修改 | `git restore -- <文件路径>` |

## 2. 分支管理、合并与冲突处理

| 场景 | 常用命令 |
| --- | --- |
| 查看本地及远程所有分支 | `git branch -a` |
| 创建并切换到新分支 | `git switch -c <分支名>` |
| 切回主分支 | `git switch main` |
| 删除已合并的本地分支 | `git branch -d <分支名>` |
| 合并指定分支到当前分支 | `git merge <分支名>` |
| 将当前分支变基到目标分支 | `git rebase main` |
| 单独挑出某次提交应用到当前分支 | `git cherry-pick <commit>` |
| 解决冲突后继续合并 / 变基 | `git merge --continue` / `git rebase --continue` |
| 放弃当前合并 / 变基并恢复原状 | `git merge --abort` / `git rebase --abort` |

## 3. 临时暂存（Stash）与清理未跟踪文件

| 场景 | 常用命令 |
| --- | --- |
| 临时保存当前工作区改动 | `git stash push -m "备注"` |
| 查看暂存列表 | `git stash list` |
| 恢复最近一次暂存并移除记录 | `git stash pop` |
| 删除指定的暂存记录 | `git stash drop stash@{0}` |
| 预览将被删除的未跟踪文件（安全检查） | `git clean -nd` |
| 删除未跟踪的文件和目录 | `git clean -fd` |

## 4. 撤销修改、历史排查与回到初始基线

| 场景 | 常用命令 |
| --- | --- |
| 查看图形化提交历史 | `git log --graph --oneline --all -20` |
| 逐行查看文件某行是谁何时改的 | `git blame <文件路径>` |
| 查看 HEAD 操作历史（找回误回退的提交） | `git reflog` |
| 撤销上一次提交但保留改动在暂存区 | `git reset --soft HEAD~1` |
| 彻底回退到上一次提交（丢弃改动） | `git reset --hard HEAD~1` |
| 生成反向提交来撤销某次历史提交 | `git revert <commit>` |

### 回到初始提交基线

做完一轮实验想彻底回到干净的初始版本重跑验证，可以直接用下面这条命令重置对应目录（注意会丢弃指定范围内已暂存和未暂存的修改）：

```bash
git restore --source=a5d92fa --staged --worktree -- src rmdb_client deps CMakeLists.txt
```

## 5. 远程仓库同步与标签

| 场景 | 常用命令 |
| --- | --- |
| 查看远程仓库地址 | `git remote -v` |
| 仅拉取远端更新（不自动合并） | `git fetch origin` |
| 以变基方式同步远端主分支 | `git pull --rebase origin main` |
| 推送本地分支并建立追踪 | `git push -u origin <分支名>` |
| 给当前提交打附注标签 | `git tag -a v1.0 -m "说明"` |

## 6. 补丁（Patch）生成、预检与隔离复测

```bash
# 将当前未提交改动导出为补丁文件
git diff > feature.patch

# 应用前先做兼容性预检（不实际修改文件）
git apply --check feature.patch
```

我把各个特性的改动分别导出到了本地 `~/rmdb-tex-patches/patches/` 下，便于每次只合入一个特性做独立回归。在 `~/RMDB/rmdb/rmdb` 中执行，把示例里的 `38` 换成对应的功能编号即可（见[功能开发笔记目录](../index.md)），每次建议只应用一个补丁：

```bash
# 应用单个特性改动
git apply ~/rmdb-tex-patches/patches/38.patch

# 回归测完后回滚还原
git apply -R ~/rmdb-tex-patches/patches/38.patch
```

---

> [← 返回手记首页](../index.md) | [目录](../README.md) | [← 上一篇：78 静态检查点](./78_静态检查点.md)
