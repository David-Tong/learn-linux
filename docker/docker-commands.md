# Docker 命令参考

本文按功能介绍 Docker CLI 的命令，并给出常用操作示例。示例面向 Linux 上的 Docker Engine；若当前用户没有访问 Docker socket 的权限，可在命令前使用 `sudo`。Docker Desktop、远程 context 和不同版本的可用命令可能不同。Compose、Buildx 等是插件，其子命令也会随版本更新；本文列出主要命令和常见选项，完整选项请查看本机帮助和文末官方参考。

```bash
docker --help
docker container --help
docker run --help
docker compose --help
docker version
```

语法中的 `IMAGE`、`CONTAINER`、`NAME` 等表示需要替换的参数；`[OPTIONS]` 表示可选参数。命令作用于当前 Docker context 指向的守护进程，执行删除、清理、推送等操作前应确认目标。容器名、卷名、镜像标签等示例只是示意。

## 命令结构和全局选项

```text
docker [全局选项] 命令 [命令选项] 参数
docker [全局选项] 管理命令 子命令 [选项] 参数
```

常见全局选项包括 `--context NAME`（选择连接目标）、`-H`（指定守护进程地址）、`--config DIR`（指定客户端配置目录）和 `-D`（调试输出）。例如 `docker --context default ps`。`docker ps` 等旧式顶层命令通常是 `docker container ls` 等管理命令的快捷形式。

## 容器：创建、启动和停止

| 命令 | 作用 |
| --- | --- |
| `docker run` / `docker container run` | 从镜像创建并启动容器 |
| `docker create` / `docker container create` | 创建容器但不启动 |
| `docker start` / `docker container start` | 启动已创建或已停止的容器 |
| `docker stop` / `docker container stop` | 请求容器停止，超时后强制终止 |
| `docker restart` / `docker container restart` | 重启容器 |
| `docker kill` / `docker container kill` | 向容器主进程发送信号，默认强制终止 |
| `docker pause` / `docker container pause` | 暂停容器中的进程 |
| `docker unpause` / `docker container unpause` | 恢复已暂停的进程 |
| `docker rm` / `docker container rm` | 删除容器；`-f` 可强制删除运行中的容器 |
| `docker rename` / `docker container rename` | 修改容器名称 |
| `docker update` / `docker container update` | 更新支持动态调整的容器配置，如资源限制和重启策略 |
| `docker wait` / `docker container wait` | 等待容器停止并输出退出码 |
| `docker container prune` | 删除所有已停止的容器，可用过滤器缩小范围 |

```bash
docker run -d --name web -p 127.0.0.1:8080:80 nginx
docker stop web
docker start web
docker restart web
docker rename web web-demo
docker stop web-demo
docker rm web-demo
```

`run` 的常用选项：`-d` 后台运行；`--name` 指定名称；`-it` 交互终端；`--rm` 退出后自动删除容器；`-p 宿主地址:端口:容器端口` 发布端口；`-e KEY=VALUE` 设置环境变量；`--mount` 或 `-v` 挂载；`--network` 指定网络；`--memory` 和 `--cpus` 限制资源。`-p 8080:80` 默认可能对宿主机所有地址发布；示例绑定回环地址。删除容器会删除其可写层，卷和绑定挂载的数据有独立生命周期。

## 容器：查看和交互

| 命令 | 作用 |
| --- | --- |
| `docker ps` / `docker container ls` | 列出运行中的容器；`-a` 包括已停止的容器 |
| `docker inspect` / `docker container inspect` | 查看对象的详细配置和状态 |
| `docker logs` / `docker container logs` | 查看容器输出；`-f` 持续跟踪 |
| `docker exec` / `docker container exec` | 在运行中的容器内启动额外命令 |
| `docker attach` / `docker container attach` | 连接容器主进程的标准输入输出 |
| `docker cp` / `docker container cp` | 在宿主机与容器之间复制文件 |
| `docker diff` / `docker container diff` | 查看容器文件系统相对镜像的变化 |
| `docker top` / `docker container top` | 查看容器内运行的进程 |
| `docker stats` / `docker container stats` | 查看容器资源使用情况 |
| `docker port` / `docker container port` | 查看容器的端口映射 |
| `docker export` / `docker container export` | 将容器文件系统导出为 tar，不包含卷数据 |
| `docker commit` / `docker container commit` | 从容器文件系统变化创建镜像，不包含卷数据 |

