# Linux cgroup：管理进程的资源使用

cgroup（Control Group）是 Linux 内核提供的进程分组与资源管理机制。它可以统计一组进程的资源使用，并通过控制器限制或分配 CPU、内存、进程数等资源。容器通常用 [namespace](namespace.md) 隔离资源视图，用 cgroup 管理资源用量。

## 从一棵实际的 cgroup 树看起

在使用 systemd 的机器上，`systemd-cgls --no-pager` 可以显示 cgroup 层级及其中的进程。下面保留了一次输出中有代表性的分支，省略了部分系统服务和过长的命令参数：

```text
CGroup /:
-.slice
├─user.slice
│ └─user-1000.slice
│   ├─user@1000.service
│   │ └─init.scope
│   │   ├─1244 /usr/lib/systemd/systemd --user
│   │   └─1246 (sd-pam)
│   ├─session-6.scope
│   │ ├─ 8667 sshd-session: lab [priv]
│   │ ├─ 8883 sshd-session: lab@pts/2
│   │ ├─ 8884 -bash
│   │ └─18991 systemd-cgls --no-pager
│   └─session-3.scope
│     ├─ 1238 sshd-session: lab [priv]
│     ├─ 1317 sshd-session: lab@pts/0
│     ├─ 1318 -bash
│     ├─ 1477 -bash
│     ├─18455 sudo bash 02-cgroup/tbox run ...
│     └─18457 sudo bash 02-cgroup/tbox run ...
├─init.scope
│ └─1 /usr/lib/systemd/systemd --switched-root --system ...
└─system.slice
  ├─run-p18458-i18458.scope
  │ ├─18458 unshare --mount --uts --ipc --net --pid --fork ...
  │ └─18464 /bin/bash
  ├─ssh.service
  │ └─810 sshd: /usr/sbin/sshd -D [listener] ...
  ├─cron.service
  │ └─917 /usr/sbin/cron -f -P
  └─systemd-logind.service
    └─779 /usr/lib/systemd/systemd-logind
```

**如何读这棵树：** `CGroup /` 是正在显示的 cgroup 层级的根；`-.slice` 是 systemd 对根 slice 的表示。缩进表示 cgroup 的包含关系，数字是进程的 PID，数字后的文字是进程命令。树显示的是 **cgroup 归属关系**，不是进程的父子关系；要查看进程的父 PID，可以使用 `ps -o pid,ppid,cmd -p 18455,18457,18458,18464`。`.slice`、`.service` 和 `.scope` 是 systemd unit 的名称类型，后文会详细介绍。

**用户分支：** `user.slice` 下的 `user-1000.slice` 汇总 UID 为 1000 的用户相关任务。`session-3.scope` 和 `session-6.scope` 是该用户的两个登录会话；它们各有 SSH 会话进程和 shell。PID 18991 是在会话 6 中运行的 `systemd-cgls` 命令本身。`user@1000.service` 则承载该用户的 systemd 用户管理器，PID 1244 是 `systemd --user`；它下面的 `init.scope` 是用户管理器自己的组。

**这台机器上哪些东西各有组？** 上图中的每个缩进层级名称都对应树中的一个 cgroup；一个组可以有子组，也可以直接包含多个进程。原始输出还显示以下独立组：

| 类别 | 示例中的 cgroup | 包含或组织的内容 |
| --- | --- | --- |
| 系统管理器 | `/init.scope` | PID 1，系统级 systemd |
| 用户和会话 | `/user.slice/user-1000.slice` 下的 `session-3.scope`、`session-6.scope` | 两个各自包含 SSH 会话进程和 shell 的登录会话 |
| 用户管理器 | `user@1000.service/init.scope` | `systemd --user` 和 `sd-pam`；完整路径位于 `user-1000.slice` 下 |
| 独立运行的任务 | `/system.slice/run-p18458-i18458.scope` | 示例中的 `unshare` 和 bash |
| 系统服务 | `/system.slice` 下各个 `.service` | 每个所显示的服务有各自的组，例如 `ssh.service`、`cron.service`、`dbus.service` 和 `systemd-logind.service` |
| 服务子层级 | `systemd-udevd.service/udev`、`system-getty.slice/getty@tty1.service` | 分别是 udev 服务内的子组，以及 getty 服务所在的 slice 和 service |

