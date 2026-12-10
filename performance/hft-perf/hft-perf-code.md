# HFT 模拟程序：编译与源码分析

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

`uint64_t` 是 64 位无符号整数；算术溢出时按 2 的 64 次方回绕。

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

递增的 `sequence` 生成模拟价格和数量：`price` 在 100000 到 100100 之间，`quantity` 在 1 到 17 之间。状态持续传到下一次调用，最后作为 `checksum` 输出。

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

`argc` 是参数数量，`argv[1]` 是可选秒数；`strtoul` 将其转换为整数，并通过 `errno`、`end` 和范围检查拒绝无效输入。`'\0'` 是数值为 0 的字符串结束符，与字符 `'0'` 不同：`*argv[1] == '\0'` 检查空字符串；`*end != '\0'` 检查转换后是否有剩余字符，例如 `123abc` 中的 `abc`。

### 6. `main`：选择并绑定 CPU

这一段先查询线程允许使用的 CPU，再选一个绑定，减少 CPU 迁移对实验的影响。**perf 不要求绑定 CPU**；绑定也不独占 CPU，不能禁止上下文切换。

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

这是主流程的简化摘录，完整源码还检查时钟读取是否成功。每批处理 100000 条后才检查时间，减少逐条读取时钟的开销。`count++` 传入递增前的序号，并将返回值保存为下一次的 `state`。

#### `duration` 是经过的时间，不是实际占用 CPU 的时间

运行 `./performance/hft-perf/hft-perf-demo 10` 时，`duration` 为 10。程序先记录 `start`，之后每处理完一批行情，就读取 `now`，比较 `seconds_between(start, now)` 是否达到 10 秒。这个差值来自 `CLOCK_MONOTONIC`：在系统正常运行时，即使线程被调度器切换出去，时钟也继续前进；它不累计系统休眠期间的时间。

假设循环开始后经过了 10 秒，其中线程累计占用 CPU 9 秒、其余约 1 秒没有获得 CPU：下一次完成批次并检查时钟时，条件已经满足，循环就会结束。程序**不会**为了补足那 1 秒而额外计算。因此，指定 10 秒不保证程序在 CPU 上执行了 10 秒，也不保证 10 秒都在执行 `process_tick`。即使程序正在 CPU 上运行，时间也可能花在循环控制、读取时钟或内核工作上。

结束条件只在批次结束后检查，因此循环可能略超过 `duration`。程序打印的 `elapsed` 只覆盖循环，perf 的 `time elapsed` 覆盖整个命令。

### 8. `main`：计算并输出结果

```c
double elapsed = seconds_between(start, now);
printf("CPU: %d, elapsed: %.3f s, ticks: %" PRIu64 "\n", cpu, elapsed, count);
printf("throughput: %.0f ticks/s, checksum: %" PRIu64 "\n", count / elapsed, state);
return 0;
```

`%.3f` 将经过时间显示到小数点后三位，`%.0f` 将吞吐以无小数位的形式显示；它们只影响显示精度。`return 0` 表示程序正常结束。

`count / elapsed` 得到每秒处理的模拟行情数。打印发生在循环之后，避免每条行情都因输出产生额外开销。`PRIu64` 让 `printf` 使用适合当前平台的 `uint64_t` 格式。

吞吐是平均值，不包含逐笔延迟分布，也不能据此计算尾延迟。

