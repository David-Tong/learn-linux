# 现代服务器拓扑：缓存、Chiplet、PCIe、GPU 与 CXL

NUMA 是理解服务器性能的起点：CPU 到不同内存节点的访问成本可能不同。程序还受到缓存共享、芯片内部互连、PCIe 设备位置和 GPU 链路影响，这些因素相互作用，不能仅凭 CPU 利用率判断瓶颈。基础概念见 [Linux NUMA、CPU 与内存拓扑](linux-numa-cpu-memory.md)。

## 缓存拓扑

CPU 访问数据可能命中 L1、L2、L3 缓存，或需要从其他核心的缓存、内存等位置获取数据。具体包含关系、共享范围和数据路径因处理器而异，并非所有访问都简单依次经过每一层。

共享某级缓存的线程可能更容易复用数据，也可能争抢容量；不共享时，数据交换可能需要经过芯片互连和一致性机制。不能给同 L3、跨 L3、跨 NUMA 和内存访问套用固定的纳秒数字；数据是否命中、读写方式及负载都会改变结果。

```bash
lscpu -e=CPU,NODE,SOCKET,CORE
lstopo --of console
cat /sys/devices/system/cpu/cpu0/cache/index3/shared_cpu_list
```

`lstopo` 由 hwloc 提供；`index3` 不保证在所有机器上都是 L3，应同时读取目录中的 `level` 和 `type` 确认。逻辑 CPU 编号相邻不代表共享缓存。

## Chiplet、CCD 和 CCX

Chiplet 是将处理器功能分布到多个芯片裸片的设计。AMD EPYC 9654 有 96 核、12 个计算芯片裸片（CCD）以及 I/O Die；CCD 通过 Infinity Fabric 与 I/O Die 相连。其他型号和代际的布局可能不同。[AMD EPYC 9004 调优指南](https://www.amd.com/content/dam/amd/en/documents/epyc-technical-docs/tuning-guides/58017-amd-epyc-9004-tg-data-plane-dpdk.pdf)

CCX 指核心复合体，CCD 和 CCX 的对应关系随架构代际变化，不能认为每个 CCD 都包含两个 CCX。跨缓存域或跨 CCD 的通信可能改变延迟与带宽，但不能只根据 Linux CPU 编号推断 CCD 位置。结合 `lstopo`、缓存共享列表和厂商资料，再用实际负载测量。

## NUMA 节点与更细粒度的拓扑

NUMA 节点和 socket 并非一一对应。某些 EPYC 平台通过 BIOS 的 NPS（每 socket 的 NUMA 节点数）设置改变操作系统看到的划分；具体支持哪些值取决于处理器和服务器。Intel 的 Sub-NUMA Clustering 是另一种平台功能，不能与 AMD NPS 当作同一个功能。

例如双路机器在每个 socket 暴露四个节点时，系统可能看到八个节点。一个节点内部仍可能包含多个缓存域或 CCD；这不意味着 Linux 一定暴露了嵌套 NUMA 节点。用 `numactl -H` 看节点和距离，用缓存拓扑看更细粒度的共享关系。

## PCIe、GPU 和网卡

设备可能挂在不同 PCIe 根节点或 socket 附近。若应用线程、内存、网卡和 GPU 位置不匹配，数据路径可能经过跨 socket 互连，增加延迟或带宽压力；实际路径取决于平台、驱动和传输方式，不能假定每次 GPU 与网卡通信都会经过 CPU 或跨 socket。

```bash
lspci -tv
cat /sys/class/net/<网卡名>/device/numa_node
nvidia-smi topo -m
nvidia-smi topo -p2p r
```

虚拟网卡可能没有设备路径，`numa_node` 为 `-1` 表示未知或无关联。`nvidia-smi` 适用于支持的 NVIDIA GPU 和驱动。拓扑矩阵显示 PCIe 和 NVLink 等连接关系，但不直接测量吞吐；P2P 是否可用还受硬件、驱动、IOMMU 和 ACS 等影响。[NVIDIA 拓扑文档](https://docs.nvidia.com/datacenter/dcgm/latest/learn/core-services/topology-and-links.html)、[NCCL GPU 排查](https://docs.nvidia.com/deeplearning/nccl/user-guide/docs/troubleshooting/gpu_troubleshooting.html)

多 GPU 之间可能通过不同数量的 NVLink、PCIe 桥或跨 socket 路径通信。GPU 显存位置、设备到 CPU 的亲和性和 GPU 间链路是相关但不同的问题；GPU NUMA 不是所有平台上统一的单一机制。

## CXL 与内存分层

CXL（Compute Express Link）是一组基于 PCIe 物理接口的互连协议，支持设备与主机之间的不同类型通信，并为支持的设备提供一致性和内存访问能力。实际功能取决于协议版本、设备类型、固件和操作系统，不意味着所有 CPU、GPU 和设备内存自动成为统一共享池。

CXL 内存可以扩展系统内存容量；在支持的平台上，Linux 可将其作为普通内存页或 DAX 设备暴露。它与 NUMA 可以一起工作，CXL 内存可能表现为 NUMA 节点，而不是取代 NUMA。[Linux CXL 文档](https://docs.kernel.org/driver-api/cxl/linux/overview.html)

内存分层可以组织不同性能的资源，例如本地 DRAM 与某些 CXL 内存。实际性能取决于设备，不能保证 CXL 总比所有 DRAM 慢。Linux 在条件和配置满足时可以进行页面降级或迁移，但不是所有数据都会自动移动。SSD 主要是块存储；swap 可把页面换出到存储，不能简单将 SSD 视为与 CPU 缓存、DRAM 相同的内存层。[Linux 内核回收文档](https://docs.kernel.org/driver-api/cxl/allocation/reclaim.html)

## 缓存一致性域

当多个计算单元缓存同一份数据时，一致性机制协调对该数据的观察和更新。支持哪些设备、地址范围及操作，由处理器、互连、设备和驱动共同决定。即使硬件提供缓存一致性，程序仍需要锁、原子操作和正确的内存顺序；这不意味着 CPU 可以直接一致地访问所有 GPU 显存。

## 结合拓扑与测量排查

双路服务器中，网卡位于节点 1 而处理线程主要运行在节点 0，可能引入跨节点流量；但 CPU 使用率只有 30% 或吞吐不足并不能证明这一点，协议栈、单核瓶颈、中断、内存带宽和设备配置也可能是原因。

1. 用 `lscpu -e`、`numactl -H`、`lstopo` 了解 CPU、节点和缓存。
2. 用 `lspci -tv`、设备 `numa_node`、`nvidia-smi topo -m` 查看设备路径。
3. 用 `taskset -apc <PID>`、`numastat -p <PID>` 和 `/proc/interrupts` 检查线程允许的 CPU、内存分布及中断计数。内存分布本身不等于远程访问比例。
4. 测量吞吐、尾延迟、带宽和相关硬件计数器；一次改变一项，例如线程位置或内存策略，再对照基线和回退结果。
