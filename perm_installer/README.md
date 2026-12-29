# GX9 NOVA · 永久 SD 卡自启动本地构建器 (Clean-Room BYOF V2)

**无需电脑、拔电池不丢的松下 LUMIX DC-GX9（日版 DC-GX7 Mark III）V1.5 固件永久 SD 卡自启动安装套件。**  
*Clean-room Bring-Your-Own-Firmware (BYOF) local builder & RAM-pubkey unlocker for permanent SD-card NOVA auto-boot on Panasonic LUMIX DC-GX9 / DC-GX7 Mark III (Firmware V1.5).*

---

## ⚖️ 法律合规与风险免责声明 / Legal & Safety Disclaimer

1. **零原厂代码与零厂商密钥（Zero Proprietary Bytes & Keys）**：  
   本目录及预编译工具中**不包含任何一字节松下官方固件、ROM 切片、松下对称加密密钥或松下公钥**（可通过 `python3 verify_cleanroom.py` 对全目录源码及四平台可执行文件进行逐字节审计验证）。所有固件解包与重签均在机主自己的电脑上，基于**机主自己连接相机实时读取的内存材料**与**机主自行从松下官网下载的官方 `GX9__V15.bin`** 本地完成，仅供合法机主自用互操作扩展。**严禁在网络上公开分发生成的任何 `.bin` 固件文件。**
2. **商标非关联声明（Non-Affiliation）**：  
   Panasonic、LUMIX 等商标归松下集团所有。本项目为独立开源爱好者研究项目，与松下公司无任何官方关联、授权或背书。
3. **刷机风险自担（AS-IS Flash Disclaimer）**：  
   本方案利用相机原生回放键 `[▶]` 固件升级流程写入闪存（不通过 USB 直写 NAND Flash）。但任何固件升级在断电、劣质电池或存储卡异常时均存在损坏设备的固有风险，也可能影响厂商保修。**请务必使用满电原装/优质电池操作，风险由使用者自行承担。**

---

## ✨ 核心特性与四重安全兜底

- **彻底告别每次拔电池重连电脑**：一次安装后，只要 SD 卡根目录放有 `GX9LDR.BIN` + `NOVAZH.BIN` + `NOVALUTS.BIN`，**无论是日常开关机还是拔掉电池更换电池**，开机进入普通取景界面约 1.5 秒后即自动加载 NOVA 中文菜单。
- **四重硬件级安全兜底（绝不锁死机身）**：
  1. **拔卡 / 删文件即原厂**：拔出 SD 卡或删掉卡上的 `GX9LDR.BIN`，相机 100% 运行松下原厂 V1.5 固件（零驻留开销）。
  2. **按住 `DISP.` 冷开机安全模式**：拔掉电池等待约 5 秒清掉 DRAM 浅休眠内存，装回电池后**按住机身 `DISP.` 键不放**拨至 `ON` 开机（保持按住直至屏幕出现实时取景图标），当次开机自动跳过 NOVA 进入纯原厂系统。
  3. **硬件级热重启防死循环熔断器（`0x11517FE0`）**：万一未来向 SD 卡拷入了损坏或不兼容的 `GX9LDR.BIN` 导致初始化异常复位，引导桩检测到 64 位熔断哨兵后会自动清零并切入原厂保护模式，**从物理机制上杜绝无限重启**。
  4. **一键免电脑恢复 100% 官方出厂原版**：构建器同时生成的 `out/restore_stock/GX9__V15.bin` 内含与松下官网原版逐比特 100% 一致的 `program`（含松下官方原厂验签公钥），随时放入空 SD 卡按回放键 `[▶]` 即可一键彻底卸载并恢复出厂状态。

---

## 🚀 快速开始（支持 macOS / Windows / Linux）

