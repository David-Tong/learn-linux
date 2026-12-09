# Linux NUMA、CPU 与内存拓扑

NUMA（Non-Uniform Memory Access，非一致内存访问）描述的是：不同 CPU 访问不同位置的内存，延迟和带宽可能不同。Linux 仍然提供统一的物理地址空间和总内存视图，但硬件到各块内存的路径并不一定一样。

理解这种差异，有助于分析数据库、虚拟机、容器、DPDK 和 GPU 工作负载的性能。先观察拓扑和实际访问，再决定是否需要绑定 CPU 或调整内存策略。

## 内存条为什么会和 CPU 有关系？

内存条插在主板上，但主板的线路会把 DIMM 插槽连接到内存控制器。现代服务器的内存控制器通常集成在处理器内；在典型双路服务器中，每颗处理器连接一组内存插槽，两颗处理器通过互连访问对方连接的内存：

```text
        CPU 插槽 0                       CPU 插槽 1
    核心 + 内存控制器  <--- 互连 --->  核心 + 内存控制器
           |                                 |
       本地 DIMM                         本地 DIMM
```

假设两侧各有 64 GiB，系统总共可用约 128 GiB。运行在 CPU 0 上的线程访问 CPU 0 附近的内存通常更快；访问 CPU 1 附近的内存需要经过互连，通常延迟更高，也会消耗互连带宽。具体差距取决于机器、负载和访问模式，不能用固定纳秒数代表所有服务器。

这不是说两个进程各自只能使用其中一半：只要权限和资源允许，进程可以访问映射到其地址空间的本地或远端内存。操作系统管理内存分配，但硬件连接决定了访问路径。插槽名称与归属应以具体服务器的主板手册为准。

## Socket、NUMA 节点和 SMP

- **Socket** 是处理器插槽；**core** 是物理核心；Linux 的 **CPU 编号**通常表示一个可调度的逻辑处理器。
- **NUMA 节点**是操作系统看到的一组具有相近内存访问特性的 CPU 和/或内存资源。一个 socket 可以包含多个节点，节点也不保证都有 CPU 或内存。
- 双路服务器常暴露多个 NUMA 节点，但数量取决于硬件、固件配置和操作系统视图。一颗 AMD EPYC 处理器也可能根据型号及 BIOS 的 NPS 等设置暴露多个节点；不能根据“单路”推断一定只有一个节点，也不能假设某型号必然显示八个节点。
- SMP 通常指多个处理器共享内存和操作系统的对称多处理系统；它与 NUMA 不互斥。UMA 指不同处理器访问内存的成本大致一致，更适合与 NUMA 对比。

云虚拟机看到的是虚拟拓扑，可能与宿主机不同；容器还可能只允许使用宿主机 CPU 和内存节点的一部分。

## 查看 CPU 和 NUMA 拓扑

```bash
lscpu
lscpu -e=CPU,NODE,SOCKET,CORE,ONLINE
numactl --hardware
```

`lscpu` 中的 `Socket(s)`、`Core(s) per socket` 和 `Thread(s) per core` 描述可见的处理器拓扑；`lscpu -e` 将逻辑 CPU 与节点、插槽和核心对应起来。CPU 编号不一定连续，同一核心的逻辑 CPU 也不一定相邻。`numactl --hardware` 显示各节点的 CPU、内存容量及节点距离。距离是固件和内核提供的相对成本信息，不是以纳秒表示的实测延迟。

Debian/Ubuntu 通常可用 `sudo apt install numactl` 安装；RHEL 系可用 `sudo dnf install numactl`。不同发行版软件包可能不同。

也可以直接读取 sysfs：

```bash
cat /sys/devices/system/node/online
cat /sys/devices/system/node/node0/cpulist
cat /sys/devices/system/node/node0/meminfo
```

节点号应以实际机器为准。`free -h` 展示总体内存，不显示完整的节点访问路径。

### 如何查看内存条的位置？

```bash
sudo dmidecode -t memory
```

输出中 `Locator`、`Bank Locator`、容量和速度来自固件的 SMBIOS 信息，可用于识别插槽，但字段可能缺失、命名含糊或不准确，`Bank Locator` 也不保证直接对应 Linux 的 NUMA 节点。要确认某个 DIMM 属于哪个处理器或通道，结合服务器型号的硬件手册和厂商管理工具核对。虚拟机中看到的通常是虚拟或不完整的信息。

## SMT、缓存和 CPU 亲和性

### SMT 和核心

SMT 允许一个物理核心呈现多个逻辑 CPU；Intel 的实现称为 Hyper-Threading。同一核心的线程共享部分硬件资源，两个逻辑 CPU 不等于两个独立物理核心。

```bash
cat /sys/devices/system/cpu/cpu0/topology/thread_siblings_list
```

例如输出 `0,64`，表示这两个逻辑 CPU 是同一核心的兄弟线程。具体编号以机器为准。

### 缓存拓扑

CPU 使用 L1、L2、L3 等缓存减少访问内存的成本；不同型号的缓存容量和共享范围不同。`lscpu` 显示缓存概况；安装 `hwloc` 后可用 `lstopo` 或 `lstopo --of console` 查看核心、缓存、节点和设备的层次。缓存容量的展示方式随工具版本而变化，应结合拓扑查看共享范围。

