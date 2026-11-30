# 将新磁盘加入 LVM 并扩展根文件系统

本文以 Ubuntu 主机为例，将两块 5G 磁盘 `/dev/sdb`、`/dev/sdc` 加入现有卷组 `ubuntu-vg`，扩展根逻辑卷 `ubuntu-lv` 和挂载在 `/` 的文件系统。命令需要在目标 Linux 主机上执行。

## 理解当前结构

```text
/dev/sda3 ── PV ──┐
/dev/sdb  ── PV ──┼── VG: ubuntu-vg ── LV: ubuntu-lv ── 文件系统: /
/dev/sdc  ── PV ──┘
```

PV（物理卷）为 VG（卷组）提供空间；LV（逻辑卷）从 VG 分配空间；文件系统建立在 LV 上。`lsblk` 中的 `ubuntu--vg-ubuntu--lv` 是 device mapper 转义后的名称，下面使用路径 `/dev/ubuntu-vg/ubuntu-lv`。

现有 `/dev/sda3` 为 38G，而根 LV 为 19G，这可能意味着 VG 已有约 19G 空闲空间；仅凭 `lsblk` 不能确定，还需用 `vgs` 检查。两块新盘合计提供约 10G，实际可分配空间会因 LVM 元数据和分配单元略少。

## 1. 检查并备份

先备份重要数据，并确认备份可恢复。`pvcreate` 会在指定设备写入 LVM 元数据，可能破坏已有数据；设备名可能随重启变化，不能仅凭名称或没有挂载点就认定磁盘为空。

```bash
lsblk -o NAME,SIZE,TYPE,FSTYPE,UUID,MOUNTPOINTS,MODEL,SERIAL
sudo pvs
sudo vgs
sudo lvs -a -o +devices
findmnt -no SOURCE,FSTYPE,TARGET /
df -hT /
sudo wipefs -n /dev/sdb /dev/sdc
```

每条命令的作用如下：

- `lsblk -o NAME,SIZE,TYPE,FSTYPE,UUID,MOUNTPOINTS,MODEL,SERIAL`：列出块设备及其名称、容量、类型、文件系统类型、UUID、挂载点、型号和序列号。用它观察磁盘与分区的关系，并结合型号和序列号确认目标磁盘；某些环境可能不提供型号或序列号。
- `sudo pvs`：查看已有 LVM 物理卷，包括它们所属的卷组、容量和空闲空间。检查新磁盘是否已经是其他卷组的物理卷。
- `sudo vgs`：查看 LVM 卷组的容量和空闲空间。关注 `ubuntu-vg` 的 `VFree`，确认扩容前卷组还有多少空间可供分配。
- `sudo lvs -a -o +devices`：查看逻辑卷，并额外显示其底层使用的设备。确认 `ubuntu-lv` 属于预期的卷组，并了解它目前占用哪些物理卷；`-a` 还会显示内部逻辑卷。
- `findmnt -no SOURCE,FSTYPE,TARGET /`：查看根挂载点 `/` 的来源设备、文件系统类型和挂载点。用它确认根文件系统位于预期的逻辑卷上，并记录文件系统类型，以便选择后续扩容工具。
- `df -hT /`：显示根文件系统的类型、总容量、已用和可用空间。`-h` 以易读单位显示容量，`-T` 显示文件系统类型；记录结果，供扩容后比较。
- `sudo wipefs -n /dev/sdb /dev/sdc`：查看两块磁盘上可识别的文件系统、RAID 或分区表签名。`-n` 表示只预览、不擦除；没有发现签名也不能证明磁盘没有需要保留的数据。

结合容量、型号、序列号及虚拟机或云平台磁盘信息，确认 `/dev/sdb` 和 `/dev/sdc` 确实是允许初始化的目标磁盘，没有分区、文件系统、RAID 或其他用途；`wipefs -n` 只查看签名，不擦除。若发现已有签名、分区或不确定用途，先停下核实。确认根 LV 路径、VG 名称和文件系统类型与下文一致，否则替换为实际值。记录 `vgs` 中的 `VFree` 和 `df` 的结果，方便比较。

