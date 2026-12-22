# cgroup 挂载与进程限额

下面是一台机器的挂载快照。它同时使用 cgroup v1 和 v2，称为 **hybrid（混合）模式**：

```text
tmpfs on /sys/fs/cgroup type tmpfs (ro,nosuid,nodev,noexec,mode=755)
cgroup on /sys/fs/cgroup/unified type cgroup2 (rw,nosuid,nodev,noexec,relatime)
cgroup on /sys/fs/cgroup/systemd type cgroup (rw,nosuid,nodev,noexec,relatime,xattr,name=systemd)
cgroup on /sys/fs/cgroup/net_cls,net_prio type cgroup (rw,nosuid,nodev,noexec,relatime,net_cls,net_prio)
cgroup on /sys/fs/cgroup/cpuset type cgroup (rw,nosuid,nodev,noexec,relatime,cpuset)
cgroup on /sys/fs/cgroup/devices type cgroup (rw,nosuid,nodev,noexec,relatime,devices)
cgroup on /sys/fs/cgroup/blkio type cgroup (rw,nosuid,nodev,noexec,relatime,blkio)
cgroup on /sys/fs/cgroup/freezer type cgroup (rw,nosuid,nodev,noexec,relatime,freezer)
cgroup on /sys/fs/cgroup/rdma type cgroup (rw,nosuid,nodev,noexec,relatime,rdma)
cgroup on /sys/fs/cgroup/pids type cgroup (rw,nosuid,nodev,noexec,relatime,pids)
cgroup on /sys/fs/cgroup/cpu,cpuacct type cgroup (rw,nosuid,nodev,noexec,relatime,cpu,cpuacct)
cgroup on /sys/fs/cgroup/memory type cgroup (rw,nosuid,nodev,noexec,relatime,memory)
cgroup on /sys/fs/cgroup/hugetlb type cgroup (rw,nosuid,nodev,noexec,relatime,hugetlb)
cgroup on /sys/fs/cgroup/perf_event type cgroup (rw,nosuid,nodev,noexec,relatime,perf_event)
none on /run/calico/cgroup type cgroup2 (rw,relatime)
```

## 怎么读挂载信息

每行格式是 `来源 on 挂载点 type 文件系统类型 (选项)`。对 cgroup 来说，来源字段 `cgroup` 或 `none` 只是挂载时提供的名称，并不表示磁盘设备。`type cgroup` 是 v1，`type cgroup2` 是 v2。`rw`/`ro` 是该挂载的读写属性；`nosuid`、`nodev`、`noexec` 是常见的安全挂载选项，`relatime` 控制访问时间更新。

`/sys/fs/cgroup` 本身是只读 tmpfs，主要提供下面各挂载点的目录。它是 `ro` 不意味着其下单独挂载的 cgroup 文件系统也是只读：这些子挂载显示为 `rw`，不过实际写入仍受文件权限、委托和其他限制约束。

`/sys/fs/cgroup/unified` 是 v2 统一层级的一个挂载点。v2 使用一棵树，通过 `cgroup.controllers` 查看某个节点可供其子组使用的控制器，通过 `cgroup.subtree_control` 启用。**挂载了 cgroup2 不代表所有控制器都在其中可用**：一个控制器不能同时绑定到 v1 层级和 v2 层级；上面的多数控制器已经被 v1 使用。具体以文件内容为准。

`/sys/fs/cgroup/systemd` 是 v1 的命名层级 `name=systemd`，供 systemd 组织和跟踪进程；它不是名为 `systemd` 的资源控制器。其余 `type cgroup` 行是 v1 控制器层级。每个层级有自己的 cgroup 目录树，进程在每个层级中分别有归属。`cpu,cpuacct` 和 `net_cls,net_prio` 是多个控制器共同绑定到同一个 v1 层级，因此共用一棵树；其他行各有自己的层级。目录名只是约定，决定绑定关系的是挂载选项。

| v1 控制器 | 用途 |
| --- | --- |
| `cpu` / `cpuacct` | 调度权重和 CPU 配额 / CPU 使用量统计 |
| `cpuset` | 限制可用 CPU 和内存节点 |
| `memory` | 内存使用量统计与限制 |
| `blkio` | 块设备 I/O 的权重、速率等控制 |
| `pids` | 限制可创建的任务数（包括线程） |
| `devices` | 控制设备访问 |
| `freezer` | 冻结和恢复组中的任务 |
| `net_cls` / `net_prio` | 网络流量分类标记 / 网络接口优先级 |
| `rdma` | RDMA 资源限制 |
| `hugetlb` | HugeTLB 页使用限制 |
| `perf_event` | 按 cgroup 进行性能事件监测 |

