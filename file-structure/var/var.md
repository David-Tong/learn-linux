# Linux /var：系统运行时产生的数据放在哪里

`/var` 中的 var 来自 **variable**，用于保存系统和应用运行过程中会变化的数据，例如日志、软件包状态、缓存、任务队列和服务数据。它与主要存放程序和共享资源的 `/usr`、存放系统配置的 `/etc` 分工不同。不过这只是理解目录的起点：具体路径由发行版、安装的软件和管理员配置决定，并非所有机器都有相同的子目录。

本文以 Ubuntu 等 Linux 系统为例。查看完整目录结构可先阅读 [Linux 文件目录结构详解](../file-structure/linux-file-structure.md)。下面的命令在 Linux 终端运行；部分目录或日志需要 `sudo` 权限。

## 先看一眼 /var

```bash
ls -lah /var
findmnt -T /var
df -h /var
df -i /var
```

`ls` 查看目录，`findmnt` 查看 `/var` 所在的挂载，`df -h` 查看文件系统容量，`df -i` 查看 inode 使用情况。`/var` 可能与根目录在同一文件系统，也可能单独挂载；磁盘空间和 inode 任一耗尽都可能导致写入失败。

| 路径 | 通常存放什么 | 典型例子 |
| --- | --- | --- |
| `/var/log` | 系统和服务日志 | `journal/`、`apt/`、`syslog` |
| `/var/lib` | 应用持久状态和数据 | `dpkg/`、`docker/`、数据库数据 |
| `/var/cache` | 可以重新生成或下载的缓存 | `apt/archives/` |
| `/var/tmp` | 需要比 `/tmp` 保留更久的临时文件 | 程序的临时工作文件 |
| `/var/spool` | 等待处理的队列数据 | 打印任务、邮件队列 |
| `/var/mail` | 本地用户邮箱 | 本地邮件投递文件 |
| `/var/www` | 一些发行版的 Web 站点文件 | `/var/www/html` |
| `/var/backups` | 部分系统工具生成的备份 | 软件包状态备份 |
| `/var/run`、`/var/lock` | 兼容旧路径的运行时数据和锁 | 通常链接到 `/run` 下 |

表中是常见用途，不保证目录存在，也不代表相应服务一定使用默认路径。

## /var/log：日志

日志记录系统和服务的事件，常用于排查启动失败、认证问题或应用错误。常见内容包括 `/var/log/apt/` 下的 APT 日志，以及某些 Ubuntu 配置中的 `/var/log/syslog`、`/var/log/auth.log`。这些文件是否存在取决于日志服务的配置。

```bash
sudo ls -lah /var/log
sudo tail -n 50 /var/log/syslog
sudo journalctl -b -p warning --no-pager
sudo journalctl -u docker -n 100 --no-pager
sudo journalctl --disk-usage
```

`tail` 示例仅在文件存在时适用。`journalctl -b` 查看当前启动周期的 systemd journal，`-p warning` 选择 warning 及更严重的消息，`-u docker` 按服务过滤。systemd journal 可以保存到 `/var/log/journal`，也可以仅保存在 `/run/log/journal` 等易失位置，取决于配置。

日志可能被 `logrotate` 等工具轮转，旧文件常带数字、日期或压缩后缀。不要直接删除正在使用的日志文件来释放空间：进程仍可能持有已删除文件，空间要到文件描述符关闭后才释放。应先确认日志来源、保留策略，再使用相应工具管理；日志还可能包含敏感信息。

## /var/lib：应用状态和持久数据

`/var/lib` 通常保存应用维护的状态，而不是供用户手工编辑的配置。例如：

| 路径 | 常见用途 |
| --- | --- |
| `/var/lib/dpkg/` | Debian/Ubuntu 的软件包数据库和状态 |
| `/var/lib/apt/` | APT 的列表和状态数据 |
| `/var/lib/docker/` | Docker 默认数据根目录，包括卷等数据 |
| `/var/lib/containerd/` | containerd 默认持久数据目录之一 |
| `/var/lib/mysql/`、`/var/lib/postgresql/` | 某些安装中的数据库数据目录 |

这些只是默认或常见路径，配置可以改变它们。特别是较新 Docker 安装可能将镜像内容和容器快照存放在 containerd 的独立目录中；详见 [Docker 在宿主机上的配置与文件](../docker/docker-host-files.md) 和 [containerd 如何与 Docker 一起工作](../docker/containerd.md)。

```bash
sudo ls -lah /var/lib
sudo du -xhd1 /var/lib 2>/dev/null | sort -h
```

