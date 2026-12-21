# 查看块设备、文件系统、超级块和挂载点

磁盘上的分区表描述分区位置；分区或逻辑卷上可以创建文件系统。文件系统的超级块记录整体元数据；挂载后，用户通过目录访问文件。

以下设备名和输出仅作示例，请根据实际情况替换；不同 Linux 发行版和工具版本的输出可能不同。

| 命令 | 查看内容 |
| --- | --- |
| `lsblk` | 块设备、分区、文件系统类型和挂载点 |
| `blkid` | 文件系统或其他设备签名、UUID、标签 |
| `parted` | 磁盘分区表和分区布局 |
| `findmnt` | 挂载关系、文件系统类型和挂载选项 |

`lsblk` 和 `blkid` 能显示从文件系统签名识别出的部分信息，但不会展示完整的超级块；`parted` 查看分区表，`findmnt` 查看挂载关系。查看 ext 超级块详情可使用 `dumpe2fs -h` 或 `tune2fs -l`。

## lsblk：查看块设备

```bash
lsblk
lsblk -f
lsblk -o NAME,PATH,SIZE,TYPE,FSTYPE,UUID,MOUNTPOINTS
```

`lsblk -f` 示例：

```text
NAME   FSTYPE FSVER LABEL UUID                                 MOUNTPOINTS
sda
├─sda1 vfat   FAT32       1111-2222                            /boot/efi
└─sda2 ext4   1.0         12345678-1234-1234-1234-123456789abc /
```

`sda1` 和 `sda2` 是磁盘 `sda` 的分区；`FSTYPE` 是识别出的文件系统类型，`UUID` 是文件系统标识，`MOUNTPOINTS` 是挂载点。LVM 环境中还可能看到分区、物理卷和逻辑卷的层次。

设备刚发生变化时，udev 信息可能尚未更新，可以先运行 `sudo udevadm settle`。旧版本可能不支持 `MOUNTPOINTS`，具体选项见本机手册。

## blkid：识别文件系统签名

```bash
sudo blkid /dev/sda2
sudo blkid -p /dev/sda2
```

示例输出：

```text
/dev/sda2: UUID="12345678-1234-1234-1234-123456789abc" TYPE="ext4" PARTUUID="aaaaaaaa-02"
```

`TYPE` 是识别出的类型，`UUID` 通常是文件系统 UUID；`PARTUUID` 是分区标识，属于分区表层次，与文件系统 UUID 不同。设置了标签时还可能显示 `LABEL`。`-p` 直接进行低级探测；普通查询可能使用缓存，权限不足也可能影响结果。没有识别到签名不代表设备为空。

`TYPE` 也可能是 `LVM2_member` 或 `crypto_LUKS` 等其他签名，并不一定是普通文件系统。上述信息不能代替完整的超级块检查。

## parted：查看分区表

```bash
sudo parted /dev/sda print
sudo parted /dev/sda unit MiB print
```

示例输出：

```text
Disk /dev/sda: 51200MiB
Partition Table: gpt
Number  Start    End       Size      File system  Name  Flags
 1      1.00MiB  513MiB    512MiB    fat32              boot, esp
 2      513MiB   51200MiB  50687MiB  ext4
```

这里查看的是整块磁盘 `/dev/sda` 的 GPT 分区表、分区位置和大小；`unit MiB` 指定显示单位。`File system` 列是识别出的类型，可能为空，并不是超级块详情。分区大小也不一定等于其中的文件系统大小。

上述 `print` 是查看操作；`parted` 的其他子命令可以修改分区表，操作前应确认目标并备份。

## findmnt：查看挂载关系

```bash
findmnt
findmnt --target /var/log
findmnt -no SOURCE,FSTYPE,TARGET,OPTIONS --target /
findmnt --fstab
```

`--target /var/log` 查找包含该路径的挂载点，即使 `/var/log` 本身不是挂载点也适用。根目录示例：

```text
/dev/sda2 ext4 / rw,relatime
```

这表示当前挂载命名空间中，`/` 的来源为 `/dev/sda2`，类型为 ext4，后面是挂载选项。来源也可能是网络地址、设备映射器或 `tmpfs`。默认查看当前挂载信息；`--fstab` 查看 `/etc/fstab` 的配置，配置不代表当前一定已挂载。容器中的挂载视图可能与宿主机不同。

## 查看 ext 超级块详情

先确认挂载来源和类型，再对实际的 **ext2/3/4 文件系统设备**查看：

```bash
findmnt -no SOURCE,FSTYPE --target /
lsblk -f
sudo dumpe2fs -h /dev/sda2
# 或者
sudo tune2fs -l /dev/sda2
```

输出可能包含 `Filesystem UUID`、`Block count`、`Block size`、`Inode count` 和 `Filesystem features`。块数乘块大小可以计算文件系统的总字节数；inode 总数不等于已使用的文件数。这些工具针对 ext 系列，不能直接用于 XFS 等其他文件系统。已挂载且正在变化的文件系统，其磁盘元数据读数可能过时或不一致。更多示例见 [e2fsprogs](e2fsprogs.md)。

