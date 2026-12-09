# Linux CPU 绑定：taskset、线程亲和性与 cgroup cpuset

CPU 绑定，也叫 CPU 亲和性（CPU affinity），是为线程指定一组允许执行的逻辑 CPU。调度器仍然决定线程何时运行、在允许集合中的哪个 CPU 上运行；绑定不意味着线程一直占用 CPU，也不意味着其他线程不能使用这些 CPU。

常见的两种控制方式是：用 `taskset` 为线程设置亲和性，用 cgroup 的 `cpuset` 控制器为一组任务设置可用 CPU 范围。它们可以同时使用，但 `taskset` 本身并不依赖 cgroup。

## 先认识逻辑 CPU

Linux 调度器看到的 CPU 编号通常代表**逻辑 CPU**，不一定对应独立的物理核心。同一个物理核心可能有多个 SMT 硬件线程，它们各有逻辑 CPU 编号，但会共享核心内的一些资源。相邻编号也不一定属于同一个核心。

```bash
lscpu
lscpu -e=CPU,NODE,SOCKET,CORE,ONLINE
cat /sys/devices/system/cpu/online
```

例如，`CPU` 为 2、`CORE` 为 1 表示逻辑 CPU 2 属于核心 1；还要结合 `SOCKET` 判断物理位置。容器或虚拟机看到的拓扑和可用范围可能受宿主机限制。下面的 CPU 编号仅作示例，实际操作前应确认它们在线且允许当前任务使用。

## 用 taskset 设置亲和性

`taskset` 通过 `sched_setaffinity()` 和 `sched_getaffinity()` 操作线程的 CPU 亲和性，不需要通过 cgroup 文件系统。内核仍会同时执行适用的 cpuset 限制。

启动一个只允许运行在逻辑 CPU 2、3 上的命令：

```bash
taskset -c 2,3 ./my-program
```

查看或修改已有任务：

```bash
taskset -pc 1234        # 查看 PID/TID 1234 的亲和性
taskset -pc 2,3 1234    # 设置 PID/TID 1234 的亲和性
taskset -apc 1234       # 查看进程当前所有线程
taskset -apc 2,3 1234   # 设置进程当前所有线程
```

请将 `1234` 替换为实际 PID。Linux 的亲和性是**每线程属性**：不加 `-a` 时，进程 PID 通常指向主线程，不会自动修改其他现有线程。`-a` 会处理执行时能枚举到的线程，但并非针对并发创建或退出线程的原子操作。新线程和子进程通常继承创建者的亲和性；`execve()` 也会保留亲和性，之后有权限的程序可以重新设置。

`taskset` 也接受十六进制位掩码，最低位对应 CPU 0。例如 `0xC` 的二进制为 `1100`，表示 CPU 2、3：

```bash
taskset 0xC ./my-program
```

CPU 列表形式通常更容易阅读。调整其他用户的线程一般需要适当权限，例如目标用户命名空间中的 `CAP_SYS_NICE`；某些内核线程的亲和性不能这样修改。

## 查看设置和实际运行位置

```bash
taskset -apc 1234
ps -L -p 1234 -o pid,tid,psr,comm
cat /proc/1234/status | grep Cpus_allowed_list
cat /proc/1234/task/1234/status | grep Cpus_allowed_list
```

`Cpus_allowed_list` 显示对应线程当前允许的 CPU 集合；检查其他线程时，将第二个 `1234` 换成其 TID。`ps` 的 `PSR` 是采样时最近运行所在的 CPU，不代表完整的允许集合，也不保证线程此刻正在运行。要确认所有线程，应逐一检查其 TID。

## cgroup cpuset：限制一组任务

cgroup 将任务组织成层级，并通过控制器管理资源。`cpuset` 控制器限制组内任务可使用的 CPU 和 NUMA 内存节点；它与控制 CPU 时间配额和权重的 `cpu` 控制器是不同的控制器。

在 cgroup v2 中，常见文件包括：

| 文件 | 作用 |
| --- | --- |
| `cpuset.cpus` | 请求分配给该 cgroup 的逻辑 CPU 列表 |
| `cpuset.cpus.effective` | 父级实际授予且当前可用的 CPU 列表 |
| `cpuset.mems` | 请求使用的 NUMA 内存节点列表 |
| `cpuset.mems.effective` | 实际可用的 NUMA 内存节点列表 |
| `cgroup.procs` | 组内进程；写入 PID 可迁移进程 |

