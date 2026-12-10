# Linux perf：从性能计数到热点分析

`perf` 是 Linux 的性能分析工具，利用内核的 `perf_events` 接口观察 CPU 硬件计数器、软件事件和内核 tracepoint。它可以回答“执行了多少指令”“CPU 时间主要花在哪些函数”，也可以辅助调查调度和系统调用。具体可用事件取决于 CPU、内核、虚拟化环境和权限。

一次常见的分析流程是：先确认问题和工作负载，再用 `perf stat` 看整体指标，用 `perf record` 采样，最后用 `perf report` 定位热点并验证修改效果。采样会引入开销，生产环境应先缩小范围、控制采样时间和频率。

## perf_events 接口如何工作

`perf` 命令是用户空间工具，`perf_events` 是 Linux 内核提供的性能监控子系统。二者通过 `perf_event_open()` 系统调用及其返回的文件描述符协作：用户空间描述要观察的事件和范围，内核负责配置和管理事件，再将计数或采样结果交给用户空间。

`perf_events` 本身不是需要挂载的文件系统。`/sys/bus/event_source/devices/` 中的 PMU 信息由 sysfs 展示；tracepoint 的事件信息可通过 tracefs（通常挂载于 `/sys/kernel/tracing`）查看，具体路径和可见内容取决于系统配置。这些文件系统提供发现和配置相关信息的入口，事件的创建和读取仍通过 `perf_event_open()` 及返回的文件描述符完成。

```text
perf 命令 → perf_event_open() → 内核 perf_events → 硬件计数器 / 软件事件 / tracepoint
    ↑                                  ↓
    └────────── 读取计数或采样记录 ──────┘
```

创建事件时，程序通过 `perf_event_attr` 指定事件类型、事件编号，以及需要计数还是采样等配置；`perf_event_open()` 的参数还指定目标进程或线程、CPU 和事件组。例如，可以监控一个线程在任意 CPU 上的执行，也可以监控某个 CPU 上的活动。具体组合受接口约束和权限限制，并非所有事件都能用于所有范围。

**计数**和**采样**使用同一套事件机制，但回答的问题不同：

- 计数模式下，内核累计事件发生的次数，用户空间通过文件描述符读取结果。`perf stat` 主要使用这种方式，适合观察总量和比率。
- 采样模式下，事件达到配置的周期或目标频率时，内核生成采样记录；记录可包含指令地址、时间、进程和线程标识及调用栈等信息。用户空间通常通过 `mmap()` 映射的环形缓冲区消费记录，`perf record` 再将数据保存到 `perf.data`。

硬件事件通常依靠 CPU 的性能监控单元（PMU）计数；软件事件由内核维护，tracepoint 则在内核指定位置产生事件。硬件计数器数量有限，内核可能在多个事件之间轮换，因此输出可能包含按运行时间缩放的估计值。采样还可能因为频率过高或缓冲区来不及消费而被限速或丢失；它是统计观察，而不是每条指令的完整记录。

