# eBPF 实验：用 bpftrace 观察系统调用

本实验使用 bpftrace 和 `raw_syscalls:sys_enter` tracepoint，先统计系统调用进入次数，再按命令名聚合，最后只观察指定进程。先阅读 [eBPF 介绍](ebpf.md) 可了解验证器、挂载点和 map。

## 环境准备

建议使用有管理员权限的 Ubuntu 测试虚拟机，以下命令在 Linux 的 Bash 中执行。内核需要支持 BPF 和相应 tracepoint；容器、WSL 或受限制的虚拟机可能无法加载或附加程序。实验会观察系统范围的活动，请勿在不允许采集的机器上运行。

```bash
sudo apt update
sudo apt install bpftrace
uname -r
bpftrace --version
sudo bpftrace -l 'tracepoint:raw_syscalls:sys_enter'
sudo bpftrace -lv 'tracepoint:raw_syscalls:sys_enter'
```

最后两条用于确认事件存在并查看本机字段；若没有列出事件，先检查 tracefs、内核配置和权限。不同发行版的包版本可能不同。示例使用常见语法，遇到语法差异时以本机 `man bpftrace` 为准。

## 1. 统计系统调用次数

在终端 A 运行：

```bash
sudo bpftrace -e 'tracepoint:raw_syscalls:sys_enter { @calls = count(); }'
```

等待出现 `Attaching ...` 后，在终端 B 产生一些活动：

```bash
ls /tmp >/dev/null
cat /etc/hostname >/dev/null
```

回到终端 A 按 Ctrl-C，程序退出时会打印类似结果（数字仅作说明）：

```text
@calls: 1248
```

这个数字包含采集期间全系统的系统调用进入事件，包括其他进程的活动，不只是终端 B 的两条命令。它不区分调用种类，也不表示成功次数。`count()` 在 map 中聚合；程序退出后其未固定的资源通常会随引用关闭而释放。

## 2. 按命令名统计

```bash
sudo bpftrace -e 'tracepoint:raw_syscalls:sys_enter { @calls[comm] = count(); }'
```

等待附加完成，在另一终端运行 `ls /tmp`、`cat /etc/hostname`，再按 Ctrl-C 查看类似结果：

```text
@calls[cat]: 96
@calls[ls]: 142
```

`comm` 是当前任务的短命令名，不是完整命令行；同名任务会合并，名称也可能被截断。由于程序运行很快，实际数字和其他条目会不同。计数按事件发生时的当前任务归类，并不能单凭此结果判断系统调用耗时。

## 3. 只观察一个进程

在终端 B 启动一个持续运行的测试进程并记下 PID：

```bash
sleep 300 &
echo "测试进程 PID: $!"
```

在终端 A 把下面的 `12345` 替换为实际 PID，启动采集：

```bash
sudo bpftrace -e 'tracepoint:raw_syscalls:sys_enter /pid == 12345/ { @calls[comm] = count(); }'
```

等待附加完成后，在终端 B 唤醒该测试进程，让它退出：

```bash
kill "$!"
```

终端 A 按 Ctrl-C 查看结果。`sleep` 大部分时间处于休眠，采集开始后事件可能很少；如果没有结果，请确认 PID、附加完成时机以及进程是否仍在运行。过滤表达式中的 `pid` 是进程 ID；本例中 `sleep` 为单线程进程。`$!` 必须在启动该后台任务的同一个 Bash 中使用，且期间不要启动其他后台任务。此步骤结束后测试进程已退出。

## 结果解读与排查

- `Permission denied` 或加载失败：检查 sudo、内核配置、capability、LSM 及容器限制；root 也不保证拥有所有必需权限。
- 找不到 tracepoint：重新运行 `-l` 和 `-lv`，检查 tracefs 是否可见；事件和字段以本机为准。
- 数值与预期不同：前两个实验是系统范围采集；后台任务、采集时间和程序启动时机都会影响结果。
- 输出为空：确认先出现附加完成提示，再触发事件；对短命进程尤其重要。

采集高频事件本身会消耗 CPU。先在测试环境运行，缩短采集时间并过滤目标；不要把一次计数当作性能瓶颈或因果关系的证明。

参考：[bpftrace 语言参考](https://bpftrace.org/docs/release_023/language)、[bpftrace 示例](https://bpftrace.org/one-liners)。
