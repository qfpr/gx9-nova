# Features & Differences vs. Upstream GX80 NOVA

**English** | [简体中文](zh/FEATURES_AND_CHANGES.md)

This document lists **every feature present in `gx9-nova`** (covering both the latest **`v1.0.2D` / `v1.0.2C` / `v1.0.2A` 6-Category Native Stock-Menu Fusion Edition** and the classic **`v1.0.2` 7-Tab Card Edition**), followed by a complete record of **every feature removed, simplified, or renamed compared to upstream GX80/GX85 NOVA**.

> [!TIP]
> **`v1.0.2D` / `v1.0.2C` / `v1.0.2A` (Native Stock-Menu Fusion + Flash Enhancement Suite + Live Waveform Edition) Hierarchy & Slimming Summary**:
> - `v1.0.2D` retains 100% of the GX9-exclusive imaging & stabilization features below — **adding #25 Touch-Draggable Live Luminance Waveform (`v1.0.2C`) plus #26 Built-in Single Pre-Flash & #27 Universal Built-in/Hotshoe Flash Exposure Lock (`v1.0.2D`, paired with `WFGD v1.0.7` Playback-safe persistence)** — while organizing everything directly inside Panasonic's stock `MENU` (7th root icon **`✨`**) into **6 high-cohesion categories** (`Colour & Film`, `Tone & Grain`, `Video & Bitrate`, `Exposure & Shutter`, `Viewfinder & Display`, `Operation & System`);
> - Strips `~360 KB` of legacy card UI code, 3D physical canister textures, and 197 KB of unused fonts/icons, and retires the redundant **`Open NOVA with`** and **`Touch control`** menu rows (both dual entry and full touch/drag remain permanently active). See **[NATIVE_MENU_1.0.2A.md](NATIVE_MENU_1.0.2A.md)** for the full 6-category map and 22 simulator screenshots.

---

## Part 1: Complete Menu Map on DC-GX9 V1.5 (7 Tabs)

### 1. Looks (`风格`)
| Menu Item | Type | Description |
|---|---|---|
| **Cinelike D 平坦曲线** | Toggle | Applies the GX9 ROM 42-byte Cinelike D flat dynamic-range gamma curve (`0x044CB4BC`) + `-12%` flat chroma when no film, LUT, or custom tone curve is active. |
| **Look** | Submenu | 87 built-in film stocks & cinema looks (`NOVALUTS.BIN`) with live tone-curve preview panel. |
| **Live LUT** | Submenu | Built-in 3D LUT library + automatic SD card `.cube` LUT scanner (`A:\LUTS\*.CUB` / `A:\LUTnn.GX3`). |
| **胶片配方 (Film Recipes)** ★ | Submenu | **GX9 Exclusive**: 6 curated presets (*Fuji Neg, Warm Portrait, Cinema Teal/Orange, Fuji Clean, Dark Slide, Leica Mono*) + 2 persistent custom slots (`A:\GX9RCP.BIN`). |
| **Strength** | 0–100% | Blends 3D LUT / look intensity toward neutral. |
| **Film variant** | 0–4 | Switches alternate scans of the same film stock when available. |
| **Film WB / WB warmth / WB tint** | Toggle / ±12 | Applies per-film characteristic WB shift and custom Amber/Blue & Green/Magenta shift before the LUT. |
| **Tone tuner** | Submenu | Contrast, Shadows, Highlights, Black/White levels, Midtones — **always applied live** (`cfg.live` forced ON). |
| **Colour mixer** | Submenu | Independent Saturation & Hue for 8 colour bands, baked into the Venus 9×9×9 hardware 3D LUT. |
| **分离色调 (Split Toning)** ★ | Submenu | **GX9 Exclusive**: Independent 6-colour Highlight & Shadow tinting + strength, baked into the hardware 3D LUT. |
| **Grain (photos)** | Choice | Hardware JPEG film grain via Venus Rough Monochrome stage (live preview + 20 MP JPEG; RAW untouched). |
| **高感颗粒减弱 (ISO Grain Atten)** ★ | Choice | **GX9 Exclusive**: Automatically reduces grain at high ISO (`Off / Standard / Strong`) using live ISO (`0x06138210`). |
| **Texture (video / live)** | Choice | Reduces NR / boosts fine sensor texture for video and live view. |
| **有机画质 (Organic IQ)** ★ | Choice | **GX9 Exclusive**: Proportionally suppresses all 8 Venus sharpening bands + NR (`Off / Light 50% / Cinema 20% / Zero`). |
| **JPEG 画质 (Super-Fine JPEG)** ★ | Choice | **GX9 Exclusive**: Hooks hardware JPEG Q-tables (`0x0408C344`) for near-lossless `Fine 95%` / `Super-Fine 98%` still JPEGs. |
| **黑白滤镜 (B&W colour filter)** ★ | Choice | **GX9 Exclusive**: `Yellow / Orange / Red / Green` optical colour filters baked into the Venus 9×9×9 hardware 3D LUT. |
| **锁定色温 (Lock AWB)** ★ | Toggle | **GX9 Exclusive**: Latches live 4-channel AWB gains inside `gx9_ip_push_hook` to prevent colour drift across bursts. |
| **原图对比 (Before/After)** ★ | Choice | **GX9 Exclusive**: Hold `DISP.` or `Fn1` (`>= 0.28s`) to bypass LUT/mixer/split-toning/grain/WB; short press (`< 0.28s`) keeps native `DISP.`/`Fn1` intact. |
| **快捷浮窗 (Quick LUT card)** ★ | Toggle | **GX9 Exclusive**: Hold `AF/AE LOCK` in Live View to open the tear-free smoked-glass switcher (`DISP.`/`Fn1`/touch tab switch, strict 3-way mutual exclusion). |

