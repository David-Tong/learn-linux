# 文件 inode 和属性标志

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
