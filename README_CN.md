# gx9-nova（松下 LUMIX DC-GX9 V1.5 版 NOVA）

[English](README.md) | **简体中文**

> [!IMPORTANT]
> **不修改原始固件 · 不需要刷机 · 零变砖风险（NO FIRMWARE MODIFICATION — NO FLASHING REQUIRED — ZERO BRICK RISK）**
> - `gx9-nova` **绝不修改相机原始固件**，**绝不擦写机身内部 NAND 闪存**，**绝不触碰出厂传感器/五轴防抖校准分区**。所有代码均从 SD 卡加载并 **100% 运行于易失性内存（RAM）** 中；随时抠出电池等待 2~3 秒，即可立刻恢复 **100% 纯原厂状态**。
> - **只要不拔电池，正常开关机不会丢失 NOVA**：通过电脑或安卓手机引导一次写入内存后，借助 GX9 原厂 DRAM 自刷新浅休眠机制，**只要不拔出电池（且电池未彻底耗尽），日常拨开关关机再开机 NOVA 都会一直保留**，无需每次开关机都插线重连，且关机待机 **0% 额外耗电**。

**面向 Panasonic LUMIX DC-GX9（DC-GX7 Mark III，固件 V1.5）的硬件加速胶片模拟、实时 3D LUT、4:3 30p 片门全开（Open Gate）、专业曝光工具、独立安卓 USB-OTG 手机引导器，以及完整硬件级 GX9 QEMU 虚拟相机仿真器。**

---

## 实机仿真截图（直接截取自 GX9 QEMU 硬件仿真器）

| NOVA 7 标签页主屏 | 3D 胶片暗盒架（内置 87 款胶片 LUT） |
|---|---|
| ![NOVA 主屏](docs/images/01_nova_home.png) | ![3D 胶片暗盒架](docs/images/02_nova_film_shelf.png) |

| 风格微调、`Cinelike D 平坦曲线` 与实时曲线预览 | GX9 独占：有机画质、JPEG 98% 与一键原图对比 |
|---|---|
| ![风格微调](docs/images/03_nova_looks.png) | ![GX9 独占画质扩展](docs/images/04_nova_gx9_imaging.png) |

| 一键胶片配方（6 套预设 + 2 个自定义槽位） | 100% 纯英文界面模式（`界面 → 语言 → English`） |
|---|---|
| ![一键胶片配方](docs/images/05_nova_recipes.png) | ![纯英文界面](docs/images/07_nova_english_looks.png) |

| 片门全开 4:3 30p（Open Gate）与 4K 码率 / 真 24.00p | V-Log L 监看还原（取景 V-709 还原，录制保持纯灰片） |
|---|---|
| ![片门全开 Open Gate](docs/images/08_nova_video_opengate.png) | ![V-Log 监看还原](docs/images/09_nova_vlog_assist.png) |

| 高光保护自动曝光 ETTR（轻度 / 标准 / 强） | 构图辅助线、静音快门闪框与精确电池电量显示 |
|---|---|
| ![高光保护 ETTR](docs/images/10_nova_exposure_ettr.png) | ![构图辅助线与电池电量](docs/images/11_nova_overlays_guides.png) |

| 自定义开机默认状态快照（`A:\GX9BOOT.BIN`） | 实时 LUT 取景 + 右上角精确电池电量胶囊 |
|---|---|
| ![开机默认状态](docs/images/12_nova_tools_boot.png) | ![实时 LUT 与电池电量取景](docs/images/13_emu_liveview_lut_batt.png) |

| 取景快捷半透明浮窗 + 极简无黑底水平仪 + 半高直方图 | GX9 虚拟相机实时取景（真实 `.RW2` RAW 虚拟 ISP + 128-bin 实时直方图 + NOVA 状态标签） |
|---|---|
| ![取景快捷浮窗与清爽 OSD](docs/images/14_emu_float_card.png) | ![GX9 仿真器实时取景](docs/images/06_emu_liveview.png) |