### 如何查看每个 PV

运行下面的命令，LVM 会为每个已发现的物理卷显示一行：

```bash
sudo pvs -o pv_name,vg_name,pv_size,pv_free
```

例如，扩容之前可能看到：

```text
  PV         VG        PSize   PFree
  /dev/sda3  ubuntu-vg  <38.00g <19.00g
```

这里 `PV` 是物理卷对应的设备路径，`VG` 是所属卷组，`PSize` 是 PV 可供 LVM 使用的容量，`PFree` 是其中尚未分配给逻辑卷的空间。具体数值以实际输出为准。PV 可以是整个磁盘，也可以是磁盘上的一个分区；此例中 `/dev/sda3` 是磁盘 `/dev/sda` 的第三个分区。

`/dev/sdb` 和 `/dev/sdc` 如果尚未初始化为 PV，就不会出现在 `pvs` 输出中；这本身不能证明磁盘为空或可以安全初始化。完成 `pvcreate` 和 `vgextend` 后，再运行同一命令，应能看到 `/dev/sda3`、`/dev/sdb` 和 `/dev/sdc` 分别占一行，且所属 VG 均为 `ubuntu-vg`。

要查看某个 PV 的详细信息，以及它的空间分配情况，可以运行：

```bash
sudo pvdisplay /dev/sda3
sudo pvs --segments -o pv_name,pvseg_start,pvseg_size,lv_name
```

第一条显示指定 PV 的详细信息；第二条按物理卷的分段列出位置、大小和使用该分段的逻辑卷。用 `lsblk -f` 可以配合查看设备树及文件系统类型，但确认 LVM 物理卷和卷组归属应以 `pvs` 为准。

### 查看 PV 和 VG 还有多少空间

```bash
# 每个 PV 的总容量和未分配空间
sudo pvs -o pv_name,vg_name,pv_size,pv_free

# 每个 VG 的总容量和未分配空间
sudo vgs -o vg_name,vg_size,vg_free
```

`pvs` 的 `PFree` 表示该 PV 中尚未分配给 LV 的空间；`vgs` 的 `VFree` 表示整个 VG 中尚未分配给 LV 的空间。一个 VG 可以包含多个 PV，VG 的空闲空间来自这些 PV 的空闲空间总和。

例如，下面是假设的结果，并非这台机器的实测值：

```text
PV         VG         PSize   PFree
/dev/sda3  ubuntu-vg  38.00g  19.00g
/dev/sdb   ubuntu-vg   5.00g   5.00g
/dev/sdc   ubuntu-vg   5.00g   5.00g

VG         VSize   VFree
ubuntu-vg  48.00g  29.00g
```

这个例子中三个 PV 分别剩余 19G、5G、5G，所以 VG 共剩余约 29G。实际数值会受 LVM 元数据、分配单元和显示精度影响。这里的空闲空间是还没有分配给 LV 的空间；查看根文件系统内还能存多少文件，使用 `df -hT /`。两者是不同层次的空间，不能直接相加。

## 2. 创建物理卷并加入卷组

下面直接使用整块磁盘，不创建分区。再次确认设备后执行：

```bash
sudo pvcreate /dev/sdb /dev/sdc
sudo pvs
sudo vgextend ubuntu-vg /dev/sdb /dev/sdc
sudo pvs
sudo vgs
```

检查两块新 PV 的 `VG` 是否为 `ubuntu-vg`，以及 `VFree` 是否增加。如果某条命令失败，先检查错误和当前 `pvs`、`vgs` 状态，不要盲目重复或强制执行。

## 3. 扩展逻辑卷和文件系统

先单独扩展 LV，观察文件系统还没有变化；之后根据实际文件系统类型执行扩容工具。以下命令将 VG 中所有当前空闲空间分配给根 LV：

```bash
sudo lvextend -l +100%FREE /dev/ubuntu-vg/ubuntu-lv
sudo lvs -o lv_name,vg_name,lv_size,devices
df -hT /
```