`/run/calico/cgroup` 也是 cgroup2 挂载点，路径表明它与 Calico 有关，但仅凭这一行无法判断其具体用途、挂载根或与 `/sys/fs/cgroup/unified` 的目录对应关系。多个 cgroup2 挂载可以暴露同一统一层级；应查看 mountinfo 的 root 字段和运行时配置，不能将它们简单视为独立的控制器树。

这些挂载一般由系统启动过程、systemd 或其他管理程序建立；输出本身不能证明具体是谁执行了每次挂载，也不能证明实际使用了哪些命令。理解 v1 挂载形式可参考 `mount -t cgroup -o cpu,cpuacct cgroup /some/mountpoint`，v2 可参考 `mount -t cgroup2 none /some/mountpoint`；这些只是语法示意，不要在现有系统上随意重复挂载或改变控制器绑定。

## 查看实际状态

```bash
findmnt -t tmpfs,cgroup,cgroup2
cat /proc/self/cgroup                 # 当前进程在各层级中的路径
cat /sys/fs/cgroup/unified/cgroup.controllers
cat /sys/fs/cgroup/unified/cgroup.subtree_control
cat /proc/self/mountinfo | grep -E 'cgroup|/sys/fs/cgroup'
```

`/proc/<PID>/cgroup` 的 v1 行列出层级 ID、控制器和进程路径；`0::路径` 是 v2 归属。容器的 cgroup namespace 或 mount namespace 可能改变看到的路径和挂载视图。

## 示例：让新进程限制自己的 CPU 使用量

这份快照的 `cpu` 在 v1 层级，下面使用 v1 的 CPU quota。以 root 在实验机运行；systemd 管理的生产系统应优先通过 systemd unit 的资源配置管理，避免与管理器竞争。需要 CPU 控制器启用、挂载点可写，父组也可能已有更严格的限制。

```bash
# 在 v1 CPU 层级创建实验组
sudo mkdir /sys/fs/cgroup/cpu,cpuacct/demo-limit

# 每 100000 微秒周期最多运行 50000 微秒，约为半个 CPU 的总算力
printf '100000\n' | sudo tee /sys/fs/cgroup/cpu,cpuacct/demo-limit/cpu.cfs_period_us
printf '50000\n' | sudo tee /sys/fs/cgroup/cpu,cpuacct/demo-limit/cpu.cfs_quota_us

# 启动一个 shell，让它先把自己移入组，再用目标进程替换自己
sudo sh -c 'echo $$ > /sys/fs/cgroup/cpu,cpuacct/demo-limit/cgroup.procs; exec sleep 300' &
```

这里写入 `cgroup.procs` 的 `$$` 是该 shell 自己的 PID；`exec` 用 `sleep` 替换 shell 后 PID 和 cgroup 归属保留。目标进程及其随后创建的子进程通常继承这个归属；限额作用于整个组及其子树，而不是单独给某个 PID 的属性。`sleep` 不消耗多少 CPU，适合观察归属，不适合演示限速。对于会占满 CPU 的任务，组内所有任务合计平均最多约半个 CPU；调度周期和父组约束会影响实际表现。

```bash
cat /sys/fs/cgroup/cpu,cpuacct/demo-limit/cgroup.procs
cat /sys/fs/cgroup/cpu,cpuacct/demo-limit/cpu.stat
# 将上面显示的 PID 代入：
cat /proc/<PID>/cgroup
```

`cpu.stat` 中的 throttling 统计可用于观察忙碌任务是否被限速。等待 `sleep` 结束后，确认 `cgroup.procs` 为空，再删除实验组：

```bash
sudo rmdir /sys/fs/cgroup/cpu,cpuacct/demo-limit
```

普通进程只有在相关 cgroup 目录和控制文件被授权写入时才能自行创建组、设置限制和迁移；否则需要管理员或 systemd 代理。`sudo` 在此提供权限，不能保证在只读挂载、容器或缺少相应能力的环境中成功。若是在 v2 且 `cpu` 已可用并在父组启用，对应接口是 `cpu.max`，例如 `50000 100000`；不能把 v1 的 `cpu.cfs_*` 文件直接用于 v2。
