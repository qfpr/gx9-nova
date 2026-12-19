# DC-GX9 硬件级 QEMU 虚拟相机仿真器

[English](../EMULATOR.md) | **简体中文**

`emulator/` 目录包含面向 **Panasonic LUMIX DC-GX9（DC-GX7 Mark III）** 的 **全系统硬件级 QEMU 8.2.2 虚拟相机仿真板（`pvc02v`）**。

它不是桌面 UI 模拟器或界面假壳，而是直接在 QEMU 仿真的 **ARMv7 Cortex-A7** 处理器上，运行**未经修改的松下官方 DC-GX9 V1.5 RTOS 固件**——从 `loader1` 的第一条指令完整启动到真实松下取景界面、实时直方图、快门拍照写卡、机内照片回放与 NOVA 菜单。

| 真实 GX9 实时取景 + 虚拟 `.RW2` ISP + 128-bin 实时直方图 | 在 GX9 QEMU 仿真器中实时运行的 NOVA 菜单 |
|---|---|
| ![GX9 仿真器实时取景](../images/06_emu_liveview.png) | ![仿真器中的 NOVA 主屏](../images/01_nova_home.png) |

---

## 仿真器如何真实模拟一台 DC-GX9 硬件相机

仿真器在 **MMIO 寄存器、DMA 内存缓冲与 GIC 硬件中断层级** 还原了 GX9 Venus Engine（`pvc02v`）SoC 的全部核心子系统，让原厂 RTOS 驱动直接与虚拟硬件通信：

### 1. 真实 4 级官方固件引导链与精确内存映射（`emulator/pvc02v.c`）
在 **ARMv7 Cortex-A7 + GIC-400** 上完整跑通官方引导流程：
```text
loader1 (NAND Flash @ 0x0)
  └─> loader2 (SRAM @ 0x60000000)
        └─> loader3 (SRAM)
              └─> program.bin (松下 RTOS @ 缓存低地址别名 0x00000000)
```
- **512 MiB DDR**（`0x80000000`）及其精确低地址缓存别名 `0x00000000 .. 0x1FFFFFFF`（`program.bin` 与 NOVA 运行区）。
- **1 MiB 片上 SRAM**（`0x60000000`，存放 `loader2`、`dram_sleep`、唤醒表与 `loader3`）。
- **GIC-400 中断控制器**（Distributor `0x70001000` / CPU Interface `0x70002000`），真实投递定时器、SDIO、NAND、M43 镜头、JPEG 编解码器与外部按键/拨盘中断。
- **启动窗口重映射寄存器**（`0x7C15024C`：写入 `0xA00` 将 `0x0` 重映射至 SRAM，行为与真实芯片一致）。

### 2. 真实 12-Bit `.RW2` 虚拟 CMOS 传感器与实时虚拟 ISP（`pvc02v_raw_isp.inc`、`pvc02v_liveview.inc`）
- **真实松下 `.RW2` 传感器输入**：解码真实 12-bit 松下 V4 压缩拜耳 `.RW2` 照片为线性 RGB 场景（未提供 `.RW2` 时自动回退到程序生成场景）。
- **由真实固件内存实时驱动的虚拟 ISP**：每帧直接从运行中的 GX9 RTOS 内存读取实时参数并渲染 `864×480` 取景画面：
  - 曝光补偿（`0x0613B76F`）与 APEX 自动测光快门/ISO
  - 白平衡模式（`0x06138111`）、色温 K 值（`0x061387A8`）与 A/B·G/M 偏移（`0x06138120` / `0x06138122`）
  - 原厂照片风格（`0x06138152`）及对比度/饱和度/滤镜/色调/颗粒
  - 画幅比例（`0x06138470`：`4:3`、`3:2`、`16:9`、`1:1`）
  - **NOVA 色彩引擎邮箱（`NLUT` @ `0x11510000`）**：实时应用 NOVA 当前的 9×9×9 3D LUT、42 字节色调曲线、白平衡缩放、饱和度、8 通道混色、分离色调与颗粒！
- **闭环硬件测光与 128-bin 直方图回填**：根据当前 RAW 场景与拨盘参数实时计算 128-bin 亮度直方图与 APEX 测光，直接写回：
  - **AVIO 硬件直方图 SRAM（`0x7C056800..0x7C0568FF`）**——同时驱动松下原厂实时直方图与 NOVA 高光保护（ETTR）！
  - **AE 测光遥测与高光斑马纹状态**（`0x05F7DC08`、`0x05EC419C` 等）。

