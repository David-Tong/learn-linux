# UEFI、GRUB 与 Linux 启动过程

UEFI 是计算机固件接口，GRUB 是可以由 UEFI 启动的引导程序。典型的 Linux 本地启动顺序如下；发行版和系统配置不同，具体文件可能不同。

```text
开机 → UEFI 初始化硬件 → 选择启动项 → ESP 上的 EFI 程序
     → 可选 shim → GRUB → Linux 内核 + initramfs
     → 挂载真正的根文件系统 → 启动 PID 1
```

## 1. UEFI 选择启动项

开机后固件初始化硬件，枚举设备，然后按照配置的启动顺序选择启动项。UEFI 启动项通常保存在固件非易失变量中：`BootOrder` 给出优先级，`Boot####` 描述目标设备和 EFI 程序路径；一次性启动项 `BootNext` 可以覆盖下一次的常规顺序。固件也可能支持启动菜单、网络启动以及默认回退路径。

对于本地磁盘，目标通常是 EFI System Partition（ESP）上的 `.efi` 程序。ESP 一般使用 FAT 文件系统；Linux 常将它挂载到 `/boot/efi`，也可能使用 `/efi` 或其他位置。固件读取的是 ESP 内的文件，Linux 挂载路径只是操作系统启动后呈现出来的位置。

```text
ESP
└── EFI/
    └── ubuntu/              # 示例，名称因发行版而异
        ├── shimx64.efi
        └── grubx64.efi
```

例如启动项可能指向 `\EFI\ubuntu\shimx64.efi`；也可能直接指向 GRUB。x86-64 的可移动介质回退路径常为 `\EFI\BOOT\BOOTX64.EFI`，其他架构的文件名不同。固件是否尝试回退路径及其时机取决于实现。

## 2. shim 和 Secure Boot

启用 Secure Boot 时，固件根据其信任和撤销数据库验证要执行的 EFI 程序。很多发行版使用经过信任的 shim 作为第一阶段；shim 再验证 GRUB，后续阶段按发行版策略验证内核等组件。是否使用 shim、信任哪些证书，以及模块验证策略都取决于发行版和配置。

Secure Boot 是对启动代码的验证机制，并不决定必须使用 GRUB；UEFI 也可以直接启动其他受支持的 EFI 程序，例如配置合适的 Linux EFI stub 或其他引导器。

## 3. GRUB 加载内核

GRUB 读取其配置，可能显示菜单，然后根据所选条目读取 Linux 内核和 initramfs，传入内核命令行，并把控制权交给内核。它可能使用固件提供的设备访问服务及自身模块访问所需文件系统。配置文件的位置和生成方式随发行版而异，不能假定所有系统都使用同一路径。

initramfs 是内核启动早期使用的临时根文件系统：其中的程序和驱动可发现存储、组装设备或解锁根文件系统。准备完成后切换到真正的根文件系统并启动 PID 1，通常是 systemd。安装是否使用 initramfs 和具体步骤取决于系统配置。

## 查看当前系统

以下是只读检查；`efibootmgr`、`findmnt` 等可能需要安装，固件变量在容器内也未必可用：

```bash
test -d /sys/firmware/efi && echo '以 UEFI 模式启动'
sudo efibootmgr -v
findmnt /boot/efi
findmnt /efi
cat /proc/cmdline
```

`efibootmgr -v` 展示固件启动项及其顺序；`findmnt` 用于确认实际挂载位置，未使用的路径可能没有输出。`/proc/cmdline` 显示当前内核收到的参数，并不直接证明 GRUB 是唯一可能的引导器。以上命令不修改启动配置。

参考：[Red Hat：UEFI 上的 GRUB 启动过程](https://docs.redhat.com/en/documentation/red_hat_enterprise_linux/6/html/installation_guide/s2-grub-whatis-booting-uefi)、[Secure Boot 组件](https://docs.redhat.com/en/documentation/red_hat_enterprise_linux/10/html/managing_monitoring_and_updating_the_kernel/signing-a-kernel-and-modules-for-secure-boot)。网络启动和安装见 [UEFI PXE 网络安装](uefi-pxe-install.md)。