原始输出中还有独立的 `systemd-networkd.service`、`polkit.service`、`networkd-dispatcher.service`、`multipathd.service`、`ModemManager.service`、`systemd-journald.service`、`unattended-upgrades.service`、`fwupd.service`、`snapd.service`、`rsyslog.service`、`chrony.service`、`upower.service`、`systemd-resolved.service` 和 `udisks2.service`。例如 `chrony.service` 在这次输出中直接包含三个进程：独立 cgroup 不等于每个进程都有自己的组。这只是观察当时的快照，服务和会话启动或结束后，树会变化。

**系统管理器和系统服务：** 根层的 `init.scope` 包含 PID 1，即系统级 systemd；它与用户管理器下面同名的 `init.scope` 路径不同。`system.slice` 包含系统服务，例如 SSH 监听进程属于 `ssh.service`，而具体 SSH 登录会话被放到相应的 `session-*.scope`。这让服务和会话可以分别统计和管理资源。

根层的 `init.scope` 与 `system.slice` 是根 cgroup `/` 下的**同级分支**：前者容纳系统管理器自身，后者组织系统服务。PID 1 可以管理 `system.slice` 下的服务，但管理关系不等于 cgroup 的父子关系。`system.slice` 的资源约束作用于它的服务子树，不会作用于同级的 `init.scope`；两者仍共同受适用的根层约束。

**示例中的容器启动进程：** 两个 `sudo bash ... tbox run` 进程仍在 `session-3.scope`，而 `unshare` 和 PID 18464 的 bash 在 `system.slice/run-p18458-i18458.scope`。这说明它们在这次观察时属于不同的 cgroup；仅凭树不能确定它们的父子关系或为何进入该 scope。进程通常继承父进程的 cgroup，但管理程序可以将进程放到其他组。这里 `unshare` 的参数涉及 namespace；cgroup 归属和 namespace 是不同的机制。

父组的资源约束会作用于其子树，例如 `user-1000.slice` 的限制也会约束它下面的会话。树本身只显示归属，不能证明某组设置了什么限额；需要进一步读取控制文件。PID、会话编号和具体分支都会随系统运行而变化。

## 核心概念

- **cgroup**：进程所属的资源管理组；子进程通常继承父进程所属的组。
- **层级**：组构成树形结构，子组受到祖先组的限制，不能突破祖先的资源上限。
- **控制器**：针对某类资源的机制，例如 `cpu`、`memory`、`io` 和 `pids`。
- **控制文件**：通过 cgroup 文件系统读取统计或设置限制，例如 `cpu.max` 和 `memory.current`。

cgroup v1 为不同控制器提供独立层级；v2 使用统一层级和一致的接口。本文仅实践 **cgroup v2**。限制不等于预留：例如 CPU 上限为半核，并不保证繁忙时一定能获得半核。

## cgroup 树

cgroup v2 将所有 cgroup 组织成一棵树，如上面的实际例子。通常可以通过 `/sys/fs/cgroup` 查看这棵树；每个目录是一个 cgroup，子目录是它的子组。每个 cgroup 的 `cgroup.procs` 列出直接属于该组的进程，而不是递归列出所有子组的进程。进程创建子进程时，子进程通常继承其所属 cgroup；有权限的管理程序也可以迁移进程。

树形结构让资源管理可以逐层进行：父组的约束作用于整个子树，子组还可以设置自己的约束。例如，父组 `memory.max` 为 1 GiB，两个子组即使各自设置 800 MiB，也要共享父组的 1 GiB 上限。子组之间的权重则用于同级组竞争资源时的相对分配；权重不是固定份额，也不能突破祖先的上限。