### CPU affinity

CPU 亲和性限定线程允许运行的逻辑 CPU，不会自动把已有内存迁移到对应节点：

```bash
taskset -p <PID>             # 查询指定线程的允许 CPU 掩码
taskset -c 0-7 ./app        # 启动程序并限制在 CPU 0–7
taskset -apc <PID>           # 查询进程中所有线程
```

Linux 的亲和性按线程设置；实际允许范围还受在线 CPU 和 cpuset/cgroup 等限制。固定绑核可能减少迁移，也可能造成负载不均，应先测量。要同时设置 CPU 与内存策略，可在确认节点存在且可用后尝试：

```bash
numactl --cpunodebind=0 --membind=0 ./app
```

这里 `--membind` 限制从指定节点分配内存；节点空间不足时分配可能失败。根据工作负载也可评估首选节点或交错分配，而不是一律强制绑定。

### CPU isolation 和中断亲和性

内核启动参数 `isolcpus=` 可将指定 CPU 从部分调度负载均衡中隔离，但这不自动消除所有中断、内核线程或其他干扰；现代系统也可使用 cpuset 等机制，具体取决于内核和目标。修改启动参数前应查阅对应内核文档并安排重启与验证。

```bash
cat /proc/interrupts
cat /proc/irq/<IRQ>/smp_affinity_list
```

前者显示中断在各 CPU 上的计数，后者显示指定 IRQ 的允许 CPU 列表。调整网卡中断时还要考虑多队列、应用线程位置和 `irqbalance` 是否会重设亲和性；不要仅凭一条命令假定所有中断都在本地节点。

## 内存位置与大页

```bash
numastat -p <PID>
cat /proc/<PID>/numa_maps
grep -E 'Huge|AnonHugePages' /proc/meminfo
```

`numastat -p` 显示进程内存按 NUMA 节点分布，`numa_maps` 可以进一步查看各映射和策略。**分布本身不等于本地命中率**：例如内存平均分布在两个节点，若线程也主要在各自节点访问各自数据，可能是合理的；反之即使大部分内存位于节点 0，也无法仅凭该输出判断访问它的线程在哪里运行。需要结合线程 CPU 位置、访问模式及合适的性能计数器分析。

Linux 常见的基础页大小是 4 KiB，但取决于架构和配置。大页可以降低页表和 TLB 开销；例如 x86-64 常见 2 MiB 或 1 GiB 大页，具体以系统支持为准。显式 HugeTLB 大页需要配置和预留；透明大页（THP）由内核管理，二者的配置和统计不同。大页不保证所有程序更快，也可能增加内存浪费或导致分配困难。

Linux 默认内存策略通常倾向于在实际发生页面分配的 CPU 附近分配（常称 first touch），但内存策略、cpuset、可用容量及自动 NUMA 平衡等会影响最终位置。初始化线程、工作线程以及页面迁移都可能改变结果。

## CPU 频率与空闲状态

```bash
cpupower frequency-info
cpupower idle-info
```

CPU 频率策略、硬件动态调频和空闲 C-state 都可能影响功耗、吞吐和尾延迟。`cpupower` 可能需要单独安装，信息也取决于驱动与权限。深度空闲状态可能增加唤醒延迟，但关闭它会增加功耗和散热压力，也可能改变睿频表现；应以实际延迟和吞吐测试决定。`/proc/cpuinfo` 中的频率只是特定时刻或驱动报告的值，不能代表完整的频率变化。

## PCIe 和设备的位置

```bash
lspci -tv
cat /sys/class/net/<网卡名>/device/numa_node
cat /sys/class/nvme/<控制器名>/device/numa_node
nvidia-smi topo -m   # 有 NVIDIA GPU 且已安装相关工具时
```

PCIe 树帮助理解 GPU、网卡和 NVMe 经过哪些桥；sysfs 的 `numa_node` 是内核报告的设备节点，`-1` 通常表示未知或没有关联，不是节点 -1。并非所有网卡都有 `device` 路径，例如虚拟接口；具体设备路径也可能不同。GPU 通信、网卡收包及 NVMe I/O 的性能可能受到设备、CPU、内存和中断位置共同影响，不能只看一个节点编号。

## 一套实用的排查顺序

1. 用 `lscpu -e`、`numactl -H` 和 `lstopo` 看 CPU、节点和缓存，确认可用资源。
2. 用 `lspci -tv`、设备的 `numa_node` 和 `/proc/interrupts` 看设备及中断分布。
3. 用 `taskset -apc <PID>`、`numastat -p <PID>`、`numa_maps` 看线程允许的 CPU 和进程内存位置；这些是快照，并不直接证明远端访问。
4. 建立吞吐、延迟、CPU 使用率等基线；针对假设逐项测试 CPU 亲和性、内存策略和中断分布，比较结果并保留回退方式。

参考：[Linux 内核 NUMA 文档](https://docs.kernel.org/mm/numa.html)、[numa(7)](https://man7.org/linux/man-pages/man7/numa.7.html)、[numactl(8)](https://man7.org/linux/man-pages/man8/numactl.8.html)、[cpuset(7)](https://man7.org/linux/man-pages/man7/cpuset.7.html)、[HugeTLB 页面](https://docs.kernel.org/admin-guide/mm/hugetlbpage.html)。
