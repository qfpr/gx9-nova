# 全平台桌面端独立引导器使用指南（macOS / Windows / Linux）

[English](../DESKTOP_LOADER.md) | **简体中文**

> [!IMPORTANT]
> **100% 纯内存 · 免刷机 · 零变砖风险**
> - 全平台桌面端引导器与安卓版 `GX9_NOVA_Loader.apk` 完全一致：内置经过校验的 `loader_stub.bin` + `cold_boot.bin`，采用相同的 `04DA:2370` 工程模式 0-Hz 触摸冷入口无撕裂协议，并执行逐字节回读校验。
> - **绝不触碰机身 NAND 闪存**；引导成功后只要**不拔出电池**，日常开关机 NOVA 都会自动保留；抠电池 2~3 秒即恢复 100% 纯原厂。

---

## 成品下载一览（GitHub Releases）

**免装 Python、免装 `libusb`**，直接从 **GitHub Releases** 下载对应系统的单个可执行文件即可：

| 平台 | 文件名 | 大小 | 架构与底层 USB 接口 | 外部依赖 |
|---|---|---|---|---|
| **macOS 通用版** | `gx9-nova-loader-macos-universal` | ~83 KB | Universal 2（`arm64` + `x86_64`），原生 `IOKit` | 无（仅调用系统自带框架） |
| **Windows x64** | `gx9-nova-loader-windows-x64.exe` | ~86 KB | `PE32+ x86-64`，原生 `SetupAPI + WinUSB` | 无（仅调用系统内置 DLL） |
| **Linux x64** | `gx9-nova-loader-linux-x64` | ~43 KB | 静态 `musl ELF x86-64`，原生 `usbdevfs` | 无（100% 静态零依赖） |
| **Linux ARM64** | `gx9-nova-loader-linux-arm64` | ~52 KB | 静态 `musl ELF aarch64`，原生 `usbdevfs` | 无（100% 静态零依赖） |

---

## 通用前置准备（所有系统相同）

1. 确认已将 `GX9LDR.BIN`、`NOVAZH.BIN`、`NOVALUTS.BIN` 拷贝到相机 SD 卡**根目录**（与 `DCIM/` 同级）。
2. 相机电源拨到 **关机（`OFF`）**。
3. 同时按住 **【回放（`▶`）+ `AF/AE LOCK` + 方向键右】** 不放，拨动电源开关 **开机（`ON`）** 进入工程模式。
4. 用 USB 数据线将相机连接到电脑。

---

## macOS（Apple Silicon M1~M4 与 Intel 通用版）

**完全不需要 Zadig，不需要装驱动，不需要装 Homebrew / `libusb` / Python。** 单个通用程序同时原生支持 Apple Silicon 与 Intel Mac。

1. 从 **GitHub Releases** 下载 `gx9-nova-loader-macos-universal`。
2. 在下载目录打开「终端」，首次赋予执行权限（如遇 macOS 隔离拦截同时解除下载标记）：
   ```bash
   chmod +x gx9-nova-loader-macos-universal
   xattr -d com.apple.quarantine gx9-nova-loader-macos-universal
   ```
3. 运行引导器：
   ```bash
   ./gx9-nova-loader-macos-universal
   ```
4. 约 3~5 秒提示 `成功 / SUCCESS!` 后，**拔掉 USB 线并在相机屏幕上轻点一下**，NOVA 立即启动。

> **提示**：若提示 `USBDeviceOpen` 权限/独占失败，请先退出可能自动占用相机的软件（如系统自带的「照片」、「图像捕捉」或 Lightroom）后重试。

---

## Windows（x64）

### 为什么 Windows 首次需要绑一次 `WinUSB`？（每台电脑仅需 15 秒，一劳永逸）
与 macOS / Linux / 安卓不同，Windows 内核禁止任何用户态程序（无论是 C/WinUSB 还是把 Python + `libusb` 打包成 `.exe`）直接向未绑定 `WinUSB` 的自定义 USB 工程口（`VID 04DA / PID 2370`）发送原始数据包。
- 绑定 `WinUSB` **仅作用于工程模式（`PID 2370`）**；相机平时正常连电脑导照片使用的是另一组 PID，**完全不受任何影响**。

