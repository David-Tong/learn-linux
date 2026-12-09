# Linux 进程间通信（IPC）

进程通常拥有独立的虚拟地址空间。一个进程不能直接读取另一个进程的普通变量；交换数据或协调工作需要进程间通信（Inter-Process Communication，IPC）。Linux 提供管道、套接字、共享内存、消息队列和信号等机制。

## 如何选择

| 机制 | 数据与方向 | 适用场景 | 注意事项 |
| --- | --- | --- | --- |
| 匿名管道 pipe | 单向字节流 | 父子进程、shell 管道 | 没有消息边界，双向通常需要两条管道 |
| 命名管道 FIFO | 单向字节流 | 通过路径连接本机进程 | 打开可能阻塞，路径本身不保存数据 |
| Unix 域套接字 | 双向字节流或数据报 | 本机服务与客户端 | 需要设计协议、权限和断线处理 |
| 共享内存 | 共享的一块内存 | 大量数据、减少复制 | 需要另外处理同步和清理 |
| 消息队列 | 有边界的消息 | 异步传递任务或事件 | 容量有限，不适合任意大小的数据 |
| 信号 | 事件通知 | 终止、重新加载配置 | 普通信号可能合并，不适合传输大量数据 |
| 信号量、互斥锁 | 同步机制 | 协调共享资源 | 需要考虑死锁和进程异常退出 |
| TCP/UDP 套接字 | 字节流或数据报 | 同机或跨主机通信 | 需要处理地址和网络协议 |

一般来说，命令组合使用管道；本机服务的请求和响应可以考虑 Unix 域套接字；如果实际测量表明复制或吞吐量是瓶颈，再评估共享内存的复杂度。

## 匿名管道

`pipe()` 创建一对文件描述符，一端读、一端写。父进程可以在 `fork()` 后把描述符传给子进程；shell 的 `|` 也使用管道连接命令：

```bash
printf 'apple\nbanana\napricot\n' | grep '^a' | wc -l
# 输出：2
```

`printf` 输出三行文本，`\n` 表示换行；第一个 `|` 将输出送给 `grep '^a'`，筛选以 `a` 开头的行；第二个 `|` 将结果交给 `wc -l` 统计行数。

管道传递的是字节流，没有消息边界。缓冲区满时，阻塞模式下的写入会等待；所有写端关闭且剩余数据读完后，读端才读到 EOF。所有读端关闭后，写入可能触发 `SIGPIPE`，或在信号被忽略等情况下返回 `EPIPE`。父子进程应关闭不需要的管道端，否则可能一直等不到 EOF。

## 命名管道 FIFO

FIFO 在文件系统中有名字，因此没有亲缘关系的进程也可以通过它通信。下面在两个终端中操作：

```bash
# 终端 1：创建 FIFO 并等待数据
mkfifo /tmp/ipc-demo-"$USER"
cat /tmp/ipc-demo-"$USER"
```

```bash
# 终端 2：写入数据
printf 'hello from another process\n' > /tmp/ipc-demo-"$USER"
```

`mkfifo` 创建命名管道，`$USER` 展开为当前用户名；`cat` 从管道读取并显示内容。另一个终端的 `printf` 生成一行文本，`>` 将输出写入 FIFO。`rm` 在实验结束后删除 FIFO 的路径。

实验结束后执行 `rm /tmp/ipc-demo-"$USER"`。普通阻塞模式下，只读打开通常等待写端，只写打开通常等待读端。FIFO 路径是通信入口，不是保存消息的普通文件。实际服务应在受控目录创建 FIFO 并设置权限。

## Unix 域套接字

Unix 域套接字使用 `AF_UNIX`，用于同一台主机上的进程通信。`SOCK_STREAM` 提供双向字节流；`SOCK_DGRAM` 保留数据报边界。Linux 还支持面向连接且保留消息边界的 `SOCK_SEQPACKET`。