### 3. 虚拟 M43 镜头通信协议（`pvc02v_lens.inc`）
模拟机身卡口挂载了一支真实的 **Panasonic LUMIX G VARIO 12–35mm F2.8** 镜头：
- 映射于真实 GX9 镜头控制器 MMIO（`0x7C080A00`）并接入 4 路真实 GIC 中断（**INTID 273 / 274 / 275 / 278**，模拟 100 µs 虚拟中断延迟）。
- 完整实现 M43 双相切体串行协议：唤醒复位握手、光学规格块（`0xC0F0`）、周期状态包（`0xC0F3`/`0xC0F1`/`0x80F1`）以及光圈/对焦马达驱动应答，让固件识别为真实 F2.8 镜头并开放全套光圈/对焦与拍摄功能。

### 4. 快门拍照与纯 C 硬件 JPEG 编码器（`pvc02v_capture.inc`）
- 模拟双通道 Venus 硬件 JPEG 编码器（`0x7C060000` / `0x7C070000`，GIC INTID 234 / 240）。
- 内置零依赖纯 C **ISO/IEC 10918-1 Baseline DCT（SOF0）JPEG 编码器**（支持 YUV 4:2:2 与 4:2:0，并生成 `160×120` EXIF 缩略图）。
- 在窗口按空格键全按快门后，会触发真实 GX9 RTOS 拍照状态机，将当前画面编码并由固件真实写入虚拟 FAT16 SD 卡的 `DCIM/` 目录，生成标准可打开的 `.JPG` 照片。

### 5. 硬件 JPEG 解码器与机内回放平面（`pvc02v_playback.inc`）
- 模拟 **Venus 硬件 JPEG 解码器**（`0x7C156000`，GIC INTID 145 / 148 / 150）与 **AVIO 回放视频平面渲染器**（读取 `0x05F8DC10` `PicSource` 结构体）。
- 仿真器里刚拍下的照片可以直接按 `P` 键进入 GX9 原厂回放界面浏览、放大与删除。

### 6. 电容触摸屏、前后双拨盘与实体按键（`pvc02v_input_ext.inc`）
- 模拟外部中断控制器（`0x7F0DD400` / `0x7F0DE400`）、ADC/GPIO 按键矩阵、前后双指令拨盘（40 ms 虚拟节拍），以及挂载于 **I2C 总线 2（从机 `0x02`）** 的电容触摸屏，把宿主机鼠标点击/拖拽/滚轮无缝映射为相机真实触控。

### 7. 持久化 NAND 闪存与虚拟 SD 卡（`pvc02v_nand_persist.inc`）
- 通过 `mmap` + `msync`/`FlushViewOfFile` 模拟完整 NAND 读写擦除，相机原厂菜单修改的设置重启后持久保留。

---

## 搭建与启动步骤（macOS / Linux / Windows）

> **提示**：本仓库不包含任何松下官方固件与 QEMU 上游源码，请开发者自备官方 **DC-GX9 V1.5** 固件包（`GX9__V15.bin`）并基于 **QEMU 8.2.2** 编译。

### 一、macOS / Linux 编译与启动

1. 下载并解压 **QEMU 8.2.2** 源码（`https://download.qemu.org/qemu-8.2.2.tar.xz`）到 `_build/qemu-8.2.2`。
2. 将 `emulator/pvc02v.c` 及全部 `emulator/pvc02v_*.inc` 复制进 `_build/qemu-8.2.2/hw/arm/`，并在 QEMU 构建配置中注册 `CONFIG_PVC02V`：
   - 在 `_build/qemu-8.2.2/hw/arm/Kconfig` 末尾追加：
     ```text
     config PVC02V
         bool
         default y
         depends on TCG && ARM
         select ARM_GIC
         select ARM_TIMER
         select SD
     ```
   - 在 `_build/qemu-8.2.2/configs/devices/arm-softmmu/default.mak` 中追加 `CONFIG_PVC02V=y`。
   - 在 `_build/qemu-8.2.2/hw/arm/meson.build` 中追加 `arm_ss.add(when: 'CONFIG_PVC02V', if_true: files('pvc02v.c'))`。
   - 编译 `qemu-system-arm`：
     ```bash
     cd _build/qemu-8.2.2
     ./configure --target-list=arm-softmmu --enable-cocoa   # Linux 请改为 --enable-sdl
     ninja -C build qemu-system-arm
     cd ../..
     ```