例如，分析一个运行中的进程时，`perf stat -p PID` 读取事件计数，而 `perf record -p PID` 收集样本以分析执行位置。两者都经过内核接口，但不会因为使用同一个接口就自动获得相同的数据或观察范围。接口细节可参考 [`perf_event_open(2)` 手册](https://man7.org/linux/man-pages/man2/perf_event_open.2.html)。

## 安装与检查

不同发行版的包名不同。例如 Ubuntu 通常可以安装 `linux-tools-common` 和与运行内核匹配的 `linux-tools-$(uname -r)`；其他发行版可查找 `perf` 包。内核更新后也要检查工具版本是否匹配。

```bash
uname -r
perf --version
perf list                    # 查看当前环境可用事件
cat /proc/sys/kernel/perf_event_paranoid
```

`perf list` 显示的事件不保证在当前权限或虚拟机中都能使用。执行时若出现 `Permission denied` 或 `<not supported>`，先检查权限、内核配置和硬件支持。

## 先理解事件和测量范围

| 类别 | 示例 | 用途 |
| --- | --- | --- |
| 硬件事件 | `cycles`、`instructions`、`cache-misses` | 观察 CPU 执行与缓存行为，语义受硬件影响 |
| 软件事件 | `task-clock`、`context-switches`、`page-faults` | 观察运行时间、调度与缺页 |
| tracepoint | `sched:sched_switch` | 记录内核中定义的特定事件 |

测量范围同样重要：直接在命令后运行程序可覆盖其运行过程；`-p PID` 附加到已有进程；`-t TID` 指定线程；`-a` 收集全系统数据，通常需要更高权限。命令行中的 `--` 用于分隔 perf 选项和被测命令。事件后缀 `:u` 表示用户态，`:k` 表示内核态；只测用户态会遗漏内核执行时间。

## 用 perf stat 看整体情况

### 监控已经运行的进程

先用当前 Bash 做实验。`$$` 由 Bash 展开为当前 shell 的 PID；在同一个交互式 Bash 中依次运行：

```bash
echo "Bash PID: $$"
ps -p "$$" -o pid,ppid,user,args
ps -L -p "$$" -o pid,tid,comm
```

统计接下来 10 秒的活动：

```bash
perf stat -p "$$" -e task-clock,context-switches,cpu-migrations,page-faults -- sleep 10
```

这里 `-p "$$"` 附加到当前 Bash；`sleep 10` 只是控制 perf 运行 10 秒的计时命令，不是被分析的目标进程。结束后 perf 打印统计结果。Bash 等待前台命令时通常大部分时间处于睡眠状态，因此计数可能很小；默认继承设置也可能影响附加后新建子任务的统计，不要把结果简单理解为纯粹的 Bash 自身活动。想持续观察可用 `perf stat -p "$$"`，按 `Ctrl+C` 结束 perf。

输出中的 `context-switches` 是采集范围内的上下文切换次数，`cpu-migrations` 是 CPU 迁移次数；比较不同时间段时应保持窗口和工作负载一致。若需要观察周期和指令，且权限和 CPU 支持，可使用 `perf stat -p "$$" -e cycles:u,instructions:u -- sleep 10`；`:u` 限定用户态，不包括内核态。

要监控实际服务，可先用 `pgrep -af 服务名` 查找，再用 `ps -p PID -o pid,ppid,user,args` 核对，将命令中的 `"$$"` 换为目标 PID。`-p` 用于进程范围，perf 通常会包含该进程已有线程；只看某个线程时，可先用 `ps -L -p PID -o pid,tid,comm` 找到 TID，再执行 `perf stat -t 线程ID -- sleep 10`。线程创建和退出、子进程继承及统计范围可能影响结果，具体以本机 perf 版本和选项为准；子进程不应仅凭进程名假定已被覆盖。如果服务退出或重启，PID 会变化，需要重新查找。监控其他用户的进程可能需要额外权限。

### 从启动开始统计

```bash
# 从启动开始统计一个可直接运行的命令
perf stat -- ls /proc

# 重复运行五次，减少单次波动的影响
perf stat -r 5 -e cycles,instructions,context-switches,page-faults -- ls /proc

# 附加已有进程，测量 10 秒
perf stat -p "$$" -e cycles,instructions -- sleep 10

# 每秒输出一次，持续 10 秒
perf stat -p "$$" -I 1000 -- sleep 10
```

常见结果包括：

- `cycles` 和 `instructions`：CPU 周期数与已执行指令数；IPC 通常为 `instructions / cycles`。它不是进程间通信（IPC），也不能单独证明瓶颈原因。
- `task-clock`：任务在 CPU 上运行的累计时间；多线程任务的累计时间可能超过墙钟时间。
- `context-switches`：上下文切换次数；高值需要结合线程数量、负载和延迟分析。
- `page-faults`：缺页次数，包含不需要磁盘 I/O 的缺页，并不等于磁盘读取次数。

计数器数量有限，一次请求太多硬件事件时 perf 可能轮流测量并估算总数（multiplexing）。留意输出中的运行比例；比例低或负载变化较快时，拆分事件并重复实验。缓存事件的定义随 CPU 而异，不能简单地跨机器比较。

## 用 perf record 和 report 找 CPU 热点

### 对当前 Bash 采样

在当前 Bash 中执行：

```bash
# 采集目标进程 10 秒的用户态 CPU 样本和调用栈
perf record -F 99 -e cycles:u -g -p "$$" -o bash.data -- sleep 10

# 查看刚保存的数据；也可加 --stdio 输出纯文本
perf report -i bash.data
```

`-p` 指定已有进程，`-F 99` 指定目标采样频率，`-g` 请求调用栈，`-o` 指定数据文件，`sleep 10` 控制采样时长。先确保当前目录可写且数据文件名不会覆盖所需数据。报告中检查占比高的函数及其调用链；百分比是采集到的 `cycles:u` 样本占比，只反映用户态运行中的 CPU 热点。若 `cycles:u` 不可用，可在权限允许时尝试 `-e cpu-clock:u`；如果进程在采样窗口内大部分时间处于等待状态，样本可能很少。

当前 Bash 等待前台 perf 命令时通常几乎不消耗 CPU，样本可能很少，甚至不足以生成有用的热点报告。要分析实际服务，请将 `"$$"` 换成确认过的服务 PID，并在代表性负载期间采样；需要只观察某个线程时，换成 `-t 线程ID`。目标进程退出或重启后要重新获取 PID。采样和调用栈采集有开销，先用短窗口评估对服务的影响。

### 其他采样方式

```bash
# 以约 99 Hz 采样进程 10 秒，记录调用栈
perf record -F 99 -g -p "$$" -- sleep 10
perf report

# 或者从启动开始采样
perf record -F 99 -g -- ls /proc
perf report --stdio
```

默认输出文件是当前目录的 `perf.data`，再次记录可能覆盖或备份已有结果；可以用 `-o run1.data` 指定文件，并用 `perf report -i run1.data` 打开。`perf report` 的 overhead 是所选事件样本的占比，不是请求延迟占比；默认 CPU 采样主要观察正在运行的代码，无法直接解释线程在锁、磁盘或网络上等待的时间。先确认采样数量、观察时段和事件，再检查热点函数及其调用路径。

采集调用栈时，默认方式依赖平台和程序的栈信息。对于省略 frame pointer 的程序，可以尝试 `--call-graph dwarf`，但会增加数据量和开销；也可以在可控的构建中使用 `-g -fno-omit-frame-pointer`。保留匹配的二进制文件和调试符号，才能更好地解析函数、源代码和行号；编译优化、内联及缺少符号都可能影响结果。

```bash
# 查看采样热点附近的汇编；可用时也显示源代码
perf annotate --stdio

# 导出采样明细，可供进一步分析
perf script > samples.txt
```

如果需要火焰图，可将 `perf script` 的输出交给兼容的栈折叠与火焰图工具处理。火焰图的宽度表示样本占比，横轴通常不是时间轴；结果仍取决于采样事件和栈的完整性。

## 调度与系统调用

CPU 热点不足以解释等待时间时，可以进一步观察调度或系统调用。可用子命令和 tracepoint 依内核和 perf 构建而异。

```bash
# 查看系统调用和信号；Ctrl+C 结束
perf trace -p "$$"

# 采集调度事件，随后查看调度延迟统计
perf sched record -- sleep 10
perf sched latency
```

调度和 tracepoint 数据可能较多，也可能需要特权；在共享机器上先确认采集范围。`perf trace` 观察到的系统调用耗时也需要结合应用行为判断，不能直接视为 CPU 消耗。

## 权限与常见问题

`/proc/sys/kernel/perf_event_paranoid` 控制非特权用户的访问范围；发行版可能增加限制。较新的内核提供 `CAP_PERFMON`，用于授权性能监控；实际权限还受内核版本、安全策略、容器和虚拟机配置影响。优先使用组织允许的最小授权和最小采集范围，不要为了方便直接全局放宽限制。参考[内核 perf 安全文档](https://www.kernel.org/doc/html/latest/admin-guide/perf-security.html)和[内核 sysctl 文档](https://www.kernel.org/doc/html/latest/admin-guide/sysctl/kernel.html#perf-event-paranoid)。

### perf_event_paranoid 的值是什么意思？

这个文件是内核 sysctl 参数 `kernel.perf_event_paranoid` 的接口，不是普通配置文件，也不是 `perf_events` 的挂载点。读取它可以查看当前内核对未获得相应特权的进程施加的性能监控限制：

```bash
cat /proc/sys/kernel/perf_event_paranoid
# 或
sysctl kernel.perf_event_paranoid
```

上游内核文档列出的限制是累加的，数值越高，对非特权用户的限制越多：

| 值 | 上游内核的主要限制 |
| --- | --- |
| `-1` | 允许非特权用户使用几乎所有事件，并放宽 perf 内存锁定限制；其他安全机制仍可能生效 |
| `>= 0` | 限制 raw tracepoint 和 ftrace 函数 tracepoint 的访问 |
| `>= 1` | 额外限制 CPU 范围的事件访问，例如全系统采集 |
| `>= 2` | 额外禁止非特权用户分析内核态；用户态事件仍可能可用 |

如果读到 **`4`**，它至少满足上游文档中 `>= 2` 的限制，但上游文档没有定义单独的“级别 4”。部分发行版内核使用额外补丁，在 `4` 时进一步禁止非特权用户使用 perf 事件，甚至仅采集用户态也可能失败；具体效果要查该发行版内核的实现，不能只凭数字断言。容器、LSM 安全策略、目标进程权限和硬件支持也可能影响结果。

可以先用当前用户测试，再查看错误信息：

```bash
perf stat -e task-clock:u -- true
uname -r
cat /etc/os-release
```

如果报权限错误，可请管理员根据机器策略授权；`CAP_PERFMON` 在上游内核中是面向性能监控的特权，但发行版额外限制、容器配置或其他检查仍可能使其不足。对于临时实验，也可以在获准的测试机上将值设为 `2`，并在结束后恢复原值：

```bash
sudo sysctl -w kernel.perf_event_paranoid=2
# 完成实验后，如果原值为 4：
sudo sysctl -w kernel.perf_event_paranoid=4
```

这是对整个内核运行环境的全局修改，会影响其他用户，且通常在重启后恢复为启动时配置；不要在共享或生产机器上未经评估就执行。`2` 仍限制内核态和全系统采集，因此测试用户态时应明确使用 `:u`。如需永久配置，应由管理员按发行版的 sysctl 配置方式管理，并评估安全影响。

- **只有地址或 `[unknown]`**：确认二进制和调试符号与被测版本匹配；内核符号还可能受权限限制。
- **调用栈不完整**：检查 frame pointer、DWARF 栈展开、优化和符号；换一种调用栈采集方式比较。
- **事件不可用**：用 `perf list` 检查名称，并考虑 CPU 型号、虚拟化 PMU 和权限。必要时先使用软件事件。
- **结果波动大**：固定工作负载和采样窗口，检查预热、CPU 频率、其他进程、采样数量与计数器复用。
- **性能数据过大或影响服务**：缩短时间、降低采样频率、限制到目标进程，并评估调用栈采集成本。采样文件可能包含敏感的进程和地址信息，应按内部规则保存和清理。

## 一个完整的排查思路

假设服务吞吐下降且 CPU 使用率升高：

1. 固定请求量、输入和运行环境，记录吞吐、延迟和 CPU 使用率，建立基线。
2. 对目标进程运行 `perf stat -p PID -- sleep 10`，结合业务指标观察指令、周期、缺页和上下文切换。
3. 用 `perf record -F 99 -g -p PID -- sleep 10` 采集代表性时段，再用 `perf report` 查看热点及调用链。
4. 根据热点提出具体假设，例如某个解析函数被重复调用；结合代码和业务数据验证，不要仅凭 IPC 或一个缓存指标下结论。
5. 修改后在相同负载下重复测量，比较吞吐、延迟和 perf 指标，并确认没有引入其他退化。

如果 CPU 不忙但延迟仍高，优先调查等待、锁竞争、调度和 I/O；CPU 采样本身不能覆盖这些问题。

想动手观察忙轮询和上下文切换，可以运行 [HFT 热路径模拟实验](hft-perf/hft-perf-lab.md)，其中包含 C 程序、编译命令和 perf 分析步骤。

## 参考资料

- [Linux 内核 perf 安全与权限](https://www.kernel.org/doc/html/latest/admin-guide/perf-security.html)
- [perf 工具手册](https://man7.org/linux/man-pages/man1/perf.1.html)，以及本机的 `man perf-stat`、`man perf-record` 和 `man perf-report`