下面用 `socat` 和 shell 演示双向通信。`socat` 可能需要单独安装：Debian/Ubuntu 可运行 `sudo apt install socat`，RHEL 系可根据发行版运行 `sudo dnf install socat`。在两个终端中操作：

```bash
# 终端 1：创建私有目录，打印 socket 路径并等待一个连接
demo_dir=$(mktemp -d)
printf 'Socket path: %s/server.sock\n' "$demo_dir"
socat - "UNIX-LISTEN:$demo_dir/server.sock"

# 通信结束后执行
rm -f -- "$demo_dir/server.sock"
rmdir -- "$demo_dir"
```

```bash
# 终端 2：将路径替换为终端 1 打印的实际路径
socat - UNIX-CONNECT:/tmp/tmp.example/server.sock
```

`mktemp -d` 创建临时目录，`$(...)` 将其路径保存到 `demo_dir`；`printf` 显示 socket 路径。服务端的 `socat -` 使用标准输入和输出，`UNIX-LISTEN:` 在指定路径监听；客户端的 `UNIX-CONNECT:` 连接该路径。`rm -f --` 删除 socket 路径，`-f` 允许路径已不存在，`--` 表示后面是路径；`rmdir` 删除空目录。安装命令中的 `apt` 和 `dnf` 是发行版的软件包管理器，`sudo` 以管理员权限执行安装。

连接后，在任一终端输入一行并按 Enter，另一终端就能看到；双方都可以发送。结束时按 Ctrl+C，然后在终端 1 执行清理命令。这里的 `socat -` 将标准输入和标准输出连接到套接字；它是交互演示，并没有定义生产协议。

生产环境的流协议必须处理短读、短写和消息边界，例如使用长度前缀。路径套接字可结合目录和 socket 文件权限控制访问；Linux 抽象命名空间不对应文件系统路径，不能依赖文件权限控制。需要验证对端身份时，可考虑 `SO_PEERCRED`；还可以通过 `SCM_RIGHTS` 传递文件描述符。

## 共享内存与同步

共享内存让多个进程把同一块内存映射到各自地址空间。常见接口包括 POSIX 的 `shm_open()`、`ftruncate()`、`mmap()`，以及 System V 的 `shmget()`、`shmat()`。也可以将同一个文件以 `MAP_SHARED` 映射。各进程映射的虚拟地址不一定相同，共享数据结构不应直接依赖普通进程内指针。

典型流程：

1. 创建共享内存对象并设置大小，其他进程按约定名称打开。
2. 各进程映射内存，约定数据格式、版本和初始化方式。
3. 使用进程间可用的同步机制保护数据，例如设置 `PTHREAD_PROCESS_SHARED` 的互斥锁或 POSIX 信号量。
4. 结束后解除映射、关闭描述符，并由约定的所有者调用 `shm_unlink()` 删除不再需要的名称。

共享内存本身不提供消息边界，也不保证并发读写的正确顺序。还要考虑初始化竞争、进程异常退出、超时和恢复。`shm_unlink()` 删除名称后，已有映射仍可使用，底层对象在所有引用释放后销毁。

### tmpfs 文件读写和共享映射有什么区别？

`/dev/shm` 通常是 tmpfs，它的内容主要保存在内存中，也可能被换出到 swap。把文件写到 `/dev/shm`，再用 `cat` 读取，确实是通过内存中的文件交换数据。和对普通文件使用 `write()`、`read()` 的**操作方式是一样的**；普通磁盘文件的内容也可能在内核页缓存中，读取不一定每次都访问磁盘。

共享内存更重要的区别是**进程如何访问数据**：两个进程可以用 `mmap(..., MAP_SHARED, ...)` 将同一对象的页映射到各自的虚拟地址空间。映射后，程序用普通内存读写指令访问这块区域，无需为每次数据访问调用 `read()` 或 `write()`。映射本身仍需系统调用，缺页、同步和输出等也可能涉及内核。普通文件也可以用 `MAP_SHARED` 映射，tmpfs 不自动意味着程序已经使用了共享映射。