控制器需要逐层向下启用。某组的 `cgroup.controllers` 列出可供它向子组启用的控制器，`cgroup.subtree_control` 则记录它实际为子组启用的控制器。例如，父组启用 `memory` 后，子组才会出现相应的内存控制文件；子组若还要继续向自己的子组分配内存资源，也需要在自己的 `cgroup.subtree_control` 中启用它。普通非根域 cgroup 还要遵守内部进程限制：启用域控制器向子组分配资源时，不能同时直接包含进程；根组和线程化子树有特殊规则。

可以用以下命令观察当前系统：

```bash
systemd-cgls                         # 以树形显示 cgroup 和进程
cat /proc/self/cgroup                # 当前进程所在的 cgroup 路径
cat /sys/fs/cgroup/cgroup.controllers
cat /sys/fs/cgroup/cgroup.subtree_control
```

容器中的 cgroup namespace 可能让进程看到相对于其 namespace 根节点的路径，而不是宿主机看到的完整路径。

## systemd 如何组织 cgroup

cgroup 是内核提供的分组和资源管理机制；systemd 是系统中的管理程序，可以利用这个机制组织自己管理的进程。systemd 把管理对象称为 **unit**，并通常为相关 unit 创建对应的 cgroup。这样既可以按服务或用户会话统计资源，也可以针对不同组配置限制，并在管理服务或会话的生命周期时识别其中的进程。

`.slice` 用于组织其他 unit，形成可共同管理资源的层级；`.service` 通常表示由 systemd 启动和管理的服务；`.scope` 则把外部创建的进程组织起来，由 systemd 管理其生命周期。登录会话通常由 systemd 的登录管理组件创建对应的 scope，登录后的 shell 和它启动的普通命令一般继承该组。用户管理器中的服务则可能位于 `user@1000.service` 下，而不在某个登录会话的 scope 中。

不同组并不自动意味着配置了不同的资源上限，也不单独构成安全隔离。systemd 管理的树应优先通过 systemd 的资源控制与委托机制修改。

## 比较进程的 cgroup 路径

例如，在使用 systemd 的宿主机上观察两个进程：

```text
$ cat /proc/18457/cgroup
0::/user.slice/user-1000.slice/session-3.scope
$ cat /proc/1/cgroup
0::/init.scope
```

每行的格式是 `层级 ID:控制器列表:路径`。在 cgroup v2 的统一层级中，前两项固定显示为 `0::`：`0` 是层级 ID，空的控制器列表不表示没有控制器；最后一项是该进程所属的 cgroup 路径。

第一个路径表示 PID 18457 属于一个用户会话：`user.slice` 汇总用户相关的任务，`user-1000.slice` 对应 UID 1000 的用户，`session-3.scope` 是编号为 3 的会话所对应的组。会话编号不是 PID，也不是 UID。第二个路径表示 PID 1 属于 `init.scope`；在 systemd 作为系统管理器的宿主机上，它通常是 systemd 自身所在的组。两者位于不同分支，分别受各自组和祖先组的资源设置约束；仅凭路径不能判断具体限额或用量。

终端提示符里的 `/sys/fs/cgroup/init.scope` 只是当前工作目录，不决定 `cat` 查看哪个进程：`/proc/18457/cgroup` 和 `/proc/1/cgroup` 分别读取指定 PID 的成员信息。通常在宿主机的 cgroup v2 挂载点下，可以查看对应组的 `cgroup.procs` 和控制文件，也可以用 `systemd-cgls` 查看树。PID、会话编号和路径会随环境变化；容器中的 PID 1 或 cgroup namespace 路径也可能有不同含义。

可以在宿主机上进一步观察实际归属：

```bash
ps -p 1,18457 -o pid,ppid,user,comm  # 查看进程身份
systemd-cgls                          # 查看组和进程的树
loginctl session-status 3             # 查看示例会话的信息
systemctl status init.scope           # 查看系统管理器所在的 scope
```