此时 `lvs` 应显示 LV 变大，但 `df` 显示的文件系统容量通常还没有变化。接下来必须按本节后面的 ext4 或 XFS 步骤扩展文件系统，才能使用新增空间。

`-l +100%FREE` 包括 VG 原有的空闲空间和新增磁盘的空闲空间；如果原有约 19G 空闲，加上新盘约 10G，根 LV 可能从 19G 增长到接近 48G，具体以实际 `vgs` 为准。这样 VG 不再保留空闲空间供其他 LV 或快照使用。

如果只想增加约 10G 并保留其他空闲空间，可在检查 `VFree` 足够后，用下面的命令替代上面的 `lvextend`：

```bash
sudo lvextend -L +10G /dev/ubuntu-vg/ubuntu-lv
```

两块标称 5G 的磁盘可分配空间可能略小于 10 GiB；若 VG 原有空闲空间不足以补足差额，`+10G` 会失败，可根据 `vgs` 结果选择更小的增量。这个命令从 VG 分配空间，不保证分配只来自新磁盘。不要将两个扩容命令连续执行，除非确实希望再次扩容。

### 指定从哪些 PV 分配空间

可以在 LV 路径后列出 PV，限制本次扩容从这些 PV 的空闲空间分配。例如，只从两块新磁盘分配约 9G：

```bash
sudo lvextend -L +9G /dev/ubuntu-vg/ubuntu-lv /dev/sdb /dev/sdc
```

执行前先用 `sudo pvs -o pv_name,vg_name,pv_size,pv_free` 确认这两个 PV 已属于 `ubuntu-vg`，且它们的 `PFree` 合计足够。VG 的 `VFree` 足够并不代表指定的 PV 也有足够空间。此命令限制分配范围，但不保证两块盘各分配相同容量；已有 LV 数据也不会因此迁移。

如果希望使用这两个 PV 上**所有当前空闲空间**，可改用下面的命令：

```bash
sudo lvextend -l +100%PVS /dev/ubuntu-vg/ubuntu-lv /dev/sdb /dev/sdc
```

`+100%PVS` 针对列出的 PV，与针对整个卷组空闲空间的 `+100%FREE` 不同。上面两条命令是不同选择，不要连续执行；分配后可用 `sudo lvs -a -o +devices` 和 `sudo pvs` 检查结果。

### 从 LV 到文件系统：选择 ext4 或 XFS

先确认 `/` 的类型，并检查 LV 和文件系统各自的大小：

```bash
findmnt -no SOURCE,FSTYPE,TARGET /
sudo lvs -o lv_name,vg_name,lv_size
df -hT /
```

下面两种情况只选与实际类型匹配的一种。示例假定根文件系统直接位于 `/dev/ubuntu-vg/ubuntu-lv`；如果中间还有加密或其他存储层，需要先扩展相应层，不能直接套用。

| 文件系统 | 扩容命令 | 操作对象 | 常见在线扩容 | 缩减 |
| --- | --- | --- | --- | --- |
| ext4 | `resize2fs /dev/ubuntu-vg/ubuntu-lv` | 块设备 | 支持，取决于内核和文件系统特性 | 支持离线缩减 |
| XFS | `xfs_growfs /` | 已挂载文件系统的挂载点 | 支持，扩容时须挂载 | 不能按本文方法缩小 |

例如根文件系统是 ext4：

```bash
sudo resize2fs /dev/ubuntu-vg/ubuntu-lv
df -hT /
```

不指定目标大小时，`resize2fs` 通常将 ext4 扩展到设备可用大小。若根文件系统是 XFS，执行：

```bash
sudo xfs_growfs /
df -hT /
```

`xfs_growfs` 对已挂载的 XFS 操作，使用 `/` 指明根文件系统；不指定大小时通常扩展到可用设备大小。两种情况下都要用 `df` 验证。若报错，先检查 `lvs`、`findmnt` 和 `df`，不要盲目重复 LV 扩容。

### 每一层实际发生了什么？