`/proc` 则主要是内核提供的进程和系统信息接口，里面的条目通常不是可任意创建、存储数据的普通文件；有的条目可写是因为内核提供了特定控制接口。读到由内核提供的数据，不等于两个用户进程映射了同一块可共享内存。

### 动手：父子进程共享映射

Bash 没有直接创建并读写共享映射的内建命令，因此这里用 Python 标准库的 `mmap` 和 `os.fork()` 演示。需要在 Linux 上安装 `python3`，不需要额外的 Python 包：

```bash
python3 - <<'PY'
import mmap
import os

message = b"hello from child"
shared = mmap.mmap(-1, 4096, flags=mmap.MAP_SHARED,
                   prot=mmap.PROT_READ | mmap.PROT_WRITE)

pid = os.fork()
if pid == 0:
    try:
        shared[:len(message)] = message
        shared.close()
    except Exception:
        os._exit(1)
    os._exit(0)

try:
    _, status = os.waitpid(pid, 0)
    if not os.WIFEXITED(status) or os.WEXITSTATUS(status) != 0:
        raise RuntimeError("child failed")
    print("Parent reads:", shared[:len(message)].decode())
finally:
    shared.close()
PY
# 输出：Parent reads: hello from child
```

逐条解释：

1. `python3 - <<'PY'`：启动 Python，从标准输入读取代码，直到单独一行 `PY`；引号阻止 Bash 展开代码中的内容。
2. `import mmap`、`import os`：导入共享映射和进程操作所需的标准库模块。
3. `message = b"hello from child"`：创建要传递的消息。比较下面两种写法：

   ```python
   message = b"hello from child"  # bytes，字节序列
   message = "hello from child"   # str，Unicode 文本
   ```

   | 比较 | `b"hello from child"` | `"hello from child"` |
   | --- | --- | --- |
   | 类型 | `bytes` | `str` |
   | 表示什么 | 一串字节；每个字节的值为 0～255 | 一串 Unicode 码点，表示文本 |
   | 长度 | 16 个字节 | 16 个 Unicode 码点 |
   | 下标 `[0]` | 整数 `104`，即第一个字节的值 | 字符串 `"h"`，即第一个码点 |
   | 写入 `mmap` 切片 | 可以直接写入 | 不能直接写入，需要先编码 |

   例如，`h` 的 ASCII 编码值是十进制的 `104`。第一种写法中的第一个元素就是数值为 104 的字节；第二种写法中的第一个元素是文本 `"h"`。`bytes` 的打印结果常用 `b"..."` 显示可打印的 ASCII 字节，便于阅读，但它仍然是字节数据，不是 `str`。两种对象也不会因为显示相似就相等：`b"hello" == "hello"` 的结果是 `False`。

   用 `print` 可以直接对照：

   ```python
   text = "hello from child"
   data = b"hello from child"
   print(text)        # hello from child
   print(data)        # b'hello from child'
   print(type(text))  # <class 'str'>
   print(type(data))  # <class 'bytes'>
   print(data.hex())  # 68656c6c6f2066726f6d206368696c64
   ```

   两行显示的字母相同，是因为 Python 为方便阅读，把 `bytes` 中可打印的 ASCII 字节显示成对应字符；直接 `print(data)` 时前面仍有 `b`，表示它是字节串。如果先用 `data.decode("utf-8")` 解码再打印，或某些工具自行解码后显示，输出就可能与文本完全一样。显示结果相同不代表类型相同，可以用 `type()` 检查。

   具体来说，UTF-8 对这些 ASCII 字符使用相同的单字节编码：`h` → 十六进制 `68`（十进制 104），`e` → `65`，`l` → `6c`，`o` → `6f`，空格 → `20`。所以 `"hello".encode("utf-8")` 得到的 5 个字节是 `68 65 6c 6c 6f`；`.hex()` 把每个字节显示为两位十六进制数字，不是在额外编码原消息。中文则不同：`"你".encode("utf-8")` 的三个字节是 `e4 bd a0`，Python 通常显示为 `b'\xe4\xbd\xa0'`。

   **`str` 和 `bytes` 如何互相转换？**

   `str.encode(编码)` 将文本**编码**成字节；`bytes.decode(编码)` 将字节**解码**成文本：

   ```python
   text = "hello from child"      # str：文本
   data = b"hello from child"     # bytes：字节

   encoded = text.encode("utf-8") # str → bytes
   print(encoded)                 # b'hello from child'
   print(type(encoded))           # <class 'bytes'>
   print(encoded == data)         # True

   decoded = data.decode("utf-8") # bytes → str
   print(decoded)                 # hello from child
   print(type(decoded))           # <class 'str'>
   print(decoded == text)         # True
   ```
   两个方法都返回新对象，不会修改原来的 `text` 或 `data`。括号中省略编码时，Python 的 `encode()` 和 `decode()` 默认使用 UTF-8；显式写出 `"utf-8"` 可以让协议更清楚。编码和解码通常应使用相同的编码。若字节不符合指定编码，默认会抛出 `UnicodeDecodeError`，例如 `b"\xff".decode("utf-8")`。可以用 `decode("utf-8", errors="replace")` 替换无效字节，但这会丢失原始文本信息。

   注意，`str(data)` 不等于解码：它会得到类似 `"b'hello'"` 的字节串表示形式；要还原文本，应使用 `data.decode("utf-8")`。
   英文字母和空格在 UTF-8 中各占一个字节，因此这里恰好都是 16。换成 `"你好"` 时，`len("你好")` 是 2，而 `len("你好".encode("utf-8"))` 是 6。`str` 的长度严格来说是 Unicode 码点数，不一定等于人眼看到的字符数；`bytes` 的长度始终是字节数。字节本身也不记录使用了哪种文本编码，收发双方需要约定编码；用不匹配的编码解码可能出错或产生错误文本。

   本例中 `shared` 是内存映射，切片写入需要字节数据，因此 `shared[:len(message)] = message` 可直接使用第一种写法。若使用第二种，先执行 `message = message.encode("utf-8")`；此后 `len(message)` 才是要写入的字节数。`b"..."` 字面量只能直接包含 ASCII 字符，非 ASCII 文本应先写成 `str` 再编码。无论 `str` 还是 `bytes`，它们本身都不会因为加上 `b` 就变成共享内存；是后面的赋值把字节写入了共享映射。