### 2. Video (`视频`)
| Menu Item | Type | Description |
|---|---|---|
| **Remove 29:59 limit** | Toggle | Patches the GX9 V1.5 recording limit check (`0x0400EA88`) in RAM. |
| **4K bitrate (experimental)** | Choice | Raises 4K encoder bitrate target (`Camera 100M / 125M / 150M / 200M`; requires V60+ card; resets to Camera on boot). |
| **FHD 60p 码率 (FHD 60p bitrate)** ★ | Choice | **GX9 Exclusive**: Unlocks MP4 FHD 60p/50p encoder bitrate (`Camera 28M / 42M`) smoothly inside H.264 Level 4.2 (`0x043601E8` / `0x0436025C`). |
| **片门全开 (Open Gate)** ★ | Choice | **GX9 Exclusive**: `Off / 4:3 30p` (`3328×2496` 100 Mbps MP4 + AAC via minimal 9-site native Mode-4 pipeline in MP4 4K 30p). **⚠️ Note: In `MP4 4K 30P`, standby Live View uses the `3568×2676` (`1.45×`) 4:3 video crop while still JPEGs shoot full `5184×3888` (`1.0×`); turn Off for everyday still photography.** |
| **4K 24p** | Choice | Simplified to `关闭 / 真 24.00p` (exact 24.000 Hz sensor retiming + MP4 timescale denominator `1001 → 1000`). |
| **V-Log 监看还原 (V-Log View Assist)** ★ | Toggle | **GX9 Exclusive**: Displays Panasonic V-709 monitoring curve on Live View while recording pure V-Log L. |
| **Synchro Scan + Frequency** | Toggle / 0.1 Hz | Precision `0.01 Hz` shutter hook (`0x04033766`) in Creative Video S/M mode to eliminate LED/screen flicker. |