3. 使用自备 `GX9__V15.bin` 解包分区至 `_build/gx9_full/`，通过 `emulator/scripts/mk_gx9_flash_full.py` 与 `mk_gx9_sdcard.py` 生成虚拟 NAND 与 SD 卡镜像，再运行 `bash tools/build_nova.sh` 编译并注入 NOVA。
4. 启动仿真器：
   ```bash
   # 带 NOVA 的图形界面仿真器（macOS 用 -display cocoa，Linux / Windows 用 -display sdl）
   bash tools/run_nova.sh -display cocoa

   # 纯原厂 DC-GX9 V1.5 仿真器（不带 NOVA）
   bash emulator/run_pvc02v.sh -display cocoa

   # 无头模式 + GDB 远程调试端口
   bash tools/run_nova.sh -display none -serial none -monitor none -gdb tcp:127.0.0.1:1234
   ```

---

### 二、Windows 下编译与运行指南（Windows 10 / 11 64 位）

`emulator/pvc02v.c` 与 `emulator/pvc02v_nand_persist.inc` 已在源码层面**原生兼容 Win32（`#ifdef _WIN32`）**：
- 持久化 NAND 闪存自动切换为 Windows 原生 `CreateFileMappingW` / `MapViewOfFile` / `FlushViewOfFile`；
- 文件读写自动走 GLib `g_fopen`（UTF-8 编码），即使工程放在含中文名的目录（如 `D:\开发\gx9-nova`）也能正常加载，无乱码问题。

在 Windows 上推荐使用以下两种方式之一编译：

#### 方案 A：使用 MSYS2 MinGW-w64 UCRT64 编译原生 Windows `.exe`（推荐）
直接生成纯原生 Windows 可执行程序 `qemu-system-arm.exe`（基于 SDL2 原生窗口渲染，无虚拟机损耗，还可以打包成免安装绿色版）。

1. **安装 MSYS2**：
   前往 https://www.msys2.org/ 下载并安装 MSYS2（默认路径 `C:\msys64`），安装完成后从开始菜单打开 **`MSYS2 UCRT64`** 终端（注意选 **UCRT64** 环境）。
2. **一键安装编译工具链与依赖库**（同时包含编译 NOVA 所需的 `arm-none-eabi-gcc`）：
   ```bash
   pacman -Syu
   pacman -S --needed base-devel mingw-w64-ucrt-x86_64-toolchain \
     mingw-w64-ucrt-x86_64-python mingw-w64-ucrt-x86_64-meson \
     mingw-w64-ucrt-x86_64-ninja mingw-w64-ucrt-x86_64-pkgconf \
     mingw-w64-ucrt-x86_64-glib2 mingw-w64-ucrt-x86_64-pixman \
     mingw-w64-ucrt-x86_64-SDL2 mingw-w64-ucrt-x86_64-gtk3 \
     mingw-w64-ucrt-x86_64-arm-none-eabi-toolchain git curl tar xz
   ```
   *（若首次运行 `pacman -Syu` 提示关闭终端，重新打开 `MSYS2 UCRT64` 再执行第二条命令即可。）*
3. **下载 QEMU 8.2.2 并注入 GX9 `pvc02v` 硬件板级源码**：
   在 `MSYS2 UCRT64` 中切换到 `gx9-nova` 根目录后执行：
   ```bash
   mkdir -p _build
   curl -L https://download.qemu.org/qemu-8.2.2.tar.xz -o _build/qemu-8.2.2.tar.xz
   tar -xf _build/qemu-8.2.2.tar.xz -C _build

   # 拷贝 GX9 虚拟相机板卡与外设模块
   cp emulator/pvc02v.c emulator/pvc02v_*.inc _build/qemu-8.2.2/hw/arm/

   # 注册 CONFIG_PVC02V 到 Kconfig / default.mak / meson.build
   cat << 'EOF' >> _build/qemu-8.2.2/hw/arm/Kconfig

   config PVC02V
       bool
       default y
       depends on TCG && ARM
       select ARM_GIC
       select ARM_TIMER
       select SD
   EOF

   echo "CONFIG_PVC02V=y" >> _build/qemu-8.2.2/configs/devices/arm-softmmu/default.mak
   echo "arm_ss.add(when: 'CONFIG_PVC02V', if_true: files('pvc02v.c'))" >> _build/qemu-8.2.2/hw/arm/meson.build
   ```