4. `mmap.mmap(-1, 4096, ...)`：创建 4096 字节的匿名映射，`-1` 表示不使用文件描述符；`MAP_SHARED` 使映射可共享，`PROT_READ | PROT_WRITE` 允许读写。
5. `pid = os.fork()`：创建子进程。父进程得到子进程的 PID，子进程得到 0；子进程继承父进程的共享映射。
6. `shared[:len(message)] = message`：子进程将字节写入映射的开头；`len(message)` 是消息长度。
7. `shared.close()` 和 `os._exit(0)`：子进程关闭自己持有的映射并成功退出；如果写入或关闭出错，则以状态 1 退出。
8. `os.waitpid(pid, 0)`：父进程等待子进程退出；`WIFEXITED` 和 `WEXITSTATUS` 检查子进程是否成功完成。等待确保父进程在写入完成后读取。
9. `shared[:len(message)].decode()`：父进程从共享映射读取相同数量的字节，并解码成文本；`print` 输出结果。
10. `finally: shared.close()`：父进程读取结束或发生错误时，关闭自己的映射。匿名映射没有创建需要手动删除的文件。

这是有亲缘关系的进程共享匿名映射，并不是通过 `shm_open()` 按名称连接的 POSIX 共享内存。无亲缘关系的进程可以通过共享内存对象或同一个文件分别建立 `MAP_SHARED` 映射。持续并发读写时，仅有共享映射不够，还需要进程间锁、信号量等同步机制。

