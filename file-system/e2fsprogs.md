# ext 文件系统工具集：e2fsprogs

`e2fsprogs` 是管理 ext2、ext3 和 ext4 文件系统的一组工具。名称中的 `2fs` 来自 ext2 的历史，并不表示这些工具只能用于 ext2。你可能会看到类似 `ck2fs`、`mk2fs` 的说法；常用的实际命令分别是 **`e2fsck`** 和 **`mke2fs`**。这些工具不用于管理 XFS。

| 命令 | 作用 | 是否修改数据 |
| --- | --- | --- |
| `dumpe2fs` | 查看 superblock 和块组等元数据 | 只读查看 |
| `resize2fs` | 调整 ext 文件系统大小 | 修改文件系统元数据 |
| `e2fsck` | 检查并按选项或交互确认修复一致性问题 | 检查时可能修复；`-n` 不写入 |
| `mke2fs` | 在设备上创建 ext2/3/4 文件系统 | **写入新文件系统，会破坏原有数据** |
| `tune2fs` | 查看或调整文件系统参数 | `-l` 查看；其他选项可能修改 |
| `debugfs` | 检查和调试 ext 文件系统 | 默认只读；启用写模式后可修改，需谨慎 |

以下输出均为示意，设备名、UUID、容量、版本和字段会因系统而异。示例使用 `/dev/ubuntu-vg/ubuntu-lv`，执行前请替换为实际设备。先检查设备和类型：

```bash
findmnt -no SOURCE,FSTYPE,TARGET /
lsblk -f
sudo blkid /dev/ubuntu-vg/ubuntu-lv
```

例如，三条命令可能分别显示：

```text
/dev/mapper/ubuntu--vg-ubuntu--lv ext4 /

NAME                      FSTYPE FSVER LABEL UUID                                 MOUNTPOINTS
sda
└─sda3                    LVM2_member
  └─ubuntu--vg-ubuntu--lv ext4   1.0         12345678-1234-1234-1234-123456789abc /

/dev/ubuntu-vg/ubuntu-lv: UUID="12345678-1234-1234-1234-123456789abc" TYPE="ext4"
```

第一行表示 `/` 挂载自该设备，类型为 ext4；`lsblk` 展示分区、LVM 和文件系统的层级，`MOUNTPOINTS` 显示挂载点；`blkid` 给出文件系统 UUID 和类型。同一 LV 可有 `/dev/mapper/` 和 `/dev/<卷组>/<逻辑卷>` 两种路径。

`blkid` 可识别文件系统签名和 UUID，但它属于另一套块设备工具，不是 e2fsprogs；没有识别到签名也不能证明设备为空。

## `dumpe2fs`：查看布局

```bash
sudo dumpe2fs -h /dev/ubuntu-vg/ubuntu-lv
```

示例输出（已省略部分字段）：

```text
Filesystem volume name:   <none>
Filesystem UUID:          12345678-1234-1234-1234-123456789abc
Filesystem features:      has_journal extent 64bit
Filesystem state:         clean
Block count:              5242880
Reserved block count:     262144
Free blocks:              3000000
Block size:               4096
```

`Filesystem features` 列出已启用的特性；`clean` 是记录的文件系统状态，并不替代一致性检查。`Block count` 与 `Block size` 相乘得到文件系统大小：此例为 20 GiB。`Reserved block count` 是预留块数，`Free blocks` 是空闲块数；普通用户可用空间还受预留块等因素影响。

`-h` 只显示 superblock 信息；不加 `-h` 还会显示块组信息。输出包含块数、块大小、UUID 等，可结合 `man dumpe2fs` 查看各字段。对于已挂载且正在变化的文件系统，磁盘上读出的信息可能陈旧或不一致。

## `resize2fs`：调整文件系统大小

```bash
sudo resize2fs /dev/ubuntu-vg/ubuntu-lv
```

假设底层 LV 已扩展，成功在线扩容时可能显示：

```text
resize2fs 1.47.0
Filesystem at /dev/ubuntu-vg/ubuntu-lv is mounted on /; on-line resizing required
old_desc_blocks = 3, new_desc_blocks = 4
The filesystem on /dev/ubuntu-vg/ubuntu-lv is now 7864320 (4k) blocks long.
```

输出表明文件系统挂载在 `/`，工具执行了在线扩容；`old_desc_blocks` 和 `new_desc_blocks` 是调整前后的块组描述符块数。最后一行表示文件系统现在有 7,864,320 个 4 KiB 块，即 30 GiB。若设备没有新增空间，可能提示 `Nothing to do!`。完成后用 `df -hT /` 查看挂载文件系统的容量；其可用空间不会等于总容量。

