# bpftrace 与 perf：如何选择

[系统调用计数实验](ebpf-lab.md)用 bpftrace 在事件发生时执行小程序并聚合结果。perf 是 Linux 的性能分析工具集，擅长性能计数、采样和离线分析。两者都能使用部分相同的内核事件，适合的问题有所不同。

| 问题 | bpftrace | perf |
| --- | --- | --- |
| 常见用途 | 按条件追踪事件、自定义聚合、关联事件 | 硬件计数、CPU 热点采样、调用栈分析 |
| 使用方式 | 编写短脚本，内核中的 BPF 程序处理事件 | `perf stat` 汇总计数，`perf record` 采样，`perf report` 分析 |
| 数据处理 | 常在内核侧过滤和聚合，再输出结果 | 可以汇总计数或记录样本到 `perf.data` 后分析 |
| 硬件性能事件 | 支持部分硬件事件的采样 | 对 PMU 事件、计数和采样提供丰富支持 |
| 自定义逻辑 | 脚本语言适合按字段过滤、分组和计算 | 提供事件过滤和分析选项；复杂关联通常需要其他工具 |
| 内核行为 | 特定探针和 helper 可有限改变行为，如 `override()` | 主要用于测量和分析 |

两者并非完全隔离：bpftrace 可以使用硬件性能事件；perf 也能使用 tracepoint，部分功能可以利用 BPF。性能开销取决于事件频率、过滤、采样率和输出量，不能简单断言哪一个总是更轻。

## 动手比较：同一个系统调用事件

在 Ubuntu 测试机上安装 `bpftrace` 和与运行内核兼容的 `perf` 包（包名因发行版和内核版本而异）。确认 tracepoint 可用：

```bash
sudo bpftrace -l 'tracepoint:raw_syscalls:sys_enter'
sudo perf list 'raw_syscalls:sys_enter'
```

先用 bpftrace 在系统范围按命令名计数，几秒后按 Ctrl-C：

```bash
sudo bpftrace -e 'tracepoint:raw_syscalls:sys_enter { @calls[comm] = count(); }'
```

再用 perf 对同一事件做系统范围的五秒计数：

```bash
sudo perf stat -a -e raw_syscalls:sys_enter -- sleep 5
```

前者按任务的短命令名分组，后者报告整个测量区间的总数。两次运行时间不同、后台负载不同，而且第一条是手动停止，因此数字不应直接视为相同负载下的对照实验。它们统计入口事件，不代表成功次数或耗时。

## 分析 CPU 热点

需要知道 CPU 时间花在哪里时，可在测试环境中采样并查看报告：

```bash
sudo perf record -F 99 -g -- sleep 10
sudo perf report
```

把 `sleep 10` 替换为实际工作负载，或按 `perf record` 手册选择已有进程。`-g` 请求调用栈，栈的完整性受二进制构建选项、展开方式和权限影响；采样结果是估计值。命令会在当前目录生成 `perf.data`。硬件事件、虚拟机 PMU、`perf_event_paranoid`、权限及内核配置会影响可用性。

如果问题是“哪些进程调用了某个事件、分布如何”，先考虑 bpftrace；如果是“CPU 热点在哪、指令和缓存表现如何”，先考虑 perf。复杂排查可以先用 perf 定位热点，再用 bpftrace 针对相关事件深入观察。

参考：[bpftrace 语言文档](https://bpftrace.org/docs/release_023/language)、[内核文档中的 bpftrace 与 perf 示例](https://docs.kernel.org/next/bpf/redirect.html)、[perf record 手册](https://man7.org/linux/man-pages/man1/perf-record.1.html)。
