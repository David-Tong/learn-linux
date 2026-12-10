# Linux sar：查看系统活动与历史性能数据

`sar`（System Activity Reporter）是 `sysstat` 工具集的一部分，用于观察 CPU、内存、磁盘、网络和调度等系统级指标。它既能实时采样，也能读取事先收集的历史数据，适合回答“故障发生时整台机器发生了什么”。具体字段与选项会随 sysstat 版本和内核变化，以本机 `man sar` 为准。

## 安装与基本用法

```bash
# Debian / Ubuntu
sudo apt install sysstat

# RHEL / Fedora 系发行版，按实际环境选择包管理器
sudo dnf install sysstat

sar -V
sar -u 2 5
```

最后一条命令每隔 2 秒报告一次 CPU 活动，共报告 5 次；省略次数时通常会持续采样，按 `Ctrl+C` 结束。输出中的 `Average` 是采样期间的平均值，可能掩盖短暂的峰值。sar 的多数速率和百分比是两个采样点之间的统计，不是瞬时值；应按故障持续时间选择采样间隔。

## CPU 和调度

```bash
sar -u 1 5             # 全部 CPU 的总体使用情况
sar -P ALL 1 5         # 每个逻辑 CPU 的使用情况
sar -q 1 5             # 运行队列和系统负载
sar -w 1 5             # 进程创建和上下文切换速率
```

CPU 报告常见列：`%user` 是用户态执行比例，`%system` 是内核态执行比例，`%iowait` 是 CPU 空闲且存在未完成磁盘 I/O 时的比例，`%steal` 是虚拟机等待宿主机分配虚拟 CPU 的比例，`%idle` 是空闲比例。`%iowait` 并非所有进程等待 I/O 的时间，也不能单独证明磁盘是瓶颈。

`-P ALL` 可以发现总体平均值掩盖的单核繁忙。`-q` 中的 `runq-sz` 表示运行队列中的任务数，负载均值还包含不可中断睡眠任务；应结合 CPU 数量、趋势和应用延迟判断，不能简单把负载均值当成 CPU 使用率。上下文切换多也不一定异常，需结合线程数和工作负载。

## 内存与分页

```bash
sar -r 1 5             # 内存使用情况
sar -S 1 5             # swap 使用情况
sar -B 1 5             # 分页活动
sar -W 1 5             # swap 换入、换出速率
```

`-r` 的具体列和内存使用率计算方式可能因版本而异；文件缓存和缓冲区是可回收内存，不能仅凭空闲内存少就判断内存不足。swap 已使用也不一定表示当前存在压力，应结合 `-W` 的持续换入换出、`-B` 的分页活动、应用延迟和可用内存分析。分页计数不等于磁盘 I/O 次数。

## 磁盘和网络

```bash
sar -b 1 5             # 系统总体块设备 I/O
sar -d -p 1 5          # 按块设备查看，尽量显示可读设备名
sar -n DEV 1 5         # 各网络接口的流量和包速率
sar -n EDEV 1 5        # 各网络接口的错误和丢包统计
```

磁盘报告中的 `tps` 是每秒传输请求数，`await` 是请求平均耗时，通常包括排队和服务时间，`%util` 表示设备有未完成 I/O 的时间比例。并行设备或虚拟设备的 `%util` 接近 100% 不一定意味着吞吐已达上限，应结合延迟、队列、吞吐量及设备拓扑。网络报告通常包含接收和发送的包及数据速率；留意实际列名和单位，并结合网卡速率、错误和丢包判断。

## 保存与查看历史数据

历史报告依赖事先启用的周期采集：通常由 `sa1` 调用 `sadc` 收集数据，再由定时器或 cron 周期运行。仅安装 `sysstat` 不一定会自动启用采集；服务名称、配置和历史文件路径因发行版而异。先检查本机的 sysstat 定时器或 cron 配置、采集间隔和保留期限。历史文件中没有采集的指标无法事后补回。

```bash
systemctl list-timers '*sysstat*'   # 使用 systemd 的系统
ls /var/log/sysstat/                # 常见路径；有些系统使用 /var/log/sa/

# 假设该文件存在，读取 16 日的数据；文件名也可能包含完整日期
sar -u -f /var/log/sysstat/sa16
sar -r -f /var/log/sysstat/sa16
sar -n DEV -s 09:00:00 -e 10:00:00 -f /var/log/sysstat/sa16
```

也可以自行短时间采样并保存二进制数据：

```bash
sar -o sar-test.data 1 10 > /dev/null
sar -u -f sar-test.data
```

`-o` 写入的是供 sar 读取的数据文件，并非纯文本。可用 `sadf` 导出，选项依本机版本而定，例如 `sadf -d sar-test.data -- -u` 输出分号分隔的数据。分析历史数据时注意时间范围、采样间隔、时区和机器重启；不要用长间隔平均值排除短时尖峰。

## 一次排查示例

假设服务在某个时间段变慢：先从应用监控确定故障窗口，再读取该窗口的历史 CPU、运行队列、内存、磁盘和网络报告。如果某个 CPU 核心持续繁忙，可以用 `pidstat` 找到相关进程和线程，再用 [perf](linux-perf.md) 采样代码热点；如果磁盘延迟同时升高，则结合 `iostat`、设备拓扑和应用 I/O 进一步调查。`sar` 提供系统级相关性，不能独自证明根因，也不能替代进程级或请求级数据。

## 参考资料

- [sysstat 项目 sar 手册](https://github.com/sysstat/sysstat/blob/master/man/sar.in)
- [sysstat 常见问题](https://github.com/sysstat/sysstat/blob/master/FAQ.md)
- 本机手册：`man sar`、`man sadf`、`man sa1` 和 `man sysstat`