不指定大小时通常扩展至底层设备可用大小。它只调整文件系统，**不会扩大分区或 LV**；要先扩展底层设备。常见 ext4 可在线扩容，缩容则需卸载并先进行检查，根文件系统通常需要救援环境。LVM 根文件系统扩容的完整流程见 [LVM 扩容文档](lvm-expand-root.md)。

## `e2fsck`：检查和修复

在确认目标是 ext 文件系统、已卸载且有可恢复备份后，可以检查：

```bash
sudo e2fsck -f /dev/ubuntu-vg/ubuntu-lv
```

未发现错误时可能显示：

```text
e2fsck 1.47.0
Pass 1: Checking inodes, blocks, and sizes
Pass 2: Checking directory structure
Pass 3: Checking directory connectivity
Pass 4: Checking reference counts
Pass 5: Checking group summary information
/dev/ubuntu-vg/ubuntu-lv: 123456/1310720 files, 2242880/5242880 blocks
```

五个阶段依次检查 inode 和块、目录结构、目录连通性、引用计数及块组汇总信息。末行的 `files` 是已使用 inode 数与 inode 总数，`blocks` 是已使用块数与块总数；它们不是文件内容的字节数。如果发现问题，输出和交互提示会不同；检查退出状态，`0` 表示没有错误，其他状态可能是按位组合的代码，应结合 `man e2fsck` 判断。

`-f` 即使文件系统看似干净也强制检查；交互模式会询问是否修复，修复会写入磁盘。不要在已挂载的根文件系统上执行此命令，应从救援环境启动并确认目标未挂载。`-n` 表示不修复，但对已挂载文件系统得到的结果仍可能无效，不能作为一致性结论。不要盲目加 `-y` 自动接受修复；故障设备应先保护数据并评估恢复方案。[e2fsck 手册](https://man7.org/linux/man-pages/man8/e2fsck.8.html)

## `mke2fs`：创建文件系统

`mke2fs -t ext4` 和 `mkfs.ext4` 可用于在指定设备上创建 ext4。创建会覆盖原有文件系统元数据，可能导致已有数据丢失；**绝不能为了扩容而在现有根 LV 上执行它**。例如，只有在明确确认某个未挂载、可清空的实验设备后，才考虑类似下面的命令：

```text
sudo mkfs.ext4 <已确认可清空的实验设备>
```

在已确认可清空的实验设备上成功创建时，可能看到：

```text
mke2fs 1.47.0
Creating filesystem with 2621440 4k blocks and 655360 inodes
Filesystem UUID: 87654321-4321-4321-4321-cba987654321
Creating journal (16384 blocks): done
Writing superblocks and filesystem accounting information: done
```

输出依次说明创建的块数和 inode 数、新文件系统的 UUID、日志创建以及元数据写入完成。实际还可能出现确认提示或其他步骤；出现错误时不能将部分输出视为创建成功。

尖括号是占位符，不是可直接执行的设备名。创建文件系统和用 `resize2fs` 扩展已有文件系统是不同操作。[mke2fs 手册](https://man7.org/linux/man-pages/man8/mke2fs.8.html)

## `tune2fs`：查看或调整参数

```bash
sudo tune2fs -l /dev/ubuntu-vg/ubuntu-lv
```

示例输出（已省略部分字段）：

```text
tune2fs 1.47.0
Filesystem volume name:   <none>
Filesystem UUID:          12345678-1234-1234-1234-123456789abc
Filesystem features:      has_journal extent 64bit
Filesystem state:         clean
Reserved block count:     262144
Block count:              5242880
Block size:               4096
Mount count:              12
Maximum mount count:      -1
```

`Filesystem volume name` 是标签；UUID 用于标识文件系统；`Reserved block count` 是预留块数。`Mount count` 是自上次检查以来的挂载次数，`Maximum mount count: -1` 表示不按挂载次数触发定期检查；实际检查策略还受其他设置影响。

这里 `-l` 只列出信息。`tune2fs` 还可以修改标签、预留块和文件系统特性等；不同选项可能写入元数据或影响兼容性，修改前应查看 `man tune2fs` 并备份。

这些工具针对 ext 家族；XFS 常用 `xfs_info`、`xfs_growfs`、`xfs_db` 和 `xfs_repair`，不能直接互换。具体参数可使用 `man dumpe2fs`、`man resize2fs` 等查看本机版本的手册。