### 首次绑定 Zadig 详细 6 步指南
1. 相机按住 **【回放 `▶` + `AF/AE LOCK` + 右方向键】** 开机进入工程模式，用 USB 线插上 Windows 电脑。
2. 下载并直接双击运行免费绿色单文件工具 **[Zadig](https://zadig.akeo.ie/)**（无需安装）。
3. 点击 Zadig 顶部菜单 **`Options`** → 勾选 **`List All Devices`**（列出所有设备）。
4. 在下方下拉列表中，找到 **USB ID 显示为 `04DA` `2370`** 的那一项（通常显示为 `LUMIX`、`DC-GX9` 或未知 USB 设备）。
5. 确认绿色箭头右侧的目标驱动显示为 **`WinUSB`**（默认就是它）。
6. 点击 **`Install Driver`**（或 `Replace Driver`），等待约 5 秒提示安装成功即可关闭 Zadig。

### 日常一键引导（以后再也不用开 Zadig）
- 直接**双击 `gx9-nova-loader-windows-x64.exe`**（或在终端运行），等待提示 `成功 / SUCCESS!`。
- **拔掉 USB 线，在相机屏幕上轻点一下**即可启动 NOVA。

---

## Linux（`x64 / arm64` 静态版）

**无需装驱动、无需安装 `libusb` 包。** 100% 静态链接，直接通过 Linux 内核自带的 `/dev/bus/usb`（`usbdevfs`）通信。

1. 下载 `gx9-nova-loader-linux-x64`（树莓派等 ARM Linux 下载 `gx9-nova-loader-linux-arm64`）。
2. 赋予执行权限并运行：
   ```bash
   chmod +x gx9-nova-loader-linux-x64
   sudo ./gx9-nova-loader-linux-x64
   ```
3. *（可选）* 添加一条 `udev` 规则即可日常免 `sudo` 运行：
   ```bash
   echo 'SUBSYSTEM=="usb", ATTR{idVendor}=="04da", ATTR{idProduct}=="2370", MODE="0666"' \
     | sudo tee /etc/udev/rules.d/99-lumix-gx9.rules
   sudo udevadm control --reload-rules && sudo udevadm trigger
   ```

---

## 命令行参数一览（全平台通用）

| 参数 | 功能说明 |
|---|---|
| *（无参数 / 直接双击）* | 默认自动执行纯内存无撕裂注入，并在结束时等待按回车退出（防止窗口一闪而过） |
| `--inject` | 非交互模式执行纯内存注入（适合命令行或脚本调用，完成后直接退出） |
| `--check` | 只读检查 GX9 V1.5 目标内存指令与引导载荷状态 |
| `--status` | 读取运行中 NOVA 共享邮箱（`0x11518000`）及 AVIO / ISP / 触控钩子计数 |
| `--self-test` | 离线校验 USB 数据包格式、Thumb-2 `BL` 编码与内置二进制载荷完整性 |
| `--help` / `-h` | 显示帮助信息 |

---

## 常见问题排查

- **提示「目标内存指令与原厂 GX9 V1.5 不匹配」**：说明内存中已残留旧版 NOVA（或机身固件不是官方 V1.5）。请关机后**抠出电池等待 2~3 秒**清空浅休眠内存，装回电池重新进工程模式即可。
- **提示「NOVA 引导程序已经就绪」**：说明引导代码已在内存中就位，无需重复写入，直接拔掉 USB 线轻点相机屏幕即可启动。

---

## 从源码自行编译

在 macOS 上安装 Apple Clang 与 [Zig](https://ziglang.org/)（0.14+）后，一条命令即可交叉编译全部 4 个桌面平台二进制：

```bash
bash desktop_loader/build_desktop.sh
```