```bash
docker ps -a
docker inspect web
docker logs --tail 50 -f web
docker exec -it web sh
docker cp web:/etc/nginx/nginx.conf ./nginx.conf
docker stats web
```

这些命令假设 `web` 已存在；`exec` 要求容器正在运行，镜像也必须包含所执行的程序。`attach` 连接的是主进程而非启动新 shell；终端输入或信号可能影响主进程。`commit` 适合临时实验，可复现的构建通常使用 Dockerfile。

## 镜像和仓库

| 命令 | 作用 |
| --- | --- |
| `docker images` / `docker image ls` | 列出本地镜像 |
| `docker pull` / `docker image pull` | 从仓库拉取镜像 |
| `docker push` / `docker image push` | 推送镜像到仓库 |
| `docker build` / `docker image build` | 根据构建上下文和 Dockerfile 构建镜像 |
| `docker tag` / `docker image tag` | 为镜像添加新的名称或标签 |
| `docker rmi` / `docker image rm` | 删除本地镜像引用 |
| `docker image inspect` | 查看镜像元数据 |
| `docker history` / `docker image history` | 查看镜像历史和层信息 |
| `docker save` / `docker image save` | 将镜像及其层保存为归档 |
| `docker load` / `docker image load` | 从镜像归档导入镜像 |
| `docker image import` / `docker import` | 从文件系统 tar 创建镜像 |
| `docker image prune` | 清理未使用的镜像；`-a` 范围更广 |
| `docker search` | 搜索 Docker Hub 镜像 |
| `docker login`、`docker logout` | 登录、退出镜像仓库 |
| `docker manifest` | 管理镜像 manifest 和 manifest list，具体可用性见帮助 |
| `docker trust` | 管理镜像信任相关操作，适用性取决于版本和仓库 |

```bash
docker pull nginx:alpine
docker image inspect nginx:alpine
docker history nginx:alpine
docker build -t myapp:1.0 .
docker tag myapp:1.0 registry.example.com/team/myapp:1.0
docker login registry.example.com
docker push registry.example.com/team/myapp:1.0
docker save -o myapp.tar myapp:1.0
docker load -i myapp.tar
```

构建命令末尾的 `.` 是构建上下文；推送示例需要真实仓库、权限和可访问的地址。`save/load` 保留镜像归档；`export/import` 处理文件系统 tar，不保留原镜像的完整历史和配置，不能等同使用。

## 卷和绑定挂载

| 命令 | 作用 |
| --- | --- |
| `docker volume create` | 创建卷 |
| `docker volume ls` | 列出卷 |
| `docker volume inspect` | 查看卷配置和挂载点 |
| `docker volume rm` | 删除指定卷及其数据 |
| `docker volume prune` | 清理未使用的卷；具体范围受选项和版本影响 |
| `docker volume update` | 更新支持该操作的集群卷配置 |

```bash
docker volume create app-data
docker volume inspect app-data
docker run --rm --mount type=volume,source=app-data,target=/data alpine ls /data
docker volume ls
```

删除卷会删除其中的数据，先确认备份和引用。绑定挂载使用守护进程所在主机的路径，例如 `--mount type=bind,source=/srv/app,target=/app`；它不是 Docker 命名卷。

## 网络