## 消息队列

消息队列由内核维护，可以发送和接收有边界的消息。Linux 支持 POSIX 消息队列（`mq_open()`、`mq_send()`、`mq_receive()`）和 System V 消息队列（`msgget()`、`msgsnd()`、`msgrcv()`）；两套接口不同。POSIX 消息队列支持优先级；队列满或空时调用可能阻塞，也可选择非阻塞模式。

队列的消息数量和大小有限制。它可以解耦发送方和接收方，但不自动提供应用级确认、重试或跨机器持久化。POSIX 队列通过 `mq_unlink()` 删除名称；System V 队列通过 `msgctl(..., IPC_RMID, ...)` 删除。

### 动手：System V 消息队列

Bash 没有直接发送 System V 消息的内建命令。下面使用 Python 标准库的 `ctypes` 调用 Linux 的 C 库，不需要安装第三方 Python 包；还需要提供 `ipcs` 和 `ipcrm` 的 util-linux。按顺序在同一个 Linux 终端运行：

```bash
# 创建临时目录和用于操作队列的脚本
demo_dir=$(mktemp -d)
cat > "$demo_dir/queue.py" <<'PY'
import ctypes
import os
import sys

libc = ctypes.CDLL(None, use_errno=True)
libc.msgget.argtypes = [ctypes.c_int, ctypes.c_int]
libc.msgget.restype = ctypes.c_int
libc.msgsnd.argtypes = [ctypes.c_int, ctypes.c_void_p, ctypes.c_size_t, ctypes.c_int]
libc.msgsnd.restype = ctypes.c_int
libc.msgrcv.argtypes = [ctypes.c_int, ctypes.c_void_p, ctypes.c_size_t, ctypes.c_long, ctypes.c_int]
libc.msgrcv.restype = ctypes.c_ssize_t

class Message(ctypes.Structure):
    _fields_ = [("type", ctypes.c_long), ("text", ctypes.c_char * 1024)]

def check(result):
    if result == -1:
        error = ctypes.get_errno()
        raise OSError(error, os.strerror(error))
    return result

action = sys.argv[1]
if action == "create":
    print(check(libc.msgget(0, 0o600)))  # IPC_PRIVATE
elif action == "send":
    message = Message()
    message.type = 1
    message.text = b"hello queue"
    check(libc.msgsnd(int(sys.argv[2]), ctypes.byref(message), len(message.text), 0))
elif action == "receive":
    message = Message()
    count = check(libc.msgrcv(int(sys.argv[2]), ctypes.byref(message), 1024, 0, 0o4000))
    print(bytes(message.text)[:count].decode())
else:
    raise SystemExit("Unknown action")
PY

# 创建只供当前用户访问的私有队列，保存队列 ID
queue_id=$(python3 "$demo_dir/queue.py" create)
printf 'Queue ID: %s\n' "$queue_id"
ipcs -q -i "$queue_id"

# 独立进程发送类型为 1 的消息
python3 "$demo_dir/queue.py" send "$queue_id"

# 另一个进程接收一条消息，输出 hello queue
python3 "$demo_dir/queue.py" receive "$queue_id"

# 删除本次创建的队列和文件
ipcrm -q "$queue_id"
rm -- "$demo_dir/queue.py"
rmdir -- "$demo_dir"
```

各条命令的作用：

