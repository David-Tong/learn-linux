# perf 实验：模拟 HFT 热路径

这个实验使用 [hft-perf-demo.c](hft-perf-demo.c) 模拟一个策略线程：生成虚构的行情价格与数量，计算信号，然后更新状态。循环不主动睡眠、不使用锁，也不发送真实订单；它只用于观察 CPU 热点，并不是交易策略或真实交易系统的延迟模型。

**普通 Linux 用户态程序不能禁止上下文切换。**线程即使忙轮询并绑定 CPU，也可能被调度器抢占，或受到中断、内核活动和其他任务干扰。CPU 亲和性只是限制线程可运行的 CPU，不代表该 CPU 被独占。本实验使用 perf 观察上下文切换；计数为零也不代表没有中断或延迟抖动。

## 编译和运行

先在 Linux 上安装 GCC 和 C 标准库开发文件。根据发行版选择一组命令：

```bash
# Ubuntu / Debian
sudo apt update
sudo apt install build-essential

# Fedora / RHEL 及兼容发行版
sudo dnf install gcc glibc-devel
```

较旧的发行版可能使用 `yum` 而不是 `dnf`。安装后用 `gcc --version` 检查。如果还要运行后面的 perf 命令，需要另外安装与内核相匹配的 perf 工具，参见 [perf 安装与检查](../linux-perf.md#安装与检查)。

进入本仓库根目录后编译：

```bash
gcc -O2 -g -fno-omit-frame-pointer -Wall -Wextra -std=c11 \
  performance/hft-perf/hft-perf-demo.c -o performance/hft-perf/hft-perf-demo

# 默认运行约 10 秒，也可传入 1 到 3600 秒
./performance/hft-perf/hft-perf-demo 10
```

`-O2` 开启常用优化，`-g` 保留调试信息，`-fno-omit-frame-pointer` 有助于 perf 使用 frame pointer 展开调用栈；`-Wall -Wextra` 打开常用编译警告，`-std=c11` 指定 C 语言标准，`-o` 指定输出文件。源码使用了 Linux 接口和 GCC 扩展，因此需要 Linux 环境。

程序从当前允许的 CPU 集合中选择编号最小的 CPU 并绑定；如果要指定 CPU，可以先用 `taskset -c 2 ./performance/hft-perf/hft-perf-demo 10` 限定允许集合，前提是 CPU 2 在当前进程可用的集合中。循环每处理一批行情才读取时间，因此实际运行时间会稍微超过指定值。它会占用一个逻辑 CPU，请在可控的测试环境运行。

输出中的 `ticks/s` 是模拟计算吞吐量，不是真实行情处理延迟；`checksum` 让计算结果可观察，避免热循环被优化掉。上下文切换等性能事件由下面的 perf 命令观察。

## C 程序逐段分析

先看程序的完整数据流：

```text
解析运行秒数 → 查询允许的 CPU → 绑定一个 CPU → 记录开始时间
    → 循环生成并处理模拟行情 → 读取结束时间 → 输出结果
```

程序只有一个线程。它主动执行循环，没有真实行情源、生产者线程或输入队列；这里的“热路径”指每条模拟行情重复执行的计算。

### 1. 宏和头文件

```c
#define _GNU_SOURCE
#include <errno.h>
#include <inttypes.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
```

文件开头的 `#define _GNU_SOURCE` 必须放在头文件之前，它启用 glibc 的 GNU 扩展声明，让程序能使用 `sched_getaffinity`、`sched_setaffinity` 和 CPU 集合宏。`<sched.h>` 提供这些接口，`<time.h>` 提供时间接口。`<stdint.h>` 定义固定宽度的 `uint64_t`，`<inttypes.h>` 提供匹配它的输出格式 `PRIu64`；`<errno.h>`、`<stdlib.h>` 和 `<stdio.h>` 分别用于错误检查、参数转换和输入输出。

`uint64_t` 是 64 位无符号整数，适合存放非负计数和状态。无符号算术超出范围时按 2 的 64 次方回绕；长时间运行时 `state` 的回绕是 C 的定义行为，不代表真实交易系统可以忽略溢出。`count` 记录已处理的模拟行情数量，`state` 保存跨行情传递的模拟状态。

### 2. `process_tick`：模拟一条行情的处理

函数完整定义如下：

```c
__attribute__((noinline))
static uint64_t process_tick(uint64_t state, uint64_t sequence)
{
    uint64_t price = 100000 + (sequence % 101);
    uint64_t quantity = 1 + (sequence % 17);
    uint64_t signal = (price * quantity + state) % 1009;
    return state + signal + (signal > 500 ? quantity : 0);
}
```

`static` 将函数的链接范围限定在本源文件；两个参数和返回值都是 `uint64_t`。`state` 是此前累计的状态，`sequence` 是当前模拟行情的序号。函数根据二者计算并返回下一状态；它不会修改调用方的变量，调用方需要接收返回值。

`sequence` 是递增序号；取模构造反复变化的价格和数量。函数根据它们和上一条行情留下的 `state` 计算信号，再返回新状态。这个公式只是制造可重复的 CPU 工作量，没有金融含义，也没有订单簿或真实行情输入。状态被持续传到下一次调用，最后作为 `checksum` 输出，使计算结果被使用。

`sequence % 101` 产生 0 到 100，因此 `price` 在 100000 到 100100 之间变化；`sequence % 17` 产生 0 到 16，加一后 `quantity` 在 1 到 17 之间变化。它们由序号计算出来，而不是随机数或市场数据，同一序号总会得到同样的价格和数量。

具体来说，`(price * quantity + state) % 1009` 先将价格、数量和旧状态混合，再对 `1009` 取余，得到 `0` 到 `1008` 之间的模拟信号。下一行中的 `signal > 500 ? quantity : 0` 是 C 的条件运算符：信号大于 `500` 时取 `quantity`，否则取 `0`；返回值是旧状态、信号和这个条件值之和。

例如，假设 `price = 100000`、`quantity = 1`、`state = 1`：

```text
signal = (100000 × 1 + 1) % 1009 = 112
新状态 = 1 + 112 + 0 = 113
```

因为 `112` 不大于 `500`，条件运算符取 `0`。返回的 `113` 会作为下一次调用的 `state`，让每次计算依赖前一次的结果。`1009` 和 `500` 都是实验中人为选定的数字，不代表真实交易策略的参数，也不会触发下单。

函数上的 `__attribute__((noinline))` 是 GCC 扩展，要求编译器不要将它内联，方便在 perf 报告中识别函数。实际系统未必会禁止内联；这个选择也会改变性能特征。

### 3. `seconds_between`：计算经过时间

```c
static double seconds_between(struct timespec start, struct timespec end)
{
    return (double)(end.tv_sec - start.tv_sec) +
           (double)(end.tv_nsec - start.tv_nsec) / 1000000000.0;
}
```

`struct timespec` 把时刻表示为秒 `tv_sec` 和纳秒 `tv_nsec`。函数分别计算两个字段的差，将纳秒差除以十亿换算成秒，再相加并返回 `double`。例如起点为 `10 秒 900000000 纳秒`，终点为 `11 秒 100000000 纳秒`，结果是 `1 + (-800000000 / 1000000000) = 0.2` 秒；纳秒差为负仍能正确计算。

这个函数只做时间差换算，不读取时钟。调用者需要确保两个时刻来自同一个时钟，程序中它们都来自 `CLOCK_MONOTONIC`。

### 4. `main`：变量与初始状态

```c
int main(int argc, char **argv)
{
    char *end;
    unsigned long duration = 10;
    uint64_t state = 1, count = 0;
    struct timespec start, now;
    cpu_set_t allowed, selected;
    int cpu;
    /* 后续步骤见下文 */
```

`duration` 是运行秒数，默认 10；`state` 初始为 1，`count` 初始为 0。`start`、`now` 存放单调时钟读数；`allowed` 和 `selected` 是 CPU 集合；`cpu` 保存选中的编号。`end` 后面用于检查命令行参数是否被完整转换。以上是 `main` 的开头摘录，并省略了后续代码及结束大括号。

### 5. `main`：解析运行时间

```c
if (argc > 2) {
    fprintf(stderr, "Usage: %s [seconds: 1-3600]\n", argv[0]);
    return 1;
}
if (argc == 2) {
    errno = 0;
    duration = strtoul(argv[1], &end, 10);
    if (errno || *argv[1] == '\0' || *end != '\0' ||
        duration < 1 || duration > 3600) {
        fprintf(stderr, "Duration must be an integer from 1 to 3600.\n");
        return 1;
    }
}
```

`main` 默认运行 10 秒。传入参数时，`strtoul` 将字符串转换为整数，代码检查转换错误、剩余字符和 `1` 到 `3600` 的范围。无效参数会打印错误并退出，避免把错误输入当作测试时间。

具体来说，`argc` 是参数数量，`argv[0]` 是程序名，`argv[1]` 是可选秒数；多于一个参数立即报错。转换前将 `errno` 清零，转换后检查它以识别溢出等错误；`end` 指向停止转换的位置，`*end != '\0'` 表示后面还有未转换字符。空字符串和范围外的值也会被拒绝。错误信息写到标准错误，返回非零状态码；因此调用脚本可以通过退出状态判断失败。

`'\0'` 是数值为 0 的空字符，C 字符串用它标记结束。它与表示数字的字符 `'0'` 不同。例如 `"123"` 在内存中依次包含 `'1'`、`'2'`、`'3'` 和结尾的 `'\0'`。

这段检查中，`*argv[1]` 是参数的第一个字符；如果它等于 `'\0'`，说明参数是空字符串。`strtoul` 将 `end` 设置到停止转换的位置：输入 `"123"` 时它指向结尾的 `'\0'`，而输入 `"123abc"` 时它指向 `'a'`。因此 `*end != '\0'` 用来检查数字后是否仍有未转换的字符。

### 6. `main`：选择并绑定 CPU

这一段要做的事是：**先问 Linux 当前线程允许在哪些 CPU 上运行，再从中选一个，把自己限制在这个 CPU 上。** 这样可以减少线程在不同 CPU 之间迁移对实验的影响。

例如，假设当前线程允许使用 CPU `2`、`3`、`4`：

```text
原来允许的 CPU：{2, 3, 4}
选择编号最小的： 2
新的允许集合：  {2}
```

绑定之后，线程只能在 CPU 2 上运行；但 CPU 2 仍然可以运行其他任务，线程也可能被抢占。下面按源码顺序看每一步。

**第一步：读取当前允许的 CPU 集合。**

```c
if (sched_getaffinity(0, sizeof(allowed), &allowed) != 0) {
    perror("sched_getaffinity");
    return 1;
}
```

`allowed` 的类型是 `cpu_set_t`，用来保存一个 CPU 编号集合。`sched_getaffinity` 把结果写入 `allowed`：第一个参数 `0` 表示当前调用线程，第二个参数是集合所占的字节数，第三个参数是接收结果的地址。返回 `0` 表示成功；非零时，`perror` 打印原因，程序以 `1` 退出。

**第二步：从小到大查找第一个允许的 CPU。**

```c
for (cpu = 0; cpu < CPU_SETSIZE && !CPU_ISSET(cpu, &allowed); ++cpu) {}
if (cpu == CPU_SETSIZE) {
    fprintf(stderr, "No CPU available in affinity mask.\n");
    return 1;
}
```

这行 `for` 的循环体是空的 `{}`：它的工作都在循环条件和 `++cpu` 中完成。

1. 从 `cpu = 0` 开始。
2. `CPU_ISSET(cpu, &allowed)` 检查该编号是否在允许集合里；前面的 `!` 表示“**不**在集合里”。
3. 如果还没找到，就通过 `++cpu` 检查下一个编号。
4. 一旦找到，`!CPU_ISSET(...)` 为假，循环结束；此时 `cpu` 就是选中的编号。

以 `{2, 3, 4}` 为例，程序依次检查 0、1、2，在 2 处停止。`CPU_SETSIZE` 是这个固定大小集合能表示的 CPU 编号范围上限；如果检查到上限还没找到，程序就报告错误并退出。

**第三步：创建只包含所选 CPU 的新集合，并应用它。**

```c
CPU_ZERO(&selected);
CPU_SET(cpu, &selected);
if (sched_setaffinity(0, sizeof(selected), &selected) != 0) {
    perror("sched_setaffinity");
    return 1;
}
```

`CPU_ZERO(&selected)` 先把新集合清空；`CPU_SET(cpu, &selected)` 再把选中的编号加入集合。`sched_setaffinity` 将这个新集合作为当前线程的 CPU 亲和性，失败时同样打印错误并退出。

先查询再选择，是为了遵守当前环境已经施加的限制，例如 `taskset` 或容器的 CPU 集合；不能假定 CPU 0 一定可用。源码使用固定大小的 `cpu_set_t`；在需要更大集合的系统上，查询可能失败，程序会报告错误。

### 7. `main`：记录起点并执行忙循环

```c
clock_gettime(CLOCK_MONOTONIC, &start);
do {
    for (unsigned int i = 0; i < 100000; ++i)
        state = process_tick(state, count++);
    clock_gettime(CLOCK_MONOTONIC, &now);
} while (seconds_between(start, now) < (double)duration);
```

这是主流程的简化摘录，完整源码还检查了系统调用的返回值。`CLOCK_MONOTONIC` 用于测量经过时间，不受手动调整系统墙上时钟的跳变影响。每批处理 100000 条后才检查时间，以减少每条行情读取时钟的额外成本；因此结束时间可能超过目标时长。循环没有显式睡眠或锁等待，会持续使用 CPU；但调度和中断仍可能打断它。

`count++` 把递增前的值作为当前 `sequence` 传给函数，然后使计数加一；返回值覆盖 `state`，供下一次调用使用。`seconds_between` 分别计算秒字段之差和纳秒字段之差，再把纳秒除以十亿并相加；即使纳秒字段之差为负，总结果仍然正确。这里的经过时间包含线程被抢占的时间，所以吞吐结果也会受到调度影响。

程序在每个批次结束后读取时间，但不逐笔计时、不保存延迟样本；也没有预热或隔离 CPU 的步骤。因此它适合练习 perf，不足以测量真实 HFT 的单笔延迟或尾延迟。批次大小和编译优化也会改变观察到的行为。

### 8. `main`：计算并输出结果

```c
double elapsed = seconds_between(start, now);
printf("CPU: %d, elapsed: %.3f s, ticks: %" PRIu64 "\n", cpu, elapsed, count);
printf("throughput: %.0f ticks/s, checksum: %" PRIu64 "\n", count / elapsed, state);
return 0;
```

`%.3f` 将经过时间显示到小数点后三位，`%.0f` 将吞吐以无小数位的形式显示；它们只影响显示精度。`return 0` 表示程序正常结束。

`count / elapsed` 得到每秒处理的模拟行情数。打印发生在循环之后，避免每条行情都因输出产生额外开销。`PRIu64` 让 `printf` 使用适合当前平台的 `uint64_t` 格式。

一次输出可能类似下面这样，数字仅用于说明，实际取决于机器和负载：

```text
CPU: 2, elapsed: 10.001 s, ticks: 500000000
throughput: 49995000 ticks/s, checksum: 123456789
```

这里的吞吐是整段运行的平均值，不包含逐笔延迟分布，也不能据此计算尾延迟。

## 用 perf 分析

先查看权限和可用事件。若 `perf_event_paranoid` 为 4，发行版可能禁止普通用户采集；参见 [perf 权限说明](../linux-perf.md#perf_event_paranoid-的值是什么意思)。

```bash
# 软件事件：上下文切换和 CPU 运行时间
perf stat -e task-clock,context-switches,cpu-migrations,page-faults -- ./performance/hft-perf/hft-perf-demo 10

# 如果允许使用硬件计数器，观察用户态周期与指令
perf stat -e cycles:u,instructions:u -- ./performance/hft-perf/hft-perf-demo 10

# 采集用户态 CPU 周期样本和调用栈
perf record -F 99 -e cycles:u -g -- ./performance/hft-perf/hft-perf-demo 10
perf report
```

`perf stat` 覆盖程序启动至退出，`context-switches` 是该范围内的上下文切换总次数，`cpu-migrations` 是 CPU 迁移次数；绑定并不保证没有上下文切换。`perf record` 采集也会带来开销和扰动；`process_tick` 使用 `noinline` 便于观察，实际热点比例仍取决于编译器、CPU 和采样结果。若硬件周期不可用，可在权限允许时尝试 `perf record -e cpu-clock:u -g -- ./performance/hft-perf/hft-perf-demo 10`。

### 一次实际输出

在 `performance/hft-perf` 目录下，有一次运行得到以下结果：

```text
$ sudo perf stat -e task-clock,context-switches,cpu-migrations,page-faults -- ./hft-perf-demo 10
CPU: 0, elapsed: 10.000 s, ticks: 2281100000
throughput: 228104323 ticks/s, checksum: 1168911632777

 Performance counter stats for './hft-perf-demo 10':

          9,920.94 msec task-clock
               889      context-switches
                 0      cpu-migrations
                65      page-faults

      10.003920064 seconds time elapsed

       3.105190000 seconds user
       6.815043000 seconds sys
```

前两行来自程序：它选择了 CPU 0，热循环约运行 10 秒，处理约 22.81 亿条模拟行情，平均每秒约 2.28 亿条。`checksum` 是最终状态，不是盈亏或交易结果。后面的统计来自 perf：

| 指标 | 这次结果 | 如何理解 |
| --- | --- | --- |
| `task-clock` | 9920.94 毫秒 | 被测任务累计在 CPU 上运行的时间，约占 10.004 秒墙钟时间的 99.2% |
| `context-switches` | 889 次 | 采集范围内发生的上下文切换总数；单凭这个数看不出每次原因或持续时间 |
| `cpu-migrations` | 0 次 | perf 在此次统计范围内没有记录到 CPU 迁移；程序绑定了 CPU 0，但这不等于没有被切换出去 |
| `page-faults` | 65 次 | 缺页总数，包括不需要磁盘读取的缺页；这不代表发生了 65 次磁盘 I/O |
| `time elapsed` | 约 10.004 秒 | perf 测量的墙钟时间，包含程序启动和退出等开销，因此与程序内部的 10 秒略有不同 |
| `user` / `sys` | 约 3.105 / 6.815 秒 | 分别是用户态和内核态累计 CPU 时间；相加约为 9.920 秒，与 `task-clock` 接近 |

这次运行中，即使迁移次数为 0，仍然有 889 次上下文切换：线程可以从 CPU 0 上被切换出去，之后再回到 CPU 0。这个结果说明 CPU 绑定和调度切换是两个不同的问题；它们的精确计数范围仍取决于 perf 的采集配置。

**内核态时间约 6.8 秒值得进一步调查。** 热循环大部分是用户态计算，但每处理一批会调用 `clock_gettime`；它是否通过 vDSO 完成、是否进入内核取决于系统配置。仅凭上面的总计数，不能断定高 `sys` 的原因，也不能把 889 次切换直接等同于 6.8 秒的来源。可以在同一目录逐步检查：

```bash
# 重复测量，确认结果是否稳定
sudo perf stat -e task-clock,context-switches,cpu-migrations,page-faults -- ./hft-perf-demo 10

# 查看系统调用汇总；strace 有额外开销，结果不能直接作为基准
sudo strace -c ./hft-perf-demo 10

# 采集用户态和内核态的 CPU 热点；按权限与系统支持情况执行
sudo perf record -F 99 -g -- ./hft-perf-demo 10
sudo perf report
```

`strace` 需要单独安装；它只能观察实际进入内核的系统调用，不能看到完全通过 vDSO 完成的时钟读取，并且跟踪本身可能显著改变耗时。`perf report` 中可检查样本落在用户态还是内核态、具体函数是什么；缺少符号或调用栈不完整时需要匹配的调试符号。结合系统环境和多次结果再提出原因假设，避免只凭一次输出下结论。

实验时可重复多次，记录吞吐和切换次数，再比较不同 CPU、系统负载或采样设置。真实 HFT 系统还要考虑行情接收、排队、风险检查、网络发送和尾延迟；仅凭此循环或平均吞吐不能推断真实交易延迟。