### 准备工作
1. **确认相机固件版本为 V1.5**：在相机菜单 `设置 -> 版本显示` 中确认机身固件为 **`Ver.1.5`**（若低于 1.5，请先按松下官方流程升级至官方 1.5）。
2. **自行下载松下官方 V1.5 固件包**：前往松下官方网站下载 LUMIX DC-GX9 V1.5 固件（解压出 `GX9__V15.bin`，大小 `102,538,240` 字节，SHA-256 为 `c08354c91d083d74b274c4884ab4f06d3f72e47ea289ea80c9685f2292f5b801`；直接保留官方 `.zip` 亦可识别）。
3. **准备满电电池**（相机满格 3 格电量，否则原厂升级程序会拒绝刷入）与一张在相机内格式化好的 SD 卡。
4. **Windows 用户首次驱动提示**：相机进入工程模式插上电脑后，若设备管理器出现未知松下设备（`04DA:2370`），请使用 [Zadig](https://zadig.akeo.ie/) 为其一键安装 `WinUSB` 驱动（macOS 与 Linux 免驱）。

---

### 方式一：一键交互式向导（推荐）

需要本机已安装 Python 3.8+（仅用标准库，**无需 `pip install` 任何第三方包**）：

```bash
python3 gx9_perm_wizard.py
```

向导会自动识别你的操作系统（macOS / Windows / Linux），引导你连接相机工程模式解锁 RAM 公钥、自动校验你下载的官方 `GX9__V15.bin` 并在本地生成 3 个升级包。

---

### 方式二：分步命令行操作

#### 第 1 步：进入工程模式并临时解锁内存验签公钥（不写闪存，断电即复原）
1. 相机装入满电电池，电源开关拨至 `OFF`；
2. 同时按住 **`[回放 ▶]` + `[AF/AE LOCK]` + `[方向键右]`** 三个键不放，将电源拨至 `ON` 开机，用 USB 数据线连接电脑；  
   *（若机身当前已在内存中运行 NOVA `v1.0.2` / `v1.0.2A` / `v1.0.2C`，也可免关机：在 NOVA 菜单开启 **`USB 工程模式`** —— `v1.0.2C` / `v1.0.2A` 位于 `操作与系统 → USB 连接模式 → 工程模式`，`v1.0.2` 位于 `工具 → USB 工程模式` —— 退回实时取景直接插线即可进入 `04DA:2370`）*
3. 运行对应系统的解锁工具：
   - **macOS (Apple Silicon & Intel)**：
     ```bash
     ./bin/gx9-perm-tool-macos-universal --unlock
     ```
   - **Windows x64 (PowerShell / CMD)**：
     ```powershell
     .\bin\gx9-perm-tool-windows-x64.exe --unlock
     ```
   - **Linux x64 / ARM64**：
     ```bash
     sudo ./bin/gx9-perm-tool-linux-x64 --unlock
     ```
   > 该步骤仅在相机易失性内存 `0x04622BAA` 处临时写入 64 字节项目 P-256 公钥（并校验周围 960 字节零改动），同时在本机导出 `gx9_camera_material.local.json`（已被 `.gitignore` 忽略）供下一步本地构建使用。

#### 第 2 步：在本地构建并校验 3 个重签固件包
```bash
python3 build_gx9_firmware.py --official /path/to/GX9__V15.bin
```
约 15 秒即可在本地 `./out/` 目录生成并完成密码学自检（精确匹配真机验证过的 SHA-256）：
- `out/step1_key/GX9__V15.bin`（`5ffa270a...`）：仅含自定义公钥，零代码改动
- `out/step2_loader/GX9__V15.bin`（`ded439fe...`）：V2 永久 SD 卡引导固件（仅改 `0x041B5C12` 4B、`0x04622BAA` 64B、`0x04762000` 1016B）
- `out/restore_stock/GX9__V15.bin`（`86703329...`）：100% 比特级官方原厂恢复包（**请务必妥善保存备份！**）

#### 第 3 步：机身原生回放键 `[▶]` 升级
1. **保持第 1 步中的相机开机不断电**，拔掉 USB 数据线（若不小心关机断电，重跑一次第 1 步即可；提示：GX9 的 SD 卡槽位于底部电池仓盖内，打开仓盖本身不会断电，切勿拨开蓝色电池锁扣或将电源拨至 `OFF`）；
2. 将 SD 卡根目录清空（**刷机时卡根目录不要放 `GX9LDR.BIN`**），把 `out/step1_key/GX9__V15.bin` 拷入 SD 卡根目录并**安全弹出 SD 卡**；
3. 将 SD 卡插入相机，按 **回放键 `[▶]`** → 屏幕弹出版本升级提示 → 选择 **「是」**，等待进度条走完自动重启；
4. 关机取出 SD 卡插回电脑，将卡上的文件替换为 `out/step2_loader/GX9__V15.bin`，**安全弹出**后插回相机，开机按 **回放键 `[▶]`** → 选择 **「是」** 完成第二次升级（此时机身已有自定义公钥，无需再连电脑）；
5. 升级完成后，删掉 SD 卡上的 `GX9__V15.bin`，将 **NOVA（最新 `v1.0.2C`、`v1.0.2A` 或经典版 `v1.0.2`）** 的 **`GX9LDR.BIN`、`NOVAZH.BIN`、`NOVALUTS.BIN`** 拷入 SD 卡根目录，插卡开机即可自动加载！（以后升级新版 `GX9LDR.BIN` 也无需再连电脑/手机：覆盖 SD 卡上的 `GX9LDR.BIN` → 关机拔电池 5 秒清掉旧版 DRAM 内存 → 装回电池开机即自动生效）

---

## 🔄 如何一键卸载并 100% 恢复松下官方出厂固件

无需电脑、无需进入工程模式：
1. 清空 SD 卡根目录（确保没有 `GX9LDR.BIN`），拷入你备份好的 `out/restore_stock/GX9__V15.bin` 并安全弹出；
2. 相机装满电电池开机，按 **回放键 `[▶]`** → 选择 **「是」**；
3. 升级完成后，机身固件与 `0x04622BAA` 验签公钥均 **100% 逐字节恢复为松下官方出厂状态**。

---

## 🔍 开发者自检与从源码完整重编译

- **运行零原厂字节 / 零密钥合规审计**：
  ```bash
  python3 verify_cleanroom.py
  ```
- **重编译 ARMv7 软浮点引导桩（含 0 VFP/NEON 反汇编门禁）**：
  ```bash
  bash src/stub/build_stub.sh
  ```
- **重编译四平台 USB 工具（需 `clang` + `zig`）**：
  ```bash
  bash src/usb_tool/build_usb_tools.sh
  ```
- **详细技术架构与硬件防坑说明**：参见 [docs/ARCHITECTURE_AND_SAFETY.md](docs/ARCHITECTURE_AND_SAFETY.md)。

---

## 🌐 English Guide (Step-by-Step)

### Clean-Room BYOF Principle
- This directory ships **0 bytes** of Panasonic firmware, ROM slices, or Panasonic cryptographic keys (cryptographically verifiable anytime via `python3 verify_cleanroom.py`).
- Everything is built locally on the owner's computer from (1) material read live over USB from the owner's own DC-GX9 V1.5 camera and (2) the owner's own official `GX9__V15.bin` downloaded from Panasonic Support (`102,538,240` bytes, SHA-256 `c08354c91d083d74b274c4884ab4f06d3f72e47ea289ea80c9685f2292f5b801`). **Never redistribute generated `.bin` firmware files.**

### Prerequisites
1. Confirm your DC-GX9 / DC-GX7 Mark III is on official **Firmware `Ver.1.5`**.
2. Use a **fully charged (3-bar) battery** and a clean FAT32/exFAT SD card formatted in-camera.
3. **Windows first-time setup**: bind `WinUSB` to `VID 04DA / PID 2370` once using [Zadig](https://zadig.akeo.ie/) (macOS & Linux need no driver).

### Option 1 — Guided Wizard (Recommended, Python 3.8+ stdlib only)
```bash
python3 gx9_perm_wizard.py
```

### Option 2 — Manual CLI Steps
1. **Unlock RAM pubkey (RAM-only, zero flash write)**:
   - Power `OFF`, hold **`[Playback ▶] + [AF/AE LOCK] + [Right]`**, switch `ON`, and connect USB *(or if NOVA `v1.0.2` / `v1.0.2A` / `v1.0.2C` is already running in RAM, enable `USB Service Mode` in NOVA and plug USB in Live View)*.
   - Run the OS binary:
     - macOS: `./bin/gx9-perm-tool-macos-universal --unlock`
     - Windows: `.\bin\gx9-perm-tool-windows-x64.exe --unlock`
     - Linux: `sudo ./bin/gx9-perm-tool-linux-x64 --unlock` (or `linux-arm64`)
2. **Build & verify the 3 local packages**:
   ```bash
   python3 build_gx9_firmware.py --official /path/to/GX9__V15.bin
   ```
3. **Flash via native Playback `[▶]` updater**:
   - **Keep the camera powered ON** and unplug USB *(note: opening the GX9 bottom battery/SD door does NOT cut power — just do not release the blue battery latch or flip the power switch `OFF`)*.
   - Copy `out/step1_key/GX9__V15.bin` to an empty SD card root (no `GX9LDR.BIN`), safely eject, insert into the camera, press **Playback `[▶]`** → select **Yes** and wait for reboot.
   - Replace the SD card file with `out/step2_loader/GX9__V15.bin`, safely eject, insert, power `ON`, press **Playback `[▶]`** → select **Yes**.
   - Delete `GX9__V15.bin` from the SD card and copy NOVA (`v1.0.2C` / `v1.0.2A` / `v1.0.2`) files (`GX9LDR.BIN`, `NOVAZH.BIN`, `NOVALUTS.BIN`) to the SD card root. From now on NOVA auto-boots even after battery swaps — and future `GX9LDR.BIN` upgrades only require overwriting `GX9LDR.BIN` on the SD card and pulling the battery for 5 s.

### 4 Hardware Failsafes & 1-Step PC-Free Stock Uninstall
1. **Remove SD / `GX9LDR.BIN` = 100% Stock**: Booting without `GX9LDR.BIN` runs untouched stock V1.5.
2. **Hold `DISP.` Cold-Boot Safe Mode**: Pull the battery for ~5 s to clear DRAM self-refresh, reinsert, and hold `DISP.` while switching `ON` until Live View icons appear to skip NOVA for that boot.
3. **Hardware Warm-Reboot Crash-Loop Breaker (`0x11517FE0`)**: Automatically trips to stock mode if a corrupted `GX9LDR.BIN` ever triggers an init reset.
4. **1-Step PC-Free 100% Factory Stock Restore**: Keep a backup of `out/restore_stock/GX9__V15.bin`. Copy it to an empty SD card root (no `GX9LDR.BIN`), insert with a full battery, power `ON`, press **Playback `[▶]`** → **Yes** to restore 100% bit-exact Panasonic factory firmware and official public key.