`cpuset.cpus` 的请求值不一定等于实际可用值：父级限制、CPU 上下线等都会影响结果。空的请求值通常继承祖先的设置；排查时应以 `cpuset.cpus.effective` 为准。cgroup v1 使用不同的层级和接口，应查阅对应文档。

例如，在普通 cgroup v2 布局中查看进程所属组：

```bash
cat /proc/1234/cgroup
findmnt -t cgroup2
```

若输出包含 `0::/example`，且 cgroup2 挂载点为 `/sys/fs/cgroup`，可查看：

```bash
cat /sys/fs/cgroup/example/cpuset.cpus
cat /sys/fs/cgroup/example/cpuset.cpus.effective
cat /sys/fs/cgroup/example/cpuset.mems.effective
```

实际路径受挂载点、cgroup 命名空间和容器视图影响。控制器需要在层级中启用；systemd 或容器运行时管理的层级应优先通过其管理接口配置，避免直接修改其管理的目录。

## 两者如何共同生效

在设置时，线程可用范围受请求的亲和性、系统实际可用 CPU 和所属 cpuset 的限制。可以用交集理解：

```text
请求的亲和性：   2,3,4
cpuset 有效范围：0,1,2,3
实际可用：       2,3
```

超出允许范围的部分会被过滤；如果请求中没有任何可用且被 cpuset 允许的 CPU，`sched_setaffinity()` 返回 `EINVAL`。例如 cpuset 只允许 `0-3`，单独请求 CPU 4 就会失败。设置后应重新读取实际掩码；之后 cpuset 或在线 CPU 发生变化，也应重新检查，不能把最初的交集视为永久不变。

| 维度 | taskset / 线程亲和性 | cgroup cpuset |
| --- | --- | --- |
| 作用对象 | 单个线程；`taskset -a` 可处理进程当前所有线程 | cgroup 层级中的任务 |
| 设置方式 | 调度亲和性系统调用 | cgroup 控制器接口 |
| 后续调整 | 有权限的调用者可以重新设置，但仍受 cpuset 等限制 | 受父级约束；修改或迁出需要相应权限 |
| 内存节点 | 不设置内存节点策略 | 可限制允许的 NUMA 内存节点 |

亲和性是内核执行的调度约束，称其为“软限制”容易让人误以为调度器可以随意忽略它。区别在于：有权限的任务可重新设置自己的亲和性，但不能仅通过该操作突破其当前 cpuset 的范围；有足够 cgroup 管理权限者则可能修改配置或迁移任务。

## 绑定、隔离与 NUMA

将程序绑定到 CPU 2、3，只限制它能在哪里运行，不会阻止其他任务、中断或内核工作使用这些 CPU。普通 cpuset 也不自动保证独占。若要减少干扰，需要结合工作负载、SMT 同级线程、中断及内核工作等进行整体配置；cgroup v2 的 cpuset 分区支持特定的独占与隔离配置，具体条件见内核文档。即便如此，也应测量系统中剩余干扰。

CPU 绑定也不会自动把内存迁移到本地 NUMA 节点。可以先用 `lscpu -e` 和 `numactl --hardware` 查看拓扑，再按需使用 `numactl` 设置 CPU 与内存策略：

```bash
numactl --cpunodebind=0 --membind=0 ./my-program
```

该示例要求节点 0 存在且在当前限制内；严格的 `--membind` 在目标节点内存不足时可能导致分配失败。设置策略也不意味着已有内存页一定自动迁移。更多背景见 [Linux NUMA、CPU 与内存拓扑](../server/linux-numa-cpu-memory.md)。

## 什么时候值得绑定？

绑定可能减少线程迁移和缓存失效，也可能改善 NUMA 局部性；但调度器本来就会尽量保持自然亲和性。绑定范围过窄可能造成负载不均、排队增加或浪费空闲 CPU，SMT 同级线程之间也可能互相竞争。

实践时先记录吞吐量、延迟分位数、CPU 利用率和线程迁移等基线，再按拓扑选择 CPU，比较绑定前后的同等负载表现。对多线程程序还要确认每个线程的实际掩码，并考虑容器的 CPU 配额、cpuset 和内存策略。只有测量结果证明有收益时，才适合保留绑定配置。

## 参考资料

- [sched_setaffinity(2)：线程 CPU 亲和性系统调用](https://man7.org/linux/man-pages/man2/sched_setaffinity.2.html)
- [taskset(1)：命令与选项](https://man7.org/linux/man-pages/man1/taskset.1.html)
- [Linux 内核文档：cgroup v2 与 cpuset](https://docs.kernel.org/admin-guide/cgroup-v2.html)