请将示例 PID 和会话编号替换为实际值；进程或会话结束后，相应查询可能不再有结果。

## cgroup 管理哪些东西

cgroup 以进程及其线程组成的组为对象，控制的是整组任务对资源的使用，而不是为每个进程单独设置一份限额。具体可用的控制器取决于内核配置和运行环境：

| 资源或能力 | cgroup v2 的典型管理方式 |
| --- | --- |
| CPU | 限制 CPU 时间配额（`cpu.max`）、设置同级组竞争时的相对权重（`cpu.weight`），并统计使用和限流情况 |
| 内存 | 统计内存用量，设置保护、回收阈值和上限（如 `memory.low`、`memory.high`、`memory.max`），记录内存压力和 OOM 事件；也可控制 swap |
| 块设备 I/O | 按设备限制读写带宽或 IOPS（`io.max`），设置相对权重并统计 I/O |
| 进程和线程数量 | 用 `pids.max` 限制可创建的任务数，防止无限创建进程或线程 |
| CPU 和内存节点 | 用 `cpuset` 限定任务可运行的 CPU 以及可分配内存的 NUMA 节点 |
| HugeTLB 大页 | 用 `hugetlb` 控制和统计显式 HugeTLB 大页的使用 |
| RDMA | 用 `rdma` 限制和统计支持的 RDMA 资源 |
| 杂项资源 | 用 `misc` 控制内核支持的特定有限资源，具体种类取决于系统 |

这些控制器可以组合使用，并受到祖先组限制。例如，父组的内存上限为 1 GiB，即使子组设置更高的上限，也不能让整棵子树突破父组上限。cgroup 也提供统计和事件信息，并不只是设置上限。

cgroup 不是通用的隔离或权限系统：网络命名空间、挂载命名空间等负责隔离视图，文件权限和其他安全机制负责访问控制。网络带宽也没有一个通用的 cgroup v2 `network.max` 文件；通常需要配合其他网络控制机制。

## 用 systemd 工具观察 cgroup

在使用 systemd 的系统中，systemd 通常将服务、会话等组织成 cgroup。下面的工具主要用于观察，不会直接修改限制：

```bash
systemd-cgls                     # 显示 cgroup 层级和组内进程
systemd-cgls /system.slice       # 查看指定子树
systemd-cgtop                    # 动态查看各组的资源使用
```

`systemd-cgls` 适合查进程属于哪个服务或子组；具体路径随系统而异。

`systemd-cgtop` 类似按 cgroup 分组的 `top`，可观察任务数、CPU、内存和 I/O 等列，按 `q` 退出。资源统计是否可见、是否完整取决于相关控制器和 systemd 的计账设置；空白或缺失数据不一定表示用量为零。它展示的是运行时用量，不代表已经配置了资源上限。可用 `systemctl show <服务名> -p ControlGroup` 查找服务对应的 cgroup 路径，再结合控制文件查看配置和统计。

## 查看当前环境

在 Linux 上执行：

```bash
stat -fc %T /sys/fs/cgroup
cat /proc/self/cgroup
cat /sys/fs/cgroup/cgroup.controllers
```

第一条输出 `cgroup2fs` 表示该挂载点使用 v2；`/proc/self/cgroup` 中形如 `0::/some/path` 的行给出当前进程在 v2 层级中的路径。`cgroup.controllers` 列出当前节点可供其子组启用的控制器，具体内容因环境而异。

## 只读示例：查看当前 shell 的已有设置

下面以 cgroup v2 和常见的 `/sys/fs/cgroup` 挂载方式为例，逐条查看当前 shell 所在组的已有设置，不需要创建组或修改配置。在 Linux 的 Bash 中执行：

```bash
stat -fc %T /sys/fs/cgroup
cat /proc/$$/cgroup
```

第一条应输出 `cgroup2fs`。假设第二条输出如下：

```text
0::/user.slice/user-1000.slice/session-2.scope
```

