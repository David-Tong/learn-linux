# cd 与 VFS：内核如何解析路径

执行 `cd /home/alice/project` 时，shell 请求内核把当前工作目录切换到目标目录。核心逻辑是：**从进程的根目录或当前目录出发，逐级查找 dentry，通过 dentry 找到 inode，并在成功后更新当前目录。**内核不会一次从磁盘读取整棵文件树。

```text
文件系统 super_block → s_root（根 dentry）→ 根目录 inode
                         └── 查找 child dentry → child inode → 继续查找

shell 进程 → 当前工作目录（mount + dentry）→ 当前目录 inode
                                         └── 相对路径从这里开始查找
```

shell 进程在内核的 `fs_struct` 中维护当前工作目录 `pwd`，它是包含 mount 和 dentry 的 `struct path`。所以 shell 确实有当前目录 dentry；还需要 mount 才能表示完整的挂载位置。内核的 `pwd` 与 shell 中保存路径字符串的 `$PWD` 不同。

相对路径从当前工作目录开始，绝对路径从进程根目录开始；进程根目录也可能位于某个文件系统内部，而不是 `s_root`。上图表示对象和查找关系，而不是每次都先从 superblock 开始。

## 用目录 x 权限观察逐级查找

目录的 `x` 是**搜索（穿越）权限**。查找 `a/b/target` 时，进程需要能搜索起点目录、`a` 和 `b`；`cd` 最终还要求能搜索目标目录 `target`。下面在独立临时目录中实验，使用普通非特权用户运行：

```bash
lab_dir=$(mktemp -d)
mkdir -p "$lab_dir/a/b/target"
chmod 700 "$lab_dir" "$lab_dir/a" "$lab_dir/a/b" "$lab_dir/a/b/target"

cd "$lab_dir/a/b/target" && pwd
cd "$lab_dir"
chmod u-x a/b
cd a/b/target                 # 预期失败：无法搜索 b
chmod u+x a/b
cd a/b/target && pwd          # 恢复搜索权限后成功
cd /
rm -r -- "$lab_dir"
```

查找 `a/b/target` 时，内核从 shell 当前目录的 mount 和 dentry 出发，依次查找 `a`、`b`、`target`。去掉 `b` 的 `x` 后，虽然可以在 `a` 中找到 `b`，但不能穿过 `b` 查找 `target`，通常返回 `EACCES`。这里假设没有 ACL 或特权绕过权限检查；root 等有权限绕过能力的进程可能仍能通过。清理前确认 `lab_dir` 仍指向本次创建的临时目录。

目录的 `r` 允许列出目录内容，`x` 允许按已知名称搜索和进入；二者用途不同。即使目标目录本身可访问，路径上的父目录缺少搜索权限也会阻止到达它。

## 从 shell 到 chdir

`cd` 通常是 shell 内建命令：当前工作目录属于进程的状态，独立的子进程不能替父 shell 修改它。shell 处理参数、变量展开和自身的路径规则后，通常调用 `chdir()`；成功后更新自己的 `PWD`、`OLDPWD` 等变量。启动的子进程会继承当前工作目录。

```bash
cd /home/alice/project
pwd
```

路径传入内核后，VFS（虚拟文件系统层）负责通用的路径解析、权限检查和挂载点处理；具体文件系统负责在需要时查找自己的目录数据。shell 可能预先处理 `.`、`..`、符号链接或 `CDPATH`，因此传给 `chdir()` 的字符串不一定与输入完全相同。

## 路径逐级解析

假设 shell 将 `/home/alice/project` 原样传给 `chdir()`：

```text
进程的根目录 /
    └── 查找 home
          └── 查找 alice
                └── 查找 project
                      └── 检查目标并更新当前工作目录
```

绝对路径从进程看到的根目录开始；相对路径从其当前工作目录开始。进程的根目录和挂载视图可能受到容器、`chroot` 和挂载命名空间影响，并不一定等同于宿主机看到的 `/`。

每一步中，VFS 在当前目录下查找下一个名字，并检查穿过目录所需的搜索权限（目录的 `x` 权限，还可能受 ACL 等机制限制）。中间分量必须能解析为目录；对于 `chdir`，最终目标也必须是有搜索权限的目录。成功后，内核更新该进程的当前工作目录引用；失败则返回错误，当前工作目录不变。

内核在路径遍历中使用的 `struct path` 包含挂载对象和 dentry：仅有 inode 不足以表达路径所在的挂载位置。内核实现的具体函数和细节随版本变化。

## 从 super_block 到 dentry 和 inode

