# /sys：查看内核设备模型

`/sys` 通常是 sysfs 虚拟文件系统的挂载点。sysfs 将内核中的设备、驱动、总线及其他内核对象组织成目录和属性文件，帮助用户空间发现设备和读取或设置部分属性。它不是保存普通文件的磁盘目录，内容由内核提供，会随设备和内核配置变化。

```bash
findmnt /sys
ls /sys
ls /sys/class/net          # 网络接口
cat /sys/class/net/lo/mtu  # 回环接口的 MTU
ls /sys/block              # 块设备
```

## 目录如何组织

| 路径 | 用途 |
| --- | --- |
| `/sys/devices` | 内核设备层次结构，包含设备及其属性 |
| `/sys/bus` | 按总线组织设备和驱动，例如 PCI、USB |
| `/sys/class` | 按功能分类，例如网络接口、块设备和电源 |
| `/sys/block` | 块设备入口 |
| `/sys/module` | 已加载模块及部分模块参数 |
| `/sys/kernel` | 内核相关对象和接口 |

许多分类目录使用符号链接指向 `/sys/devices` 中的实际设备目录，同一设备因此可以从多个角度访问：

```bash
readlink -f /sys/class/net/lo
ls -l /sys/class/net/lo
```

具体目录和属性取决于硬件、驱动和内核版本。设备移除后，对应项目也可能消失。

## 属性与设备管理

属性文件通常提供简单的文本值，有些可写。写入可触发内核操作，权限和实际效果由对应接口决定；不要把它当作修改普通配置文件。运行时设置的持久性也取决于具体接口和系统配置。`udev` 等用户空间组件利用设备信息和事件管理设备节点及规则；`/dev` 中的设备节点与 `/sys` 中描述设备的属性是不同接口。

## 与 /proc 的区别

`/proc` 主要提供进程信息和各种内核运行状态，`/sys` 主要呈现内核对象、设备及其关系；两者都有其他用途，也都可能包含可写接口。容器中 `/sys` 常受挂载和权限限制；容器共享宿主机内核，能看到哪些设备取决于配置，不能假定它拥有独立内核。参见 [/proc 介绍](../proc/proc.md)和[容器文件系统介绍](../docker/container-filesystem-kernel.md)。

进一步阅读：[Linux 内核 sysfs 文档](https://docs.kernel.org/filesystems/sysfs.html)。
