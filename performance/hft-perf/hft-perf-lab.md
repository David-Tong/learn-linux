# perf 实验：分析 HFT 模拟程序

本实验使用 [hft-perf-demo.c](hft-perf-demo.c) 模拟单线程行情计算，用 perf 观察 CPU 时间、上下文切换和热点。程序不连接行情或发送订单，结果不能代表真实交易延迟。安装、编译及代码讲解见[编译与源码分析](hft-perf-code.md)。

程序绑定当前允许集合中编号最小的 CPU，以减少迁移对实验的影响；**perf 不要求绑定 CPU**。绑定也不独占 CPU，线程仍可能被切换或被中断。`duration` 控制循环经过的时间，不保证线程始终占用 CPU。

以下命令在 `performance/hft-perf` 目录执行。某些事件需要管理员权限，见 [perf 权限说明](../linux-perf.md#perf_event_paranoid-的值是什么意思)。采集会影响负载；不同次运行的数据只能作为相互印证的线索，不能直接拼成同一次运行的时间账本。

## 1. 查看整体时间和切换次数

```bash
sudo perf stat -e task-clock,context-switches,cpu-migrations,page-faults -- ./hft-perf-demo 10
```

一次实际运行的结果：

```text
CPU: 0, elapsed: 10.000 s, ticks: 2281100000
throughput: 228104323 ticks/s, checksum: 1168911632777

     9,920.94 msec task-clock
          889      context-switches
            0      cpu-migrations
           65      page-faults

    10.003920064 seconds time elapsed
     3.105190000 seconds user
     6.815043000 seconds sys
```

| 指标 | 含义 |
| --- | --- |
| `elapsed` | 程序热循环经过约 10 秒；包含线程未运行的时间 |
| `time elapsed` | 从程序启动到退出约 10.004 秒 |
| `task-clock` | 目标累计占用 CPU 约 9.921 秒 |
| `user` / `sys` | 用户态约 3.105 秒、内核态约 6.815 秒 |
| `context-switches` | 889 次切换；本项不说明原因和每次耗时 |
| `cpu-migrations` | 0 次迁移；线程仍可能在同一 CPU 被切出再切回 |
| `page-faults` | 65 次缺页，不等于 65 次磁盘读取 |

墙钟时间与 `task-clock` 差约 0.083 秒，可能包含等待调度及统计边界差异，不能直接当作切换开销。`user` 包含模拟计算和其他用户态代码，单凭这份输出无法精确算出业务计算时间。

## 2. 查看切换过程

```bash
# 写入 perf.data；已有数据请先保存
sudo perf sched record -- ./hft-perf-demo 10
sudo perf sched latency -p
sudo perf sched timehist --state -n
```

`perf sched record` 记录多种调度事件，`perf report` 显示事件选择列表是正常的；使用 `latency` 和 `timehist` 更适合分析调度。采集可能包含其他任务，tracepoint 和选项的支持取决于内核及 perf 版本。

一次 `latency -p` 的目标线程结果：

```text
Task                 Runtime ms   Count   Avg delay ms   Max delay ms
hft-perf-demo:18806    9919.511     925          0.095          2.171
```

线程累计运行约 9.920 秒；925 是参与延迟统计的次数，不一定等于全部上下文切换次数。平均和最大调度延迟表示线程**已经可运行，但尚未获得 CPU** 的时间，分别约 95 微秒和 2.171 毫秒；它们不是单笔行情延迟，也不直接说明等待原因。

同一份数据的时间线中有多次类似记录：

```text
time         cpu     task                  wait     delay    run    state  next
4412.687903  [0000]  hft-perf-demo[18806]  0.006    0.006   12.025    R    ksoftirqd/0[14]
4412.687909  [0000]  ksoftirqd/0[14]      19.533    0.009    0.005    S    hft-perf-demo[18806]
```

时间戳单位是秒，`wait`、`delay`、`run` 单位是毫秒。第一行中目标运行 12.025 ms 后被切出，`R` 表示切出时仍可运行；随后 `ksoftirqd/0` 运行约 0.005 ms，再切回目标。第二行的 `wait 19.533 ms` 属于 **ksoftirqd**，不是目标线程的等待时间。片段中这类切换多次出现，间隔约 10 ms，但仅凭它不能确认软中断类型或解释所有切换。

`Samples of sched_switch event do not have callchains` 表示调度事件没有记录调用栈，时间线仍可阅读。要查看这次统计中最大延迟发生的窗口，可在**同一份** `perf.data` 上运行：

```bash
sudo perf sched timehist --state -n --time 4417.684,4417.688
```

这个 PID 和时间窗口只适用于本次采集；重新采集后使用新结果。邻近任务是线索，不能单凭相邻记录断定因果关系。

## 3. 查看 CPU 热点和中断路径

```bash
sudo perf record -F 99 -e task-clock -g -o cpu.data -- ./hft-perf-demo 10
sudo perf report -i cpu.data --stdio --no-children
```

一次新的采样包含 976 个样本，报告 `Total Lost Samples: 0`，事件计数约 9.859 秒。主要结果如下：

```text
Overhead  Shared Object      Symbol
  75.61%  hft-perf-demo      [.] process_tick
  23.16%  [kernel.kallsyms]  [k] handle_softirqs
   0.61%  [kernel.kallsyms]  [k] vbg_req_perform
```

这是 `--no-children` 的自身开销：百分比是本次 `task-clock` 样本的事件权重占比，**不是函数的精确计时**。调用链显示 `handle_softirqs` 位于定时器中断路径之上，而被打断的 `process_tick` 在路径下方。`vbg_req_perform` 的调用链包含 `vbg_heartbeat_timer`，是 VirtualBox 客户机驱动相关的定时器线索；不能因此断定它造成了全部软中断开销。

结合调度时间线，两个独立采集都提示 CPU 0 上值得调查软中断活动：一次看到 `ksoftirqd/0` 与程序交替，另一次看到中断返回路径上的 `handle_softirqs`。它们并非同一次采集，也不代表所有软中断都在 `ksoftirqd` 线程中运行；还不能据此解释上一次的 6.815 秒 `sys` 或 889 次切换。

### 为什么采样比例与 `user` 时间不一致？

按此次样本计数机械计算 `9.859 × 75.61% ≈ 7.45` 秒，与另一次 `perf stat` 的 `user = 3.105` 秒相差很大。**不能把 7.45 秒当成已验证的业务 CPU 时间**：两者来自不同运行，样本权重、事件归属和 CPU 时间记账也可能影响比较；零丢样不代表没有采样偏差。相同运行和统计范围下，用户态函数自身 CPU 时间应是总用户态 CPU 时间的一部分。

另一次嵌套 `perf stat -- perf record ...` 的实验中，`task-clock`、`task-clock:u`、`task-clock:k` 都显示 10621.50 ms；在这个环境里它们没有表现出预期的区分，不能把后两者当作用户态和内核态的独立计数。外层 `stat` 还包含 `perf record` 自身，不能精确代表目标程序。应在尽量相同的目标进程和时间窗口内对照计数与采样，并检查内核、perf 版本及虚拟机时间记账；目前差异的具体原因尚未确定。

## 4. 验证中断线索

先检查可用事件，再短时间采集全系统中断事件：

```bash
perf list 'irq:*'
sudo perf record -a -e irq:irq_handler_entry -e irq:softirq_entry -o irq.data -- sleep 10
sudo perf script -i irq.data > irq-events.txt
```

这个命令本身只采集系统事件；需要在另一个终端**同时**运行测试程序，再按时间和实际 CPU 编号检查 `irq-events.txt`。全系统采集可能产生较多数据，事件字段和设备名称依环境而异。事件次数本身不等于 CPU 耗时；要确认影响，应在可控环境中改变一个条件并重复测试。调度工具的选项可查 [`perf sched` 手册](https://man7.org/linux/man-pages/man1/perf-sched.1.html)。

## 5. 排查 page fault 从哪里来

前面的 `perf stat` 显示 65 次 `page-faults`，但这个总数不能告诉我们缺页发生在哪条指令、是否需要磁盘 I/O，也不能说明它们都发生在热循环中。程序启动、加载共享库、访问新页面和写时复制都可能产生缺页；需要先测量，再判断。

### 先区分 minor 和 major

```bash
# 从启动到退出统计三种事件
sudo perf stat -e page-faults,minor-faults,major-faults -- ./hft-perf-demo 10
```

`minor-faults` 是处理时不需要磁盘 I/O 的缺页，例如某些首次访问或写时复制；`major-faults` 通常涉及读取缺失的页面数据。缺页次数不是 I/O 次数，也不是耗时；即使 major 为 0，minor 仍可能造成延迟。以上命令覆盖启动和退出，不单独代表热循环。实际支持的事件名称和权限可用 `perf list` 查看。

这次实际运行得到：

```text
65  page-faults
65  minor-faults
 0  major-faults
```

在这次统计范围内，65 次都是次缺页，没有记录到主缺页。因此，**没有证据表明这些缺页需要磁盘 I/O 来处理**；但这不表示整个程序没有其他磁盘 I/O，也不表示缺页完全没有开销。计数本身不能判断它们是否来自启动、加载库、首次访问或写时复制，更不能据此解释 `sys` 的 6.876 秒。下一步用缺页事件采样查看触发位置，并与运行中附加统计比较。

### 找到触发缺页的代码

缺页数量较少时，可以尝试每次缺页都采样，并记录调用栈：

```bash
# -c 1：事件每发生一次请求一个样本；-o 指定数据文件
sudo perf record -e page-faults -c 1 -g -o faults.data -- ./hft-perf-demo 10
sudo perf report -i faults.data --stdio --no-children
```

报告按样本展示发生缺页时的指令位置和调用路径。启动阶段可能看到动态链接器、共享库或程序初始化函数；如果看到了 `process_tick` 或 `main`，应结合调用栈、源代码和地址进一步分析，不能只凭函数名断言具体原因。缺页很多时 `-c 1` 的开销和数据量可能很大，也可能丢样；留意采集提示和报告中的 lost samples，并可改用更大的 `-c` 值采样。

#### 实际结果：启动阶段的缺页线索

一次 `sudo perf report -i faults.data --stdio --no-children` 报告共显示 **64 个 `page-faults` 样本**，`Total Lost Samples: 0`。下面是用户提供的报告片段：

```text
Overhead  Shared Object         Symbol
   6.25%  libc.so.6             __libc_early_init
   3.12%  [kernel.kallsyms]     rep_stos_alternative
   3.12%  ld-linux-x86-64.so.2  0x0000000000008be4
   3.12%  ld-linux-x86-64.so.2  0x00000000000108a3
   3.12%  ld-linux-x86-64.so.2  0x0000000000010904
```

`__libc_early_init` 和 `ld-linux-x86-64.so.2` 指向 C 运行库和动态链接器初始化路径；`rep_stos_alternative` 的部分调用链包含 `load_elf_binary`、`exec_binprm`，对应内核装载程序的路径。这说明**至少部分样本与程序启动、装载或初始化有关**。它们不是 `process_tick` 热循环的直接证据，但也不能仅凭这个片段断言其他缺页全部发生在启动时。

这里 `--no-children` 的百分比是该行自身的事件权重占比；由于本次共 64 个样本，若各样本权重均为 1，`6.25%` 对应 4 个、`3.12%` 约对应 2 个。报告中的部分函数只显示地址，可能需要安装与运行版本匹配的 libc 和动态链接器调试符号才能进一步解析。`Total Lost Samples: 0` 只表示报告未记录到丢样，不保证采集从进程生命周期的每一个时刻都完整覆盖。

之前 `perf stat` 的 65 次缺页和这次的 64 个样本来自**不同次运行**，不能将少 1 次解释为丢样；而且此报告事件是总 `page-faults`，并没有在这份输出中单独标出每个样本是 minor 还是 major。要进一步判断热循环期间是否还缺页，可以按下文方法附加到已运行的进程，或在同一数据中结合事件时间与程序阶段分析。

还可以用 `perf trace` 观察缺页的类型和地址：

```bash
# 在支持该选项的 perf 版本中，显示主、次缺页，关闭系统调用输出
sudo perf trace --no-syscalls --pf=all -- ./hft-perf-demo 10
```

输出中的 `min` / `maj` 表示次缺页 / 主缺页，指令符号是触发位置，地址信息可提供对应映射的线索；缺少调试符号时可能只显示地址。`perf trace` 的缺页事件显示时长并不反映缺页实际处理耗时。选项、符号和权限随版本与环境而异，参见 [`perf trace` 手册](https://man7.org/linux/man-pages/man1/perf-trace.1.html)。

#### 实际输出：是否都是加载库造成的？

此次 `perf trace --no-syscalls --pf=all -- ./hft-perf-demo 10` 的输出片段中，事件均显示为 `minfault`。很多行的地址映射到动态链接器或 libc，也有其他映射：

| 输出中的对象 | 可以确认的线索 |
| --- | --- |
| `ld-linux-x86-64.so.2`、`libc.so.6` | 缺页地址落在动态链接器或 C 库的映射内，与程序启动和库初始化有关的可能性较高 |
| `hft-perf-demo` | 缺页地址落在程序自身的文件映射内 |
| `/etc/ld.so.cache` | 缺页地址落在动态链接器缓存文件的映射内 |
| `//anon`、`[stack]` | 分别指匿名映射和栈映射，不能简单归类为加载库文件 |
| `/tmp/perf-vdso.so-...` | perf 用于表示 vDSO 的临时文件映射，不应简单当作应用加载的普通库 |

因此，**不能说所有缺页都是加载库导致的**。即使地址映射到库文件，也只能说明访问了该映射的某个页面，不代表每次都从磁盘加载；本次显示的是 `minfault`。`minfault [指令] => 地址` 中方括号是触发缺页的指令位置，箭头之后是被访问地址所属映射，两者不一定属于同一个对象。`?k` 表示该条地址或映射未能完整解析，不应仅凭它推断具体原因。

所贴片段的相对事件时间从 `0.000` 到约 `33.556` 毫秒，集中在跟踪开始附近，且包含大量动态链接器与初始化路径，支持“启动阶段有一批缺页”的判断；但这些时间不是 `main` 开始时间的精确标记，也不能据此断言完整运行中没有后续缺页。每行括号里的 `0.000 ms` **不是实际缺页处理耗时**。要确认热循环是否继续缺页，可在程序运行后附加统计，如下所示。

### 区分启动和运行期间的缺页

若要只观察运行中的程序，在一个终端启动较长测试：

```bash
./hft-perf-demo 60
```

在另一终端找到并核对该进程，再附加统计 10 秒：

```bash
pgrep -af hft-perf-demo
ps -p PID -o pid,user,args      # 将 PID 换成上一步确认的数字
sudo perf stat -p PID -e page-faults,minor-faults,major-faults -- sleep 10
```

这里 `sleep 10` 控制观察窗口，`-p PID` 指向已有进程；这个窗口不包含附加前的启动缺页，但也不能排除它包含其他运行阶段。每次启动的 PID 可能不同，避免附加到错误进程。将附加期间的数量与完整运行的数量对比，可以判断缺页是否集中在启动阶段；两次测量并非原子或同一窗口，不能简单逐项相减归因。必要时同时查看 `/proc/PID/maps` 中地址对应的映射，并结合调用栈、内存分配和文件访问确认原因。
