# 从当前 Bash 认识进程的 /proc 目录

Linux 的 `/proc` 是内核提供的虚拟文件系统；`/proc/<pid>/` 把进程和线程的一部分运行状态呈现为文件。读取这些文件时，内核根据当时的状态生成内容，值可能随时变化，并不是磁盘上的固定快照。本文用当前 Bash 的 PID 探索这些入口。

## 找到当前 Bash

在交互式 Bash 中执行：

```bash
echo "当前 Bash 的 PID: $$"
cd /proc/$$
pwd
```

`$$` 在这里由 Bash 展开为 shell 自己的 PID；例如得到 `/proc/1670`。以下命令中的 `$$` 都指运行命令的这个 Bash，不要把示例中的 `1670` 当作固定值。Bash 在括号形式的子 shell 中的 `$$` 仍可能是父 shell 的 PID；需要实际执行环境的 PID 时可查看 `$BASHPID`。另外，`/proc/self` 指**访问该路径的进程自己**：`cat /proc/self/status` 看到的是 `cat`，不是父 Bash。

在 Bash 中执行外部的 `cat` 时，通常会启动子进程并等待其结束。因此你从外部命令读取 Bash 状态时，经常会看到 Bash 正在等待；具体状态取决于采样时刻和 shell 的执行方式。

## status：可读的进程状态

```bash
cat /proc/$$/status
```

它按名称展示多种信息，常见字段如下：

| 字段 | 含义 |
| --- | --- |
| `Name` | 任务名，长度有限，不等同完整命令行 |
| `State` | 当前状态，例如 `R` 运行或可运行、`S` 可中断睡眠、`D` 不可中断睡眠、`Z` 僵尸 |
| `Tgid`、`Pid`、`PPid` | 线程组 ID、任务 ID 和父进程 ID；对单线程 Bash，前两者通常相同 |
| `Uid`、`Gid` | 实际、有效、保存和文件系统 UID/GID |
| `Threads` | 线程组中的线程数量 |
| `VmSize`、`VmRSS` | 虚拟地址空间大小、常驻内存的近似值；不等于实际独占物理内存 |
| `voluntary_ctxt_switches`、`nonvoluntary_ctxt_switches` | 主动和被动上下文切换累计次数 |

`State: S` 并不意味着故障：交互式 shell 等待输入或等待子进程时都可能处于睡眠。不同字段的可见性和精度依内核而异；用两次读取的差值才能观察一段时间内的计数变化。

## stat：按位置排列的状态

```bash
cat /proc/$$/stat
getconf CLK_TCK
getconf PAGESIZE
```

`stat` 将多个字段放在一行，更适合程序读取。以问题中提供的输出为例，前几个字段是：

```text
1670 (bash) S 1669 1670 1670 34816 8461 ...
```

| 序号 | 名称 | 示例值 | 含义 |
| --- | --- | --- | --- |
| 1 | `pid` | `1670` | 进程 ID |
| 2 | `comm` | `(bash)` | 括号包围的任务名，可包含空格 |
| 3 | `state` | `S` | 可中断睡眠 |
| 4 | `ppid` | `1669` | 父进程 ID |
| 5 | `pgrp` | `1670` | 进程组 ID |
| 6 | `session` | `1670` | 会话 ID |
| 7 | `tty_nr` | `34816` | 控制终端的设备编号编码，并非直接的文件描述符 |
| 8 | `tpgid` | `8461` | 控制终端前台进程组 ID；这里不是 Bash 的进程组，可能是正在运行的前台命令 |
| 10、12 | `minflt`、`majflt` | `9033`、`0` | 自身累计次缺页、主缺页；主缺页涉及加载页面，不能简单把所有缺页都视为磁盘读取 |
| 14、15 | `utime`、`stime` | `2`、`9` | 自身用户态和内核态 CPU 时间，单位为 clock ticks |
| 16、17 | `cutime`、`cstime` | `42`、`23` | 已等待子进程累计的用户态、内核态 CPU 时间，单位为 clock ticks |
| 20 | `num_threads` | `1` | 线程数 |
| 22 | `starttime` | `10621` | 自系统启动以来到进程启动的时间，单位为 clock ticks |
| 23 | `vsize` | `9191424` | 虚拟内存大小，单位字节 |
| 24 | `rss` | `1513` | 常驻内存大小，单位为页，近似值 |

