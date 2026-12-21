# 稀疏文件：文件大小和实际占用空间

稀疏文件（sparse file）中的某些范围没有分配普通数据块，这些范围称为**空洞**（hole）。读取空洞会得到零字节，但文件系统不必为每个零字节分配存储空间。因此，一个文件的逻辑大小可以远大于文件系统报告的已分配空间。

**逻辑大小是文件末尾相对于文件开头的字节偏移量，不是磁盘上的物理位置。**例如，逻辑大小为 1 GiB 的文件，其有效字节偏移范围是 0 到 1 GiB−1；从偏移 1 GiB 开始读取会遇到文件末尾（EOF）。这个范围可以包含尚未分配数据块的空洞。

## 创建并观察稀疏文件

在 Linux 的 `~/learn-linux` 目录下运行以下命令，查看已有的 `spares.img`。你的文件逻辑大小为 2 GiB；这些查看命令不会修改它：

```bash
cd ~/learn-linux
ls -lh -- spares.img
du -h -- spares.img
du -h --apparent-size -- spares.img
stat -c '逻辑大小：%s 字节；已分配：%b 个 512 字节块' -- spares.img
```

根据你的跟踪结果，在文件未变化时可能看到：

```text
-rw-rw-r-- 1 lab lab 2.0G Dec 21 17:22 spares.img
0       spares.img
2.0G    spares.img
逻辑大小：2147483648 字节；已分配：0 个 512 字节块
```

如需从头创建一个新的 2 GiB 实验文件，可以使用下面的独立临时目录；`truncate` 不会触碰已有的 `~/learn-linux/spares.img`：

```bash
lab_dir=$(mktemp -d)
truncate -s 2G "$lab_dir/spares.img"
```

| 命令 | 显示的内容 |
| --- | --- |
| `ls -lh` | 文件逻辑大小，以人类可读单位显示 |
| `du -h` | 文件系统报告的已分配空间，以人类可读单位显示 |
| `du --apparent-size` | 逻辑大小 |
| `stat` 的 `%s`、`%b` | 逻辑字节数、已分配的 512 字节块数 |

例如 `%b` 为 8 时，报告的分配空间为 8 × 512 = 4096 字节；`stat` 输出中的 `IO Block` 不是这个乘数。实际结果取决于文件系统和工具，`du -h` 的显示还会进行单位换算和舍入。

### 写入少量数据

先执行上面创建临时目录的命令，然后在同一个 shell 中向**临时文件**开头写入 6 字节：

```bash
printf 'hello\n' | dd of="$lab_dir/spares.img" bs=1 conv=notrunc status=none
ls -lh "$lab_dir/spares.img"
du -B1 "$lab_dir/spares.img"
stat -c '逻辑大小：%s 字节；已分配：%b 个 512 字节块' "$lab_dir/spares.img"
od -An -tx1 -j 1048576 -N 16 "$lab_dir/spares.img"
```

`conv=notrunc` 保留文件原有的逻辑大小；通常只有写入区域需要分配少量空间，分配单位可能大于 6 字节。`od` 从 1 MiB 偏移处读取 16 字节，在本实验中通常会显示一串 `00`。但仅凭读到零不能判断是否为空洞：实际写入的零也会读作零。

实验结束后，可删除本次临时目录：

```bash
rm -r -- "$lab_dir"
```

只在变量仍指向上面创建的临时目录时执行清理。

## 内核如何表示大小

```text
ls、du、stat
      │
      ▼
stat / statx 等文件属性查询
      │
      ▼
VFS（虚拟文件系统层）和具体文件系统
      │
      ├── 逻辑大小：st_size 或 stx_size
      └── 已分配块数：st_blocks 或 stx_blocks
```

内核 inode 使用 `i_size` 表示逻辑大小；已分配块数则有相关的 `i_blocks` 统计。用户空间通过文件属性查询取得结果，具体使用哪个系统调用取决于程序、C 库和系统版本。块数以 512 字节为单位，文件系统如何维护和返回统计则取决于其实现。

例如，`truncate -s 2G` 增大逻辑大小时，文件系统通常不必为新增范围分配数据块。文件系统还维护文件偏移与存储位置的映射：读取空洞时返回零。对于 ext4，inode 中的大小字段记录逻辑大小，extent 等结构描述数据位置；实际映射和磁盘布局因文件系统而异。

默认 `du` 使用文件系统报告的文件级分配统计，并非总能反映底层介质上**独占的物理空间**。压缩、共享块、写时复制、快照、延迟分配和文件系统元数据等都可能影响结果或解释。

## 用 strace 观察系统调用

以下命令针对当前 `~/learn-linux` 目录已有的 `spares.img`，只读取信息：

```bash
cd ~/learn-linux
pwd
ls -lh -- spares.img
stat -- spares.img
du -B1 -- spares.img
df -B1 -- spares.img

strace -v -e trace=%%stat,statx ls -lh -- spares.img 2>&1
strace -v -e trace=%%stat,statx du -B1 -- spares.img 2>&1
strace -v -e trace=%%stat,statx,statfs,fstatfs df -B1 -- spares.img 2>&1
```

