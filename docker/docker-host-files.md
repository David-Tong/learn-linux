# Docker 在宿主机上的配置与文件

本文以使用 systemd 的 Ubuntu/Linux 上的 Docker Engine 为例，介绍 Docker 在宿主机上的常见配置、数据和运行时文件。路径是默认值，安装方式、版本、rootless 模式和自定义配置都可能改变它们。Docker Desktop 的守护进程通常运行在 Linux 虚拟机或 WSL 环境中，不能直接把下面的路径理解为 Windows 或 macOS 的路径。

安装和基本使用参见 [在 Ubuntu 上安装和运行 Docker](ubuntu-docker.md)，容器内部的文件系统参见 [容器的文件系统、镜像与宿主机内核兼容性](container-filesystem-kernel.md)。以下命令在 Docker 守护进程所在的 Linux 主机上执行；需要权限时使用 `sudo`。

## 先看整体

| 类别 | 常见路径 | 用途 |
| --- | --- | --- |
| 守护进程配置 | `/etc/docker/daemon.json` | 配置 `dockerd`，文件可以不存在 |
| systemd 配置 | `/etc/systemd/system/docker.service.d/` | 服务覆盖配置，例如代理或启动参数 |
| Docker 数据 | `/var/lib/docker/` | Docker 管理的数据、卷及其他状态 |
| containerd 数据 | `/var/lib/containerd/` | 使用 containerd 镜像存储时保存镜像内容和容器快照 |
| 运行时 socket | `/var/run/docker.sock` | Docker CLI 与守护进程通信的 Unix socket |
| 客户端配置 | `~/.docker/config.json` | 当前用户的 CLI 设置和认证相关配置 |
| 仓库证书 | `/etc/docker/certs.d/` | 特定镜像仓库的 CA 和客户端证书 |
| containerd 配置 | `/etc/containerd/config.toml` | containerd 的配置；不一定存在 |

这些文件不一定全部存在。Docker 服务端与客户端可以在不同机器上，客户端的 `~/.docker` 属于执行命令的用户，而数据目录属于实际运行守护进程的主机。

## 查看当前机器的实际状态

```bash
docker context ls
docker context show
docker version
sudo docker info
sudo systemctl status docker --no-pager
sudo systemctl cat docker
sudo systemctl show docker -p ExecStart -p FragmentPath -p DropInPaths
```

`docker context show` 显示当前用户选择的连接目标；`sudo docker` 可能使用 root 的客户端配置和不同的 context，因此比较结果时要注意执行身份。`docker info` 中的 `Docker Root Dir` 显示 Docker 数据根目录，`Storage Driver` 和 `DriverStatus` 有助于判断存储后端；它们不一定显示 containerd 的独立数据根目录。`systemctl cat` 显示服务单元和覆盖文件，`ExecStart` 可帮助发现启动参数或自定义配置路径。

## 守护进程配置：daemon.json

普通 Linux 安装默认读取 `/etc/docker/daemon.json`。rootless 模式默认读取 `~/.config/docker/daemon.json`；设置了 `XDG_CONFIG_HOME` 时使用 `$XDG_CONFIG_HOME/docker/daemon.json`。启动参数 `--config-file` 可以指定其他位置。

```bash
sudo cat /etc/docker/daemon.json
sudo dockerd --validate --config-file=/etc/docker/daemon.json
```

文件不存在并不代表 Docker 未配置：它可以使用默认值和服务启动参数。第二条命令只适用于文件存在的情况，用于检查配置文件；还需结合服务参数检查是否冲突。

下面是一个独立示例，展示日志轮转和 DNS 设置；应根据网络环境调整 DNS，并与已有配置合并，不能直接覆盖已有文件：

```json
{
  "log-driver": "json-file",
  "log-opts": {
    "max-size": "10m",
    "max-file": "3"
  },
  "dns": ["192.0.2.53"]
}
```

这里的 DNS 地址是文档示例地址，实际使用时必须换成可访问的 DNS 服务器。`log-opts` 的值使用字符串；日志默认设置通常只影响新建的容器，已有容器需要重建才能采用新的日志配置。配置文件必须是合法 JSON，不能写注释。同一选项不能同时在启动参数和 JSON 中指定，否则守护进程可能启动失败。修改前备份并检查服务参数；修改后通常需要重启服务才能应用，重启可能影响工作负载：

```bash
sudo systemctl restart docker
sudo systemctl status docker --no-pager
sudo journalctl -u docker -n 100 --no-pager
```

