# gx9-nova (DC-GX9 V1.5) Feature Roadmap

**English** | [简体中文](zh/ROADMAP.md)

This roadmap tracks GX9-specific feature development from both **enthusiast** (straight-out-of-camera look & ease of use) and **pro** (exposure control, reliability, efficiency) perspectives.

Legend: `✅ Implemented` | `🟡 In Progress` | `⬜ Planned` | `⏸️ Deferred (High Risk / Low ROI)`

---

## Baseline GX9 Core Imaging & Video Capabilities (Complete)

- ✅ **Open Gate 4:3 30p** (`3328×2496` 29.97p/25p 100 Mbps MP4 + AAC via 9-site native Mode-4 pipeline)
- ✅ **SD Card Real-Time `.cube` 3D LUTs** (`A:\LUTS\*.CUB` / `A:\LUTnn.GX3` → Venus 9×9×9 hardware LUT)
- ✅ **V-Log L + V-Log View Assist** (V-709 preview on Live View while recording pure V-Log L)
- ✅ **Organic IQ** (proportional 8-band sharpening & NR suppression: `50% / 20% / 0%`)
- ✅ **Hardware Split Toning** (6-colour independent Highlight/Shadow tinting baked into hardware 3D LUT)
- ✅ **Super-Fine JPEG Quality Unlock** (`95%` / `98%` near-lossless hardware Q-table scaling)
- ✅ **Hardware Film Grain** (Venus Rough Monochrome stage for Live View + 20 MP JPEG stills)
- ✅ **Core Video, Exposure & UI**: Remove 29:59 limit, 4K bitrate unlock (`125/150/200M`), True `4K 24.00p`, `0.01 Hz` Synchro Scan, `Cinelike D Flat Curve`, always-live Tone Tuner, M-mode EC, Auto-ISO limits & min shutter, Red Night Mode, native touch interception, bilingual CN/EN UI, Android USB-OTG Loader App, and GX9 QEMU Virtual Camera Emulator

---

## Tier 1: Low-Risk Native Extensions (Complete)

| # | Feature | Status | Notes |
|---|---|---|---|
| 1 | **One-Tap Film Recipes (6 Presets + 2 Custom)** | ✅ Done | `Looks → 胶片配方`; persists to `A:\GX9RCP.BIN` |
| 2 | **Advanced Composition Guides (`3:4`, Diagonals, 4-Way Golden Ratio)** | ✅ Done | `Overlays → Frame guide / 构图辅助线` |
| 3 | **ISO-Adaptive Grain Attenuation** | ✅ Done | `Looks → 高感颗粒减弱`; reads live ISO (`0x06138210`) |
| 4 | **Silent Shutter Edge Flash** | ✅ Done | `Overlays → 静音快门闪框`; ~80 ms 3px AVIO perimeter flash |
| 5 | **Before/After Original Comparison** | ✅ Done | `Looks → 原图对比`; hold `DISP.`/`Fn1` (`>=0.28s`), short press preserved |
| 6 | **Minimalist HUD Parameter Bar** | ⚪ Removed | Removed after real-HW feedback to keep stock `DISP.` clean & save 58 KB RAM |
| 7 | **Tripod / Timelapse Screen & Key Lock** | ✅ Done | `Interface → 防误触锁屏`; long-press menu key to unlock |
| 8 | **Custom Boot Default Snapshot** | ✅ Done | `Tools → 开机默认状态`; persists to `A:\GX9BOOT.BIN` |

---

## Tier 2: Medium Complexity (Targeted Firmware Hooks)