### 3. Exposure (`曝光`)
| Menu Item | Type | Description |
|---|---|---|
| **Exposure comp. in M** | Toggle | Enables native exposure compensation dial in `M` mode (ideal with Auto ISO). |
| **高光保护 (ETTR Highlight Protect)** ★ | Choice | **GX9 Exclusive**: Reads Venus 128-bin hardware histogram (`0x7C056800`) and dynamically biases AE (`-0.7 / -1.0 / -1.3 EV`) to preserve highlights. |
| **数字 ND (Digital ND)** ★ | Choice | **GX9 Exclusive (NEW in V1.0.1)**: `Off / ND2 / ND4 / ND6 / ND8` (`2 / 4 / 6 / 8` merged frames via Venus `M5` hardware compositor in `A` mode single JPEG or `SCN 17`; captures `N + 1` frames skipping Frame 1 settling shake, dims Live View via AVIO gamma, holds iris `1/1`, and mutes trailing electronic shutter clicks — see [DIGITAL_ND.md](DIGITAL_ND.md)). |
| **ND 对齐 (ND alignment)** ★ | Choice | **GX9 Exclusive (NEW in V1.0.1)**: `Handheld / Tripod / Background` — 12-zone 2D + medoid handheld registration (`X ±129 px, Y ±97 px` at `4:3 L`), zero-shift tripod stacking, or `4:3 L` foreground-water separation & read-only `1.6875 MHz` gyro/O.I.S. stationary-mount protection (`12-35mm F2.8`). |
| **内闪单次预闪 (Built-in 1-Preflash)** ★ | Toggle | **GX9 Exclusive (NEW in V1.0.2D, `Exposure & Shutter`, default `ON`)**: Suppresses stock GX9 V1.5's redundant 2nd built-in xenon TTL pre-flash (`0x0424F3FC` / `0x0424F64C`) while keeping native TTL accuracy, slow-sync, and red-eye logic intact — reducing built-in TTL to 1 metering pre-flash + 1 main flash to prevent portrait subject eye-blinks. |
| **闪光曝光锁 (Flash Exp. Lock / FEL)** ★ | Choice | **GX9 Exclusive (NEW in V1.0.2D, `Exposure & Shutter`, default `Manual Key`)**: `OFF / Manual Key / Auto 1st Shot` — 0-pre-flash locked firing across both built-in xenon IGBT (`0x0424DF9C` + Core-0 `S2` snapshot penetration) and external M43 TTL hotshoe speedlights (`0x55 0x09` `1/8 EV` wire byte `0x0634F803`); coexists cleanly with `AF/AE LOCK` (short-press FEL vs. long-press 4-tab Floating Card), tracks native Flash Adjust `±EV` live, survives capacitor recharge, auto-unlocks on charged-capacitor pop-down, and renders `● FEL -- / 1/xx` beneath top-bar `⚡` (paired with `WFGD v1.0.7` Playback-safe zero-reload persistence). |
| **Auto-ISO min / max / min shutter** | Submenu | Custom Auto-ISO floor, ceiling, and minimum shutter speed limits. |
| **Exposure offset (Multi / Centre / Spot)** | Submenu | Per-metering-mode `±1 EV` calibration offset via AE packer hook (`0x04225C1E`). |

### 4. Overlays (`辅助显示`)
| Menu Item | Type | Description |
|---|---|---|
| **Frame guide** | Choice | Cinema & social aspect frame lines (`2.39:1`, `2:1`, `1.85:1`, `16:9`, `4:3`, `1:1`, `4:5`, `9:16`, plus GX9-added **`3:4`**). |
| **Outside the frame** | Choice | Darkens cropped-out area (`Off / 20% / 40% / 60% / 80% / Black`). |
| **Safe area** | Choice | Broadcast `90%` action / `80%` title safe-area box. |
| **构图辅助线 (Composition Guides)** ★ | Choice | **GX9 Exclusive**: Diagonal, Cross-Diagonal, and 4-way Golden Ratio curves (`TL / TR / BR / BL`). |
| **静音快门闪框 (Silent Shutter Flash)** ★ | Choice | **GX9 Exclusive**: ~80 ms 3-pixel edge flash (`White / Yellow / Red`) on shutter trigger. |
| **电池电量显示 (Battery Readout)** ★ | Choice | **GX9 Exclusive**: Top-right Live View capsule (`Off / Percent (%) / % + Voltage`) calibrated from live battery ADC (`0x7F030014`) with 2S Li-ion curve. |
| **极简水平仪 (Clean level gauge)** ★ | Toggle | **GX9 Exclusive**: Signature-verified `postboot1` halfword patch removing black boxes behind the native level gauge. |
| **直方图半高 (Compact histogram)** ★ | Toggle | **GX9 Exclusive**: Signature-verified `postboot1` halfword patch shrinking the native live histogram to half height. |
| **实时波形图 (Live Waveform)** ★ | Toggle | **GX9 Exclusive (NEW in V1.0.2C, `Viewfinder & Display`)**: Zero-frame-drop `144×80` IRE luminance waveform sampled from Venus Engine's `48×36` spatial metering grid (`0x05EC5F78`) + live Display Pipe curve / NOVA 3D LUT / Digital ND dimming; independent of Stock Histogram ON/OFF, `60+ fps` touch-draggable with Amber-Yellow selection border & `[DISP.]`/double-tap reset, automatic Rear LCD `(658, 314)` ↔ Rangefinder LVF `(954, 524)` mapping with High-DDR save-under (`0x1B6A0000`), EVF Touchpad-AF pass-through, and `650 ms` pre-EVF nose/cheek rollback. |