`0::` 后面是当前 shell 的 cgroup 路径。把它接在 `/sys/fs/cgroup` 后面，再逐条查看该目录中的文件。以下路径只是示例，请替换为自己看到的路径：

```bash
cat /sys/fs/cgroup/user.slice/user-1000.slice/session-2.scope/cpu.max
cat /sys/fs/cgroup/user.slice/user-1000.slice/session-2.scope/memory.max
cat /sys/fs/cgroup/user.slice/user-1000.slice/session-2.scope/memory.current
cat /sys/fs/cgroup/user.slice/user-1000.slice/session-2.scope/pids.max
cat /sys/fs/cgroup/user.slice/user-1000.slice/session-2.scope/pids.current
```

假设五条 `cat` 命令依次得到：

```text
max 100000
1073741824
123456789
512
42
```

这些数字分别来自不同文件，需要按命令顺序对应起来：

| 文件 | 示例输出 | 含义 |
| --- | --- | --- |
| `cpu.max` | `max 100000` | 本组没有单独设置 CPU 时间配额上限；周期为 100000 微秒（0.1 秒） |
| `memory.max` | `1073741824` | 本组及其后代的内存硬上限为 1073741824 字节，即 1 GiB |
| `memory.current` | `123456789` | 本组及其后代当前计入 cgroup 的内存约为 117.7 MiB，会随运行变化 |
| `pids.max` | `512` | 本组及其后代最多允许 512 个任务，线程也计入 |
| `pids.current` | `42` | 本组及其后代当前共有 42 个任务，运行时会变化 |

### CPU：如何读 `cpu.max`

`cpu.max` 有两个字段：**配额**和**周期**，单位都是微秒。配额限制的是一个周期内整个组及其后代合计可使用的 CPU 时间，并非每个进程各有一份。`max 100000` 中的 `max` 表示本组没有设置配额上限；`100000` 是 0.1 秒的周期，并不表示只能使用 0.1 秒 CPU。

如果输出是 `50000 100000`，则该组在每 100000 微秒周期内合计最多使用 50000 微秒 CPU 时间，长期平均相当于约半个逻辑 CPU 的算力。实际运行仍受调度、可用 CPU 和祖先组限制等影响。配额是上限，不保证一定能获得这么多 CPU 时间。

### 内存：上限和当前用量

`memory.max` 和 `memory.current` 的单位都是**字节**。`1073741824 ÷ 1024 ÷ 1024 ÷ 1024 = 1 GiB`；`123456789 ÷ 1024 ÷ 1024 ≈ 117.7 MiB`。这里的内存用量是内核计入该 cgroup 的内存，并非单纯把进程的 RSS 相加；它还可能包括文件缓存等。

当用量逼近 `memory.max` 时，内核会尝试回收内存；如果无法回收足够内存，可能触发该 cgroup 内的 OOM 处理。上限不是预留内存，也不表示程序一定能用满它；其他限制或系统可用内存同样会影响结果。

### 任务数：上限和当前数量

`pids.max` 限制的是内核任务数，线程也会计入，因此不能简单理解为最多 512 个应用程序。示例中已有 42 个任务，距离本组设置的上限还有 470；达到有效上限时，创建新进程或线程可能失败。任务数会变化，祖先组也可能先达到自己的上限。

### 查看结果时的注意事项

`memory.max` 或 `pids.max` 输出 `max`，表示本组没有设置对应的本地上限。**本组显示 `max` 不代表没有有效限制**：祖先组仍可能设置更严格的上限，而且祖先组的资源由其整个子树共享。可以用 `systemd-cgls` 查看层级，再读取相应祖先目录中的控制文件。

部分文件可能因为控制器未启用、权限或当前组是根组而不存在。若挂载路径或挂载根经过特殊配置，上面的路径拼接可能不适用，可用 `findmnt /sys/fs/cgroup` 检查挂载信息。容器中看到的路径也可能是 cgroup namespace 内的路径。

## 实践：限制 CPU 并观察统计