有关完整选项和是否支持重新加载，参见 [dockerd 参考文档](https://docs.docker.com/reference/cli/dockerd/) 和 [守护进程配置](https://docs.docker.com/engine/daemon/)。

## systemd 服务和日志

软件包通常安装 `docker.service` 和 `docker.socket`，具体位置由发行版和安装方式决定。不要直接修改软件包提供的单元文件；需要覆盖时使用 `/etc/systemd/system/docker.service.d/` 下的 drop-in，例如代理配置。修改 drop-in 后需要 `sudo systemctl daemon-reload`，并按需要重启服务。设置 `ExecStart` 时需遵守 systemd 的覆盖规则，且避免与 `daemon.json` 重复配置。

```bash
sudo systemctl cat docker.service docker.socket
sudo journalctl -u docker --since today --no-pager
```

这是 **dockerd 服务日志**。容器应用输出则通常通过 `docker logs <容器名>` 查看；它的保存位置取决于容器使用的日志驱动。默认 `json-file` 驱动会在宿主机保存日志文件；不要直接修改这些由 Docker 管理的文件。可以用 `sudo docker inspect --format '{{.HostConfig.LogConfig.Type}} {{.LogPath}}' <容器名>` 查看驱动和 Docker 记录的日志路径，某些驱动可能没有本地日志路径。

## 数据目录、镜像和卷

普通 Linux 安装的 Docker 数据根目录默认是 `/var/lib/docker`，可通过 `daemon.json` 的 `data-root` 修改。目录内部结构是实现细节，随版本和存储后端变化；不要手动删除或编辑其中的文件来管理镜像、容器和卷。

Docker Engine 29.0 及以后版本的**全新安装**默认使用 containerd 镜像存储：镜像内容和容器快照通常位于 `/var/lib/containerd`，其他 Docker 数据仍在 `/var/lib/docker`。从旧版本升级的安装可能继续使用经典存储驱动，例如 `overlay2`，其数据通常位于 Docker 数据目录中。实际情况应以机器配置为准。`data-root` 不会移动 containerd 镜像存储的数据；containerd 的根目录需要单独配置。变更存储路径或后端前应规划停机、迁移和备份；切换后端可能暂时隐藏另一后端的镜像和容器。

```bash
sudo docker info --format 'Docker 根目录: {{.DockerRootDir}}；存储驱动: {{.Driver}}；状态: {{json .DriverStatus}}'
sudo docker system df
sudo docker volume ls
sudo docker volume inspect <卷名>
sudo docker inspect --format '{{json .Mounts}}' <容器名>
```

将尖括号及其中的内容替换为实际名称。`docker system df` 是 Docker 管理对象的空间统计，不等于宿主机所有相关目录的磁盘占用。默认本地卷常在 Docker 数据目录的 `volumes/` 下，实际挂载点以 `docker volume inspect` 的 `Mountpoint` 为准；其他卷驱动可能将数据保存在别处。绑定挂载则使用创建容器时指定的宿主机路径，不受 `data-root` 管理。删除容器、卷或执行清理命令之前，先确认数据是否仍需保留。

## Socket 和运行时文件

`/var/run/docker.sock` 通常是客户端访问本机守护进程的 Unix socket，`/var/run` 在许多系统上指向 `/run`。它是运行时通信端点，不是永久数据文件；服务重启后可能重新创建。具有该 socket 访问权限通常相当于拥有宿主机的 root 级控制能力，因此不要随意开放权限或挂载给容器。`docker` 组成员也应视为具有类似特权。

```bash
ls -l /var/run/docker.sock
sudo systemctl status docker.socket --no-pager
```

Docker 和 containerd 还会在 `/run` 下保存临时运行时状态，具体路径取决于配置和安装方式。不要把它当作持久数据目录。

## 客户端配置、凭据和证书

`~/.docker/config.json` 保存当前用户的 CLI 配置，例如输出格式、凭据助手和仓库认证相关设置。`DOCKER_CONFIG` 可以改变客户端配置目录；`sudo` 执行时通常使用 root 的配置目录。若没有配置凭据助手，认证信息可能保存在该文件中，因此不要把它提交到版本库或随意分享。`docker login` 和 `docker logout` 用于管理登录状态。

`/etc/docker/certs.d/<仓库主机名>:<端口>/` 可为特定镜像仓库提供 CA 或客户端证书；使用默认端口时目录命名规则有所不同。证书属于敏感配置，应限制私钥权限。配置细节见 [Docker 仓库证书文档](https://docs.docker.com/engine/security/certificates/)。

## Rootless 模式的区别

Rootless Docker 以普通用户运行守护进程，常见默认位置如下，实际值仍受 XDG 环境变量和配置影响：

| 内容 | 常见位置 |
| --- | --- |
| 守护进程配置 | `~/.config/docker/daemon.json` |
| 用户服务 | `~/.config/systemd/user/docker.service` |
| Docker 数据 | `~/.local/share/docker` |
| socket | `$XDG_RUNTIME_DIR/docker.sock`，通常为 `/run/user/<UID>/docker.sock` |

使用对应用户执行 `systemctl --user status docker`、`journalctl --user -u docker` 和 `docker info`；不要套用普通模式的 `sudo systemctl` 检查。参见 [Rootless 模式](https://docs.docker.com/engine/security/rootless/) 和 [Rootless 提示](https://docs.docker.com/engine/security/rootless/tips/)。

## 网络配置也会影响宿主机

Docker 网络不只是磁盘上的配置文件：桥接网络可能创建网桥、虚拟网卡和防火墙规则；端口发布可能修改 NAT 和过滤规则。实际行为取决于网络驱动、防火墙后端与配置。可以使用 `docker network ls`、`docker network inspect <网络名>`、`ip addr` 和 `ip route` 查看。Docker 的端口发布可能与 UFW 等防火墙工具的预期不同，对外发布服务时应结合 [Docker 防火墙文档](https://docs.docker.com/engine/network/packet-filtering-firewalls/) 检查实际访问规则。

## 参考资料

- [Docker 守护进程配置和数据目录](https://docs.docker.com/engine/daemon/)
- [Docker 的 containerd 镜像存储](https://docs.docker.com/engine/storage/containerd/)
- [Docker 守护进程代理配置](https://docs.docker.com/engine/daemon/proxy/)
- [Docker CLI 配置](https://docs.docker.com/reference/cli/docker/)
- [Docker 日志配置](https://docs.docker.com/engine/logging/configure/)
