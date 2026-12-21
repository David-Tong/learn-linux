# UEFI PXE：网络启动与系统安装

PXE 让机器在本地磁盘已有系统之前，通过网络取得启动程序。UEFI PXE 网络启动后，可以运行 Linux 安装程序，把系统安装到本地磁盘；PXE 本身并不负责分区或安装操作系统。

## 一次典型安装的顺序

```text
UEFI 选择网卡启动
  → DHCP 获取网络配置和引导信息
  → TFTP 下载适合 UEFI 架构的 EFI 启动程序
  → shim / GRUB 等引导程序取得配置、内核和 initramfs
  → Linux 安装环境启动并重新配置网络
  → 从 HTTP 等安装源获取安装文件和可选的自动安装配置
  → 安装到本地磁盘（包括 ESP 和引导器）
  → 重启，UEFI 从本地磁盘启动已安装系统
```

这是常见的 UEFI PXE + TFTP 方案，不是所有网络启动实现的固定流程：引导器、文件传输协议、安装源和自动化方式都可以不同。

## 各阶段怎样配合

1. **固件和 DHCP**：选择网卡启动后，UEFI 网络栈请求 IP 地址等信息，同时获得网络引导服务器和启动文件位置。这些信息可以由 DHCP 服务和独立的代理服务配合提供；跨子网通常需要正确配置 DHCP relay。服务器应根据客户端架构和固件类型提供相应的 EFI 程序，不能把传统 BIOS 的启动文件直接当成 UEFI 程序。
2. **下载第一阶段**：固件常用 TFTP 下载 EFI 程序，例如发行版提供的 shim 或 GRUB。Secure Boot 开启时，第一阶段和后续可执行组件必须满足该系统的信任策略。文件名和链式加载方式取决于发行版与架构。
3. **引导安装环境**：引导程序读取网络配置文件或菜单，下载安装用的内核及 initramfs，并传入内核参数。内核启动后，安装环境需要驱动和网络配置；固件阶段获得的 DHCP 配置不一定自动成为 Linux 的网络配置。
4. **获取安装源**：安装程序通过 HTTP、HTTPS、NFS 或其他受支持方式获取安装镜像、软件包等。安装源与启动用的 TFTP 目录是不同的服务角色，可以在同一台服务器，也可以分开。
5. **安装并重启**：安装程序交互式或依据自动安装配置进行分区、安装软件、配置引导器。重启后应选择本地磁盘；如果网卡仍排在首位，可能再次进入安装环境。可使用一次性网络启动，或调整启动策略。

## 示例拓扑

```text
目标机器的 UEFI 网卡
    ├── DHCP：地址、引导服务器和 EFI 文件信息
    ├── TFTP：EFI 引导程序、配置及启动文件
    └── HTTP：安装源和可选的自动安装配置
```

例如，RHEL 系列安装介质提供安装用的 `images/pxeboot/vmlinuz` 和 `initrd.img`；服务器还需要提供发行版对应的 UEFI 引导文件、配置和安装源。具体内核参数、目录结构及 Secure Boot 文件应使用所选发行版和版本的安装文档，不能把不同发行版的配置混用。

UEFI 还可能支持 **HTTP Boot**：固件直接通过 HTTP 获取启动程序；它与传统 PXE/TFTP 方案相关但并非同一个传输流程。是否可用取决于固件、网络和部署配置。

## 排查时按阶段定位

| 现象 | 先检查 |
| --- | --- |
| 没有获得地址 | 网卡链路、VLAN、DHCP 和跨网段 relay |
| 获得地址但下载失败 | 引导服务器地址、文件路径、TFTP 服务和防火墙 |
| EFI 程序无法启动 | 客户端架构、EFI 文件、固件模式和 Secure Boot 信任 |
| 引导器启动但找不到内核 | 引导器配置、路径及引导器支持的网络协议 |
| 内核启动后找不到安装源 | Linux 网卡驱动、安装环境网络配置、安装源地址和服务 |
| 安装后又进入安装程序 | 启动顺序、一次性启动项及本地引导项 |

排查安装阶段时也应确认自动安装配置选择的目标磁盘：自动分区可能清除磁盘数据。

参考：[RHEL 10：准备 PXE 安装源](https://docs.redhat.com/en/documentation/red_hat_enterprise_linux/10/html/interactively_installing_rhel_over_the_network/preparing-a-pxe-installation-source)、[RHEL 网络安装与 HTTP Boot](https://docs.redhat.com/en/documentation/red_hat_enterprise_linux/8/html/system_design_guide/preparing-for-a-network-install_system-design-guide)。本地启动过程见 [UEFI、GRUB 与 Linux 启动过程](uefi-grub-boot.md)。