### 5. Interface (`界面`)
| Menu Item | Type | Description |
|---|---|---|
| **Language** | Choice | Simplified to **`简体中文` / `English`** (keeps CJK glyph store resident in both modes so all 27 GX9-exclusive labels never render `?`). |
| **Accent colour** | Choice | `Lumix yellow / Leica red / Teal / Mono`. |
| **Open NOVA with** | Choice | `Hold MENU / Hold DISP. / Hold Fn1` (short press keeps normal camera function). |
| **Status chip in live view** | Toggle | Shows compact active look / LUT chip at top center in Live View. |
| **Touch control** | Toggle | Enables/disables NOVA menu taps while keeping touch events isolated from stock UI when NOVA is open. |
| **防误触锁屏 (Screen & Key Lock)** ★ | Toggle | **GX9 Exclusive**: Locks touch, dials, and non-shutter buttons after closing NOVA; long-press menu key to unlock. |
| **Night mode** | Submenu | Red-channel AVIO display matrix (`0x05EC3E34` / `0x7C05646C`) separately configurable for LCD and EVF. |
| **Red frame while recording** | Toggle | Draws a 4-pixel red recording border around the Live View frame while recording. |

### 6. Tools (`工具`)
| Menu Item | Type | Description |
|---|---|---|
| **USB 工程模式 (USB Service Mode)** ★ | Action | **GX9 Exclusive (NEW in V1.0.2)**: Arm `04DA:2370` engineering USB while unplugged and plug in Live View; toggle off while connected for cable-attached safe return to stock `04DA:2372` PC Mass Storage (9-gate guard + SD write isolation, resets on reboot — see [STEADY_AND_USB_SERVICE.md](STEADY_AND_USB_SERVICE.md)). |
| **半按手抖提示 (Half-Press Shake HUD)** ★ | Choice | **GX9 Exclusive (NEW in V1.0.2)**: `Standard / Relaxed / Sensitive / Off` *(default `Standard`)* — 100% read-only focal-normalized 3-axis gyro two-stage right-angled HUD in the `4:3` left pillarbox (lower White / upper Yellow-Red, persisted to `A:\GX9EXT.CFG`). |
| **波谷快门 (Gyro Valley Shutter)** ★ | Choice | **GX9 Exclusive (NEW in V1.0.2)**: `Smart Slow-SS / Always 300ms / Short 120ms / Off` *(default `Smart Slow-SS`)* — blanks `48 ms / 80 ms` finger-press shock and releases on the breathing-shake velocity valley with Lumix Focus-Lock Green HUD cap coupling. |
| **NOVA settings** | Info | Auto-save status for `A:\NOVA.CFG` (safely written 2 s after closing menu). |
| **开机默认状态 (Boot Default Mode)** ★ | Choice | **GX9 Exclusive**: `Auto restore last` vs. `Fixed boot default`. |
| **保存当前为开机默认 / 恢复开机默认** ★ | Action | **GX9 Exclusive**: Saves or restores a full shooting & colour snapshot to `A:\GX9BOOT.BIN`. |
| **Reset NOVA settings** | Action | Resets all settings to defaults and removes `NOVA.CFG`. |

### 7. About (`关于`)
| Menu Item | Value | Description |
|---|---|---|
| **NOVA** | `Ver.1.0.2D` (`GX9 V1.0.2`) | RAM-only SD card payload; battery pull clears RAM completely. |
| **Firmware** | `DC-GX9 V1.5` | Target Panasonic firmware version. |
| **Shutter count** | Live integer | Reads GX9's real hardware shutter counter from EEPROM (`0x03EB5A04`). |
| **电池电量 (Battery)** ★ | Live `% + V` | Real-time battery percentage & 2-decimal voltage (`0x7F030014`, also shown in NOVA top bar). |

*(Items marked ★ are GX9-exclusive additions not present in upstream GX80 NOVA.)*

---

## Part 2: Complete List of Removed, Simplified & Renamed Upstream Features