1. **PV 和 VG**：`pvcreate` 在新设备写入 LVM 标签与元数据；`vgextend` 将 PV 加入 VG，更新 LVM 元数据。VG 获得可分配的物理区段（PE），但根 LV 和文件系统还没有变大。
2. **LV 和内核块设备**：`lvextend` 从 VG 的空闲 PE 分配空间给 LV，更新持久化 LVM 元数据，并通过 device mapper 更新内核中该 LV 的映射表和可见大小。新增的 LV 逻辑区段映射到所选 PV 的物理区段；这不要求数据自动重排，也不会自动更新文件系统。
3. **文件系统**：扩容工具识别底层设备的新大小，让文件系统管理新增区域。磁盘上的文件系统元数据和内核中挂载实例的状态需要保持一致；完成后，内核才能将新空间纳入文件系统分配器，`df` 查询文件系统统计信息时才会看到扩大的容量。

例如 LV 从 19G 扩到 29G 时，块设备可寻址范围扩大了约 10G；如果文件系统仍记录原来的大小，应用仍不能把新增范围当成文件空间使用。`lvs` 看的是 LV，`df` 看的是文件系统；两者回答不同问题。

### superblock 和内核如何更新

superblock 是文件系统的关键元数据，记录文件系统大小及其他布局信息；内核挂载时也维护对应的内存状态。下面描述常见在线扩容的概念流程，具体布局、日志和更新细节随版本及文件系统特性变化，并不是用户直接编辑 superblock：

- **ext4**：`resize2fs` 检测设备容量，对已挂载文件系统通过内核接口请求扩容。ext4 内核驱动扩展或添加 block group，按需建立块和 inode 位图、inode 表等元数据，更新块组描述信息及 superblock 中相关容量和计数，同时更新内核的分配状态。ext4 使用日志机制保护相关元数据更新。内核文档描述了 `EXT4_IOC_RESIZE_FS`：用户态传入目标块数，内核负责分配位图和 inode 表等结构。离线扩容路径不同，由用户态工具处理文件系统元数据。
- **XFS**：`xfs_growfs` 对挂载点发出扩容请求，由 XFS 内核驱动处理；驱动根据新增范围扩展末尾或建立新的 allocation group（分配组），初始化相应的空闲空间等元数据，并更新 superblock、计数和内存中的文件系统状态。XFS 使用日志记录元数据事务；具体分配组布局取决于原有文件系统和目标大小。

这些操作不是简单地把 superblock 的大小数字改大：分配器必须有与新增空间对应的有效元数据，文件系统才能安全地分配和回收块。`df` 的可用值还会受到元数据开销、预留空间和已有数据影响，不一定等于 LV 增量。

#### 输入 `resize2fs` 后发生了什么？

以下以 `/` 上已挂载的 ext4 文件系统为例。假设 LV 已从 19 GiB 扩大到 29 GiB，文件系统仍为 19 GiB：

```bash
sudo resize2fs /dev/ubuntu-vg/ubuntu-lv
```

```text
用户态 resize2fs                  内核 ext4 / 块设备
读取设备和文件系统信息  ──────>  获取底层设备大小
判断已挂载、计算目标块数
对挂载点发出 ioctl     ──────>  检查并执行在线扩容
                               更新块组、superblock 和内存状态
接收 ioctl 结果         <──────  完成或返回错误
输出结果并退出
```