> 基于上游 **frxncyyy** 开发的 GX80/GX85 版 [NOVA](https://github.com/frxncyyy/nova) 深度移植至 **DC-GX9 V1.5** Venus 引擎架构，补充了大量 GX9 独占影像功能、零刷机安卓手机引导器与完整硬件级仿真器。

---

## 核心亮点

> [!TIP]
> ![松下实时 LUT](https://img.shields.io/badge/%E9%87%8D%E7%A3%85-%E6%9D%BE%E4%B8%8B%E5%AE%98%E6%96%B9%E5%AE%9E%E6%97%B6_LUT_%E7%9B%B4%E8%AF%BB_%28.cube%29-FF6B35?style=flat-square) **直读松下俱乐部 / LUMIX Lab 官方实时 LUT 与自定义 `.cube`**：将任意 `17³ / 33³ / 65³` 标准 `.cube` 改名为 8.3 短名 `.CUB` 放入 `SD:/LUTS/`，机内自动编译为 Venus 引擎原生 **9×9×9 硬件 3D LUT**，实时取景、直出 JPEG、4K / 片门全开录像全链路硬件加速！（详见下方 [SD 卡实时 LUT 启用教程](#使用松下官方实时-lut--自定义-cube-lutsd-卡直读教程)）

- ![零变砖风险](https://img.shields.io/badge/%E5%AE%89%E5%85%A8-100%25_%E7%BA%AF%E5%86%85%E5%AD%98_%C2%B7_%E5%85%8D%E5%88%B7%E6%9C%BA-2EA043?style=flat-square) **100% 纯内存、免刷机、零变砖风险**：不改写机身任何闪存分区；抠电池 2~3 秒即恢复 100% 纯原厂。
- ![零待机耗电](https://img.shields.io/badge/%E7%BB%AD%E8%88%AA-%E4%B8%8D%E6%8B%94%E7%94%B5%E6%B1%A0%E6%8C%81%E4%B9%85%E9%A9%BB%E7%95%99_%C2%B7_0%25_%E5%BE%85%E6%9C%BA%E8%80%97%E7%94%B5-0969DA?style=flat-square) **不拔电池即持久驻留，关机零额外耗电**：GX9 拨 `OFF` 时原厂本身就走 DRAM 浅休眠保电，NOVA 随内存秒唤醒，关机待机耗电与原厂 100% 一致。
- ![硬件加速](https://img.shields.io/badge/%E7%A1%AC%E4%BB%B6-Venus_Engine_3D_LUT_%E4%B8%8E_ISP-8250DF?style=flat-square) **全走 Venus Engine 硬件管线**：3D LUT、色调曲线、胶片颗粒、分离色调、黑白彩色滤镜、有机画质与超精细 JPEG 量化表全部交给松下原生 ISP/JPEG 硬件电路完成，不靠 CPU 软算拖慢取景。
- ![全平台引导器](https://img.shields.io/badge/%E5%85%A8%E5%B9%B3%E5%8F%B0%E5%BC%95%E5%AF%BC-Android_%2F_macOS_%E9%80%9A%E7%94%A8_%2F_Win_%2F_Linux-BF3989?style=flat-square) **全平台零依赖独立引导器（免装 Python / libusb）**：提供 **安卓 OTG 手机端（29 KB APK）**、**macOS 通用版（Apple Silicon + Intel，原生 IOKit）**、**Windows x64（`.exe`，原生 WinUSB）** 与 **Linux（`x64 / arm64` 静态二进制）**，均内置完整引导代码与逐字节回读校验。
- ![中英双语](https://img.shields.io/badge/%E5%8F%8C%E8%AF%AD-100%25_%E7%AE%80%E4%BD%93%E4%B8%AD%E6%96%87_%2F_English-1F883D?style=flat-square) **100% 中/英双语界面**：`界面 → 语言` 一键切换 `简体中文` / `English`，连同全部 21 项 GX9 独占菜单与提示均已完整双语化。
- ![硬件仿真器](https://img.shields.io/badge/%E4%BB%BF%E7%9C%9F%E5%99%A8-QEMU_GX9_%E7%A1%AC%E4%BB%B6%E7%BA%A7%E8%99%9A%E6%8B%9F%E7%9B%B8%E6%9C%BA-D29922?style=flat-square) **附带完整硬件级 GX9 QEMU 虚拟相机仿真器（`emulator/`）**：直接在电脑上运行未经修改的官方 GX9 V1.5 RTOS 固件，支持真实 `.RW2` 传感器、虚拟 M43 镜头、拍照写卡、回放、触控与拨盘。

---

## 中文文档索引

| 文档 | 内容说明 |
|---|---|
| [docs/zh/FEATURES_AND_CHANGES.md](docs/zh/FEATURES_AND_CHANGES.md) | 全部 7 个菜单页逐项功能清单 + 相对原版 GX80 NOVA 的移除/精简/改名对照表 |
| [docs/zh/EMULATOR.md](docs/zh/EMULATOR.md) | GX9 QEMU 硬件级仿真器原理详解、**macOS / Linux / Windows 编译与启动指南**及完整键盘/鼠标交互键位表 |
| [docs/zh/ANDROID_LOADER.md](docs/zh/ANDROID_LOADER.md) | 独立安卓 USB-OTG 引导器 App 安装、使用与源码编译指南 |
| [docs/zh/DESKTOP_LOADER.md](docs/zh/DESKTOP_LOADER.md) | 全平台桌面端独立引导器指南（**macOS 通用版、Windows Zadig 6 步教程、Linux 静态版**与命令行参数） |
| [docs/zh/ROADMAP.md](docs/zh/ROADMAP.md) | GX9 功能开发路线图与三梯队落地进度 |

---

## 真机按键与快捷浮窗速查表 ![快捷键速查](https://img.shields.io/badge/%E5%BF%85%E7%9C%8B-%E7%9C%9F%E6%9C%BA%E6%8C%89%E9%94%AE_%26_%E5%BF%AB%E6%8D%B7%E6%B5%AE%E7%AA%97-FF6B35?style=flat-square)

> [!IMPORTANT]
> **核心两大入口（日常拍摄记住这两下就够了）：**
> - **长按 `MENU/SET`（约 0.6 秒）**：呼出 / 关闭 **NOVA 完整主菜单**（可在 `界面 → 打开 NOVA 方式` 改为长按 `DISP.` 或 `Fn1`；短按始终保留原厂功能）。
> - **长按 `AF/AE LOCK`（约 0.4 秒）**：不离开取景画面，在左侧直接呼出 **取景实时胶片 / LUT 快捷半透明浮窗**（短按自动透传保留原厂对焦/测光锁定；QEMU 仿真器按住 `G` 键）。

### 1. 取景实时胶片 / LUT 快捷半透明浮窗快捷键

| 按键 / 触控操作 | 功能说明 |
|---|---|
| **长按 `AF/AE LOCK`（~0.4s）** | 在纯取景模式下**呼出左侧毛玻璃快捷浮窗**（短按仍为原厂 AF/AE 锁定） |
| **`DISP.` / `Fn1` / 触屏点顶部标签** | 循环切换三大分类：**「配方」↔「胶卷」↔「实时 LUT」**（严格三选一互斥，选定任一类预设后其余两类自动归零为 `关闭`） |
| **`▲` / `▼` 方向键 · 前/后拨轮 · 触屏点选** | 上下切换并**实时生效**胶片配方 / 胶卷 / 实时 LUT（长按方向键自动连发滚动） |
| **`◀` / `▶` 方向键 · 底部触屏滑条** | 实时微调当前风格或 LUT **强度（每次 `±10%`）** |
| **短按 `AF/AE LOCK`**（浮窗已打开时） | 实时切换 **原图对比（Before / After 旁路）**，立即看关闭调色与颗粒后的原厂画面 |
| **半按快门 / 录像键 / 回放键** | **零延迟无缝关闭浮窗**并立即执行原厂对焦拍照、录像或回放 |
| **`Fn2` / `MENU/SET` / 触屏点浮窗外区域** | 关闭浮窗返回纯取景 |

### 2. NOVA 主菜单与 3D 胶片暗盒架按键

| 按键 / 触控操作 | 功能说明 |
|---|---|
| **长按 `MENU/SET`（~0.6s）** | 呼出或关闭 NOVA 主菜单（短按仍进入松下原厂菜单） |
| **`▲` / `▼` 方向键 · 触屏** | 上下选择菜单项或滚动列表（主屏与 3D 胶片架中 `▲/▼` 切换胶片分类架） |
| **`◀` / `▶` 方向键 · 触屏滑条** | 更改开关/选项值或调节数值滑条（3D 胶片架中 `◀/▶` 左右翻选胶卷） |
| **`SET`（中间键）· 触屏点击** | 进入子菜单、载入选中胶片 / LUT 或执行操作 |
| **`Fn2`（返回键）· 左上角 `< 返回`** | 返回上一级菜单；在主屏按返回或点右上角 `✕` 退出 NOVA |
| **`DISP.` · 右上角眼睛图标** | 隐藏菜单背景，**实时预览**当前调色/曲线在取景画面中的效果 |
| **回放键 `▶`**（在 3D 胶片架中） | 查看当前胶片的详细介绍与特性参数 |

### 3. 拍摄辅助与系统快捷键

| 按键组合 | 功能说明 |
|---|---|
| **按住 `DISP.` 或 `Fn1`（`≥ 0.28s`）** | **一键原图对比**（需先在 `风格 → 原图对比` 启用）：按住瞬时关闭全部 LUT/色彩/颗粒/WB 偏移，松手立即恢复；短按保留原厂功能 |
| **长按 NOVA 呼出键**（锁屏状态下） | 解除 **延时 / 三脚架防误触锁屏**（锁屏时仅保留快门与录像键可用） |
| **按住 `DISP.` 启动加载** | **安全模式跳过**：引导阶段按住 `DISP.` 可跳过加载 `GX9LDR.BIN` |
| **【回放 `▶` + `AF/AE LOCK` + 方向键右】+ 开机** | 进入 GX9 工程模式（供安卓手机 OTG 或电脑引导器写入 RAM） |

---

## LUMIX DC-GX9 V1.5 已落地功能

### 核心移植功能（均已在 GX9 V1.5 真机接通验证）
- **87 款内置胶片模拟 & 实时 3D LUT**（`NOVALUTS.BIN`）+ **SD 卡自定义 `.cube` 实时 LUT 自动扫描**（支持 `A:\LUTS\*.CUB` / `A:\LUTnn.GX3`，机内自动编译为 Venus 9×9×9 硬件 3D LUT）
- **8 通道色彩混合器**（独立调节 8 色相/饱和度，直接合成进硬件 3D LUT）
- **色调调节（Tone Tuner）**（对比度/阴影/高光/黑白场/中间调，**GX9 上已强制默认实时生效**）
- **硬件胶片颗粒**（Venus 引擎 Rough Monochrome 硬件颗粒管线，支持实时取景与 20MP 静态照片直出，RAW 原片不受影响）
- **Cinelike D 平坦曲线**（未选胶片/LUT/色调调节时，直接应用 GX9 ROM 内置 42 字节高动态平坦曲线 `0x044CB4BC`）
- **视频增强**：解除 29:59 录像限制、4K 码率解锁（`125 / 150 / 200 Mbps`）、真 `4K 24.00p` 传感器重定时、`0.01 Hz` 同步扫描防频闪、录像红框
- **曝光工具**：M 档曝光补偿（配合 Auto-ISO）、Auto-ISO 上下限与最低快门速度、分测光模式曝光偏移（`±1 EV`）
- **辅助显示与界面**：电影与竖拍画幅参考线（`2.39:1` ~ `9:16` + 新增 `3:4`）、画幅外压暗、安全区、夜间红屏模式（LCD / EVF 独立 AVIO 矩阵）、原生电容触屏接管、真实硬件快门数读取（`0x03EB5A04`）、完整中/英双语菜单

### GX9 独占新增功能（21 项）
1. **片门全开 4:3 30p（Open Gate `3328×2496` 100M MP4 + AAC）**：极简 9 处原生 Mode-4 通路，在 MP4 4K 30p 下自动生效，切回 4K 24p 或 4K 连拍自动无损还原（**⚠️ 日常拍静态照片时请关闭此项，详见下方特别提示**）。
2. **V-Log L 监看还原**：开启后 Live View 屏幕显示松下 V-709 还原预览，录制视频仍保持纯 V-Log L 灰片。
3. **有机画质（Organic IQ）**：按比例压低 Venus 引擎全部 8 频段边缘锐化并抑制涂抹降噪（`轻度 50% / 电影 20% / 无降噪 0%`），消除数码白边。
4. **硬件分离色调（Split Toning）**：高光与阴影 6 色独立着色 + 强度调节，直接烘焙进硬件 3D LUT。
5. **超精细 JPEG 画质解锁（`精细 95% / 极高 98%`）**：挂钩硬件 JPEG 量化表设置函数（`0x0408C344`），大幅减少大尺寸静态照片压缩涂抹（自动跳过 EXIF 缩略图）。
6. **高光保护自动曝光（ETTR）**：读取 Venus 128-bin 硬件亮度直方图（`0x7C056800`），逆光/强光下自动动态微压曝光（`-0.7 / -1.0 / -1.3 EV`）保住高光细节。
7. **一键胶片配方**：内置 6 套常用直出预设（富士负片 / 人像暖调 / 电影青橙 / 富士清透 / 暗调正片 / 徕卡黑白）+ 2 个自定义持久化槽位（`A:\GX9RCP.BIN`），一键打包切换 LUT、强度、颗粒、色调、分离色调与白平衡偏移。
8. **高感颗粒自动减弱**：实时读取机身 ISO（`0x06138210`），高感下自动降档减少人为颗粒，防止暗部噪点叠加发脏。
9. **一键原图对比（Before / After）**：拍摄时按住 `DISP.` 或 `Fn1`（`≥ 0.28s`）瞬时旁路所有色彩/LUT/颗粒/WB 偏移并提示「原图对比中」，松手立即恢复；短按（`< 0.28s`）自动补发原生短按信号，100% 保留原厂按键功能。
10. **进阶构图辅助线**：对角线、两对角线、四向黄金比例曲线（左上 / 右上 / 右下 / 左下）+ `3:4` 竖拍参考框。
11. **静音快门边缘轻闪提示**：拍照瞬间屏幕四周轻闪 ~80 ms 极细 3px 边框（白 / 黄 / 红），给静音电子快门明确触发反馈。
12. **延时 / 三脚架防误触锁屏**：退出菜单后锁定触屏、拨盘与非快门按键（保留快门与录像键），长按菜单呼出键解锁。
13. **自定义开机默认状态（`A:\GX9BOOT.BIN`）**：支持在「自动恢复上次」与「固定开机默认快照」之间自由切换。
14. **独立安卓手机 USB-OTG 引导器 App（`android_loader/`）**：29 KB 签名 APK，协议与电脑 Python 版 100% 逐字节一致并带回读校验。
15. **精确电池百分比 + 实时电压**：读取 GX9 10-bit 电池 ADC（`0x7F030014`，10.8V 1:3.6 分压真机标定），经 4 采样平滑与 8 点 2S 锂电（DMW-BLG10）曲线换算，在 NOVA 菜单顶栏、`叠加 → 电池电量显示`（取景右上角胶囊）与 `关于 → 电池电量` 三处同步显示。
16. **胶片黑白彩色滤镜（黄 / 橙 / 红 / 绿）**：直接合成进 Venus Engine 9×9×9 硬件 3D LUT，通过 YCbCr→RGB 光学滤镜加权亮度与胶片 S 曲线实现（取景/拍照/录像全链路硬件加速，可与分离色调叠加出硒调/暖调黑白）。
17. **一键锁定当前 AWB 色温（`风格 → 锁定色温`）**：在 `gx9_ip_push_hook` 中实时锁存 4 通道白平衡增益 `[B, Gb, Gr, R]`，防止连拍偏色，同时保留胶片白平衡偏移叠加能力。
18. **取景实时胶片/LUT 快捷半透明浮窗（长按 `AF/AE LOCK` 呼出，仿真器按住 `G` 键）**：不离开取景画面，长按 `AF/AE LOCK`（~0.4s）在左侧呼出烟熏毛玻璃半透明浮窗（短按自动透传保留原厂对焦/测光锁定）。采用双缓冲乒乓 HUD 无闪烁渲染；支持 **`DISP.` 键、`Fn1` 键或触屏点击顶部标签** 切换「配方 / 胶卷 / 实时 LUT」（三大分类严格三选一互斥，选定任一类预设后其余两类自动归零为 `关闭`）；支持方向键、前后双拨轮与触屏选预设、`◀/▶` 或触屏滑条调节 `±10%` 强度、短按 `AF/AE LOCK` 原图对比、`Fn2 / MENU` 或点窗外退出、半按快门无缝对焦拍照。
19. **极简水平仪 + 原厂直方图半高（`辅助显示 → 极简水平仪 / 直方图半高`）**：对 `postboot1` 原厂水平仪与直方图函数执行全函数 FNV-1a 签名校验后精准打半字 RAM 补丁，去除水平仪黑色背景框并将直方图高度减半，取景视野瞬间清爽（关闭即可 100% 原样还原）。
20. **MP4 FHD 60p/50p 合法满血码率解锁（`视频 → FHD 60p 码率`：`相机 28M / 42M / 50M / 56M`）**：精准修改 MP4 FHD 60p/50p 原厂编码器码率表（`0x043601E8` / `0x0436025C`），将原厂 28M 翻倍提升至最高 **56 Mbps**（严格保持在 H.264 Level 4.2 的 62.5M 硬件安全上限与 `cls=1` 内，零掉帧，大幅提升 1080p 60p 慢动作暗部与运动细节）。
21. **免快门线「B 门长曝倒计时（10s~5m）+ 间隔拍」（`曝光 → 定时与 B 门`）**：通过 100 Hz 按键扫描层虚拟维持快门，支持 `10s / 20s / 30s / 45s / 60s / 90s / 2m / 3m / 5m` B 门倒计时自动松快门，以及 `3s~60s` 间隔、`5~100 张 / 无限` 延时连拍与 `2s / 5s / 10s` 防手震延时；取景顶部实时显示 `MM:SS` 倒计时胶囊，按 `Fn2` 随时安全停止。

> [!WARNING]
> **⚠️ 特别标注：关于「片门全开 (Open Gate)」开启时的拍照取景视野裁切说明**
> - 当相机视频录制质量设为 **`MP4 4K 30P`** 且在 NOVA 中开启了 **`视频 → 片门全开 (Open Gate)`** 时，为了让按下红色录像键能随时零延迟录制 `3328×2496` 4:3 30p 视频，机身在 `P / A / S / M` 待机取景下也会预先运行在 **传感器中央点对点视频模式（`3568×2676`，4:3 比例，相当于 `1.45×` 视角裁切，仅显示传感器中央约 47% 面积）**；而按下快门拍摄静态照片时，固件会自动切回 **2000 万像素完整传感器（`5184×3888`，同样为 4:3 比例，`1.0×` 无裁切全广角）**。因此会出现 **「成片与预览比例一致（均为 4:3），但保存的 JPG 比取景预览更广角、画面面积更大」** 的正常硬件机制现象。
> - **日常拍照使用建议**：**平时拍摄静态照片时，请将 `NOVA → 视频 → 片门全开 (Open Gate)` 设为「关闭」**（关闭后按一次回放键再返回取景，或拧一下顶部模式转盘刷新传感器模式），取景预览即恢复 100% 原厂全传感器无裁切广角，与拍出的 JPG 视野 1:1 完全一致；仅在需要录制 4:3 Open Gate 30p 视频时再开启。

---

## 相对原版 GX80 NOVA 移除与精简的项目

为了保证 GX9 真机菜单干净零废项，所有在 GX9 硬件上无效、空桩或冗余的原版菜单已全部清理或优化（详细底层原因见 [docs/zh/FEATURES_AND_CHANGES.md](docs/zh/FEATURES_AND_CHANGES.md)）：

| 原版 GX80 NOVA 项目 | GX9 处理方式 | 原因说明 |
|---|---|---|
| **隐藏画质（FHD ALL-I）** | 已移除 | GX9 的 FHD H.264 编码器硬件受限于 Level 4.2（62.5 Mbps 上限），拉高码率会掉帧；原厂 4K 100M 与 Open Gate 30p 实用得多。 |
| **USB 摄像头（USB Webcam）** | 已移除 | GX9 开机插 USB 不支持充电/供电，且 GX80 UVC 驱动未移植。 |
| **Lumix S9 换皮菜单（`-DNOVA_NO_S9`）** | 已移除 | 依赖 GX80 私有 UI 结构；移除后节约 ~131 KB 内存且更稳定。 |
| **紫外（Ultraviolet）** | 已移除 | GX80 专属 Open Gate 补丁，GX9 原生 Mode-4 通路不需要。 |
| **关闭自动电平（Audio / ALC off）** | 已移除 | 写入 GX80 麦克风地址 `0x1d6fd78`，在 GX9 上无效。 |
| **相机菜单主题** | 已移除 | 依赖 GX80 专用调色板资源包，GX9 底层为空桩。 |
| **NOVA Fn** | 已移除 | 依赖 GX80 按键地址；防误触锁屏已由 GX9 原生「防误触锁屏」替代。 |
| **对焦页 / AF 区域放大** | 整页移除 | 依赖未移植的 `NOVA Fn`，且 GX9 原厂已自带完整的 MF/AF 区域放大。 |
| **颗粒类型（Grain type）** | 已移除 | GX9 直接使用 Venus Engine 硬件颗粒管线。 |
| **外观色彩（Look colour）** | 已移除 | 未接入空桩。 |
| **启动指示（Start-up indicator）** | 已移除 | 指向 GX80 顶部 LED 地址 `0x243c2e`。 |
| **立即应用（Apply instantly）** | 移除开关（底层常驻开启） | 强制 `cfg.live = 1`，彻底修复 `色调调节` 默认不生效的隐患。 |
| **保存/恢复相机设置** | 已移除 | 底层恢复函数未实现，已由 GX9 原生「开机默认状态」快照取代。 |
| **照片风格中的 L.Monochrome D** | 从菜单移除 | GX9 原厂照片风格已自带真 `L.单色 D`（底层保留字段供「徕卡黑白」配方使用）。 |
| **照片风格中的 Cinelike D / V** | 改名 | 改名为直白的 **`Cinelike D 平坦曲线`**（内嵌 `坦` 7 字号 RLE 点阵，绝不显示 `?`）。 |
| **4K 24p** | 精简 | 从 4 个冗余项精简为 **`关闭 / 真 24.00p`** 2 项真实有效选项。 |
| **语言（Language）** | 精简 | 从 20 个含失效语种的列表精简为 **`简体中文 / English`** 2 项，全菜单 100% 双语无 `?`。 |
| **关于 → 固件 / 版本号** | 修正 | 由 GX80 的 `"1.2 + loader v6"` / `"slim 1"` 修正为 **`"DC-GX9 V1.5"`** / **`"GX9 V1.0"`**。 |

---

## 快速上手（真机 DC-GX9 V1.5）

### 准备工作
- 机身：**Panasonic LUMIX DC-GX9**（或 **DC-GX7 Mark III**），官方固件版本 **V1.5**
- 从 GitHub **Releases** 下载最新成品：`GX9LDR.BIN`、`NOVAZH.BIN`、`NOVALUTS.BIN`（以及可选的 `GX9_NOVA_Loader.apk`）。

### 第一步：拷贝文件到 SD 卡根目录
将 `GX9LDR.BIN`、`NOVAZH.BIN`、`NOVALUTS.BIN` 拷入相机 SD 卡根目录（与 `DCIM/` 同级）；如有自定义 `.cube` 实时 LUT，放到根目录或 `LUTS/` 文件夹下。安全退卡后插回相机。

### 第二步：进工程模式一键引导（纯内存，不刷机）
1. 相机先拨到 **关机（`OFF`）**。
2. 同时按住 **【回放（`▶`）+ `AF/AE LOCK` + 方向键右】** 不放，拨动电源开关 **开机（`ON`）** 进入工程模式。
3. 通过 USB 线连接相机，从 **GitHub Releases** 选择对应平台的独立引导器运行（均免装 Python 与 `libusb`）：
   - **方式 A（推荐 · 安卓手机 OTG）**：安装 `GX9_NOVA_Loader.apk`（vivo/OPPO 等手机需先在系统设置中打开 **OTG 开关**），插上 USB-OTG 线并授权 → 点击 **「一键加载 NOVA」**（详见 [docs/zh/ANDROID_LOADER.md](docs/zh/ANDROID_LOADER.md)）。
   - **方式 B（macOS Apple Silicon + Intel 通用版）**：下载 `gx9-nova-loader-macos-universal`，首次赋予执行权限（`chmod +x gx9-nova-loader-macos-universal`）后运行 `./gx9-nova-loader-macos-universal`（原生 IOKit 直连，无需 Homebrew/libusb）。
   - **方式 C（Windows x64）**：下载 `gx9-nova-loader-windows-x64.exe` 直接双击即可一键注入（Windows 首次使用需用 [Zadig](https://zadig.akeo.ie/) 将 `VID 04DA / PID 2370` 绑定一次 `WinUSB` 驱动）。
   - **方式 D（Linux `x64 / arm64` 静态版）**：下载 `gx9-nova-loader-linux-x64`（或 `linux-arm64`），`chmod +x` 后运行 `sudo ./gx9-nova-loader-linux-x64`（或配置 `04da:2370` udev 规则免 sudo）。
   - *（完整桌面端教程——含 macOS 解除下载拦截、Windows Zadig 6 步图解式步骤、Linux udev 规则与全部命令行参数，请看 [docs/zh/DESKTOP_LOADER.md](docs/zh/DESKTOP_LOADER.md)）*
   - **方式 E（Python 开发者脚本）**：
     ```bash
     DYLD_LIBRARY_PATH=/opt/homebrew/lib python3 tools/gx9_ram_inject.py --inject
     ```
4. 提示成功后**拔掉数据线，在相机屏幕上轻点一下**，NOVA 立即从 SD 卡加载启动。
5. 日常取景时，**长按 `MENU/SET` 约 0.6 秒**随时呼出或关闭 NOVA 菜单。

### 日常使用、更新版本与恢复 100% 纯原厂
- **正常开关机不会丢失 NOVA**：引导一次后，只要**不拔电池**，平时拨开关 `OFF`/`ON` 都会秒唤醒 NOVA，不用重复插线。
- **彻底恢复 100% 纯原厂（不加载 NOVA）**：关机 → **抠出电池等 2~3 秒** → 装回电池正常开机即可（即使 SD 卡里留着 `GX9LDR.BIN` 也不会加载）。
- **升级新版 `GX9LDR.BIN` 必读**：覆盖 SD 卡里的 `GX9LDR.BIN` 后，**务必先抠一次电池等 2~3 秒**清掉浅休眠里的旧版内存，再重新引导一次即可生效。
- **电池待机功耗评估**：拨 `OFF` 关机待机与自动黑屏休眠均为 **0% 额外耗电**；亮屏取景拍摄额外功耗 **< 0.5%**，体感无差别。

---

## 使用松下官方实时 LUT / 自定义 `.cube` LUT（SD 卡直读教程）

松下俱乐部（LUMIX Club）/ **LUMIX Lab** 提供的实时 LUT，以及网上任意标准 3D `.cube` LUT（支持 `17×17×17` / `33×33×33` / `65×65×65`，Rec.709 或 V-Log 均支持），都可以直接放到 SD 卡里由 GX9 机内自动编译成 Venus Engine 原生 9×9×9 硬件 3D LUT，实时取景、直出 JPEG 与 4K/片门全开录像全链路生效：

1. **下载 LUT 文件**
   - 从 **松下俱乐部 / LUMIX Lab** 或创作者分享处下载 **`.cube`** 格式的 3D LUT 文件；
   - *(注意：如果下载的是松下 `.vlt` 格式，需先在达芬奇或转换工具中导出为标准 `.cube` 格式，NOVA 直接解析标准 `.cube`)*。
2. **重命名并拷入 SD 卡 `LUTS/` 目录**
   - 在 SD 卡根目录新建 **`LUTS`** 文件夹（与 `DCIM/` 同级）；
   - 将 `.cube` 文件拷进 `LUTS/`，并**改名为简短英文/数字 8.3 文件名 + `.CUB` 后缀**（最多 8 个英文/数字字符，不要包含中文或空格，以兼容 GX9 原厂 FAT 8.3 文件系统），例如：
     ```text
     SD 卡根目录/
     ├── DCIM/
     ├── GX9LDR.BIN
     ├── NOVAZH.BIN
     ├── NOVALUTS.BIN
     └── LUTS/
         ├── KODAK238.CUB
         ├── FUJICC.CUB
         └── VLOG709.CUB
     ```
   - *(可选)* 也支持直接把预转换好的 `.GX3` 文件（命名为 `LUT01.GX3` ~ `LUT16.GX3`）放在 SD 卡根目录。
3. **在 GX9 NOVA 菜单中启用**
   - 长按 `MENU/SET` 呼出 NOVA → 进入 **`实时 LUT`**（每次打开菜单时 NOVA 都会自动重新扫描 `LUTS/` 文件夹）。
   - 向下翻到列表底部的 **`SD 卡`** 分组，就能看到你刚刚拷入的所有 LUT，按 **`SET`** 键加载（首次机内编译约需 1~2 秒，之后自动缓存）。
   - **选对底片类型（Base）**：
     - **普通 Rec.709 / 照片风格 LUT**（绝大多数胶片/滤镜 LUT）：底片保持 **`相机风格`**；
     - **V-Log / V-Log L 还原 LUT**（松下官方 V-Log 转 Rec.709 或电影灰片 LUT）：底片选 **`V-Log L`**（文件名或 `TITLE` 含 `VLOG` / `V-LOG` / `V709` 时 NOVA 会自动识别，也可按需手动切换）。
   - 按左右键或进入 `微调` 调节 **不透明度（0~100%）**，退出菜单即可实时取景拍摄！

---

## 从源码编译

1. 安装 **LLVM/Clang**（支持 `armv7-none-eabi`）、**Python 3.10+** 与 **Pillow**（`pip install pillow`），并将上游 [frxncyyy/nova](https://github.com/frxncyyy/nova) 放在工作区同级 `nova-zh-cn/` 目录。
2. 编译 `GX9LDR.BIN`（自动执行 `[Safety Gate]` 零 GX80 硬编码地址门禁与 `[Glyph Safety Gate]` 100% 中文字形门禁）：
   ```bash
   bash tools/build_nova.sh
   ```
3. 编译安卓 OTG 引导器 APK（需 JDK 17+ 与 Android SDK Build-Tools）：
   ```bash
   bash android_loader/build_apk.sh
   ```
4. 编译全平台桌面端独立引导器（`macOS 通用版` / `Windows x64` / `Linux x64 & arm64`，需 Apple Clang 与 `zig`）：
   ```bash
   bash desktop_loader/build_desktop.sh
   ```

---

## 致谢与免责声明

- **上游致谢**：本项目基于 **frxncyyy** 及社区贡献者开发的 [frxncyyy/nova](https://github.com/frxncyyy/nova)。
- **社区灵感致谢**：特别致谢 **[FuchaZ/gx9-nova-lab](https://github.com/FuchaZ/gx9-nova-lab)** 在 GX9 极简无黑底水平仪/半高直方图与取景快捷调色交互方向上的探索与启发（相关功能在本仓库中均以洁净室方式独立设计与实现）。
- **零原厂固件声明**：本仓库**仅包含原创源码、脚本与文档**，不包含、不分发任何松下原厂固件、ROM 转储或受版权保护的资源。
- **免责声明**：本项目为非商业独立社区研究项目，使用风险自担。“Panasonic” 与 “LUMIX” 为松下控股株式会社注册商标，本项目与松下无任何关联。
- **开源协议**：遵循 **MIT License + Commons Clause v1.0**（免费供个人与社区使用，**禁止商业售卖**，详见 [LICENSE](LICENSE)）。
