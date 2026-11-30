# /proc：查看进程与内核运行状态

`/proc` 通常是挂载在该路径上的 procfs 虚拟文件系统。它由内核提供接口，许多文件的内容在读取时生成，并非磁盘上的普通文件。它用于观察进程、系统状态和部分内核参数；内容会随系统运行而变化。

```bash
findmnt /proc              # 查看挂载信息
ls /proc
cat /proc/uptime           # 运行时间与空闲时间，单位为秒
head /proc/meminfo         # 内存统计
cat /proc/loadavg          # 平均负载等信息
```

## 进程信息

`/proc/<PID>` 对应一个可见进程，进程退出后目录也会消失。`/proc/self` 指向访问它的进程自身；因此在 shell 中执行 `cat /proc/self/status` 时，看到的是 `cat` 的状态，而不是 shell 的状态。

```bash
echo $$                    # 当前 shell 的 PID
cat /proc/$$/status        # 状态、内存等信息
tr '\0' ' ' < /proc/$$/cmdline  # 命令行参数以 NUL 分隔
ls -l /proc/$$/fd          # 打开的文件描述符
readlink /proc/$$/cwd      # 当前工作目录
```

其他常见项目包括 `exe`（可执行文件链接）、`maps`（内存映射）和 `task/`（线程）。部分信息受权限、挂载选项和安全策略限制；进程也可能在查看期间退出。`ps`、`top` 等工具会利用 procfs 获取进程信息。

## 内核参数

`/proc/sys` 暴露部分运行时内核参数，例如：

```bash
cat /proc/sys/kernel/hostname
sysctl kernel.hostname
```

部分参数可通过 `sysctl` 或写入相应文件调整，通常需要权限，并可能影响系统或对应 namespace。运行时修改通常不会自动跨重启保留；持久配置方式取决于发行版，常见方式是使用 `sysctl.d`。修改前应确认参数含义及影响范围。

## 容器中的视图

容器通常也挂载 procfs，但看到的进程受 PID namespace 和挂载配置等影响；其他信息不一定都被容器隔离。容器与宿主机共享内核，因此不要把容器中的 `/proc` 理解为一份独立内核的状态。参见 [namespace 介绍](../namespace-cgroup/namespace.md)和[容器文件系统介绍](../docker/container-filesystem-kernel.md)。

进一步阅读：[Linux 内核 proc 文档](https://docs.kernel.org/filesystems/proc.html)。