1. **启动程序**：`sudo` 以所需权限运行 e2fsprogs 中的 `resize2fs`。参数指向 ext4 所在的 LV 块设备；这条命令不会扩大 LV，也不会创建新文件系统。
2. **读取和检查**：工具读取文件系统元数据，检查设备和挂载状态、文件系统特性及目标大小。没有指定大小时，目标通常是底层块设备可提供的大小，按文件系统块大小换算并受布局和版本限制。若设备没有额外空间，可能提示已经是目标大小。
3. **进入在线路径**：工具发现文件系统已挂载，找到并打开其挂载点，通过 `ioctl` 请求内核的 ext4 驱动扩容；常见的新接口是 `EXT4_IOC_RESIZE_FS`，参数是目标文件系统块数。具体工具和内核版本也可能使用其他兼容接口。在线路径不是用户态程序绕过内核直接修改正在挂载的文件系统。
4. **内核准备新增空间**：内核验证请求及文件系统状态，按需扩展末尾块组或加入新块组，并建立或更新块组描述符、块和 inode 位图、inode 表等元数据。实际新增哪些结构取决于布局和目标大小。
5. **更新状态和持久元数据**：ext4 更新 superblock 中的块数、空闲空间等相关信息，以及内存中的块组和分配器状态；有日志时，相关元数据变更通过 ext4 日志机制进行保护，并最终写入底层设备。具体事务、写回和备份 superblock 的处理取决于实现，不能理解为用户态只改了一个数字。内核可以在文件系统中分配新增区域后，应用才有机会使用它。
6. **返回并验证**：`ioctl` 将成功或错误返回给 `resize2fs`，程序打印结果并退出。成功后 `df -hT /` 通过内核查询已挂载文件系统的统计信息；`sudo lvs` 则显示 LV 大小。文件系统元数据和保留空间会影响 `df` 中的可用值。

如果 `resize2fs` 报错，不要假设 LV 也回退了：此前的 `lvextend` 是独立操作。先查看错误、`sudo lvs`、`findmnt -no SOURCE,FSTYPE,TARGET /` 和 `df -hT /`，再处理具体原因。在线扩容不等于在线缩减：ext4 缩减需卸载文件系统；对于根文件系统，通常需要从救援环境启动。未挂载时 `resize2fs` 使用离线处理路径，用户态工具直接处理设备上的文件系统元数据，流程不同。