4. **配置并编译 `qemu-system-arm.exe`**：
   ```bash
   cd _build/qemu-8.2.2
   ./configure --target-list=arm-softmmu --enable-sdl --disable-werror
   ninja -C build qemu-system-arm.exe
   cd ../..
   ```
   编译完成后，原生可执行文件位于 `_build/qemu-8.2.2/build/qemu-system-arm.exe`。
5. **在 Windows 下运行仿真器**（注意 Windows 下显示后端请用 **`-display sdl`**，不要用 macOS 专属的 `-display cocoa`）：
   - **方式 1 — 在 MSYS2 UCRT64 终端直接运行**：
     ```bash
     QEMU=$PWD/_build/qemu-8.2.2/build/qemu-system-arm.exe bash tools/run_nova.sh -display sdl

     # 指定自己的 .RW2 RAW 原片启动（如 D:\photos\P1000123.RW2 写作 /d/photos/P1000123.RW2）：
     PVC02V_RAW=/d/photos/P1000123.RW2 QEMU=$PWD/_build/qemu-8.2.2/build/qemu-system-arm.exe bash tools/run_nova.sh -display sdl
     ```
   - **方式 2 — 在 Windows 原生 PowerShell 中直接启动 `.exe`**（镜像生成完毕后，无需再进 MSYS2）：
     ```powershell
     $env:PATH = "C:\msys64\ucrt64\bin;" + $env:PATH
     $env:PVC02V_FLASH = "$PWD\_build\gx9_nova\gx9_flash_nova.bin"
     $env:PVC02V_RAW   = "D:\photos\P1000123.RW2"   # 可选：加载实拍 .RW2 原片
     .\_build\qemu-8.2.2\build\qemu-system-arm.exe -M pvc02v -smp 4 -cpu cortex-a7 -m 1024 `
       -drive "if=sd,format=raw,file=_build/gx9_nova/gx9_sdcard_nova.img" `
       -device "loader,file=_build/gx9_full/loader1_patched.bin,addr=0x0" `
       -device "loader,file=_build/gx9_full/loader2.bin,addr=0x60000000" `
       -device "loader,file=_build/gx9_full/dram_sleep.bin,addr=0x60008000" `
       -device "loader,file=_build/gx9_full/loader3.bin,addr=0x6000a000" `
       -device "loader,file=_build/gx9_nova/program_nova.bin,addr=0x03e80000" `
       -display sdl
     ```
   - **（进阶技巧）打包免安装 Windows 绿色独立目录**：
     在 `MSYS2 UCRT64` 中运行下面一行命令，即可将所需的所有运行时 `.dll` 自动拷到 `qemu-system-arm.exe` 同目录，拷到任何未装 MSYS2 的 Windows 电脑都能直接运行：
     ```bash
     ldd _build/qemu-8.2.2/build/qemu-system-arm.exe | awk '/\/ucrt64\/bin\// {print $3}' | xargs -I{} cp -n {} _build/qemu-8.2.2/build/
     ```

#### 方案 B：使用 Windows 11 WSL2（Ubuntu + WSLg 图形直出）
如果你已在 Windows 11 中启用了 **WSL2**（自带 WSLg Linux 图形窗口支持，无需额外安装 X Server）：
```bash
sudo apt update
sudo apt install -y build-essential git curl xz-utils python3 python3-venv \
  ninja-build meson pkg-config libglib2.0-dev libpixman-1-dev libsdl2-dev \
  gcc-arm-none-eabi