- `demo_dir=$(mktemp -d)`：创建私有临时目录并保存路径。
- `cat > "$demo_dir/queue.py" <<'PY'`：把后续内容写入 Python 脚本，直到单独一行的 `PY`；引号阻止 shell 展开脚本内容。
- `queue_id=$(python3 "$demo_dir/queue.py" create)`：运行脚本创建队列，并将输出的 ID 保存到变量；权限 `0600` 允许所有者读写。
- `printf 'Queue ID: %s\n' "$queue_id"`：显示队列 ID。
- `ipcs -q -i "$queue_id"`：显示指定队列的详细信息；`-q` 选择消息队列，`-i` 指定 ID。
- `python3 "$demo_dir/queue.py" send "$queue_id"`：启动独立进程，向该队列发送一条类型为 1 的消息。
- `python3 "$demo_dir/queue.py" receive "$queue_id"`：启动另一个进程，读取并显示队列的第一条消息。
- `ipcrm -q "$queue_id"`：删除指定 ID 的 System V 消息队列。
- `rm -- "$demo_dir/queue.py"`：删除脚本文件；`rmdir -- "$demo_dir"`：删除空目录。

脚本中 `ctypes.CDLL` 加载 C 库，`argtypes` 和 `restype` 声明各函数参数及返回值；`Message` 包含消息类型和正文。`msgget(0, 0o600)` 使用 Linux 的 `IPC_PRIVATE` 创建队列；`msgsnd` 发送正文，`msgrcv` 的类型参数 `0` 选择第一条消息。接收标志 `0o4000` 是 Linux 的 `IPC_NOWAIT`：队列为空时立即报错，而不是无限等待。`check` 将系统调用错误转为 Python 异常。

如果实验中途失败，使用保存的队列 ID 执行 `ipcrm -q "$queue_id"`，然后删除临时目录中的脚本。这演示的是 System V 队列，而不是 POSIX 消息队列。

## 信号与同步原语

信号主要用于通知进程发生了事件。例如启动进程并请求其终止：

```bash
sleep 300 &
pid=$!
kill -TERM "$pid"
wait "$pid" 2>/dev/null
```

`sleep 300 &` 在后台启动一个等待 300 秒的进程；`$!` 是最近启动的后台任务的 PID，保存在 `pid` 中。`kill -TERM` 向该 PID 发送 `SIGTERM`；`wait` 等待其结束并回收退出状态，`2>/dev/null` 隐藏标准错误中的结束提示。

`SIGTERM` 默认终止进程，程序可以捕获它并执行清理；`SIGKILL` 不能被捕获或忽略。普通信号可能合并，不适合统计每次事件；实时信号支持排队，但也有资源限制。信号处理函数中只能调用异步信号安全的函数，复杂工作通常交给正常执行流程。

信号量和互斥锁用于控制并发，而不是传输业务数据。Linux 的 `eventfd` 也常用于事件通知，`futex` 是许多用户态锁的底层构件。

### 动手：用文件锁保护共享计数器

`flock` 提供跨进程的协作式文件锁，可以演示互斥访问；它不是 POSIX 互斥锁或信号量的直接演示。下面启动两个 Bash 进程，各自递增 100 次：

```bash
demo_dir=$(mktemp -d)
printf '0\n' > "$demo_dir/count"

worker() {
  local i value
  for ((i = 0; i < 100; i++)); do
    (
      flock -x 9
      read -r value < "$demo_dir/count"
      printf '%s\n' "$((value + 1))" > "$demo_dir/count"
    ) 9> "$demo_dir/lock"
  done
}

worker & first=$!
worker & second=$!
wait "$first" "$second"
cat "$demo_dir/count"  # 输出：200
rm -- "$demo_dir/count" "$demo_dir/lock"
rmdir -- "$demo_dir"
```

`mktemp -d` 创建临时目录，`printf` 初始化计数文件。`worker()` 定义函数，`local` 声明局部变量，`for ((...))` 循环 100 次。每次循环的 `( ... )` 创建子 shell，`9> "$demo_dir/lock"` 将锁文件打开为文件描述符 9；`flock -x 9` 获取独占锁。`read -r` 读取计数，`$((value + 1))` 计算新值，`printf` 写回文件；子 shell 结束时描述符关闭并释放锁。