上述在线流程可对照 [resize2fs 的在线扩容实现](https://github.com/tytso/e2fsprogs/blob/master/resize/online.c)和 [Linux ext4 ioctl 文档](https://docs.kernel.org/6.2/admin-guide/ext4.html)。

### 如何读取 superblock

先确认文件系统类型和来源设备，再选择对应工具。下面假定 `/` 直接位于 `/dev/ubuntu-vg/ubuntu-lv`；若实际来源不同，请替换设备路径。不要把 ext4 工具用于 XFS，也不要对正在使用的文件系统运行修复或写入操作。

```bash
findmnt -no SOURCE,FSTYPE,TARGET /
lsblk -f
```

#### ext4：查看 superblock 字段

```bash
sudo dumpe2fs -h /dev/ubuntu-vg/ubuntu-lv
```

`dumpe2fs` 读取 ext2/ext3/ext4 的磁盘元数据；`-h` 只显示 superblock 信息，不显示每个块组的详情。也可用 `sudo tune2fs -l /dev/ubuntu-vg/ubuntu-lv` 列出 superblock 信息；这里的 `-l` 是查看，`tune2fs` 的其他选项可能修改文件系统。

输出中常见字段如下（数值为便于计算的假设示例）：

```text
Filesystem UUID:          示例 UUID
Filesystem features:      ... 64bit ...
Block count:              7602176
Reserved block count:     380108
Free blocks:              5000000
Block size:               4096
Inode count:              1900000
Free inodes:              1800000
```

| 字段 | 含义 |
| --- | --- |
| `Filesystem UUID` | 文件系统的标识，不是 PV 或 LV 的 UUID。 |
| `Filesystem features` | 文件系统启用的特性，影响布局和工具兼容性。 |
| `Block count`、`Block size` | 文件系统块总数及每块字节数；两者相乘可估算文件系统覆盖的总字节数。 |
| `Free blocks` | superblock 中记录的空闲块数，不等同于普通用户可用块数。 |
| `Reserved block count` | 预留块数；预留机制会影响普通用户看到的可用空间。 |
| `Inode count`、`Free inodes` | inode 总数和空闲数量；即使数据块有空间，inode 耗尽也可能无法创建新文件。 |

示例中 `7602176 × 4096 = 31138512896` 字节，即约 29 GiB。这个计算包括文件系统自身使用的空间，不能直接当作 `df` 中普通用户的可用容量。`df -hT /` 查看内核报告的容量和可用空间，`df -i /` 查看 inode 使用情况。

扩容前后可各运行一次 `dumpe2fs -h`，比较 `Block count`；同时记录 `sudo lvs` 和 `df -hT /`，分别观察 LV 和文件系统容量。**已挂载文件系统会持续变化，直接读取磁盘的输出可能陈旧或不一致**，尤其空闲计数受内存状态和写回影响；不要要求它与 `df` 的实时统计完全相同，也不要依据一次不一致就判断损坏。需要一致的离线检查时，应按维护流程从救援环境卸载目标文件系统后检查，不要在运行中的根文件系统上执行 `e2fsck`。[dumpe2fs 手册](https://man7.org/linux/man-pages/man8/dumpe2fs.8.html)

#### XFS：查看几何信息与 superblock

如果 `findmnt` 显示根文件系统为 XFS，可先查看已挂载文件系统的几何信息：

```bash
sudo xfs_info /
df -hT /
```

`xfs_info` 的 `data` 行通常包含 `bsize`（文件系统块大小）和 `blocks`（数据区块数），可比较扩容前后的变化。它是查看文件系统几何信息的便捷方式，不是直接展示所有 superblock 字段。

如需只读查看磁盘上的主 superblock，可使用：

```bash
sudo xfs_db -r -c 'sb 0' -c 'p' /dev/ubuntu-vg/ubuntu-lv
```

`-r` 以只读方式打开设备；`sb 0` 选择 allocation group 0 的 superblock，`p` 打印字段。关注 `blocksize`、`dblocks`、`agcount` 和 `uuid`；它们分别表示块大小、数据区块数、分配组数量和文件系统 UUID。已挂载且正在变化时，磁盘元数据可能不是一致的实时快照，容量验证仍应结合 `xfs_info /` 与 `df -hT /`。不要添加启用写入的选项或执行写命令。[xfs_db 手册](https://man7.org/linux/man-pages/man8/xfs_db.8.html)

参考：[Linux 内核 ext4 接口说明](https://docs.kernel.org/6.2/admin-guide/ext4.html)、[Red Hat ext4 扩容说明](https://docs.redhat.com/en/documentation/red_hat_enterprise_linux/9/html/managing_file_systems/getting-started-with-an-ext4-file-system_managing-file-systems)、[XFS 扩容手册](https://man7.org/linux/man-pages/man8/xfs_growfs.8.html)。

### 合并执行的替代方式

也可以在 `lvextend` 上加 `-r`，让 LVM 调用文件系统调整工具，例如 `sudo lvextend -l +100%FREE -r /dev/ubuntu-vg/ubuntu-lv`。它是前面分步操作的替代方案，不要在分步扩容后再次执行。若文件系统调整失败，LV 可能已经扩展，不要直接重新运行 `lvextend`。先用 `lvs` 和 `df -hT /` 检查，再根据 `findmnt` 查出的文件系统类型执行对应命令：

```bash
# ext4
sudo resize2fs /dev/ubuntu-vg/ubuntu-lv

# XFS（使用挂载点）
sudo xfs_growfs /
```

只执行适用于实际文件系统的一条；其他类型请查阅对应工具的文档。若工具不存在或报错，先解决错误后再验证。

## 4. 验证结果

```bash
sudo pvs
sudo vgs
sudo lvs -a -o +devices
lsblk -f
df -hT /
```

确认新 PV 属于正确的 VG、LV 大小已增加、`/` 的文件系统容量也已增加。`lsblk` 或 `lvs` 显示 LV 变大，并不单独证明文件系统已经扩容；应以 `df -hT /` 检查文件系统。`df` 显示的可用空间还会受文件系统元数据、预留空间和已有数据影响。

根 LV 跨多块磁盘后，普通线性 LVM 不提供磁盘故障冗余；任一承载该 LV 数据的磁盘故障都可能导致数据丢失。持续保留可恢复的备份。

## ext 文件系统工具集：e2fsprogs

`e2fsprogs` 是管理 ext2、ext3 和 ext4 文件系统的一组工具。名称中的 `2fs` 来自 ext2 的历史，并不表示这些工具只能用于 ext2。你可能会看到类似 `ck2fs`、`mk2fs` 的说法；常用的实际命令分别是 **`e2fsck`** 和 **`mke2fs`**。这些工具不用于管理 XFS。

| 命令 | 作用 | 是否修改数据 |
| --- | --- | --- |
| `dumpe2fs` | 查看 superblock 和块组等元数据 | 只读查看 |
| `resize2fs` | 调整 ext 文件系统大小 | 修改文件系统元数据 |
| `e2fsck` | 检查并按选项或交互确认修复一致性问题 | 检查时可能修复；`-n` 不写入 |
| `mke2fs` | 在设备上创建 ext2/3/4 文件系统 | **写入新文件系统，会破坏原有数据** |
| `tune2fs` | 查看或调整文件系统参数 | `-l` 查看；其他选项可能修改 |
| `debugfs` | 检查和调试 ext 文件系统 | 默认只读；启用写模式后可修改，需谨慎 |

先检查设备和类型，以下示例中的 LV 路径只适用于本文的机器：

```bash
findmnt -no SOURCE,FSTYPE,TARGET /
lsblk -f
sudo blkid /dev/ubuntu-vg/ubuntu-lv
```

`blkid` 可识别文件系统签名和 UUID，但它属于另一套块设备工具，不是 e2fsprogs；没有识别到签名也不能证明设备为空。

### `dumpe2fs`：查看布局

```bash
sudo dumpe2fs -h /dev/ubuntu-vg/ubuntu-lv
```

`-h` 只显示 superblock 信息；不加 `-h` 还会显示块组信息。输出包含块数、块大小、UUID 等，具体字段见前面的“如何读取 superblock”。对于已挂载且正在变化的文件系统，磁盘上读出的信息可能陈旧或不一致。

### `resize2fs`：调整文件系统大小

```bash
sudo resize2fs /dev/ubuntu-vg/ubuntu-lv
```

不指定大小时通常扩展至底层设备可用大小。它只调整文件系统，**不会扩大分区或 LV**；要先扩展底层设备。常见 ext4 可在线扩容，缩容则需卸载并先进行检查，根文件系统通常需要救援环境。执行流程及验证方法见前面的 `resize2fs` 小节。

### `e2fsck`：检查和修复

在确认目标是 ext 文件系统、已卸载且有可恢复备份后，可以检查：

```bash
sudo e2fsck -f /dev/ubuntu-vg/ubuntu-lv
```

`-f` 即使文件系统看似干净也强制检查；交互模式会询问是否修复，修复会写入磁盘。不要在已挂载的根文件系统上执行此命令，应从救援环境启动并确认目标未挂载。`-n` 表示不修复，但对已挂载文件系统得到的结果仍可能无效，不能作为一致性结论。不要盲目加 `-y` 自动接受修复；故障设备应先保护数据并评估恢复方案。[e2fsck 手册](https://man7.org/linux/man-pages/man8/e2fsck.8.html)

### `mke2fs`：创建文件系统

`mke2fs -t ext4` 和 `mkfs.ext4` 可用于在指定设备上创建 ext4。创建会覆盖原有文件系统元数据，可能导致已有数据丢失；**绝不能为了扩容而在现有根 LV 上执行它**。例如，只有在明确确认某个未挂载、可清空的实验设备后，才考虑类似下面的命令：

```text
sudo mkfs.ext4 <已确认可清空的实验设备>
```

尖括号是占位符，不是可直接执行的设备名。创建文件系统和用 `resize2fs` 扩展已有文件系统是不同操作。[mke2fs 手册](https://man7.org/linux/man-pages/man8/mke2fs.8.html)

### `tune2fs`：查看或调整参数

```bash
sudo tune2fs -l /dev/ubuntu-vg/ubuntu-lv
```

这里 `-l` 只列出信息。`tune2fs` 还可以修改标签、预留块和文件系统特性等；不同选项可能写入元数据或影响兼容性，修改前应查看 `man tune2fs` 并备份。

这些工具针对 ext 家族；XFS 常用 `xfs_info`、`xfs_growfs`、`xfs_db` 和 `xfs_repair`，不能直接互换。具体参数可使用 `man dumpe2fs`、`man resize2fs` 等查看本机版本的手册。

## 5. 缩减 LV 和文件系统

缩减会释放 LV 的一部分空间，归还给 VG，供该 VG 中的其他 LV 使用。**缩减有数据丢失风险**：先备份并确认备份可恢复；文件系统必须先缩小到不大于目标 LV，不能直接用 `lvreduce` 截断正在使用的文件系统。VG 空间增加也不等于磁盘已从 VG 移除。

先检查目标 LV、文件系统类型、使用量及 VG 空闲空间：

```bash
sudo lvs -a -o lv_name,vg_name,lv_size,devices
findmnt -no SOURCE,FSTYPE,TARGET /
df -hT /
sudo vgs
```

以下示例仅适用于普通线性 LV 上的 ext4 文件系统，且目标大小是 **30 GiB**。实际目标必须小于当前 LV，并大于文件系统实际所需空间，留出充足余量；不能仅根据 `df` 的已用空间判断是否可以缩至某个大小。`-L 30G` 指缩减后的总大小，`-L -10G` 才表示减少 10 GiB。不要对 thin pool、RAID、加密设备或其他复杂存储直接套用示例。

### 根文件系统为 ext4 时

ext4 缩减需要离线进行。当前运行系统的根文件系统不能直接卸载：使用 Ubuntu Live 或救援系统启动，安装或启用 LVM 工具，激活目标 VG，并确认设备身份。确保目标文件系统及其子挂载均未挂载，也未被自动挂载：

```bash
sudo vgchange -ay ubuntu-vg
sudo lvs -a -o lv_name,vg_name,lv_size,devices
lsblk -f
findmnt -S /dev/ubuntu-vg/ubuntu-lv
```

如果 `findmnt` 找到挂载，先卸载对应挂载点及其子挂载，重新检查；不要卸载救援系统自己的根文件系统。核对 LV 路径、类型和大小后，检查文件系统：

```bash
sudo e2fsck -f /dev/ubuntu-vg/ubuntu-lv
```

`e2fsck` 必须在未挂载的文件系统上运行。若检查报告无法修复的错误，先停止并处理。确认目标 30G 合适后，使用 `-r` 让 LVM 调整文件系统和 LV：

```bash
sudo lvreduce -L 30G -r /dev/ubuntu-vg/ubuntu-lv
```

阅读工具的提示并确认目标；不要使用 `-f` 或自动确认跳过检查。如果文件系统无法缩到目标大小，停止并检查原因，不要去掉 `-r` 强行缩减 LV。若过程中报错，先检查文件系统和 LV 的实际状态，不要盲目重试。

完成后检查并重新启动原系统，验证容量：

```bash
sudo e2fsck -f /dev/ubuntu-vg/ubuntu-lv
sudo lvs -o lv_name,vg_name,lv_size,devices
sudo vgs
# 启动回原系统后
df -hT /
```

若缩减后检查报错，先在救援环境处理，再启动原系统。对于非根 ext4 文件系统，流程类似，但可在停止使用它的程序并卸载后操作，无需一定从救援系统启动。

### 根文件系统为 XFS 时

XFS 不支持通过上述方式缩小文件系统，不能直接缩减承载它的 LV。若确实需要更小的 XFS 根文件系统，通常需要备份数据，在离线或救援环境中重建较小的 LV 和文件系统，再恢复数据并处理启动配置；这是独立的迁移工作，先验证恢复方案。

缩减操作参考：[Red Hat 缩减逻辑卷文档](https://docs.redhat.com/en/documentation/red_hat_enterprise_linux/8/html/configuring_and_managing_logical_volumes/proc_shrinking-logical-volume-lvm-activation)。
