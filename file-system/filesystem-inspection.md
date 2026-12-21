# 查看文件系统、超级块、挂载点和 inode

磁盘上的分区表描述分区位置；分区或逻辑卷上可以创建文件系统。文件系统的超级块记录整体元数据，inode 则描述单个文件。挂载后，用户通过目录访问文件。

以下设备名和输出仅作示例，请根据实际情况替换；不同 Linux 发行版和工具版本的输出可能不同。

| 命令 | 查看内容 |
| --- | --- |
| `lsblk` | 块设备、分区、文件系统类型和挂载点 |
| `blkid` | 文件系统或其他设备签名、UUID、标签 |
| `parted` | 磁盘分区表和分区布局 |
| `findmnt` | 挂载关系、文件系统类型和挂载选项 |
| `ls -i`、`stat` | 文件的 inode 编号和元数据 |
| `lsattr` | 文件系统支持的文件属性标志 |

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

## ls 和 stat：查看文件 inode

inode 保存文件类型、权限、所有者、大小、时间戳和数据位置等元数据；文件名保存在目录项中，目录项关联名称与 inode。inode 编号只在其所在文件系统内有意义，不同文件系统可以出现相同编号。

```bash
ls -li example.txt
stat example.txt
stat -c '设备=%d inode=%i 硬链接数=%h 权限=%A 大小=%s' example.txt
```

`ls -li` 示例输出：

```text
123456 -rw-r--r-- 2 alice alice 12 Dec 21 10:00 example.txt
```

`ls -i` 在最前面显示 inode 编号 `123456`；`-l` 输出中的 `2` 是硬链接数。`stat` 提供设备号、inode、链接数、权限、大小和时间戳。`mtime` 是内容修改时间，`ctime` 是 inode 状态变更时间，并非创建时间；`atime` 是访问时间，具体更新受挂载选项影响。创建时间是否可用取决于文件系统和工具。

可以在同一文件系统中观察硬链接：

```bash
printf 'hello\n' > /tmp/inode-demo
ln /tmp/inode-demo /tmp/inode-demo-link
ls -li /tmp/inode-demo /tmp/inode-demo-link
stat /tmp/inode-demo /tmp/inode-demo-link
rm /tmp/inode-demo /tmp/inode-demo-link
```

两个名字指向同一个 inode，因此设备号和 inode 编号相同，硬链接数通常为 2。删除一个名字不会删除另一个名字指向的内容。符号链接则有自己的 inode；`stat link` 默认查看链接本身，`stat -L link` 跟随链接查看目标。`ls -li` 同样列出链接自身的 inode。

## lsattr：查看文件属性标志

`lsattr` 显示部分 Linux 文件系统支持的文件属性标志。这些标志与 `ls -l` 显示的读写执行权限不同，也不是 `stat` 输出的完整替代品。

```bash
lsattr example.txt
lsattr -d /path/to/directory
lsattr -a /path/to/directory
```

示例输出：

```text
----i---------e------- example.txt
```

其中 `i` 表示 immutable（不可变）属性，通常会阻止修改、删除和重命名；`e` 表示文件使用 extent 映射。连字符表示对应位置没有显示属性。可用 `lsattr -l example.txt` 尝试以文字显示属性名称，具体选项和输出取决于工具版本。

对目录使用 `-d` 查看目录自身的属性；默认则列出目录中条目的属性。`-a` 包含以点开头的名称。属性支持情况取决于文件系统、内核和工具；不支持时命令可能报错，空白或未列出的属性也不应理解为所有文件系统都支持。设置或清除属性使用 `chattr`，某些属性需要特权；查看本身不修改属性。详情见 `man lsattr` 和 `man chattr`。

## 常用排查顺序

1. `findmnt --target /path`：确认路径所属的挂载点和文件系统。
2. `lsblk -f`、`sudo blkid <设备>`：确认设备层次、类型和 UUID。
3. `sudo parted <整块磁盘> print`：需要分区布局时查看分区表。
4. 对 ext 文件系统用 `sudo dumpe2fs -h <文件系统设备>` 查看超级块；对具体文件用 `ls -li <文件>` 或 `stat <文件>` 查看 inode，用 `lsattr <文件>` 查看支持的属性标志。

尖括号表示占位符，执行时请替换为实际路径。可用 `man lsblk`、`man blkid`、`man parted`、`man findmnt`、`man ls` 和 `man stat` 查看本机手册。