`strace` 通常需要单独安装。`-e trace=...` 筛选系统调用，`-v` 请求展开结构体字段，`2>&1` 合并跟踪信息和命令输出。不同系统可能使用 `statx`、`newfstatat` 等不同调用；如果本机 strace 不支持某个过滤项，可查看 `man strace` 或去掉 `-e` 查看完整输出。

### 实际结果：ls 查询 spares.img

下面是一次 `strace -v -e trace=%%stat,statx ls -lh -- spares.img 2>&1` 的实际输出，摘录了目标文件的调用和最终结果；为便于阅读，省略了部分字段：

```text
statx(AT_FDCWD, "spares.img", AT_STATX_SYNC_AS_STAT|AT_SYMLINK_NOFOLLOW, STATX_ALL,
      {stx_mask=STATX_ALL|STATX_MNT_ID, stx_blksize=4096,
       stx_attributes=0, stx_nlink=1, stx_uid=1000, stx_gid=1000,
       stx_mode=S_IFREG|0664, stx_ino=137728,
       stx_size=2147483648, stx_blocks=0, ...}) = 0
-rw-rw-r-- 1 lab lab 2.0G Dec 21 17:22 spares.img
+++ exited with 0 +++
```

这次查询成功，`stx_size=2147483648` 表示逻辑大小为 2 GiB，与 `ls -lh` 显示的 `2.0G` 一致；`stx_blocks=0` 表示文件系统当时报告该文件分配了 0 个 512 字节块。两者对照展示了稀疏文件的特点，但零块不代表文件没有 inode，也不代表文件系统没有为管理它使用任何元数据空间。

其他字段的含义：

- `AT_FDCWD` 让相对路径从当前工作目录解析；`AT_SYMLINK_NOFOLLOW` 表示目标是符号链接时查询链接本身。`= 0` 表示调用成功，最后的 `exited with 0` 表示 `ls` 成功退出。
- `stx_mode=S_IFREG|0664` 表示普通文件，权限为 `rw-rw-r--`；`stx_nlink=1` 是硬链接数。`stx_uid=1000` 和 `stx_gid=1000` 是用户和组 ID，`ls` 在这次输出中将它们显示为 `lab lab`。
- `stx_ino=137728` 是该文件系统内的 inode 编号；`stx_blksize=4096` 是建议的 I/O 块大小，**不是** `stx_blocks` 的计数单位。
- `STATX_ALL` 是请求的属性集合；返回的 `stx_mask` 标识有效字段。`stx_attributes=0` 是当前报告的属性值，`stx_attributes_mask` 则表示哪些属性位可供查询，不能把后者列出的属性理解为已经启用。

### 实际结果：du 查询同一个文件

随后运行 `strace -v -e trace=%%stat,statx du -B1 -- spares.img 2>&1`，目标文件的调用和命令输出如下（省略部分字段）：

```text
statx(AT_FDCWD, "spares.img", AT_STATX_SYNC_AS_STAT|AT_SYMLINK_NOFOLLOW, STATX_ALL,
      {stx_mode=S_IFREG|0664, stx_ino=137728,
       stx_size=2147483648, stx_blocks=0, ...}) = 0
0       spares.img
+++ exited with 0 +++
```

`du` 查询得到的 inode 编号、逻辑大小和块数与之前的 `ls` 结果一致。它以 `-B1` 按字节输出分配空间：`0 × 512 = 0` 字节。`ls -lh` 显示的则是逻辑大小 2.0 GiB。两次跟踪说明各自的查询都返回了大小和块数；结合命令行为，才能解释为什么它们显示的数字不同。

这两次输出分别来自独立调用，反映各自运行时的文件状态；如果文件在两次查询之间发生变化，结果也可能不同。这里尚未提供 `df` 的实际跟踪输出。

程序启动时也可能查询其他文件：例如 `fstat(3, ...)` 查询文件描述符 3 当时指向的对象，而 `/usr/share/coreutils/locales/...` 是本地化相关路径。文件描述符编号可以复用，这些行不一定针对目标文件。

`df` 查询的是文件所在**整个文件系统**的容量，而非单个文件的分配空间。跟踪中可能出现 `statfs` 或 `fstatfs`，其中 `f_blocks`、`f_bfree` 和 `f_bavail` 分别描述文件系统总块数、空闲块数和非特权用户可用块数，并非文件的 `stx_blocks`。

如果看到 `= -1 ENOENT`，表示路径查询失败，应检查当前目录和文件名：这里的实际名称是 `spares.img`，与 `sparse.img` 拼写不同。strace 跟踪的是 Linux 系统调用，不是直接列出 POSIX 库函数。

## 使用时的注意事项

磁盘镜像、虚拟机磁盘和数据库文件等可能使用稀疏文件。向空洞写入数据后，实际占用可能增长，甚至导致文件系统空间不足。复制、归档或传输时，工具可能保留空洞，也可能把空洞写成实际的零；GNU `cp` 提供 `--sparse=auto` 和 `--sparse=always` 选项，效果还取决于源、目标文件系统和复制方式。复制后可再次用 `ls`、`du` 和 `stat` 检查。

更多选项可查看 `man truncate`、`man du`、`man stat`、`man strace` 和 `man cp`。