| # | Feature | Status | Notes |
|---|---|---|---|
| 1 | **Exact Battery Percentage + Live Voltage** | ✅ Done | 10-bit ADC (`0x7F030014`, calibrated 10.8V 1:3.6 divider) + 4-sample EMA + 8-point 2S Li-ion curve: shown in NOVA top bar, `Overlays → Battery readout`, and `About → Battery` |
| 2 | **Retro Film Date Imprint (Glowing Orange-Red)** | ⚪ Removed | Removed to keep stock still-capture ISP→JPEG pipeline completely untouched |
| 3 | **Manual Vintage Lens IBIS Focal Length Quick Presets** | ⬜ Planned | Locate GX9 5-axis IBIS manual focal-length RAM/EEPROM variable |
| 5 | **One-Tap Live AWB Lock** | ✅ Done | `Looks → Lock AWB`; latches live 4-ch WB gains `[B, Gb, Gr, R]` inside `gx9_ip_push_hook` prior to `feat_ip_edit` (stacks cleanly with film WB shift) |
| 6 | **Highlight-Weighted Metering (ETTR)** | ✅ Done | Reads Venus 128-bin HW histogram (`0x7C056800`) → `gx9_ae_pack_hook` (`0x04225C1E`) |
| 7 | **B&W Optical Colour Filters (Yellow / Orange / Red / Green)** | ✅ Done | `Looks → B&W colour filter`; hardware-accelerated inside Venus 9×9×9 3D LUT via YCbCr→RGB filter weights + film S-curve (Live View, JPEG & video) |
| 8 | **Live-View Smoked-Glass Quick Film/LUT Floating Card** | ✅ Done | Hold `AF/AE LOCK` (`G` in QEMU) for tear-free double-buffered card (`DISP.`/`Fn1`/touch tab switch, strict 3-way mutual exclusion, dials/touch slider) |
| 9 | **Minimal Native Level Gauge & Compact Half-Height Histogram** | ✅ Done | `Overlays → Clean level gauge / Compact histogram`; FNV-1a verified `postboot1` halfword patches, 100% reversible |
| 10 | **MP4 FHD 60p/50p Bitrate Unlock (`42M`)** | ✅ Done | `Video → FHD 60p bitrate`; patches `0x043601E8` / `0x0436025C` to smooth 42 Mbps (`cls=1`, H.264 Level 4.2) |
| 11 | **In-Camera Hardware Digital ND (`ND2 / ND4 / ND6 / ND8`)** | ✅ Done (V1.0.1) | `Exposure → Digital ND / ND alignment`; Venus `M5` linear hardware accumulator (`N+1` capture skipping Frame 1 $\to$ `2/4/6/8` merge), AVIO gamma dimming, `1/1` iris hold, single shutter click, 8-petal HUD, `2:1` anisotropic 12-zone + 2D medoid alignment, and `1.6875 MHz` gyro/O.I.S. foreground-motion veto — see [DIGITAL_ND.md](DIGITAL_ND.md) |
| 12 | **Half-Press Shake HUD & Gyro Valley Shutter** | ✅ Done (V1.0.2) | `Tools → Half-press shake HUD / Gyro valley shutter`; 100% read-only `0x05FA2E60` focal-normalized two-stage left-pillarbox HUD + Task `0x08` single-site `S2` soft-gating (press-shock blank, velocity-valley release, green cap coupling, dual-clock timeout & zero phantom shots) — see [STEADY_AND_USB_SERVICE.md](STEADY_AND_USB_SERVICE.md) |
| 13 | **Live-View USB Service Mode & RTOS Touch-Pool Fix** | ✅ Done (V1.0.2) | `Tools → USB service mode`; one-click temporary Live-View `04DA:2370` + cable-attached safe return to stock `04DA:2372` (9-gate guard + SD isolation); permanently fixes `EVM Pool 0x44` (33-block) NOVA menu touch freeze |
| 14 | **Touch-Draggable Live Luminance Waveform (Rear LCD & Rangefinder LVF)** | ✅ Done (V1.0.2C) | `Viewfinder & Display → Live Waveform`; zero-frame-drop `144×80` IRE waveform driven by Venus `48×36` spatial metering grid (`0x05EC5F78`) + live Display Pipe curve / NOVA 3D LUT, independent of Stock Histogram ON/OFF, `60+ fps` touch-drag & `[DISP.]`/double-tap reset, automatic LCD `(658, 314)` ↔ LVF `(954, 524)` mapping with High-DDR save-under (`0x1B6A0000`), EVF Touchpad-AF pass-through & `650 ms` cheek-swipe rollback — see [NATIVE_MENU_1.0.2A.md](NATIVE_MENU_1.0.2A.md) |
| 15 | **Flash Enhancement Suite (Built-in Single Pre-Flash & Universal FEL Lock) + `WFGD v1.0.7` Playback-Safe Persistence** | ✅ Done (V1.0.2D) | `Exposure & Shutter → Built-in 1-Preflash / Flash Exp. Lock`; suppresses stock built-in redundant 2nd TTL pre-flash to prevent subject eye-blinks; 0-preflash locked firing across both built-in xenon IGBT (`0x0424DF9C` + `S2` snapshot penetration) and M43 TTL hotshoe speedlights (`0x55 0x09` `1/8 EV` wire byte), zero-conflict `AF/AE LOCK` short-press FEL vs. long-press 4-tab Floating Card, live Flash Adjust `±EV` tracking, recharge survival, charged-capacitor pop-down auto-unlock & top-center `● FEL -- / 1/xx` capsule HUD; upgrades `WFGD v1.0.7` (`0x7001/24/7C/A0` Wi-Fi whitelist) for 0-delay 3D LUT / Waveform & FEL persistence across `[▶]` Playback — see [NATIVE_MENU_1.0.2A.md](NATIVE_MENU_1.0.2A.md) |

---

## Tier 3: Deferred (High Complexity / Low ROI on GX9)

| # | Feature | Status | Reason |
|---|---|---|---|
| 1 | **GR-Style Snap Focus** | ⏸️ Deferred | Requires full M43 focus-motor step calibration across inconsistent third-party lenses |
| 2 | **Full-Resolution Pixel-Overlay Live False Color** | ⏸️ Deferred | Per-pixel CPU scan of full Live View YUV frames risks frame drops (zero-frame-drop `48×36` hardware spatial-grid **Live Luminance Waveform** is implemented in `V1.0.2C`) |
| 3 | **Anamorphic De-Squeeze** | ⏸️ Deferred | Requires taking over AVIO hardware scaler registers (conflicts with MF zoom & Playback) |
| 4 | **Extended ±3 EV AEB / Focus Bracketing** | ⏸️ Deferred | Requires deep burst/shutter state machine hijacking with many edge cases |