| 命令 | 作用 |
| --- | --- |
| `docker network create` | 创建网络 |
| `docker network ls` | 列出网络 |
| `docker network inspect` | 查看网络详情及连接的容器 |
| `docker network connect` | 把容器连接到网络 |
| `docker network disconnect` | 断开容器的网络连接 |
| `docker network rm` | 删除网络 |
| `docker network prune` | 删除未使用的自定义网络 |

```bash
docker network create app-net
docker run -d --name app-web --network app-net nginx:alpine
docker network inspect app-net
docker network disconnect app-net app-web
docker network connect app-net app-web
docker rm -f app-web
docker network rm app-net
```

这个例子创建并删除自己的容器和网络。Docker 网络与宿主机防火墙和端口发布的关系见 [宿主机配置与文件](docker-host-files.md)。

## 系统、事件和连接目标

| 命令 | 作用 |
| --- | --- |
| `docker version` | 查看客户端和服务端版本 |
| `docker info` / `docker system info` | 查看守护进程和系统信息 |
| `docker events` / `docker system events` | 持续查看 Docker 事件 |
| `docker system df` | 查看 Docker 对象的磁盘使用情况 |
| `docker system prune` | 清理未使用的对象；`-a`、`--volumes` 会扩大范围 |
| `docker context ls`、`inspect` | 列出或查看连接目标 |
| `docker context create`、`update` | 创建或修改连接目标 |
| `docker context use` | 切换当前用户的默认连接目标 |
| `docker context export`、`import` | 导出或导入 context |
| `docker context rm` | 删除 context，不删除远程守护进程上的容器 |

```bash
docker context ls
docker context inspect default
docker info
docker system df
docker events --filter type=container
```

`events` 持续运行，按 `Ctrl+C` 结束。清理前先查看目标和命令帮助；`system prune` 会删除符合条件的多个类别对象，并非只清理当前项目。

## Compose：多容器应用

Compose 使用 `compose.yaml` 等文件定义服务。以下示例在包含 Compose 文件的项目目录运行，`web` 是其中的服务名：

```bash
docker compose config
docker compose up -d
docker compose ps
docker compose logs -f web
docker compose exec web sh
docker compose down
```

`config` 解析并展示最终配置，可能包含插值后的敏感信息；`up -d` 创建或更新并后台启动服务。`down` 停止并删除项目容器和网络；默认不删除命名卷，`down --volumes` 会删除项目命名卷和匿名卷。

| 命令 | 作用 |
| --- | --- |
| `docker compose up`、`down` | 创建启动项目；停止并移除项目资源 |
| `docker compose create`、`start`、`stop`、`restart` | 创建、启动、停止或重启服务容器 |
| `docker compose pause`、`unpause`、`kill`、`rm` | 暂停、恢复、强制停止或删除已停止的服务容器 |
| `docker compose ps`、`ls`、`top`、`stats` | 查看容器、项目、进程或资源使用 |
| `docker compose logs`、`events`、`wait` | 查看日志、事件或等待容器停止 |
| `docker compose exec`、`run`、`attach` | 在运行中容器执行命令、运行一次性命令或连接主进程 |
| `docker compose build`、`pull`、`push` | 构建、拉取或推送服务镜像 |
| `docker compose config`、`convert` | 解析并输出 Compose 配置 |
| `docker compose cp`、`export`、`commit` | 复制文件、导出文件系统或从容器创建镜像 |
| `docker compose images`、`volumes`、`port` | 查看服务镜像、卷或端口映射 |
| `docker compose scale` | 调整服务容器数量 |
| `docker compose watch` | 监视文件并根据配置同步或重建 |
| `docker compose publish`、`bridge`、`version` | 发布 Compose 应用、转换模型或显示版本 |

可用子命令及实验功能以 `docker compose --help` 为准。`docker compose run` 创建一次性容器；`exec` 则在现有运行中容器中执行命令。

## Buildx 和构建缓存

`docker buildx` 是基于 BuildKit 的构建插件，支持多平台构建和构建器管理。`docker builder` 提供构建缓存管理。