理解路径查找时，可以先记住下面的对象关系：

```text
VFS struct super_block（一个文件系统实例）
    └── s_root → 该文件系统的根 dentry
                    ├── d_inode → 根目录 inode
                    └── 子名称查找 → child dentry
                                        ├── d_inode → 子目录或文件的 inode
                                        └── 子名称查找 → 下一级 dentry → inode
```

`super_block` 是内核对文件系统实例的通用表示；其 `s_root` 指向该文件系统的根 dentry。dentry 表示某个父目录下的名称，并关联相应的 inode；inode 表示对象本身，提供类型、权限以及文件系统相关的操作。遍历路径时，VFS 从当前 dentry 对应的目录出发，按名字找到 child dentry，再检查它关联的 inode；如果该 inode 是目录，就可以继续查找下一个分量。

例如，假设下面各目录都在同一个文件系统内，且进程根目录恰好是该文件系统的根：

```text
super_block → s_root（/） → home dentry → alice dentry → project dentry
                  ↓               ↓              ↓                ↓
                / inode      home inode     alice inode      project inode
```

这是一张**关系示意图**，不是说每次 `cd` 都从 `super_block` 开始，也不是说 VFS 仅沿固定的内存指针遍历完整子树。相对路径从当前工作目录的 `struct path` 开始；绝对路径从进程的根 `struct path` 开始，它也可能位于文件系统内部。每一级子名称先查 dcache，需要时再让具体文件系统执行查找。负 dentry 不关联目标 inode；遇到挂载点时，VFS 还会切换到相应挂载的根 dentry，再继续遍历。

## dentry、inode 和缓存

- **dentry** 是 VFS 用于表示目录中名称及其位置的内存对象；正 dentry 可以关联 inode，负 dentry 可以缓存某个名称不存在的查找结果。
- **inode** 表示文件系统对象及其元数据，例如类型、权限和所有者。目录也是文件系统对象，有对应 inode。不同名称可以通过硬链接关联同一个 inode。
- **dcache** 缓存 dentry。查找命中且结果有效时，VFS 可以利用缓存；缓存未命中或需要重新验证时，VFS 会调用具体文件系统的查找方法。ext4 等文件系统再根据自己的目录格式查找名称和 inode，必要时读取存储设备。

因此，路径遍历不等于每个分量都发生磁盘 I/O：dentry、inode 和文件数据等缓存可能已包含所需信息。文件系统也可能要求重新验证缓存，例如某些网络文件系统；是否产生 I/O 取决于缓存、文件系统和当前状态。

## 挂载点、符号链接和 `..`

若 `/home` 是挂载点，VFS 在走到这里时会切换到挂载在该位置的文件系统根目录，然后继续查找 `alice`。这让不同文件系统呈现为一棵目录树；`findmnt --target /home` 可查看当前命名空间中相关的挂载关系。

路径中的符号链接会让查找转到链接目标，再继续处理余下分量；相对链接目标相对于链接所在目录解析。`..` 向上走，但不会越过进程的根目录，也可能跨越挂载点。shell 的 `cd -L` 和 `cd -P` 对符号链接及 `..` 的处理方式不同，所以展示的逻辑路径与物理路径可能不同。

## 动手观察

在 Linux 上运行下面的命令；`strace` 可能需要单独安装。使用新的 Bash，是为了跟踪执行 `cd` 的 shell 本身，不改变当前交互式 shell 的工作目录：

```bash
strace -e trace=chdir,fchdir,getcwd bash --noprofile --norc -c 'cd /tmp && pwd -P' 2>&1
```

输出中可能出现 `chdir("/tmp") = 0`，表示切换成功；其他调用及显示格式取决于 shell 和系统版本。`strace` 展示的是系统调用边界，**不会逐个显示 VFS 的 dentry 查找或每次缓存命中**。要深入观察内部路径，需要内核跟踪工具和对应版本的内核信息。

常见失败包括：`ENOENT`（路径分量不存在）、`ENOTDIR`（要求为目录的分量不是目录）、`EACCES`（缺少搜索权限）和 `ELOOP`（解析时符号链接过多）。可以用 `ls -ld` 检查目录权限，用 `namei -l /path/to/dir` 逐级查看路径；实际权限还可能受 ACL 等因素影响。

参考：[Linux 内核路径查找文档](https://docs.kernel.org/filesystems/path-lookup.html)、[chdir(2)](https://man7.org/linux/man-pages/man2/chdir.2.html)、[path_resolution(7)](https://man7.org/linux/man-pages/man7/path_resolution.7.html)。