用 `getconf CLK_TCK` 获取每秒 tick 数，用 `getconf PAGESIZE` 获取每页字节数。例如页大小为 4096 时，示例的 RSS 约为 `1513 × 4096 = 6197248` 字节（约 5.91 MiB）；实际应使用目标机器的页大小。字段 11、13 分别是已等待子进程的次缺页和主缺页，不能与自身统计混淆。`utime` 和 `stime` 是累计 CPU 时间，不能单独等同 CPU 使用率；计算使用率需要对时间窗口内的增量进行比较。

不要用简单的 `awk '{print $N}'` 把它当成可靠的通用解析器：第二字段 `comm` 可以包含空格或括号，会影响按空格切分的位置。编写工具时应按该文件格式专门解析；完整字段及访问限制见 [`proc_pid_stat(5)`](https://man7.org/linux/man-pages/man5/proc_pid_stat.5.html)。

## stack：线程此刻的内核调用栈

```bash
cat /proc/$$/stack
# 如果被拒绝，并且你有权限对本机进行诊断：
sudo cat /proc/$$/stack
```

`$$` 在调用 `sudo` 前由当前 Bash 展开，所以读取的仍是 Bash 的 stack，而非 sudo 或 cat 的 stack。问题中的结果是：

```text
[<0>] do_wait+0x5d/0x150
[<0>] kernel_wait4+0xbc/0x170
[<0>] __do_sys_wait4+0xb2/0xc0
[<0>] __x64_sys_wait4+0x1c/0x30
[<0>] x64_sys_call+0x1c7c/0x2390
[<0>] do_syscall_64+0x105/0x580
[<0>] entry_SYSCALL_64_after_hwframe+0x76/0x7e
```

这是一份**内核栈**，不是 Bash 用户空间的函数调用栈。通常从下往上看：Bash 从用户态进入系统调用，经过 x86-64 的 `wait4` 路径，最后在 `do_wait` 等待子进程的状态变化。这与 Bash 启动前台 `sudo cat` 并等待它完成的场景吻合，但仅凭栈本身不能证明等待的是哪个子进程。`+0x5d/0x150` 表示函数内偏移和函数大小；符号和具体栈帧随内核版本、架构及采样时机变化。`[<0>]` 表示这里的地址没有暴露出有效的内核地址，不能据此认为函数地址真的为零。

普通用户即使能读 `status`，读取 `stack` 仍可能得到 `Permission denied`：该文件受 ptrace 访问检查和内核安全策略约束，还可能受 capability、LSM 和容器配置影响。`sudo` 在示例中成功不保证所有环境都成功；文件本身也依赖内核启用 `CONFIG_STACKTRACE`。不要为排查而盲目关闭全局安全限制。参见 [`proc_pid_stack(5)`](https://man7.org/linux/man-pages/man5/proc_pid_stack.5.html)。

## 其他常用入口

```bash
tr '\0' ' ' < /proc/$$/cmdline; echo  # 启动参数以 NUL 分隔
readlink /proc/$$/exe                  # 可执行文件
readlink /proc/$$/cwd                  # 当前工作目录
ls -l /proc/$$/fd                      # 已打开的文件描述符
cat /proc/$$/maps                      # 虚拟内存映射
cat /proc/$$/wchan                     # 等待的内核位置，可能受限或显示 0
ls /proc/$$/task                       # 线程 ID 列表
```

`cmdline` 是进程当前暴露的参数区域，可能被程序更改，不一定是可靠的原始启动记录。`fd` 可以指向文件、终端、管道或 socket；读取命令本身也可能影响被观察 shell 的文件描述符。`maps` 展示地址范围、权限和映射对象，不等于每个区域都实际占用物理内存。多线程程序可查看 `/proc/<pid>/task/<tid>/status` 和 `stack`，分别观察线程状态与内核栈。

这些文件不是同一时刻的原子快照，进程退出后目录会消失，PID 也可能被复用。权限、PID 命名空间和 procfs 挂载选项会影响可见内容；环境变量等条目可能包含敏感数据，应谨慎查看与分享。

## 参考资料

- [Linux 内核 proc 文件系统文档](https://docs.kernel.org/filesystems/proc.html)
- [`proc_pid_status(5)`](https://man7.org/linux/man-pages/man5/proc_pid_status.5.html)、[`proc_pid_stat(5)`](https://man7.org/linux/man-pages/man5/proc_pid_stat.5.html)、[`proc_pid_stack(5)`](https://man7.org/linux/man-pages/man5/proc_pid_stack.5.html)
