# eBPF 实验：改变内核函数的返回结果

在[系统调用计数实验](ebpf-lab.md)中，我们只观察系统调用。这次使用 bpftrace 的 `override()`，让内核跳过被探测的函数，向调用者返回指定值。

实验针对 `getuid`：成功时，`id -ru` 会看到 `4194304`，而不是原来的真实 UID。改变的是这次调用看到的结果，账户和进程的实际凭据不会改变；停止 bpftrace 后探针解除。

## 环境和限制

使用有 sudo 权限的隔离 Linux 测试虚拟机，安装 bpftrace 和 GNU coreutils。示例针对 `x86_64` 的 `__x64_sys_getuid`，其他架构的函数名可能不同。

内核须支持 kprobe 和 `CONFIG_BPF_KPROBE_OVERRIDE`，目标函数还必须允许错误注入（`ALLOW_ERROR_INJECTION`）。不同内核、bpftrace 版本和安全策略可能导致附加失败或探针不生效；列出函数或启用配置都不保证实验成功。

```bash
uname -m
bpftrace --version
sudo bpftrace -l 'kprobe:__x64_sys_getuid'
grep CONFIG_BPF_KPROBE_OVERRIDE /boot/config-$(uname -r) 2>/dev/null
```

这些命令只检查环境，不修改返回值。`-l` 查询可列出的探测点；没有输出表示该查询没有列出目标，并不单独证明实际附加一定失败。`CONFIG_BPF_KPROBE_OVERRIDE=y` 表示配置项开启，不代表目标函数一定可用。最后一条没有输出也可能是配置文件不存在或无法读取，因为 `2>/dev/null` 隐藏了错误。

## 1. 记录正常结果

在终端 B 以普通用户运行：

```bash
id -ru
```

例如输出 `1000`。`-r` 指定真实 UID；GNU `id -u` 默认显示的是有效 UID，通常调用 `geteuid`，与本实验探测的 `getuid` 不同。两者平时可能同为 `1000`，但不能因此互换。

## 2. 附加探针并测试

在终端 A 运行，保持程序运行：

```bash
sudo bpftrace --unsafe -e 'kprobe:__x64_sys_getuid /comm == "id"/ { @hits = count(); override(4194304); }'
```

其中 `comm == "id"` 过滤短命令名为 `id` 的任务，`@hits` 记录动作块命中次数，`override(4194304)` 指定替代返回值。该过滤会匹配系统中所有同名任务，因此应在隔离环境运行。

等待显示 `Attached 1 probe` 或附加完成的提示，再在终端 B 以普通用户运行：

```bash
id -ru
```

如果探针命中且覆盖生效，预期输出 `4194304`。附加提示本身不证明探针已命中；若出现 `not traceable` 警告，也需要通过实际测试确认结果。

实际运行中，在启动探针前后分别执行 `id -ru`，观察到：

```text
# 探针启动前
1000

# 探针运行期间
4194304
```

第二次输出说明这次测试中返回值覆盖生效，即使附加时出现了 `not traceable` 警告。它并不表示真实 UID 已被修改。

## 3. 停止并验证

在终端 A 按 Ctrl-C，查看 `@hits`，然后在终端 B 再运行 `id -ru`。正常情况下，探针解除后会重新显示步骤 1 的 UID，例如 `1000`。计数表示动作块被执行过；输出的 UID 才能验证用户程序是否看到了预期结果。

## 为什么之前没有成功？

之前探测的是 `__x64_sys_getuid`，测试却使用了 `id -u`。GNU `id -u` 查询有效 UID，而 `id -ru` 查询真实 UID；当前 GNU coreutils 对这两种情况分别调用 `geteuid()` 和 `getuid()`。因此，即使两个 UID 都是 `1000`，原测试也可能根本没有调用被探测的函数。这是原实验中的命令不匹配，请改用 `id -ru` 重试。

之前还观察到：目标没有被 `bpftrace -l` 列出，附加时出现 `not traceable` 警告，随后显示 `Attached 1 probe`；`id -u` 输出 `1000`，退出后没有 `@hits`。这些结果证明没有观察到动作块命中，但**不能确定**修正命令后目标函数一定能被探测或允许覆盖。请在探针运行期间测试 `id -ru`，再检查退出时的计数。

如果 `id -ru` 仍没有命中，先确认两终端的执行顺序和架构，再查看可列出的相关探测点：

```bash
uname -m
sudo bpftrace -l 'kprobe:*getuid*'
```

还可以用 `strace -e trace=getuid,geteuid id -ru` 查看本机 `id` 实际发出的调用（需要安装 strace）。若能看到 `getuid()`，却仍没有命中，继续检查目标符号、kprobe 支持和权限；若没有看到，则根据实际输出检查本机 `id` 实现。相似函数名不一定具有相同语义，也不一定允许错误注入，不能直接替换。

参考：[GNU coreutils 的 id 实现](https://github.com/coreutils/coreutils/blob/master/src/id.c)、[bpftrace override 文档](https://github.com/bpftrace/bpftrace/blob/master/docs/stdlib.md)、[bpftrace 命令参考](https://github.com/bpftrace/bpftrace/blob/master/man/adoc/bpftrace.adoc)。
