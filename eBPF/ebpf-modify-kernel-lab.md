# eBPF 实验：改变内核函数的返回结果

在[系统调用计数实验](ebpf-lab.md)中，`count()` 只更新 BPF map，不会自动改变系统调用的结果。本实验使用 bpftrace 的 `override()`，让符合条件的内核函数跳过执行并返回指定值，观察用户程序看到的变化。这里改变的是**临时的运行时行为**，不是修改内核源代码或内核镜像。

## 环境和限制

建议在有 sudo 权限的隔离测试虚拟机中运行。示例针对 x86-64 Linux，使用 `__x64_sys_getuid`；其他架构的函数名不同。需要安装 bpftrace 和 `id`（通常来自 coreutils）。

`override()` 需要 kprobe、`CONFIG_BPF_KPROBE_OVERRIDE`，并且目标函数必须允许错误注入（`ALLOW_ERROR_INJECTION`）。即使有 root 权限，也可能由于内核配置、安全策略或虚拟化限制而无法使用。函数名称可用不代表一定允许覆盖。bpftrace 版本和内核不同，实验可能无法运行；不要尝试绕过这些限制。

```bash
uname -m
bpftrace --version
sudo bpftrace -l 'kprobe:__x64_sys_getuid'
grep CONFIG_BPF_KPROBE_OVERRIDE /boot/config-$(uname -r) 2>/dev/null
```

配置文件不存在时，最后一条命令没有输出，并不能据此判断配置是否开启。若函数未列出或加载失败，检查内核配置及权限；并非所有系统都支持该示例。

## 1. 记录正常结果

在终端 B 执行：

```bash
id -u
```

记下当前用户的真实 UID，例如 `1000`。不要以 root 运行这个测试命令。

## 2. 覆盖返回值

在终端 A 运行：

```bash
sudo bpftrace --unsafe -e 'kprobe:__x64_sys_getuid /comm == "id"/ { @hits = count(); override(4194304); }'
```

等待 `Attaching ...` 后，在终端 B 再次执行：

```bash
id -u
```

若内核支持且程序成功附加，预期输出 `4194304`。返回值由探针替代，`id` 看到的 UID 随之改变。`@hits` 记录命中次数；它与 `override()` 是两个独立操作，计数本身不会触发修改。`comm == "id"` 会匹配系统中所有短命令名为 `id` 的任务，而不只匹配终端 B，因此仅在隔离环境中运行。

这不是修改账户的真实 UID 或权限凭据，也不是让进程获得新的权限。`override()` 跳过被探测函数并返回给定值；它只能用于内核允许错误注入的函数，不能任意修改任何系统调用或内核内存。

## 3. 停止并验证恢复

在终端 A 按 Ctrl-C，查看 `@hits`；退出后探针解除。回到终端 B 再运行 `id -u`，应重新看到步骤 1 的 UID。若没有命中，确认附加完成后才执行测试，并检查命令名、架构与内核支持。

## 延伸

其他 eBPF 程序类型可在各自允许的范围内影响行为，例如 XDP 程序可以对入站数据包返回 `XDP_DROP`。不同类型的挂载点、允许操作和返回值语义不同；不能把本实验的 `override()` 用于普通 tracepoint。若要持久修改内核逻辑，应研究内核源码、构建和部署流程，而不是依赖本实验的临时探针。

参考：[bpftrace `override()` 文档](https://bpftrace.org/docs/0.21#override)、[Linux 内核 BPF 运行文档](https://docs.kernel.org/bpf/bpf_prog_run.html)。