## 内核如何读取超级块

### 挂载一个 ext4 文件系统

假设 `/dev/sdb1` 是一个已经创建好的 ext4 文件系统，且没有挂载到其他位置。先确认设备和类型，再将它挂载到空目录：

```bash
lsblk -f
sudo blkid /dev/sdb1
sudo mkdir -p /mnt/data
sudo mount -t ext4 /dev/sdb1 /mnt/data
findmnt --target /mnt/data
```

示例中，`mount` 把设备 `/dev/sdb1` 挂载到 `/mnt/data`；`-t ext4` 指定文件系统类型。挂载成功后，`findmnt` 会显示来源、类型、挂载点和选项。设备名仅是示例，实际操作前应确认设备及目录；挂载期间目录中原有的内容会被遮住。

处理挂载请求时，内核的 ext4 驱动读取 `/dev/sdb1` 上的超级块并检查文件系统，再建立根目录供 `/mnt/data` 访问。主超级块的位置是**从 `/dev/sdb1` 的起点算起偏移 1024 字节**，不是从整块磁盘 `/dev/sdb` 的起点算起。下面的流程进一步说明内核做了什么。

使用完毕后，离开该挂载点，并在没有进程使用它时卸载：

```bash
cd /
sudo umount /mnt/data
```

### 挂载时的读取过程

以块设备上的 ext4 为例，挂载时的过程可以概括为：

```text
mount 请求 → VFS 选择 ext4 文件系统驱动
           → ext4 通过块设备读取并解析磁盘超级块
           → 检查格式、特性和必要的元数据
           → 初始化内存中的文件系统状态，建立根目录并完成挂载
```

ext4 的主超级块从文件系统起始位置偏移 1024 字节处开始，超级块结构本身为 1024 字节；这里的起点是文件系统所在设备或分区的起点，不一定是整块磁盘的起点。超级块包含块数、inode 数、块大小、UUID 和特性标志等信息，部分块组还保存备用副本。具体布局见 [Linux 内核 ext4 块组文档](https://docs.kernel.org/6.17/filesystems/ext4/blockgroup.html)和[超级块字段文档](https://docs.kernel.org/6.17/filesystems/ext4/super.html)。

内核通过块层和缓存读取数据；缓存命中时不一定发生实际设备 I/O。驱动验证魔数、特性及适用的校验信息，并读取其他必要元数据；不支持的特性或损坏可能导致挂载失败，或使文件系统只能以只读方式挂载。如果需要日志恢复，驱动也会在挂载过程中处理。细节依文件系统、挂载选项和内核版本而异。

磁盘上的 ext4 超级块和内核中的 VFS `struct super_block` 不是同一个结构：前者是文件系统格式定义的持久化数据，后者是内核运行时管理已挂载文件系统的通用对象，ext4 还维护自己的内存状态。运行中状态可能尚未同步到磁盘，因此磁盘上的数值与内存中的实时状态不一定完全一致。

### tune2fs 和 dumpe2fs 走哪条路径

`sudo dumpe2fs -h /dev/sda2` 和 `sudo tune2fs -l /dev/sda2` 是用户空间程序。它们打开指定设备，通过内核提供的文件和块设备 I/O 接口读取数据，再由 e2fsprogs 的代码解析 ext 元数据并格式化输出；它们不是要求已挂载的 ext4 驱动把内存中的 VFS 超级块直接打印出来。读取同样可能命中内核缓存，不保证每次都访问物理介质。

`dumpe2fs -h` 只显示超级块信息；不加 `-h` 还显示块组信息。`tune2fs -l` 列出超级块内容；`tune2fs` 的其他选项可以修改文件系统参数。上面的查看命令是只读用途，但对正在变化的已挂载文件系统读取时，输出可能过时或不一致；需要一致的离线视图时，应使用已卸载的文件系统或一致性快照，并确认目标设备。

想查看已挂载文件系统的容量统计，可以执行 `df -h /路径` 或 `stat -f /路径`。这些命令通过文件系统统计接口获取内核运行时提供的数据，而不是展示完整磁盘超级块；它们与上述工具的输出可能因缓存、更新时机和统计口径而不同。


## 常用排查顺序

1. `findmnt --target /path`：确认路径所属的挂载点和文件系统。
2. `lsblk -f`、`sudo blkid <设备>`：确认设备层次、类型和 UUID。
3. `sudo parted <整块磁盘> print`：需要分区布局时查看分区表。
4. 对 ext 文件系统用 `sudo dumpe2fs -h <文件系统设备>` 查看超级块。

尖括号表示占位符，执行时请替换为实际路径。可用 `man lsblk`、`man blkid`、`man parted`、`man findmnt`、`man dumpe2fs` 和 `man tune2fs` 查看本机手册。