```
随后按上方 Linux 相同的步骤注入 `pvc02v` 并执行 `./configure --target-list=arm-softmmu --enable-sdl --disable-werror && ninja -C build qemu-system-arm`，最后运行：
```bash
bash tools/run_nova.sh -display sdl
```
即可直接在 Windows 11 桌面上弹出 GX9 虚拟相机窗口。

---

## 自备 `.RW2` RAW 照片作为虚拟传感器输入（可选）

为保护个人照片与 EXIF 序列号隐私、并控制仓库体积，本仓库不附带 `.RW2` 照片。**即使不放 `.RW2`，仿真器也会自动回退到内置程序化取景场景正常运行。**

如果你想使用自己 GX9 实拍的 **12-bit 松下 `.RW2` 原片**驱动虚拟 CMOS 传感器和 Venus 实时 ISP，有以下 3 种方式：

1. **方式一：启动时通过 `PVC02V_RAW` 环境变量指定任意路径（推荐，无需改名）**
   ```bash
   PVC02V_RAW=/你的路径/任意照片.RW2 bash tools/run_nova.sh -display cocoa
   # 纯原厂仿真器同样支持：
   PVC02V_RAW=/你的路径/任意照片.RW2 bash emulator/run_pvc02v.sh -display cocoa
   ```
2. **方式二：放在默认自动发现位置**
   将你自己的 `.RW2` 文件放到当前运行目录（或 `PVC02V_FLASH` 所在目录的上一级目录），并命名为 **`P1021104.RW2`**，直接运行启动脚本即可自动加载。
3. **方式三：用普通 JPG / PNG 图片替代 `.RW2`**
   先用自带脚本转为 `864×480` PPM，再通过 `PVC02V_LV_IMAGE` 启动：
   ```bash
   python3 emulator/scripts/set_liveview_image.py my_photo.jpg /tmp/lv_scene.ppm
   PVC02V_LV_IMAGE=/tmp/lv_scene.ppm bash tools/run_nova.sh -display cocoa
   ```
4. **其他可选启动参数**（`emulator/run_pvc02v.sh` 支持）：
   - `--ae=native` 或 `--ae=apex`：切换测光模式（对应 `PVC02V_AE_MODE`）
   - `--lut=/路径/风格.cube`：在宿主机虚拟 ISP 端加载 `.cube` 3D LUT（对应 `PVC02V_LUT`）

---

## 交互按键说明（键盘与鼠标）

所有相机按键、前后拨盘、模式转盘、对焦拨杆与电容触摸屏均直接映射到 QEMU 窗口（定义于 `emulator/pvc02v.c`）：

| 电脑键盘 / 鼠标操作 | 对应模拟的 DC-GX9 机身控制 |
|---|---|
| **鼠标左键点击 / 拖拽** | 电容触摸屏（I2C2 — 原厂 UI 与 NOVA 菜单均支持） |
| **鼠标滚轮** | 指令拨盘 |
| **`F`** 或 **`F4`** | **打开 / 关闭 NOVA 菜单**（`Fn`） |
| **`M`** 或 **`Enter`** | `MENU / SET`（确认键） |
| **`↑` `↓` `←` `→`** | 四向方向键 |
| **`Backspace`** 或 **`Delete`** | 返回 / 删除（`Fn2`） |
| **`Q`** 或 **`Esc`** | `Q.MENU` 快捷菜单 |
| **`D`** | `DISP.` 信息屏切换键 |
| **`P`** | 回放键（`▶`） |
| **`A`** | 半按快门（对焦 / 测光） |
| **`Space`（空格）** | 全按快门（拍照并生成真实 `.JPG` 写入虚拟 SD 卡 `DCIM/`） |
| **`R`** 或 **`Tab`** | 录像键（`●`） |
| **`E`** | 曝光补偿键（`+/-`） |
| **`I`** | `Fn1` / LVF |
| **`G`** | `AF/AE LOCK`（短按对焦/测光锁定；取景下长按约 0.4 秒呼出半透明胶片/LUT 快捷浮窗） |
| **`,` / `.`** | 后指令拨盘（`-` / `+`） |
| **`;` / `'`** | 前指令拨盘（`-` / `+`） |
| **`1`–`9`、`0`** 或 **`[` / `]`** | 顶部模式转盘（`P / A / S / M / 创意视频 / C1 / C2 ...`） |
| **`-` / `=`** | 实体曝光补偿转盘（`-3` ~ `+3 EV`） |
| **`L`** | 对焦模式拨杆（`AFS/AFF` → `AFC` → `MF`） |
| **`O`** 或 **`F12`** | 软关机（安全刷盘保存持久化 NAND 设置） |