`du` 统计目录使用量，`-x` 不跨越文件系统，`-d1` 只展开一层；扫描大型目录可能较慢。**不要把 `/var/lib` 当作缓存批量删除**：其中可能有数据库、容器卷和软件包状态。迁移或备份数据时，先查服务文档并采用一致性备份方法；运行中的数据库直接复制文件不一定能得到可恢复的备份。

## /var/cache：缓存

缓存用于避免重复计算或下载，理论上可以从其他来源重新生成，但重新生成可能消耗时间、带宽或依赖网络。应使用应用自己的清理命令，而不是假设所有目录都能随意删除。

在 Debian/Ubuntu 上，APT 下载的软件包常缓存在 `/var/cache/apt/archives/`：

```bash
sudo du -sh /var/cache/apt/archives
sudo apt-get autoclean
```

`autoclean` 清理已无法下载的软件包缓存；`sudo apt-get clean` 会清除更大范围的已下载包缓存。它们不卸载已经安装的软件，但之后可能需要重新下载包。其他发行版和包管理器的缓存位置、清理命令不同。

## /var/tmp、/tmp 和 /run

`/var/tmp` 用于需要跨重启保留的临时文件；它仍可能由系统的定期清理策略删除，不能作为永久存储。`/tmp` 也用于临时文件，但通常不保证重启后保留；具体保留时间取决于发行版和配置。`/run` 则存放本次启动期间的运行时数据，重启后通常重新创建。

```bash
ls -ld /tmp /var/tmp /run
findmnt -T /var/tmp
```

公共临时目录常带有 sticky bit（权限显示末尾为 `t`），用于限制普通用户删除或改名其他用户的文件。实际权限和清理策略以本机为准；不要假设临时目录中的文件一定可以无影响地立即删除。

## /var/spool 和 /var/mail：队列与邮件

`/var/spool` 保存等待程序处理的任务或数据，例如邮件队列和打印队列。具体子目录取决于安装的服务。`/var/mail` 通常用于本地用户邮箱；它与邮件服务器使用的所有存储路径并不等同。

```bash
sudo ls -lah /var/spool
sudo ls -lah /var/mail
```

队列文件可能正在被服务处理，也可能包含用户数据。要管理队列，应使用对应邮件或打印服务的命令，不要直接删除未知文件。

## /var/www 和 /var/backups

在一些 Debian/Ubuntu 安装中，Web 服务的默认站点目录是 `/var/www/html`。实际站点根目录由 Web 服务配置决定，也可能位于 `/srv` 或其他地方；`/var/www` 可能是应用数据，不能当作临时目录清理。

`/var/backups` 可能包含系统工具自动生成的状态备份，但它不是完整的备份方案。它与原数据可能位于同一块磁盘，也未必包含应用数据；需要根据恢复目标制定独立备份并测试恢复。

## /var/run 和 /var/lock

现代系统通常将 `/var/run` 链接到 `/run`，将 `/var/lock` 链接到 `/run/lock`，以兼容使用旧路径的程序。这里可包含 PID 文件、Unix socket 和锁文件等运行时状态，实际布局以本机为准。

```bash
ls -ld /var/run /var/lock
readlink -f /var/run
ls -l /var/run/docker.sock
```

最后一条仅在该 socket 存在时有输出。Docker socket 是与守护进程通信的端点，不是普通数据文件；能访问它通常意味着对宿主机有很高的控制权限。锁文件也可能正被程序使用，排查时先确认持有者和服务状态。

## 磁盘空间不足时如何排查

先确认是哪个文件系统、哪个目录或 inode 用尽，再确定数据归属：

```bash
df -h /var
df -i /var
sudo du -xhd1 /var 2>/dev/null | sort -h
sudo journalctl --disk-usage
```

`df` 统计整个文件系统；`du` 遍历可见文件，因此二者可能不同，例如文件已被删除但仍被进程打开，或者 `du -x` 跳过了其他挂载。可按需要用 `sudo lsof +L1` 检查已删除但仍打开的文件（需安装 `lsof`）。

找到占用来源后，使用对应工具和服务的清理或归档方式：日志查看轮转策略，APT 使用缓存清理命令，Docker 先用 `docker system df` 检查对象；数据库和业务数据应按备份与保留要求处理。不要对 `/var` 执行批量删除。

## 参考资料

- [Filesystem Hierarchy Standard：/var](https://specifications.freedesktop.org/fhs/latest/varHierarchy.html)
- [Ubuntu 文件系统层级](https://documentation.ubuntu.com/project/how-ubuntu-is-made/concepts/filesystem-hierarchy-standard/)
- [systemd 文件系统层级](https://www.freedesktop.org/software/systemd/man/latest/file-hierarchy.html)
- [systemd journal 日志配置](https://www.freedesktop.org/software/systemd/man/latest/journald.conf.html)