以下示例需要 root、可写的 cgroup v2 挂载点以及可用的 `cpu` 控制器。请在专用测试虚拟机运行：它会在根 cgroup 启用 CPU 控制器并创建临时组；某些 systemd 管理的系统、容器或只读挂载环境不允许直接修改。不要在生产环境中直接修改 systemd 管理的层级。

先进入 root shell，检查前提：

```bash
sudo -i
stat -fc %T /sys/fs/cgroup
cat /sys/fs/cgroup/cgroup.controllers
cat /sys/fs/cgroup/cgroup.subtree_control
```

确认第一条输出为 `cgroup2fs`，且 `cgroup.controllers` 包含 `cpu`。下面启用根节点对子组的 CPU 控制，并建立实验组：

```bash
cd /sys/fs/cgroup
echo +cpu > cgroup.subtree_control
mkdir learn-cgroup
cat learn-cgroup/cpu.max
```

若 `mkdir` 提示目录已存在，请先检查它是否属于其他任务，不要继续复用。默认 `cpu.max` 常为 `max 100000`，表示没有 CPU 配额上限。设置限制：

```bash
echo '50000 100000' > learn-cgroup/cpu.max
cat learn-cgroup/cpu.max
```

这表示每 100000 微秒的周期内，该组所有进程合计最多使用 50000 微秒的 CPU 时间，长期平均约为一个逻辑 CPU 的 50%。这是总配额，不是每个进程各 50%。

启动一个持续占用 CPU 的任务，并在其启动实际工作前将自身加入实验组：

```bash
bash -c 'echo "$BASHPID" > /sys/fs/cgroup/learn-cgroup/cgroup.procs; exec yes > /dev/null' &
job=$!
cat learn-cgroup/cgroup.procs
cat learn-cgroup/cpu.stat
```

等待几秒后再次读取 `cpu.stat`；`usage_usec` 会增长，`nr_throttled` 和 `throttled_usec` 在触发配额限制时通常也会增长。调度和系统负载会影响具体数值。

清理实验任务与目录：

```bash
kill "$job"
wait "$job" 2>/dev/null
rmdir /sys/fs/cgroup/learn-cgroup
exit
```

如果删除目录失败，先检查 `learn-cgroup/cgroup.procs` 中是否还有实验进程并停止它们。实验不会自动撤销根节点启用的 CPU 控制器；如果它在实验前未启用且确认没有其他使用者，管理员可另行评估是否执行 `echo -cpu > /sys/fs/cgroup/cgroup.subtree_control`。

## 其他常用控制文件

以下文件是否存在取决于父组是否启用了对应控制器。它们作用于所在 cgroup 及其后代，具体语义请参考内核文档。

| 文件 | 用途 | 示例 |
| --- | --- | --- |
| `cpu.max` | CPU 带宽上限 | `50000 100000`，约半个逻辑 CPU |
| `cpu.weight` | 同级组竞争 CPU 时的相对权重 | `100` 为默认值，不是百分比 |
| `memory.current` | 当前内存用量 | 只读，单位为字节 |
| `memory.max` | 内存硬上限 | `268435456` 表示 256 MiB；无法回收足够内存时可能触发组内 OOM |
| `memory.events` | 内存限制和 OOM 等事件计数 | 查看 `max`、`oom`、`oom_kill` |
| `pids.max` | 进程和线程数量上限 | `100`；达到上限时创建新任务会失败 |
| `io.max` | 指定设备的 I/O 速率上限 | 按设备主次设备号设置读写 BPS 或 IOPS |

控制器先由父组在 `cgroup.subtree_control` 中启用，子组才会出现相应控制文件。非根组启用域控制器时还需遵守不能同时容纳进程并向子组分配资源等规则；在 systemd 系统中，应优先通过 systemd 的资源控制和委托机制管理服务或子树。

## 参考资料

- [Linux 内核：Control Group v2](https://docs.kernel.org/admin-guide/cgroup-v2.html)
- [cgroups(7)](https://man7.org/linux/man-pages/man7/cgroups.7.html)