To ensure 100% reliability on real DC-GX9 V1.5 hardware and eliminate every non-functional stub or GX80-specific memory address, the following upstream GX80 NOVA items were intentionally removed or revised:

### Removed Completely (13 Items + 1 Empty Tab)
1. **Hidden quality (`Video` — FHD 100M/200M ALL-I)**: Removed because the GX9's FHD H.264 encoder is hardware-limited to Level 4.2 (62.5 Mbps ceiling), causing dropped frames at 100M/200M. Native 4K 100M and Open Gate 4:3 30p offer much higher quality.
2. **USB webcam & Webcam camera HUD (`Tools`)**: Removed because the GX9 cannot power/charge over USB while turned on, and the GX80 UVC streaming module is not ported.
3. **Lumix S9 Menu Style & S9 sub-options (`-DNOVA_NO_S9`)**: Removed because S9 menu tables rely on GX80 private UI structures; disabling it saves ~131 KB of RAM and avoids crashes.
4. **Ultraviolet (`Video`)**: GX80-only Open Gate UV workaround; unused stub on GX9 (`og_uv_changed()`).
5. **Audio header & Auto level control off (`Video`)**: Wrote to GX80 microphone RAM address `0x1d6fd78` (no-op on GX9).
6. **Camera menu theme (`Interface`)**: Relied on GX80-only palette packs (`p_theme()` stub).
7. **NOVA Fn (`Interface`)**: Relied on GX80 Fn RAM `0x01f6028f`; its useful lock feature is replaced by GX9's native **Screen & Key Lock**.
8. **Focus tab / AF point scope (`Focus`)**: Entire tab was removed because it depended on unported `NOVA Fn`, and the GX9 natively includes full MF Assist & Fn AF magnification.
9. **Grain type (`Looks`)**: Removed because GX9 uses Venus Engine's native hardware grain stage directly.
10. **Look colour (`Looks`)**: Unwired stub on GX9.
11. **Start-up indicator (`Interface`)**: Targeted GX80 top LED function `0x243c2e`.
12. **Save / restore camera settings (`Tools` / `G9P_TOOLS_ITEMS`)**: `g9cs_restore()` is unimplemented on GX9; replaced by GX9's working **Boot Default Snapshot** (`A:\GX9BOOT.BIN`).
13. **L.Monochrome D in Photo Style (`Looks`)**: Removed from the menu because the DC-GX9 natively ships authentic Panasonic `L.Monochrome D` in its stock Photo Style menu. *(The internal `cfg.lmonod` field is preserved so NOVA's "Leica Mono" preset recipe continues to work.)*

### Simplified or Renamed (5 Items)
1. **Apply instantly (`Looks` / `cfg.live`)**: Removed from the menu and **forced ON unconditionally** in `feat_defaults()`, `cfg_parse()`, `feat_apply_engine()`, and `gx9_boot_restore_default()`. On GX9, stock `pstyle_install_curve()` is a stub, so leaving `cfg.live = 0` previously caused `Tone tuner` to do nothing until the user manually enabled `Apply instantly`.
2. **Cinelike D / V in Photo Style (`Looks`)** → Renamed to **`Cinelike D 平坦曲线`** (`Cinelike D Flat Curve`), moved under `Looks`, and switched from `native_changed` to `look_changed` so it honestly reflects applying the Cinelike D curve in NOVA (with an embedded 7-size RLE glyph for `坦` `U+5766` inside `GX9LDR.BIN` so it never displays `?`).
3. **4K 24p (`Video`)**: Simplified from 4 redundant options (`Off / 24.00p crop / 23.98p full width / 24.00p full width`) to **`Off` / `True 24.00p`** (`关闭 / 真 24.00p`), matching the two distinct behaviors actually implemented on GX9.
4. **Language (`Interface`)**: Simplified from 20 entries (where 18 required an absent `NOVALANG.BIN`) to **`简体中文` / `English`**, while keeping the Chinese glyph store resident in RAM so switching to English never turns GX9 Chinese labels into `????`.
5. **About → Firmware & Version (`About`)**: Replaced hardcoded GX80 strings (`"1.2 + loader v6"` / `"slim 1"`) with **`"DC-GX9 V1.5"`** and **`"Ver.1.0.2D"`** (`"GX9 V1.0.2"` in classic card UI).