两个 `worker &` 在后台运行工作函数，`$!` 分别保存任务 PID；`wait` 等待两者结束。`cat` 显示最终计数，`rm` 删除数据文件和锁文件，`rmdir` 删除空目录。

两个进程都必须使用同一把锁，才能保护读、修改、写的整个过程。`flock` 通常由 util-linux 提供；此处锁的作用是同步，不是传输消息。

## TCP 和 UDP 套接字

下面的命令使用前面安装的 `socat`，只在本机回环地址 `127.0.0.1` 通信。先启动终端 1，再启动终端 2；端口被占用时可选择其他空闲端口。

### TCP：双向字节流

```bash
# 终端 1：等待一个 TCP 连接
socat - TCP-LISTEN:18080,bind=127.0.0.1,reuseaddr
```

```bash
# 终端 2：连接服务端
socat - TCP:127.0.0.1:18080
```

服务端 `socat` 的 `TCP-LISTEN:18080` 监听端口，`bind=127.0.0.1` 限制为本机，`reuseaddr` 允许重用本地地址；客户端的 `TCP:127.0.0.1:18080` 发起连接。两边的 `-` 都表示标准输入和输出。

双方输入一行并按 Enter，另一端会显示；按 Ctrl+C 结束。TCP 是字节流，应用需要自行定义消息边界。

### UDP：数据报

```bash
# 终端 1：等待一个 UDP 数据报，然后原样返回
socat UDP-RECVFROM:18081,bind=127.0.0.1 EXEC:/bin/cat
```

```bash
# 终端 2：发送一条数据报并等待回复
printf 'hello udp\n' | socat -T 2 - UDP:127.0.0.1:18081
# 输出：hello udp
```

服务端的 `UDP-RECVFROM:18081` 接收数据报，`bind=127.0.0.1` 只监听本机；`EXEC:/bin/cat` 启动 `cat`，把收到的数据写回。客户端 `printf` 产生文本，`|` 把文本传给 `socat`，`UDP:127.0.0.1:18081` 指定目标，`-T 2` 设置两秒的总空闲超时。

本例服务端处理一次后退出；客户端等待时间最多约两秒。UDP 保留数据报边界，但不保证交付、顺序或去重；真正的应用需要按需求处理超时和重试。

## 查看和排查

```bash
ipcs -a                                      # 查看 System V IPC 对象
ss -xap                                      # 查看 Unix 域套接字
ls -l /proc/<PID>/fd                         # 查看进程的文件描述符
strace -p <PID> -e trace=network,read,write,close
```

`ipcs -a` 显示 System V IPC 资源；`ss -xap` 查看所有 Unix 域套接字及可见的进程信息。`ls -l` 列出指定进程的文件描述符链接；`strace -p` 附加到进程，`-e trace=...` 限定要跟踪的系统调用。查看其他用户的进程或附加跟踪可能需要额外权限，按 Ctrl+C 结束跟踪。

把 `<PID>` 替换为实际进程号。`ipcs` 主要显示 System V IPC 对象，不代表所有 IPC 资源；POSIX 消息队列和共享内存在 Linux 上通常分别与 `/dev/mqueue` 和 `/dev/shm` 有关，是否可见取决于挂载和权限。`ss` 和 `/proc` 的结果也受权限及 namespace 影响。容器之间能否通信还取决于 IPC、网络和挂载等 namespace 配置，以及套接字路径是否共享。不要在不了解所有者时删除 IPC 对象。

参考：[ipc(7)](https://man7.org/linux/man-pages/man7/ipc.7.html)、[pipe(7)](https://man7.org/linux/man-pages/man7/pipe.7.html)、[unix(7)](https://man7.org/linux/man-pages/man7/unix.7.html)、[shm_overview(7)](https://man7.org/linux/man-pages/man7/shm_overview.7.html)、[mq_overview(7)](https://man7.org/linux/man-pages/man7/mq_overview.7.html)、[signal-safety(7)](https://man7.org/linux/man-pages/man7/signal-safety.7.html)。
