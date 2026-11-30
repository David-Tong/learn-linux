# containerd 如何与 Docker 一起工作

containerd 是容器运行时，负责管理容器生命周期，并提供镜像内容、快照和运行时等能力。Docker Engine 可以使用 containerd 来运行容器；containerd 也可以由 Kubernetes 等其他客户端使用。本文以 Ubuntu/Linux 上的 Docker Engine 和独立运行的 containerd 为例，介绍它们的关系以及常用的查看命令。

安装 Docker 的过程见 [在 Ubuntu 上安装和运行 Docker](ubuntu-docker.md)，宿主机上的文件和配置见 [Docker 在宿主机上的配置与文件](docker-host-files.md)。示例在宿主机执行，访问系统服务和 socket 通常需要 `sudo`。Docker Desktop、rootless 或自定义安装的服务和 socket 路径可能不同。

## Docker、containerd 和 runc 的分工

| 组件 | 主要职责 |
| --- | --- |
| `docker` | 命令行客户端，把用户请求发送给 Docker Engine API |
| `dockerd` | Docker 守护进程，管理 Docker 容器、网络、卷、构建和 API 等功能，并协调底层运行时 |
| `containerd` | 提供容器生命周期管理、镜像内容和快照等运行时能力 |
| `containerd-shim` | 作为 containerd 与容器运行时及容器进程之间的中间层，管理进程生命周期和 I/O |
| `runc` | 常见的 OCI 低层运行时，按照容器配置创建并启动进程 |

典型调用链可以概括为：

```text
docker CLI → dockerd → containerd → containerd-shim → runc → 容器进程
```