| 命令 | 作用 |
| --- | --- |
| `docker buildx build`、`bake` | 执行构建，或依据构建定义执行构建 |
| `docker buildx ls`、`inspect`、`version` | 查看构建器和版本 |
| `docker buildx create`、`use`、`stop`、`rm` | 创建、选择、停止或删除构建器 |
| `docker buildx du`、`prune` | 查看或清理构建缓存 |
| `docker buildx imagetools` | 检查和操作仓库中的镜像及 manifest |
| `docker buildx history`、`replay` | 查看构建记录或基于来源信息重放构建 |
| `docker buildx debug`、`dap`、`dial-stdio` | 调试或连接构建器的工具 |
| `docker buildx policy` | 管理构建策略，是否可用取决于版本 |
| `docker builder build`、`prune` | 构建镜像或清理构建缓存 |

```bash
docker buildx version
docker buildx ls
docker buildx build --platform linux/amd64 -t myapp:1.0 --load .
docker buildx du
```

`--load` 将兼容的构建结果载入本地镜像存储；多平台结果的输出能力取决于构建器和镜像存储，推送仓库常用 `--push`。清理缓存前应确认影响。

## Swarm 和其他管理命令

Swarm 是 Docker 的集群模式，下面的命令需要相应的集群状态和权限；在生产环境执行前先阅读帮助。

| 命令组 | 作用及主要子命令 |
| --- | --- |
| `docker swarm` | 集群生命周期：`init`、`join`、`leave`、`update`、`join-token`、`unlock`、`unlock-key`、`ca` |
| `docker node` | 管理节点：`ls`、`inspect`、`ps`、`update`、`promote`、`demote`、`rm` |
| `docker service` | 管理集群服务：`create`、`ls`、`inspect`、`ps`、`logs`、`update`、`scale`、`rollback`、`rm` |
| `docker stack` | 管理应用栈：`deploy`、`ls`、`services`、`ps`、`config`、`rm` |
| `docker secret` | 管理 Swarm secret：`create`、`ls`、`inspect`、`rm` |
| `docker config` | 管理 Swarm 配置：`create`、`ls`、`inspect`、`rm` |
| `docker plugin` | 管理 Engine 插件：`install`、`ls`、`inspect`、`enable`、`disable`、`set`、`upgrade`、`rm` 等 |
| `docker checkpoint` | 管理容器检查点；属于实验性功能，依赖环境和版本 |

```bash
docker swarm --help
docker service --help
docker plugin ls
```

## 其他插件和工具

官方 CLI 还可能显示 `docker init`（生成项目的 Docker 起始文件）、`debug`、`desktop`、`dhi`、`mcp`、`model`、`offload`、`pass` 和 `scout` 等命令。这些功能取决于安装的插件、平台、版本和服务；例如 `docker desktop --help` 可查看本机实际支持的子命令。不要假设它们都随 Linux Engine 默认安装。

## 常见排查

| 现象 | 检查方向 |
| --- | --- |
| 无法连接 daemon | `docker context ls`、服务状态、socket 路径和权限；远程 context 还要检查网络 |
| 找不到容器 | `docker ps -a`，并确认当前 context 和执行用户 |
| 容器立即退出 | `docker logs 容器名`、`docker inspect 容器名` 查看退出码和配置 |
| 端口无法访问 | `docker port 容器名`、服务监听地址、宿主机防火墙和网络规则 |
| 磁盘占用高 | `docker system df`，结合宿主机磁盘和日志检查；清理前确认数据用途 |

## 参考资料

- [Docker CLI 官方参考](https://docs.docker.com/reference/cli/docker/)
- [Docker Compose 命令参考](https://docs.docker.com/reference/cli/docker/compose/)
- [Docker Buildx 命令参考](https://docs.docker.com/reference/cli/docker/buildx/)
- [Docker 容器运行参考](https://docs.docker.com/reference/cli/docker/container/run/)
- [Docker 卷和挂载](https://docs.docker.com/engine/storage/)
