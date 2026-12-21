# 从 PCI 控制器找到块设备和文件系统

查看存储设备时，可以从硬件、块设备和文件系统三个层次入手：

```text
PCI 存储控制器 → 内核识别的块设备 → 分区或其他存储层 → 文件系统 → 挂载点
```

这只是常见路径：USB、虚拟磁盘和网络存储不一定能直接对应一个 PCI 磁盘控制器；LVM、加密和 RAID 等还可能增加层次。`lspci` 列的是 PCI 设备，通常显示存储控制器，而不是控制器后面的每块磁盘。`lsblk` 列的是内核识别到的块设备。下面的输出和设备名均为示例。

## 1. 用 lspci 查看存储控制器

```bash
lspci
lspci | grep -iE 'storage|sata|raid|nvme|scsi'
lspci -nnk
```

例如：

```text
03:00.0 Non-Volatile memory controller: Example NVMe Controller [1234:5678]
        Kernel driver in use: nvme
        Kernel modules: nvme
```

`03:00.0` 是 PCI 地址；方括号中的数字是厂商和设备 ID；`Kernel driver in use` 是当前使用的驱动。`-nnk` 同时显示名称、数字 ID 和内核驱动信息。过滤命令只是按文本筛选，可能漏掉名称不匹配的控制器。

若要查看某个 PCI 设备的详情：

```bash
lspci -s 03:00.0 -nnk
```

`lspci` 常由 `pciutils` 软件包提供。如果没有显示某块磁盘，不能因此断定磁盘不存在：PCI 设备可能是 SATA、RAID 或 NVMe 控制器，磁盘本身要继续用块设备工具确认。

## 2. 用 lsblk 查看磁盘和分区

```bash
lsblk
lsblk -o NAME,PATH,SIZE,TYPE,TRAN,MODEL
lsblk -f
```

例如：

```text
NAME        SIZE TYPE FSTYPE      UUID                                 MOUNTPOINTS
nvme0n1     100G disk
├─nvme0n1p1   1G part vfat        1111-2222                            /boot/efi
└─nvme0n1p2  99G part LVM2_member aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee
  └─vg-root   80G lvm  ext4        12345678-1234-1234-1234-123456789abc /
```

`disk` 是磁盘或磁盘类设备，`part` 是分区，`lvm` 是逻辑卷；树形结构展示它们之间的依赖。这里第二个分区是 LVM 物理卷，ext4 文件系统位于其上方的逻辑卷，而不是直接位于分区上。`FSTYPE` 显示识别出的类型，`UUID` 是相应层的标识，`MOUNTPOINTS` 是挂载点。

`TRAN` 和 `MODEL` 有助于识别传输方式和型号，但可能为空。设备名不是永久标识，重启或设备变化后可能改变。部分列在旧版工具中不可用；设备刚出现时，可先运行 `sudo udevadm settle` 等待 udev 完成处理。

## 3. 将 PCI 控制器和块设备关联起来

对 NVMe 设备，可以查看 sysfs 中的设备路径：

```bash
readlink -f /sys/class/block/nvme0n1/device
lsblk -o NAME,PATH,HCTL,TRAN,MODEL
```

例如路径可能包含：

```text
/sys/devices/pci0000:00/0000:00:01.0/0000:03:00.0/nvme/nvme0/nvme0n1
```

其中 `0000:03:00.0` 对应上面 `lspci` 的 `03:00.0`，因此可以沿 sysfs 路径把该块设备关联到 PCI 控制器。实际路径和拓扑依硬件及驱动而异；SATA、SCSI、USB 和虚拟设备可能有不同的中间层。分区、LVM 和 RAID 的设备层次应结合 `lsblk` 查看，不能只凭名称推断。

## 4. 找到设备上的文件系统

```bash
lsblk -f
sudo blkid /dev/mapper/vg-root
findmnt -no SOURCE,FSTYPE,TARGET --target /
```

例如：

```text
/dev/mapper/vg-root: UUID="12345678-1234-1234-1234-123456789abc" TYPE="ext4"
/dev/mapper/vg-root ext4 /
```

`blkid` 探测指定设备的签名；`findmnt --target /` 找到包含指定路径的当前挂载点，并显示来源和类型。若要从某个目录反查，应把 `/` 换成目标路径。文件系统可能尚未挂载，此时 `lsblk -f` 或 `blkid` 仍可能识别到它，但 `findmnt` 不会显示该设备的当前挂载。

`blkid` 可能受权限或缓存影响；`sudo blkid -p <设备>` 可直接进行低级探测。没有识别到签名不代表设备为空。文件系统 UUID 与分区的 `PARTUUID` 也不是同一个标识。网络文件系统、`tmpfs` 和容器中的叠加文件系统可能没有对应的本地块设备；`findmnt` 显示的是当前挂载命名空间的视图。

如果要查看分区起止位置，可以对**整块磁盘**执行 `sudo parted /dev/nvme0n1 print`。查看 ext 文件系统的超级块详情，可对确认后的**文件系统设备**使用 `sudo dumpe2fs -h <设备>`。这些操作和 inode 查看方法详见 [文件系统查看文档](../file-system/filesystem-inspection.md)。

## 从路径反查的顺序

1. `findmnt --target /path`：确认路径所在挂载点、来源和文件系统类型。
2. `lsblk -f`：查找该来源及其下层设备、分区和文件系统。
3. `lsblk -o NAME,PATH,SIZE,TYPE,TRAN,MODEL`：识别底层磁盘。
4. 需要关联 PCI 硬件时，查看该磁盘的 sysfs 设备路径，再用 `lspci -nnk` 对照 PCI 地址。

尖括号是占位符，执行前请换成实际设备。可使用 `man lspci`、`man lsblk`、`man blkid` 和 `man findmnt` 查询本机支持的选项。