这是便于理解的简化图，不代表这些进程始终具有这条父子关系。`runc` 通常在创建或启动任务后退出；shim 会继续处理容器进程的生命周期和 I/O。也可以配置其他兼容运行时，因此不一定使用 `runc`。具体机制见 [containerd Runtime V2](https://containerd.io/docs/main/runtime-v2/) 和 [Docker 运行时配置](https://docs.docker.com/engine/daemon/alternate-runtimes/)。

执行 `docker run` 时，CLI 先请求 `dockerd`；Docker 检查镜像并处理容器配置、网络和挂载等，再通过 containerd 创建和启动任务。底层运行时利用 Linux 的 namespace、cgroup 等机制启动容器进程。相关隔离机制见 [容器运行时如何使用 namespace 和 cgroup](../namespace-cgroup/container-runtime.md)。

### 镜像存储与运行容器

是否使用 containerd **镜像存储**，与 Docker 是否使用 containerd **运行容器**是两个问题。Docker Engine 29.0 及以后版本的全新安装默认使用 containerd 镜像存储；旧版本升级后的安装可能继续使用经典存储驱动，如 `overlay2`。使用 containerd 镜像存储时，containerd 通过 snapshotter 管理镜像层和容器快照；经典存储驱动则由 Docker 管理相应的镜像和可写层。两种情况下 Docker 都可以使用 containerd 管理容器运行。

```bash
sudo docker info --format '驱动: {{.Driver}}；驱动状态: {{json .DriverStatus}}'
```

结果取决于版本和配置，结合 [Docker 的 containerd 镜像存储文档](https://docs.docker.com/engine/storage/containerd/) 判断。不要为了观察而切换后端：另一后端中的镜像和容器可能暂时不可见。

## 查看服务和进程

```bash
containerd --version
ctr version
sudo systemctl status containerd --no-pager
sudo systemctl cat containerd
sudo journalctl -u containerd -n 100 --no-pager
ps -ef | grep '[c]ontainerd'
```

`containerd --version` 查看本机可执行文件版本；`ctr version` 还会尝试连接服务端。服务名称和启动方式因安装而异；Docker 也可能使用自己管理的 containerd 或嵌入式 containerd，因此没有独立的 `containerd.service` 不一定表示 Docker 没有使用 containerd。停止或重启 containerd 可能影响 Docker 以及共享它的其他工作负载，排查时先检查依赖。

常见系统 containerd socket 是 `/run/containerd/containerd.sock`，可用 `sudo systemctl cat containerd`、Docker 的启动参数和日志确认实际地址。本文下面的 `ctr` 示例假设连接这个默认 socket；如果实际地址不同，在 `ctr` 后面加 `--address /实际路径/containerd.sock`。例如：

```bash
sudo ctr --address /run/containerd/containerd.sock version
```

Docker 的嵌入式 containerd 使用不同的 endpoint；应查看 [嵌入式 containerd 文档](https://docs.docker.com/engine/daemon/embedded-containerd/) 和实际日志。直接访问 Docker 管理的 endpoint 适合诊断，不应通过它修改 Docker 拥有的状态。

## ctr：containerd 的底层客户端

`ctr` 是 containerd 提供的调试和管理工具，不是 Docker CLI 的直接替代品；其命令和选项不保证跨版本稳定。先查看本机帮助：

```bash
ctr --help
ctr containers --help
ctr tasks --help
ctr images --help
```

下面以只读查询为主。`ctr` 直接访问 containerd，绕过 Docker 的管理逻辑；对 Docker 管理的对象请使用 `docker` 命令创建、停止和删除，不要用 `ctr` 修改或删除它们，否则可能使两边状态不一致。

### containerd namespace

containerd namespace 是客户端使用的管理范围，与 Linux 内核 namespace 不同，也不是安全边界。不同 namespace 可以有各自的容器和镜像名称等元数据，底层按内容寻址的数据可以共享。

```bash
sudo ctr namespaces list
sudo ctr --namespace moby containers list
sudo ctr --namespace moby tasks list
sudo ctr --namespace moby images list
```

不指定时 `ctr` 通常使用 `default`；Docker 默认使用 `moby`，但用户命名空间映射或具体配置可能改变名称。先用 `namespaces list` 查看实际值。即使选对 namespace，也不能保证 `ctr images list` 与 `docker images` 完全相同：镜像存储后端、地址和客户端管理的元数据可能不同。Kubernetes 常使用 `k8s.io`，前提是它连接的是同一个 containerd 实例。

### 容器、任务、镜像和插件

```bash
sudo ctr --namespace moby containers list
sudo ctr --namespace moby containers info <容器ID>
sudo ctr --namespace moby tasks list
sudo ctr --namespace moby images list
sudo ctr plugins list
```

将 `<容器ID>` 替换为 `containers list` 中的 ID。containerd 的 container 对象保存配置和元数据；task 表示执行容器工作负载的运行时任务。容器对象存在并不表示任务正在运行；任务列表中的状态也应结合 Docker 的 `docker ps -a` 和 `docker inspect` 理解。`plugins list` 可查看运行时、snapshotter 等插件及其状态，不同版本的插件名称和输出可能不同。

### 观察事件

```bash
sudo ctr --namespace moby events
```

该命令持续输出事件，按 `Ctrl+C` 退出。在另一个终端用 Docker 启动或停止自己的测试容器，可以观察相应事件；事件内容和数量因版本与操作而异。

## 一个独立的 ctr 实验

下面的例子在 containerd 的 `default` namespace 创建临时容器，**不会成为 Docker 管理的容器**。需要联网拉取镜像、安装并正确配置兼容的运行时；镜像引用使用完整名称。先确认名称 `ctr-hello` 未被占用：

```bash
sudo ctr --namespace default containers list
sudo ctr --namespace default images pull docker.io/library/busybox:latest
sudo ctr --namespace default run --rm docker.io/library/busybox:latest ctr-hello echo 'hello from containerd'
```

运行成功会输出 `hello from containerd`。`--rm` 在任务结束后清理这个实验的容器对象和相关快照，拉取的镜像仍会保留。`ctr run` 不会自动提供与 `docker run` 相同的网络、端口发布和其他高层功能。实验镜像如需清理，先确认没有其他用途，再使用 `sudo ctr --namespace default images remove docker.io/library/busybox:latest`；共享内容可能仍被其他对象引用。

## nerdctl 与 crictl

- `nerdctl` 是面向 containerd 的 Docker 风格客户端，提供比 `ctr` 更方便的日常操作；它是独立工具，不一定随 Docker 安装。即使连接同一个 containerd，直接创建的容器也不等同于 Docker 管理的容器。参见 [nerdctl](https://github.com/containerd/nerdctl)。
- `crictl` 面向 Kubernetes 的 CRI 接口，常用于排查 Kubernetes 节点。它连接的是 CRI endpoint，不是 Docker Engine API；具体 endpoint 和安装方式取决于集群。参见 [crictl 文档](https://kubernetes.io/docs/tasks/debug/debug-cluster/crictl/)。

日常管理 Docker 容器优先使用 `docker`；需要排查 containerd 时，再确认 endpoint 和 namespace 后使用 `ctr` 等工具。

## 参考资料

- [containerd 入门与客户端](https://containerd.io/docs/main/getting-started/)
- [containerd namespace](https://containerd.io/docs/main/namespaces/)
- [containerd Runtime V2 和 shim](https://containerd.io/docs/main/runtime-v2/)
- [ctr 源码中的工具说明](https://github.com/containerd/containerd/blob/main/cmd/ctr/app/main.go)
- [Docker containerd 镜像存储](https://docs.docker.com/engine/storage/containerd/)
