# gx9-nova (NOVA for DC-GX9 V1.5)

**English** | [简体中文](README_CN.md)

## What's New / Changelog (Newest First)

> ### ⚠️ Important Correction & Sincere Apology: Retiring the "Open Gate" Name
> We owe all GX9 NOVA users a **sincere apology**: in earlier versions and documentation, we followed an informal community label and referred to the `3328×2496` (4:3 30p) video mode as **"Open Gate"**. That naming was **inaccurate and misleading** — modern cameras use "Open Gate" to mean a `1.00×` full-sensor uncropped readout.
>
> Auditing GX9's IMX272 sensor readout table inside `program.bin` (`0x047FF53C..0x047FF5DC`) confirms that `5184×3888` (`1.00×`) 24p/30p video is physically impossible on GX9 hardware (full-sensor readout caps at ~`9–10 fps`, Venus ISP 30fps front-end caps at `≤ 9.59 MP/frame`, and Gaia H.264 Level 5.1 caps at ~`8.3 MP/frame`). What `3328×2496` actually unlocks is Panasonic's native **Mode-4 4:3 1:1 center-crop video pipeline (`~1.56×` horizontal crop vs full sensor, while delivering `+15.6%` more vertical FOV than stock 16:9 4K)**. Starting in **`v1.0.6A`**, we have retired "Open Gate" everywhere and renamed it honestly to **`4:3 4K Video`** (`4:3 4K 录像`). We sincerely apologize for the confusion caused earlier.

### `v1.0.6A` (2027-01-01 · Latest · Hardware 60fps Anamorphic Desqueeze, True 4:3 4K Preview Fix, Live Body Temp HUD & Recording HUD Persistence)
- **Download**: **[GitHub Release `v1.0.6A`](https://github.com/qfpr/gx9-nova/releases/tag/v1.0.6A)** · **Changelog (`v1.0.6A`)**: **[docs/zh/CHANGELOG_v1.0.6A.md](docs/zh/CHANGELOG_v1.0.6A.md)** · **Snap Focus Guide**: **[docs/SNAP_FOCUS_GUIDE.md](docs/SNAP_FOCUS_GUIDE.md)** | **[简体中文手册](docs/zh/SNAP_FOCUS_GUIDE.md)**
- **New Feature (#29 GX9 Exclusive) — Real-Time 60fps Hardware Anamorphic Desqueeze (`MENU → ✨ → Video & Bitrate → Anamorphic desqueeze`: `OFF / 1.33x / 1.5x / 1.6x / 1.8x / 2.0x`)**:
  - Hooks all 4 callers of `aspect_to_WH_ext` (`0x040300AE`) via `WFGD v1.0.7`-registered `gx9_hook_bl()` + conditional bypass at `0x040A6E6E`, computing exact integer fractions + GCD (`0` VFP/NEON) for 60fps hardware desqueeze with zero CPU cost and untouched recording resolution; automatically bypassed in Playback `[▶]` and persisted in `A:\GX9NM.CFG`.
- **True 4:3 Recording Preview Fix & Honest Renaming (`4:3 4K Video`)**:
  - Fixes the stock 16:9 stretch bug when pressing Record in **`4:3 4K Video`** (`3328×2496` 30p), keeping true 4:3 preview (or desqueezed widescreen when combined with Anamorphic Desqueeze) while preserving 16:9 still-photo Live View.
- **New Feature (#30 GX9 Exclusive) — Live Body Temperature HUD & Larger Top-Right Fonts (`MENU → ✨ → Viewfinder & Display → Body temperature`)**:
  - Reads the hardware-calibrated internal NTC sensor (`0x03EA9222`) into an independent High-DDR Save-Under slot (`0x1B7A4000`) left of the top-right battery icon in **`20 px` bold (`F_MDB`, matching stock `AFS`)** with native anti-aliased `°` (amber `≥ 48°C`, red `≥ 58°C`); upgrades battery percentage/voltage beneath the battery icon from `13 px` to **`16 px` (`F_SM`)**.
- **HUD Persistence During Video Recording + Instant `100 ms` Settle + `100%` Bilingual i18n**:
  - Real-hardware USB telemetry identified `postboot1` movie-recording flag `gs[0x531] == 1` (`0x07FD41D1`) as the cause of HUD badges vanishing during recording; LUT badge, body temperature, battery %, and waveform now stay visible throughout recording (while still hiding cleanly on Clean `DISP.`, Menus, and Playback).
  - Reduced HUD settle delay from `250 ms` to `100 ms` with immediate redraw on boot/menu exit, and completed **278/278** English translations with a build-time `[i18n Safety Gate]`.
- **Upgrading from `v1.0.2D / v1.0.3A / v1.0.4A / v1.0.5A`**: Overwrite **`GX9LDR.BIN`** (`859,112` bytes, `sha256: dd459ed23e191fe3d36cde1c3f8e882415892e2f0425fe73e86711d31f396e10`) on your SD card root (keep `NOVAZH.BIN` and `NOVALUTS.BIN`), **remove the battery for 5–10 seconds while `OFF`**, and verify **`Ver.1.0.6A`** under `MENU → ✨ → Operation & System → Version & Body Info`.

<details>
<summary><strong><code>v1.0.5A</code> (2027-01-01 · Ricoh GR-Style Snap Focus, Smart <code>[PEAK]</code> Anti-Overlap, Cold-Boot Speedups, 60fps Floating Card & Bitrate Pipeline Edition)</strong></summary>

- **Download**: **[GitHub Release `v1.0.5A`](https://github.com/qfpr/gx9-nova/releases/tag/v1.0.5A)** · **Snap Focus Deep-Dive Guide**: **[docs/SNAP_FOCUS_GUIDE.md](docs/SNAP_FOCUS_GUIDE.md)** | **[简体中文手册](docs/zh/SNAP_FOCUS_GUIDE.md)** · **Full Changelog (`v1.0.2D → v1.0.5A`)**: **[docs/zh/CHANGELOG_v1.0.5A.md](docs/zh/CHANGELOG_v1.0.5A.md)**
- **New Feature (#28 GX9 Exclusive) — Ricoh GR-Style Snap Focus (`MENU → ✨ → Exposure & Shutter → Snap Focus`: `OFF / Hyperfocal / 1.0m / 1.5m / 2.0m / 2.5m / 5.0m / Infinity`)**:
  - **Zero-New-Hook Virtual `MF` Release**: Overrides the focus-lever ADC channel (`buf+0x2A`) to factory EEPROM `MF_cal` (`0x03F191B8 = 0x0200`) inside the existing key hook so shutter release fires with **zero autofocus hunting or lag**, staying rock-solid in `MF` across Playback `[▶]` and menu transitions.
  - **Authentic Closed-Loop M43 Motor Lock**: Drives electronic M43 lenses via Panasonic's native `MF` protocol (`0x0B` unlock → `0x1F` fast absolute step supporting both `0x03` and `0x23` M43 wire opcodes → closed-loop refinement against factory distance telemetry `0x0621A2BE * 5 mm` to `±3%` / `1` pulse → `0x0B` relock), auto re-seeking on zoom, aperture change (`Hyperfocal`, `150 ms` debounce), or lens re-mount.
  - **Live Aperture-Tracked DOF Readout (`10 ms` Instant Refresh, `0` VFP)**: Reads live `GX9_AV_CUR` (`0x061381FA`) and renders a native stock-style **`[SNAP]`** badge + distance & live DOF range (e.g. `2.5m 1.7-4.8m`, `H1.6m 0.8-INF`) in 100% pure integer math, persisted backward-compatibly in `A:\GX9NM.CFG` (auto-restore + fixed boot default + factory reset).
- **Smart Focus Peaking `[PEAK] L/H` Anti-Overlap (`LCD 864×480` & `EVF 1280×720`)**:
  - Cleanly erases redundant stock `[PEAK] L/H` pixels beneath `STD.` while Snap Focus is active (preserving Electronic Shutter `[E]` and all other stock icons); when Snap Focus is `OFF` and you physically flip the top lever to `MF` with a LUT/Film active, **losslessly relocates stock `[PEAK] L/H` directly beneath the LUT/Film name (`y = 99`)** and restores 100% stock pixels byte-for-byte when turned off.
- **Included `v1.0.3A` & `v1.0.4A` Upgrades**:
  - **4 Cold-Boot Speedups + Unified SD Safe-Window Gate**: Strips `.bss` zero tail (`GX9LDR.BIN` slimmed `-38%` vs `v1.0.2D` to **`855,328` B**, `0` VFP/NEON), defers `1.48 MB` `NOVAZH.BIN` load to idle Live View / on-demand, adds `< 1 ms` binary `.cube` cold-boot cache (`A:\GX9CUBC.BIN`), and gates all background SD I/O via `gx9_sd_bg_safe_now()`.
  - **`60fps` Non-Destructive Floating Card & Unified Dual-Dial Control**: Direct front-buffer Plane-6 push + 2-slot Save-Under (`0x1B6C0000`) + 1-pass High-DDR render (`0x0AC80000`), unified **Rear Dial = select, Front Dial = strength (`±5%`) / param** across all 4 tabs, plus rapid-scroll debounce.
  - **Authentic Stock-Style Live-View OSD Badges & 5-Point FEL Accuracy Fixes**: Replaces dark capsule pills with native `[LUT]`, `[Film]`, `[FEL]`, `[SNAP]`, `[NDx]` plates + `1px` black-outlined text; FEL now tracks live `Av`, `Sv`, Flash Comp, and Auto-ISO boost (`0x05F7DCD4`) with full 2-preflash calibration on `FEL --` and red clip warning.
  - **4K `125M` & MP4 FHD `42M/50M` Runtime Video Bitrate Pipeline + Venus 3D LUT Rescue**: 5 runtime `gx9_hook_bl()` encoder hooks (zero ROM table writes), MP4 FHD `42M/50M` across `60p/50p/30p/25p/24p`, universal built-in/hotshoe TTL Fast Shutter (`OFF / Safe 1-Preflash / Smart Fast`), Venus 3D LUT SRAM deadlock fix, and authentic 32-bit shutter count (`0x03EBF004`).
- **Upgrading from `v1.0.2D / v1.0.3A / v1.0.4A`**: Overwrite **`GX9LDR.BIN`** (`855,328` bytes, `sha256: f66cdc32d78e921e48cad3ec1563fce2fd51475446d999f84376e6b351e03d90`) on your SD card root (keep `NOVAZH.BIN` and `NOVALUTS.BIN`), **remove the battery for 5–10 seconds while `OFF`** to clear previous DRAM self-refresh memory, and verify **`Ver.1.0.5A`** under `MENU → ✨ → Operation & System → Version & Body Info`.
</details>

<details>
<summary><strong><code>v1.0.2D</code> (2026-12-30 · Native Stock-Menu Fusion + Flash Enhancement Suite & Zero-Reload Playback Edition)</strong></summary>

- **Download**: **[GitHub Release `v1.0.2D`](https://github.com/qfpr/gx9-nova/releases/tag/v1.0.2D)** · **Full Deep-Dive Guide (22 Simulator Screenshots + Flash Suite + Live Waveform + Byte-Level Slimming)**: **[docs/NATIVE_MENU_1.0.2A.md](docs/NATIVE_MENU_1.0.2A.md)**
- **New Feature (#26 GX9 Exclusive) — Built-in Single Pre-Flash (`MENU → ✨ → Exposure & Shutter → Built-in 1-Preflash`: `OFF / ON`, default `ON`)**:
  - Eliminates stock GX9 V1.5's redundant 2nd built-in xenon TTL pre-flash (`0x0424F3FC` / `0x0424F64C`, where stock fires up to 3 total pulses separated by ~8 CMOS frames `~133 ms`, frequently causing portrait subjects to blink mid-exposure): suppresses the redundant extra pre-flash while preserving 100% of native TTL metering accuracy, slow-sync, and red-eye logic (**1 metering pre-flash + 1 main flash**, or **0 pre-flashes + 1 main flash** once locked with FEL below).
- **New Feature (#27 GX9 Exclusive) — Universal Flash Exposure Lock (`MENU → ✨ → Exposure & Shutter → Flash Exp. Lock`: `OFF / Manual Key / Auto 1st Shot`, default `Manual Key`)**:
  - **Native Dual-Channel Support (Built-in Pop-Up Xenon + M43 TTL Hotshoe Speedlights)**: For the built-in flash, captures Shot #1's solved TTL Guide Number (`0x05F7DCD2`) into exact `Q8.8 EV` and routes Panasonic's Master `S2` Dispatcher (`0x04250CD8`) into the **0-pre-flash firing path (`0x0424EF94 → 0x0424F070`)**, penetrating Core-0's `S2`-latched `menu_cfg` copy (`[s2_pkt + 0x328][0xBF]`) and scaling the hardware IGBT duration LUT (`0x0424DF9C`); for external M43 TTL hotshoe speedlights (Panasonic / Olympus / Godox `0x55 0x09` protocol), bypasses the 2-stage hotshoe pre-flash (`0x0424D9CE`) and writes the locked `1/8 EV` power directly to the native M43 TTL main-flash wire byte (`0x0634F803 = (code << 1) | 1`) for instant, blink-free, recompose-proof flash shots.
  - **Zero-Conflict `AF/AE LOCK` Coexistence**: When flash is closed/off, short-pressing `AF/AE LOCK` passes 100% through to native AF/AE Lock; when flash is open & ready in TTL mode, **short-press (`< 0.40 s`)** pre-arms cyan **`● FEL --`** (auto-promoting after Shot #1) or locks the latest TTL solve as amber **`● FEL 1/16`** directly beneath the top-bar `⚡` flash icon (short-press again to unlock), while **long-press (`≥ 0.40 s`)** still opens the 4-tab Smoked-Glass Floating Card without unlocking FEL; **`Auto 1st Shot`** auto-arms on flash open and locks automatically after Shot #1.
  - **Live Flash Adjust (`±EV`) Tracking & Hardware Safety Gates**: Adjusting stock Flash Adjust (`±1/3 EV` to `±3 EV`) scales locked output and HUD readout (`● FEL 1/16+0.3` → `● FEL 1/8`) live; survives capacitor recharge windows (`0` false unlocks), auto-unlocks within `~200 ms` on physical pop-down (even while the 300V capacitor remains charged `0x83`) or hotshoe power-off, and pauses/hides automatically in Electronic Shutter `[E]` / Silent Mode.
- **`WFGD v1.0.7` — Playback-Safe Zero-Reload 3D LUT & FEL Persistence**:
  - Resolves the dual-core `REC ↔ PLAY` `20–80 ms` transition race (`top_state == 2`) that previously triggered a ~1.5 s post-playback reload of 3D LUTs and Live Waveform: `WFGD v1.0.7` whitelists genuine Wi-Fi screens (`0x7001 / 0x7024 / 0x707C / 0x70A0`) so Photo Playback `[▶]` causes **`0` unloads, `0 ms` instant 3D LUT & Waveform return, and 100% FEL lock retention**, while genuine Wi-Fi, BLE `Remote Wakeup` / sleep (`top_state` `{7, 8, 9}`), and soft power-off still restore all hooks (including all 10 flash callsites) byte-for-byte in `< 150 ms`.
- **Upgrading from `v1.0.1 / v1.0.2 / v1.0.2A / v1.0.2C`**: Overwrite **`GX9LDR.BIN`** (`1,377,620` bytes, `sha256: 14bb323e4335773b6233c2065bbb8df5b1fe615921249c15e1785b0907204b85`) on your SD card root (keep `NOVAZH.BIN` and `NOVALUTS.BIN`), **remove the battery for 5–10 seconds while `OFF`** to clear previous DRAM self-refresh state (V2 permanent SD base users then simply power ON with no PC/phone needed), and verify **`NOVA Firmware [Ver.1.0.2D]`** under `MENU → ✨ → Operation & System → Version & Body Info`.
</details>

<details>
<summary><strong><code>v1.0.2C</code> (2026-12-29 · Live Waveform Edition) — Touch-Draggable Live Luminance Waveform (LCD & Rangefinder LVF) + Left-Rail Navigation Fix</strong></summary>

- **Download**: **[GitHub Release `v1.0.2C`](https://github.com/qfpr/gx9-nova/releases/tag/v1.0.2C)** · **Full Deep-Dive Guide**: **[docs/NATIVE_MENU_1.0.2A.md](docs/NATIVE_MENU_1.0.2A.md)**
- **New Feature (#25 GX9 Exclusive) — Touch-Draggable Lumix-Native Live Luminance Waveform (`MENU → ✨ → Viewfinder & Display → Live Waveform`: `OFF / ON`)**:
  - **Zero-Frame-Drop Hardware `48×36` Spatial Grid + Real-Time Grading Tracking**: Read-only sampling of Venus Engine's native `48×36` (`1,728`-zone) spatial metering grid (`0x05EC5F78`, auto-cropped to active `4:3 / 3:2 / 16:9 / 1:1` aspect ratio @ `0x06138470`) — **zero CPU YUV frame scanning, 0% Live-View frame drop** — evaluated live through the Venus Display Pipe 28-segment tone curve (`gx9_ip_push_hook`, `type == 0`), active NOVA Film Look, `Cinelike D / V`, Tone Tuner, 9×9×9 hardware 3D LUT, B&W Optical Filter, and Digital ND preview dimming across **`144` horizontal columns × `80` IRE rows** (`0 / 25 / 50 / 75 / 100%` IRE graticule).
  - **1:1 Stock-Histogram Visual Style & Independent `[DISP.]` Tracking**: Right-angled `158×92 px` semi-transparent smoked-black monitor (`2 px` `RGB(100,100,100)` gray border when idle, Panasonic Amber-Yellow `RGB(255,192,0)` border when touched); **works 100% independently whether Panasonic's stock Histogram is `ON` or `OFF`**, automatically following Shooting OSD `g_disp_mode` (`0x07FD8226`).
  - **`60+ fps` Touch-Drag Repositioning & `[DISP.]` / Double-Tap Snap Reset**: Press and drag anywhere inside the waveform on the rear LCD (`x=24..658, y=48..326`, freeing `EVM Pool 0x44` blocks so Touch-AF never misfires); while the yellow border is lit (`~1.5 s`), press **`[DISP.]`** (or double-tap) to snap back to default lower-right `(658, 314)`, persisted to `A:\GX9NM.CFG` & `A:\GX9BOOT.BIN`.
  - **Dual-Canvas Rear LCD (`864×480`) ↔ Rangefinder LVF (`1280×720`) Auto-Mapping & Cheek/Nose Guard**: Maps `(658, 314)` on LCD automatically to lower-right **`(954, 524)`** inside the `1280×720` rangefinder LVF `4:3` frame with a pixel-exact 2-slot High-DDR save-under compositor (`0x1B6A0000`), releases 100% of rear-LCD touches for **EVF Touchpad AF**, and rolls back accidental nose/cheek swipes within `650 ms` before eye-sensor switchover.
- **Bug Fix — Closed-Loop Left-Rail `◀` + `▲/▼` Root-Tab Handoff**:
  - Proactively exits underlying stock's 2nd-level item list while resting on NOVA's Left Root Rail (`✨`) and verifies stock RAM state (`INLIST @ 0x07FD497C == 0 && STATE @ 0x07FD4976 == 27 && TAB @ 0x07FD4975 == target`) before releasing Plane 6 (`GX9LDR.BIN`: `1,368,660` bytes, `sha256: 1543eca82815329645b7d9da6a63f3bb677b8a3ca046067cc8cc08571df4255a`).
</details>

<details>
<summary><strong><code>v1.0.2A</code> (2026-12-26 · Native Stock-Menu Fusion Edition) — Fused as Panasonic <code>MENU</code> 7th Root Tab <code>✨</code>, <code>~360 KB</code> Slimmer & <code>60 Hz</code> VBlank Smoothness</strong></summary>

- **Download**: **[GitHub Release `v1.0.2A`](https://github.com/qfpr/gx9-nova/releases/tag/v1.0.2A)** · **Full Deep-Dive Guide (18 Simulator Screenshots + Byte-Level Slimming + UX Changelog)**: **[docs/NATIVE_MENU_1.0.2A.md](docs/NATIVE_MENU_1.0.2A.md)**
- **Native Integration into Panasonic's Stock Menu (7th Left-Rail Root Tab `✨`)**:
  - Replaces the standalone card launcher home screen with **direct fusion inside Panasonic's stock `MENU` as the 7th root icon `✨`** below Playback (`▶`) — scrolling onto or tapping `✨` **immediately expands NOVA's 6 second-level categories** in 1:1 native Lumix UI style.
  - **1:1 Pixel-Calibrated Factory Font & Icons**: Self-contained `34 px` anti-aliased CJK+ASCII menu font + bilinear / 4× supersampled icons matching genuine stock GX9 pixel metrics (`46×37 px` rail `✨`, `41–48 × 36–38 px` category icons, `34×33 px` leading `▶` triangles), paired with **`A:\GX9NM.CFG` zero-flash position memory** (plus Hold `MENU` ~0.55 s direct entry and Hold `AF/AE LOCK` ~0.4 s Smoked-Glass Quick Floating Card).
- **Clean, Lightweight & Heavily Slimmed (`~360 KB` Legacy Card UI & Graphic Bloat Stripped)**:
  - Retires the legacy 7-tab card engine `menu.o` (`~102 KB`), 3D physical film-canister renderer & artwork `can.o` (`~40 KB`), legacy S9 skin `ui.o` (`~20 KB`), and curve/wheel panels down to a **`2.16 KB`** compatibility stub (`ui_stubs.o`);
  - Prunes **`197 KB`** of unused fonts & icon packs (`asset_blob` cut `73.8%` from `134,272 B → 35,165 B`; `asset_blob_s9` cut `97.0%` from `100,668 B → 3,020 B`), embeds `457` `34 px` menu glyphs directly in `.rodata`, and enforces `-mfloat-abi=soft` across all 17 modules (**`0` VFP/NEON instructions**).
- **Dramatically Faster & Smoother (`< 1.5 ms` Single-Pass Direct OSD + `60 Hz` VBlank Latch)**:
  - Single-pass direct `0xRRGGBBAA` `864×480` rendering (`< 1.5 ms / frame`, zero `g_to_osd` conversion pass) + per-framebuffer rail caching + active-column `DCCMVAC` (saving `~1.22 MB` redundant memory writes per frame);
  - Full Panasonic `AVIO_PLANE_SetOsdDisplaySource` (`0x0405F1BA + 0x0408D25C + 0x0406122E(2)`) `60 Hz` VBlank hardware Plane-6 flip & latch (eliminating `7.04 Hz` / `142 ms` stock timer lag), physically isolated framebuffers, SMP hook hardening, and deferred idle-Live-View SD persistence (**zero entry/exit garble, zero stock flash during rapid scrolling, zero SD stalls**).
- **Streamlined 6-Category Hierarchy & Native Panasonic UX Rules**:
  - Reorganized into **6 high-cohesion categories** (`Colour & Film`, `Tone & Grain`, `Video & Bitrate`, `Exposure & Shutter`, `Viewfinder & Display`, `Operation & System`; top-used pages fit 8 rows on 1 single screen);
  - Obeys strict Panasonic status rules: **category/submenu rows with icons or `▶` show zero right-side `ON`/value clutter**, and **`None / No LUT / No recipe` rows never show a misleading `ON`**;
  - Replaces 3D canister preview with a **fast text list** matching `▶ Live LUT`; flattens `▶ Film Recipes` into a **1-tap list** (3-way mutually exclusive with Look & Live LUT); prunes redundant `Open NOVA with` and `Touch control` rows (both dual entry and full touch/drag are always active); upgrades `USB Mode`, `Half-Press Shake HUD`, and `Gyro Valley Shutter` to **native Panasonic `IT_CHOICE` popups**; adds **parent → child linked dimming** and factory-style **`Version & Body Info [Ver.1.0.2A]`**.
- **Seamless Always-On Bluetooth, Remote Wakeup & Wi-Fi Auto-Recovery (`WFGD v1.0.5`, 2026-12-27 Refresh)**:
  - Relocates 100% of NOVA dynamic buffers (`NM_GCACHE`, `NOVALUTS`, `GEN_STRM`, `LEASE`, `NOVAZH`, `HUD 0/1`, `NOVA_FB 0/1`) into unused High DDR (`0x0AC00000..0x0BB53FFF`, below stock Pool 1 `0x0BC00000`) and redirects V2 `loader_stub_perm`'s `NCRS` sentinel in RAM from `0x11517FE0` to `0x14761FF0` — **zero interference with Core-3 Linux (`0x00200000..0x03DFFFFF`) during always-on Bluetooth (`蓝牙 ON`), BLE shutter remote, GPS geotagging, and `Reset Network Settings` (`< 1.2 s`)**;
  - Adds earliest `NetMW_DrvOpen` pre-hook (`0x0417A8CC`), Bluetooth `Remote Wakeup` / sleep (`top_state` `{7, 8, 9}`) & soft power-off (`0x05EC70CC`) instant 100% stock restoration, and a post-Wi-Fi Core-3 Linux Bluetooth-reboot readiness gate (`ebeb = 1/1/x/4` + `1.5 s` Live-View settle) for automatic SD hot-reload after exiting Wi-Fi or waking from BLE standby, alongside **true 4-core (`-smp 4`) QEMU** support (`GX9LDR.BIN`: `1,349,204` bytes, `sha256: 0c42ba363fc253075d2afe095ff04d012ae765c9d0db3162506e07be3c490d33`).
</details>

<details>
<summary><strong><code>v1.0.2</code> (2026-12-25 · Classic Standalone Card UI Edition) — Half-Press Shake HUD, Gyro Valley Shutter, Live-View USB Service Mode & Touch-Pool Fix</strong></summary>

- **Download**: **[GitHub Release `v1.0.2`](https://github.com/qfpr/gx9-nova/releases/tag/v1.0.2)** · **Full Guide**: **[docs/STEADY_AND_USB_SERVICE.md](docs/STEADY_AND_USB_SERVICE.md)**
- **New Feature — Half-Press Shake HUD (`Tools → Half-Press Shake HUD`: `Standard / Relaxed / Sensitive / Off`, default `Standard`)**:
  - 100% read-only (zero IBIS/VCM actuator interference), polling the GX9's native 3-axis gyro ring (`0x05FA2E60`) and live focal length (`0x063501B4`, with `25 mm` split-cap fallback for manual lenses) to compute focal-normalized physical pixel velocity.
  - Renders a native Lumix-style **two-stage right-angled semi-transparent bar** (`24×136 px @ x=12..35, y=172..308`) **completely outside the `4:3` image frame** inside the left pillarbox (lower White stable box, upper Yellow/Red exceeded box), persisted to `A:\GX9EXT.CFG` and `A:\GX9BOOT.BIN`.
- **New Feature — Gyro Valley Shutter (`Tools → Gyro Valley Shutter`: `Smart Slow-SS / Always 300ms / Short 120ms / Off`, default `Smart Slow-SS`)**:
  - Hooks the single Task `0x08` `S2` convergence point (`0x041B5C2C`), preserving `S1` AF/AE lock and immediately restoring `*ks`: blanks the initial `48 ms / 80 ms` finger-press shock and releases on the focal-normalized velocity valley, with dual-clock hard timeout (`300 ms / 120 ms`), zero phantom shots on early release, `0 ms` passthrough on unfocused mash, and **Lumix Focus-Lock Green** cap coupling on the left HUD while waiting.
- **New Feature — Live-View USB Service Mode (`Tools → USB Service Mode`)**:
  - Arm `04DA:2370` engineering USB while unplugged (`Armed (Rec)`), exit to Live View and plug USB (no power-off 3-button combo), PLUS **toggle off while connected (`Device Responded`) for cable-attached safe online return to stock `04DA:2372` PC Mass Storage** (`R3_WAIT_STOP → top_state 1→3` on UI Task `0xC1`), protected by 9 idle/VBUS/SD-isolation gates and automatically reset to stock on power cycle.
- **Critical Fix — Permanent Resolution of `v1.0.0–v1.0.1` NOVA Menu Touch Freeze**:
  - Live `04DA:2370` inspection of `mpfcb(0x44) @ 0x06216BA4` proved Panasonic's RTOS `EVM Pool 0x44` holds only 33 blocks camera-wide; NOVA-swallowed touch paths now release via `0x0426BEFA(ev)` (verified `33/33` free — 0 leaks on real hardware), alongside EVF eye-sensor `g_tp_fw_down` lockup fixes and a `64`-slot SMP-safe touch queue.
- **Cinema Curves & Colour Pipeline Refresh (2026-12-26, Classic 3-Tab Floating Card Preserved)**:
  - Unlocks both hidden GX9 ROM cinema curves under `Looks → Cinelike curve` (**`Off / Cinelike D (Flat DR) / Cinelike V (Contrast)`** @ `0x044CB564` `88%` sat & `0x044CB4BC` `96%` sat, with live curve-panel preview and `Texture` toggle tone symmetry), upgrades `Colour mixer → Hue per colour` to pure-integer 8-band smooth HSV `±60°` + Tapered Gamut-Delta + `dmb ish` ping-pong double-buffered 3D LUT (`Peek (DISP.)` instant preview), adds `Fn2` close key-swallow, and enforces `-mfloat-abi=soft` (`0` VFP/NEON) across all 22 modules.
- **Always-On Bluetooth, Remote Wakeup & Wi-Fi Auto-Recovery (`WFGD v1.0.5`, 2026-12-27 Refresh)**:
  - High-DDR physical buffer isolation (`0x0AC00000..0x0BB53FFF`), in-RAM `0x11517FE0 → 0x14761FF0` `NCRS` sentinel redirect, `0x0417A8CC` earliest Wi-Fi pre-hook, Bluetooth `Remote Wakeup` / sleep / soft power-off 100% stock restoration, and post-Wi-Fi Core-3 Linux readiness gate (`ebeb = 1/1/x/4`) for silent Live-View hot-reload (`GX9LDR.BIN`: `1,183,964` bytes, `sha256: 9c599dd1a71e2714bb73feba8df273a17ccfeb8e41392dc1209d5d9963a21f35`).
- **Upgrading from `v1.0.1`**: Replace **`GX9LDR.BIN`** on the SD card root (`NOVAZH.BIN`, `NOVALUTS.BIN`, Android APK, Desktop loaders, and `A:\GX9EXT.CFG` are 100% compatible), **remove the camera battery for 5–10 seconds while `OFF`** to clear old DRAM self-refresh memory, then boot NOVA once and verify **`GX9 V1.0.2`** under `About`.
</details>

<details>
<summary><strong><code>v1.0.1</code> (2026-12-23) — In-Camera Hardware Digital ND (<code>ND2</code> – <code>ND8</code>)</strong></summary>

- **Download**: **[GitHub Release `v1.0.1`](https://github.com/qfpr/gx9-nova/releases/tag/v1.0.1)** · **Full Guide**: **[docs/DIGITAL_ND.md](docs/DIGITAL_ND.md)**
- **New Feature — Hardware Digital ND (`Exposure → Digital ND`: `Off / ND2 / ND4 / ND6 / ND8`)**:
  - Drives Panasonic's native Venus Engine **`M5` hardware multi-frame compositor** in **`A` mode** (and `SCN 17`) on **Single-Shot `JPEG`** (`4:3 L` `5184×3888` Fine recommended; automatically bypassed in `RAW` / `RAW+JPEG`, burst, bracketing, or video).
  - Captures **`N + 1` physical frames (`3 / 5 / 7 / 9`)**, automatically **discards Frame 1** to absorb shutter-press shake, and equal-weight hardware-merges **`2 / 4 / 6 / 8` frames** (`~1 to 3 EV` motion smoothing & shadow denoising).
  - Includes **hardware AVIO gamma Live-View dimming** (`• ND2–ND8` capsule), **single-cycle M43 iris burst hold (`1/1`)** when stopped down, **single electronic-shutter click**, and a **central 8-petal `Hold steady` progress ring** (resets safely to `Off` after battery removal).
- **New Feature — 3-Mode Inter-Frame Alignment (`Exposure → ND alignment`: `Handheld / Tripod / Background`)**:
  - **`Handheld` (default)**: 12-zone hardware motion-vector alignment (`2:1` anisotropic full-size scale calibration + X-only fallback + 2D medoid consensus recovery within `X ±129 px, Y ±97 px`).
  - **`Tripod`**: Exact `(0, 0)` zero-shift accumulation for any tripod, railing, or fixed surface (+ 2s self-timer).
  - **`Background` (`4:3 L`)**: Separates minority static rocks from dominant horizontal flowing water (`ND8`), plus zero-thread `1.6875 MHz` clock + 3-axis gyro ring + O.I.S. stationary-mount foreground-motion veto (calibrated for `LUMIX G X VARIO 12-35mm F2.8`, `0x1033`, interval `≤ 800 ms`).
- **Recommended Sweet Spot & Key Limitations**:
  - **Silky Waterfalls (`1/15s – 1/50s` per frame)**: Use `A` mode + `ISO 100–200` + `F8–F14` in shade/overcast/dusk so per-frame water streaks bridge the `~90–96 ms` sensor readout cadence (`~0.2s–0.5s` equivalent flow on `ND8`); include ~25–30% textured static shore/rocks.
  - **Boundaries**: Does not block single-frame photon clipping like dark optical glass; very fast shutters (`1/500s–1/2000s`) create stroboscopic stepped droplets across `~90 ms` readout gaps; `JPEG`-only; global 2D translation crop cannot undo intra-frame blur, roll rotation, or parallax.
</details>

<details>
<summary><strong><code>v1.0.0</code> (2026-12-19) — Initial Public Release for LUMIX DC-GX9 V1.5</strong></summary>

- Clean-room port of NOVA to **Panasonic LUMIX DC-GX9 / DC-GX7 Mark III (Firmware V1.5)** running **100% in volatile RAM** (zero NAND modification, zero brick risk, persists across normal `OFF`/`ON` via DRAM self-refresh with 0% extra standby drain).
- **87 built-in 9×9×9 hardware 3D Film LUTs**, SD-card `.cube` Real-Time LUT compiler (`SD:/LUTS/`), 8-band Colour Mixer, Live Tone Tuner, and 6 Film Recipes + 2 custom SD slots.
- **30 GX9-Exclusive Features**: 4:3 4K 30p Video (`3328×2496` 100M/125M MP4, 1:1 center readout), Real-Time 60fps Hardware Anamorphic Desqueeze (`1.33x–2.0x`), Ricoh GR-style Snap Focus, Live Body Temperature HUD, MP4 FHD `42M/50M` bitrate unlock, V-Log L View Assist, Organic IQ, Hardware Split Toning, Hardware B&W Optical Filters, Super-Fine JPEG (95%/98%), Highlight-Weighted Metering (ETTR), Smoked-Glass Quick Film/LUT Floating Card (hold `AF/AE LOCK`), Clean Level Gauge & Half-Height Histogram, Exact Battery % & Voltage, and 100% Simplified Chinese / English UI.
- Standalone zero-dependency RAM loaders for **Android USB-OTG (29 KB APK)**, **macOS Universal**, **Windows x64**, and **Linux (`x64`/`arm64`)**, plus the full **GX9 QEMU Virtual Camera Emulator** (`emulator/`).
</details>

---

> [!IMPORTANT]
> **NO FIRMWARE MODIFICATION — NO FLASHING REQUIRED — ZERO BRICK RISK**
> - `gx9-nova` **never modifies your camera's original firmware**, **never flashes or erases internal NAND memory**, and **never touches factory sensor/IBIS calibration partitions**. Everything runs **100% in volatile RAM** from your SD card — pull the battery for 2–3 seconds at any time to return immediately to **100% untouched factory stock**.
> - **Stays Active Until You Pull the Battery**: Once loaded into RAM via PC or Android USB-OTG, **NOVA persists across normal power-switch `OFF` / `ON` cycles as long as the battery is not removed** (via the GX9's native DRAM self-refresh with **0% extra standby drain**) — no need to reconnect your phone or PC every time you turn the camera off and on.
> - **Optional Advanced — Permanent SD-Card Auto-Boot Base (Survives Battery Swaps)**: If you want NOVA to **auto-boot from your SD card even after pulling or swapping batteries without reconnecting a phone or PC**, this repository includes a clean-room Bring-Your-Own-Firmware local builder in **[perm_installer/](perm_installer/README.md)** (0 Panasonic bytes/keys in repo; installs a `1,016 B` soft-float SD loader stub with **4 hardware failsafes**: remove SD = 100% stock, hold `DISP.` on cold boot = Safe Mode, warm-reboot crash-loop breaker, and 1-step PC-free 100% factory stock uninstall via `restore_stock`).
>
> **不修改原始固件 · 不需要刷机 · 零变砖风险**：默认模式绝不擦写机身 NAND 闪存，绝不触碰传感器/防抖出厂校准分区，全程 100% 运行于易失性内存；随时抠电池 2~3 秒即可完全恢复 100% 纯原厂状态。**通过电脑或安卓手机引导一次后，只要不拔出电池，正常拨开关关机再开机都不会丢失 NOVA**（依赖机身原厂 DRAM 浅休眠，关机零额外耗电）。如需**拔换电池也免插线自动启动**，亦可选用仓库内置的零原厂字节本地固化底座套件 **[perm_installer/](perm_installer/README.md)**（支持四重防砖兜底与免电脑一键还原 100% 出厂原版）。

**Hardware-accelerated film simulations, Real-Time 3D LUTs, In-Camera Hardware Digital ND (`ND2–ND8`), 4:3 4K 30p Video & Hardware Anamorphic Desqueeze, Ricoh-style Snap Focus, cinema exposure tools, Android USB-OTG loader, and a full hardware-level QEMU virtual camera emulator for the Panasonic LUMIX DC-GX9 (DC-GX7 Mark III), Firmware V1.5.**

---

## Screenshots (Captured Directly from the GX9 QEMU Hardware Emulator)

### `v1.0.2D` / `v1.0.2C` / `v1.0.2A` Native Stock-Menu Fusion + Flash Enhancement Suite + Live Waveform Edition (Latest)

| `Exposure & Shutter → Built-in 1-Preflash & Flash Exp. Lock` (`v1.0.2D` `NEW`) | Pre-Shot Armed `● FEL --` Cyan Capsule Beneath Top-Bar `⚡` Icon |
|---|---|
| ![Flash Suite Menu](docs/images/37_v102d_menu_flash_suite.png) | ![Live View FEL Armed Capsule](docs/images/38_v102d_liveview_fel_armed.png) |

| Locked `● FEL 1/16` Amber Capsule (0-Preflash Instant Firing + Live `±EV`) | Factory Pure-Black `Version & Body Info [Ver.1.0.2D]` Screen |
|---|---|
| ![Live View FEL Locked Capsule](docs/images/39_v102d_liveview_fel_locked.png) | ![Version & Body Info Ver.1.0.2D](docs/images/40_v102d_version_body_info.png) |

| `Viewfinder & Display → Live Waveform` (`v1.0.2C`) | `60+ fps` Touch-Draggable Live Luminance Waveform on Shooting OSD |
|---|---|
| ![Live Waveform Menu Item](docs/images/33_v102c_menu_waveform.png) | ![Touch Dragging Live Waveform](docs/images/35_v102c_waveform_touch_drag.png) |

| Stock Panasonic `MENU` with 7th Root Tab `✨` on Left Rail | Selecting `✨` Directly Expands 6 Categories (Zero Right-Side `ON`, 1:1 Stock Font/Icons) |
|---|---|
| ![Stock Rail with NOVA Icon](docs/images/19_v102a_stock_rail_nova_icon.png) | ![Rail Focus Expanding 6 Categories](docs/images/20_v102a_rail_focus_6cats.png) |

| `Colour & Film` (Single-Page 8 Rows, 1:1 `34×33` `▶` Triangles & Linked Dimming) | Flattened 1-Tap `▶ Film Recipes` & Direct Text Film List (Zero 3D Canister Bloat) |
|---|---|
| ![Colour & Film Single Page](docs/images/22_v102a_cat0_colour_film.png) | ![Flattened Film Recipes](docs/images/24_v102a_recipes_flat.png) |

> See all **22 high-resolution `v1.0.2D` / `v1.0.2C` / `v1.0.2A` simulator screenshots** (Flash Enhancement Suite & FEL HUD, Live Waveform menu/HUD/touch-drag, all 6 categories, direct text film list, horizontal slider popup, choice popups, and 100% English mode) in **[docs/NATIVE_MENU_1.0.2A.md](docs/NATIVE_MENU_1.0.2A.md)**.

### Live-View HUDs, Quick Floating Card & Classic Standalone Card UI (`v1.0.0 – v1.0.2`)

| NOVA Home Menu (7-Tab Layout) | 3D Film Stock Shelf (87 Built-in LUTs) |
|---|---|
| ![NOVA Home Menu](docs/images/01_nova_home.png) | ![3D Film Stock Shelf](docs/images/02_nova_film_shelf.png) |

| Looks & Cinelike D Flat Curve + Live Curve Panel | GX9-Exclusive Organic IQ, Super-Fine JPEG & Before/After |
|---|---|
| ![Looks & Cinelike D](docs/images/03_nova_looks.png) | ![GX9 Imaging Extensions](docs/images/04_nova_gx9_imaging.png) |

| One-Tap Film Recipes (6 Presets + 2 Custom Slots) | Full English UI Mode (`Interface → Language → English`) |
|---|---|
| ![Film Recipes](docs/images/05_nova_recipes.png) | ![English UI Mode](docs/images/07_nova_english_looks.png) |

| 4:3 4K Video (`3328×2496`) & 4K Bitrate / 24.00p | V-Log L View Assist (Live V-709 Preview, Flat V-Log L Rec) |
|---|---|
| ![4:3 4K Video](docs/images/08_nova_video_opengate.png) | ![V-Log L View Assist](docs/images/09_nova_vlog_assist.png) |

| Highlight-Weighted Metering / ETTR (`Light / Std / Strong`) | Composition Guides, Silent Shutter Flash & Battery Readout |
|---|---|
| ![Highlight-Weighted ETTR](docs/images/10_nova_exposure_ettr.png) | ![Overlays & Battery Readout](docs/images/11_nova_overlays_guides.png) |

| Custom Boot Default Snapshot (`A:\GX9BOOT.BIN`) | Live View with Real-Time LUT + Exact Battery Capsule |
|---|---|
| ![Boot Default Snapshot](docs/images/12_nova_tools_boot.png) | ![Live View LUT & Battery](docs/images/13_emu_liveview_lut_batt.png) |

| Smoked-Glass Quick LUT Card + Clean Level Gauge + Half-Height Histogram | GX9 Virtual Camera Live View (Real `.RW2` ISP + 128-bin Histogram + NOVA Chip) |
|---|---|
| ![Quick LUT Card & Clean OSD](docs/images/14_emu_float_card.png) | ![GX9 Emulator Live View](docs/images/06_emu_liveview.png) |

| In-Camera Hardware Digital ND (`ND2–ND8`, V1.0.1 `NEW`) | Live View ND Dimming, `• ND8` Capsule & 8-Petal Progress HUD |
|---|---|
| ![Digital ND Menu](docs/images/15_nova_digital_nd_menu.png) | ![Digital ND 8-Petal Progress](docs/images/16_emu_digital_nd_petals.png) |

| Three New `Tools` Features (V1.0.2 `NEW`) | Left-Pillarbox Shake HUD (Stable White / Exceeded Red / Valley Armed Green) |
|---|---|
| ![Tools Menu V1.0.2](docs/images/17_nova_v102_tools_menu.png) | ![Shake HUD & Valley Shutter](docs/images/18_emu_steady_1a_1b_hud.png) |

> Based on upstream [NOVA](https://github.com/frxncyyy/nova) for the Lumix GX80/GX85 by **frxncyyy** — ported cleanly to the **DC-GX9 V1.5** Venus Engine architecture with extensive GX9-exclusive imaging features, zero NAND flash modification, and a complete virtual GX9 camera emulator.

---

## Key Highlights

> [!TIP]
> ![Panasonic Real-Time LUT](https://img.shields.io/badge/NEW-Panasonic_Real--Time_LUT_%28.cube%29-FF6B35?style=flat-square) **Direct Support for Panasonic LUMIX Lab / LUMIX Club & Custom `.cube` Real-Time LUTs**: Drop any standard `17³ / 33³ / 65³` `.cube` file (renamed to 8.3 `.CUB`) into `SD:/LUTS/` and NOVA compiles it in-camera into Venus Engine's native **9×9×9 hardware 3D LUT** — live in EVF/LCD, full-res JPEGs, and 4K / 4:3 4K video! *(See the [step-by-step SD Card LUT Guide](#using-panasonic-real-time-luts--custom-cube-luts-sd-card) below.)*

- ![Zero Brick Risk](https://img.shields.io/badge/SAFE-100%25_RAM--Only_%2F_Zero_Flashing-2EA043?style=flat-square) **100% Non-Destructive & RAM-Only**: Never writes to, erases, or modifies the camera's internal NAND Flash or factory calibration partitions. Pull the battery for 2–3 seconds and the camera is **100% stock** again *(default RAM-only boot mode)*.
  - ![Optional Permanent Base](https://img.shields.io/badge/OPTIONAL-Permanent_SD_Auto--Boot_Base-D97706?style=flat-square) **Optional Permanent SD Auto-Boot Base (No Phone/PC After Battery Swaps)**: Users who swap batteries frequently can optionally build and install the clean-room BYOF permanent SD auto-boot base in **[perm_installer/](perm_installer/README.md)** (0 Panasonic bytes/keys; guided wizard for macOS / Windows / Linux). Once installed, NOVA auto-boots whenever `GX9LDR.BIN` is on the SD card, removing the card returns to 100% stock, and `restore_stock` uninstalls back to bit-exact factory firmware without a PC (see **[Permanent SD Auto-Boot Guide](perm_installer/README.md)**).
- ![Zero Drain](https://img.shields.io/badge/POWER-0%25_Extra_Standby_Drain-0969DA?style=flat-square) **Instant Wake via Native DRAM Self-Refresh**: Because the GX9 keeps DDR in low-power self-refresh when switched `OFF`, NOVA stays resident across normal power-switch cycles with **0% extra standby battery drain**.
- ![Venus Engine](https://img.shields.io/badge/HARDWARE-Venus_Engine_3D_LUT_%26_ISP-8250DF?style=flat-square) **Hardware-Accelerated Venus Engine Pipeline**: 3D LUTs, tone curves, film grain, split toning, B&W optical filters, organic IQ, and Super-Fine JPEG quantization run inside Panasonic's native Venus Engine ISP/JPEG hardware — not slow CPU pixel loops.
- ![Android OTG](https://img.shields.io/badge/MOBILE-Android_USB--OTG_Loader_%2829KB%29-BF3989?style=flat-square) **Standalone Native Loaders for All Platforms (Zero Python / Zero libusb)**: Ready-to-run standalone RAM loaders for **Android USB-OTG (29 KB APK)**, **macOS Universal (`arm64` + `x86_64`, native IOKit)**, **Windows x64 (`.exe`, native WinUSB)**, and **Linux (`x86_64` & `arm64` static ELF)** — all embedding the exact same verified RAM payloads.
- ![QEMU Emulator](https://img.shields.io/badge/EMULATOR-Full_GX9_QEMU_Virtual_Camera-D29922?style=flat-square) **Full GX9 Hardware Emulator Included (`emulator/`)**: Run the unmodified official GX9 V1.5 ARMv7 RTOS firmware on QEMU 8.2.2 with virtual CMOS `.RW2` RAW sensor, live ISP, virtual M43 lens, hardware JPEG encode/decode, playback, capacitive touchscreen, rotary dials, and persistent NAND.

---

## Documentation

| Document | Description |
|---|---|
| **[docs/NATIVE_MENU_1.0.2A.md](docs/NATIVE_MENU_1.0.2A.md)** | **NEW (V1.0.2D / V1.0.2C / V1.0.2A): Native Stock-Menu Fusion + Flash Enhancement Suite (Built-in 1-Preflash & Universal FEL Lock) + Touch-Draggable Live Waveform deep dive — 22 simulator screenshots, `WFGD v1.0.7` Playback-safe persistence, `~360 KB` slimming & `60 Hz` VBlank AVIO** |
| **[docs/STEADY_AND_USB_SERVICE.md](docs/STEADY_AND_USB_SERVICE.md)** | **NEW (V1.0.2): Half-Press Shake HUD, Gyro Valley Shutter, Live-View USB Service Mode & RTOS Touch-Pool Fix deep dive** |
| **[docs/DIGITAL_ND.md](docs/DIGITAL_ND.md)** | **NEW (V1.0.1): Complete Digital ND (`ND2–ND8`) guide — step-by-step usage, golden `1/15s–1/50s` waterfall settings, physical limitations, and 17-iteration reverse-engineering deep dive** |
| **[perm_installer/README.md](perm_installer/README.md)** | **Optional Advanced: Permanent SD-Card Auto-Boot Base (Clean-Room BYOF V2) — auto-boot across battery swaps without PC/phone, 4 hardware failsafes, 1-step PC-free 100% factory stock uninstall & [Safety Architecture](perm_installer/docs/ARCHITECTURE_AND_SAFETY.md)** |
| [docs/FEATURES_AND_CHANGES.md](docs/FEATURES_AND_CHANGES.md) | Complete menu-by-menu feature list (all 7 tabs) + every feature removed or simplified from upstream GX80 NOVA |
| [docs/EMULATOR.md](docs/EMULATOR.md) | Deep dive into how the GX9 QEMU Virtual Camera simulates real DC-GX9 hardware + build & run guides for **macOS, Linux, and Windows** |
| [docs/ANDROID_LOADER.md](docs/ANDROID_LOADER.md) | Installing, using, and building the standalone Android USB-OTG Loader APK |
| [docs/DESKTOP_LOADER.md](docs/DESKTOP_LOADER.md) | Step-by-step guide for standalone **macOS Universal, Windows x64 (Zadig WinUSB), and Linux** RAM loaders |
| [docs/ROADMAP.md](docs/ROADMAP.md) | Feature implementation roadmap (Tier 1, Tier 2, Tier 3 status) |

---

## Camera Controls & Quick Floating Card Shortcuts ![Controls Quick Reference](https://img.shields.io/badge/ESSENTIAL-Camera_Controls_%26_Quick_LUT_Card-FF6B35?style=flat-square)

> [!IMPORTANT]
> **Two Essential Everyday Shortcuts:**
> - **Press `MENU` → select the 7th root icon `✨`, OR long-press `MENU/SET` (~0.55 s) in Live View**: Open the **NOVA menu** (`v1.0.2A – v1.0.2D` fuses directly into Panasonic's stock `MENU` with automatic position memory; `v1.0.2` classic card UI opens via Hold `MENU/SET` ~0.6 s).
> - **Long-press `AF/AE LOCK` (~0.4 s)**: Open the **Live-View Smoked-Glass Quick Film / LUT / Tone Floating Card** on the left without leaving Live View (when flash is off/closed, short press replays native `AF/AE LOCK`; when flash is open & ready in TTL mode, **short-press `AF/AE LOCK` arms/locks/unlocks FEL Flash Exposure Lock**; press/hold `G` in QEMU).

### 1. Live-View Quick Film / LUT Floating Card Shortcuts

| Button / Touch Action | Function |
|---|---|
| **Long-press `AF/AE LOCK` (~0.4 s)** | **Open the left smoked-glass Quick Card** in plain Live View (short press preserves native AF/AE Lock) |
| **`DISP.` / `Fn1` / Tap top tabs** | Cycle between **Recipes ↔ Films ↔ Live LUT** (strict 3-way mutual exclusion: picking a preset in one tab automatically resets the other two to `Off`) |
| **`▲` / `▼` D-pad · Front/Rear Dials · Tap row** | Browse and **live-apply** Recipes / Film Stocks / Real-Time LUTs (holding `▲`/`▼` auto-repeats) |
| **`◀` / `▶` D-pad · Bottom touch slider** | Adjust active Look or LUT **strength in real time (`±10%` per press)** |
| **Short-press `AF/AE LOCK`** *(while card is open)* | Toggle live **Before / After original bypass** (instantly compare against stock ungraded image) |
| **Half-shutter / Record / Playback** | **Instant zero-latency dismissal** and immediate passthrough to native AF/shutter, video record, or playback |
| **`Fn2` / `MENU/SET` / Tap outside card** | Close the floating card and return to plain Live View |

### 2. NOVA Menu & 3D Film Shelf Controls

| Button / Touch Action | Function |
|---|---|
| **Long-press `MENU/SET` (~0.6 s)** | Open or close the NOVA menu (short press opens stock Panasonic menu) |
| **`▲` / `▼` D-pad · Touch** | Navigate menu rows (in the 3D Film Shelf, `▲`/`▼` switches film categories) |
| **`◀` / `▶` D-pad · Touch slider** | Change toggle/choice values or adjust sliders (in the 3D Film Shelf, `◀`/`▶` scrolls canisters) |
| **`SET` (center) · Tap** | Enter submenu, load selected Film / LUT, or trigger action |
| **`Fn2` (Back) · Top-left `< Back`** | Go back one level; press from Home or tap top-right `✕` to exit NOVA |
| **`DISP.` · Top-right Eye icon** | Hide menu overlay to **live-preview** current grading / curve on the Live View feed |
| **Playback (`▶`)** *(in 3D Film Shelf)* | View film stock details & characteristics |

### 3. Shooting Assist & System Shortcuts

| Button Combination | Function |
|---|---|
| **Short-press `AF/AE LOCK`** *(when flash open in TTL)* | **Arm / Lock / Unlock FEL Flash Exposure Lock** *(default `Manual Key`, V1.0.2D)*: short-press before a shot to arm cyan `● FEL --` (auto-locks after Shot #1) or lock latest TTL power `● FEL 1/xx` for 0-preflash firing; passes 100% through to native AF/AE Lock when flash is closed/off |
| **Drag Live Waveform · `[DISP.]` / Double-tap** | **Reposition or Reset Live Luminance Waveform** *(enable in `Viewfinder & Display → Live Waveform`, V1.0.2C)*: drag anywhere on rear LCD; while yellow border is lit (`~1.5 s`), press `[DISP.]` or double-tap to snap back to default `(658, 314)` |
| **Hold `DISP.` or `Fn1` (`≥ 0.28 s`)** | **Instant Before / After Comparison** *(enable in `Looks → Before/After`)*: bypasses all LUTs/colour/grain/WB while held; short press keeps stock button function |
| **Long-press NOVA open key** *(while locked)* | Unlock **Tripod / Timelapse Screen & Key Lock** (shutter & record remain active while locked) |
| **Hold `DISP.` during stub load** | **Safe Mode Skip**: skips loading `GX9LDR.BIN` on boot |
| **[Playback (`▶`) + `AF/AE LOCK` + D-pad `Right`] + Power `ON`** | Enter GX9 Service Mode (for Android OTG or Desktop RAM loader) |

---

## What's Included on LUMIX DC-GX9 V1.5

### Core NOVA Features (Ported & Verified on Real GX9 V1.5)
- **87 Built-in Film Stocks & Real-Time 3D LUTs** (`NOVALUTS.BIN`) + **SD Card `.cube` LUT Loader** (`A:\LUTS\*.CUB` / `A:\LUTnn.GX3` automatically compiled into Venus 9×9×9 hardware 3D LUTs)
- **8-Band Colour Mixer** (per-band hue & saturation compiled into the hardware 3D LUT)
- **Tone Tuner** (Contrast, Shadows, Highlights, Black/White levels, Midtones — **always live by default** on GX9)
- **Hardware Film Grain** (live view + 20 MP still JPEG output via Venus Engine Rough Monochrome grain stage; RAW untouched)
- **Cinelike D Flat Curve** (`Cinelike D 平坦曲线` — applies the GX9 ROM 42-byte flat dynamic-range gamma curve at `0x044CB4BC` when no film/LUT/tone curve is active)
- **Video Unlockers**: Remove 29:59 recording limit, 4K Bitrate boost (`125 / 150 / 200 Mbps`), True `4K 24.00p` sensor retiming, `0.01 Hz` Synchro Scan shutter, Red Recording Frame
- **Exposure Tools**: Exposure Compensation in `M` mode (with Auto ISO), Auto-ISO min/max limits & minimum shutter speed, per-metering Exposure Offset (`±1 EV`)
- **Overlays & Interface**: Cinema & social Frame Guides (`2.39:1` through `9:16` + `3:4`), outside dimming, Safe Area, Red Night Mode (LCD & EVF AVIO matrix), native capacitive touchscreen interception, real hardware shutter count (`0x03EB5A04`), Simplified Chinese & English UI

### GX9-Exclusive Additions (27 Features in `gx9-nova` V1.0.2D)
1. **4:3 4K Video (`3328×2496` 100/125 Mbps MP4 + AAC, ~1.56× 1:1 center crop)**: Minimal 9-site native Mode-4 anamorphic pipeline (`Approach A`) with `+15.6%` extra vertical FOV over 16:9 4K; activates automatically in MP4 4K 30p and restores cleanly when switching to 4K 24p or 4K Photo (**⚠️ Turn this Off for everyday still photography — see the Important Note below**).
2. **V-Log L View Assist**: Displays a Panasonic V-709 monitoring curve on Live View while recording pure flat V-Log L.
3. **Organic IQ**: Proportionally attenuates all 8 Venus Engine edge-sharpening bands + NR (`Light 50%` / `Cinema 20%` / `Zero Sharpening & NR Off`) to eliminate digital halos.
4. **Hardware Split Toning**: Independent 6-colour Highlight & Shadow tinting with adjustable strength, baked directly into the hardware 3D LUT.
5. **Super-Fine JPEG Quality Unlock (`95%` / `98%`)**: Hooks the Venus hardware JPEG quantization table setter (`0x0408C344`) for full-res still JPEGs (`>=1600×1200`) while leaving EXIF thumbnails untouched.
6. **Highlight-Weighted Metering (ETTR)**: Reads the Venus 128-bin hardware luminance histogram (`0x7C056800`) and dynamically biases AE (`-0.7 / -1.0 / -1.3 EV`) via the AE packer hook (`0x04225C1E`) to protect highlights.
7. **One-Tap Film Recipes**: 6 curated presets (*Fuji Neg, Warm Portrait, Cinema Teal/Orange, Fuji Clean, Dark Slide, Leica Mono*) + 2 persistent custom slots (`A:\GX9RCP.BIN`) bundling LUT, strength, grain, tone, colour mixer, split toning, and WB shift.
8. **ISO-Adaptive Grain Attenuation**: Reads live ISO (`0x06138210`) and automatically dials back added grain at high ISO to prevent shadow muddiness.
9. **Before/After Original Comparison**: Hold `DISP.` or `Fn1` (`>= 0.28s`) to instantaneously bypass all LUTs, colour mixing, split toning, grain, and WB shift; short-pressing (`< 0.28s`) replays a clean native tap so stock `DISP.`/`Fn1` functionality is 100% preserved.
10. **Advanced Composition Guides**: Diagonal, Cross-Diagonal, and 4-way Golden Ratio curves (`TL / TR / BR / BL`) + `3:4` vertical frame guide.
11. **Silent Shutter Edge Flash**: Subtle ~80 ms 3-pixel perimeter flash (`White / Yellow / Red`) on shutter capture for clear tactile feedback in silent electronic shutter mode.
12. **Tripod / Timelapse Screen & Key Lock**: Locks touch, dials, and non-shutter buttons after closing NOVA; long-press the menu key to unlock.
13. **Custom Boot Default Snapshot (`A:\GX9BOOT.BIN`)**: Choose between resuming the last session (`NOVA.CFG`) or restoring a saved default shooting & colour snapshot on every boot.
14. **Standalone Android USB-OTG Loader App (`android_loader/`)**: 29 KB signed APK implementing the exact GX9 USB RAM bootstrap protocol with readback verification.
15. **Exact Battery Percentage & Live Voltage**: Calibrated from GX9's 10-bit battery ADC (`0x7F030014`, 10.8V 1:3.6 divider) with a 4-sample EMA filter and 8-point 2S Li-ion (DMW-BLG10) discharge curve — displayed in the NOVA top bar, `Overlays → Battery readout` (top-right Live View capsule), and `About → Battery`.
16. **Hardware B&W Optical Colour Filters (`Yellow / Orange / Red / Green`)**: Baked directly into the Venus Engine 9×9×9 3D LUT via YCbCr→RGB filter weights + film S-curve (stacks cleanly with Split Toning for warm/selenium B&W).
17. **One-Click Live AWB Lock (`Looks → Lock AWB`)**: Latches the camera's live 4-channel white balance gains `[B, Gb, Gr, R]` before NOVA's film WB shift to prevent colour drift across bursts.
18. **Live-View Smoked-Glass Quick Film/LUT Floating Card (Hold `AF/AE LOCK`, or hold `G` in QEMU)**: Long-press `AF/AE LOCK` (~0.4s) in plain Live View to open a tear-free, ping-pong double-buffered smoked-glass switcher on the left without leaving Live View (short-press replays native `AF/AE LOCK`). Switch tabs between **Recipes / Films / Live LUT** via **`DISP.`**, **`Fn1`**, or **direct touch** (strict 3-way mutual exclusion automatically resets the other two modes to `Off` when any preset is chosen), and adjust items/strength (`±10%`) via D-pad, Front/Rear dials, or touch slider, with `AF/AE LOCK` Before/After bypass and instant half-shutter dismissal.
19. **Minimal Native Level Gauge & Half-Height Native Histogram (`Overlays → Clean level gauge / Compact histogram`)**: Full-function FNV-1a signature-verified `postboot1` halfword RAM patches that remove the black background boxes behind the native level gauge and shrink the native live histogram to half height (100% reversible).
20. **MP4 FHD 60p/50p Bitrate Unlock (`Video → FHD 60p bitrate`: `Camera 28M / 42M`)**: Raises stock 28 Mbps FHD 60p/50p bitrate to a smooth, stutter-free **42 Mbps** (`1.5×` stock) by patching verified MP4 FHD 60p/50p encoder table entries (`0x043601E8` / `0x0436025C`, `cls = 1`, H.264 Level 4.2) for cleaner slow-motion detail.
21. **In-Camera Hardware Digital ND (`Exposure → Digital ND`: `ND2 / ND4 / ND6 / ND8` + `ND alignment`: `Handheld / Tripod / Background`, *V1.0.1*)**: True hardware-accelerated multi-frame slow-shutter simulation via GX9's native Venus Engine `M5` compositor (`N + 1` physical exposures skipping Frame 1 settling shake $\to$ exact `2 / 4 / 6 / 8` equal-weight hardware merge in `A` mode or `SCN 17`), with live AVIO hardware gamma dimming (`n^(-1/2.2)`), single iris stop-down hold (`1/1`), single electronic shutter click, 8-petal capture progress HUD, 12-zone 2D + medoid handheld alignment, and read-only `1.6875 MHz` gyro + O.I.S. foreground-water mis-tracking protection. *(Full guide: **[docs/DIGITAL_ND.md](docs/DIGITAL_ND.md)**)*
22. **Half-Press Shake HUD (`Tools → Half-Press Shake HUD`: `Standard / Relaxed / Sensitive / Off`, *NEW in V1.0.2*)**: 100% read-only 3-axis gyro ring (`0x05FA2E60`) + focal-length normalized (`0x063501B4`, `25 mm` split-cap fallback for manual lenses) Lumix-style two-stage right-angled semi-transparent meter in the `4:3` left pillarbox (lower White stable box, upper Yellow/Red exceeded box).
23. **Gyro Valley Shutter (`Tools → Gyro Valley Shutter`: `Smart Slow-SS / Always 300ms / Short 120ms / Off`, *NEW in V1.0.2*)**: Single Task `0x08` `S2` convergence soft-gating (`0x041B5C2C`) keeping `S1` locked — blanks initial `48 ms / 80 ms` finger-press shock, releases on the focal-normalized velocity valley with dual-clock hard timeout, zero phantom shots on early release, `0 ms` unfocused-mash passthrough, and Lumix Focus-Lock Green HUD cap coupling.
24. **Live-View USB Service Mode (`Tools → USB Service Mode`, *NEW in V1.0.2*)**: Arm `04DA:2370` engineering USB while unplugged and plug in Live View, then toggle off while connected for cable-attached safe online return to stock `04DA:2372` PC Mass Storage (9-gate safety guard + SD write isolation; resets automatically to stock on power cycle). *(Full V1.0.2 guide & touch-pool fix: **[docs/STEADY_AND_USB_SERVICE.md](docs/STEADY_AND_USB_SERVICE.md)**)*
25. **Touch-Draggable Live Luminance Waveform (`Viewfinder & Display → Live Waveform`: `OFF / ON`, *NEW in V1.0.2C*)**: Zero-frame-drop `144×80` IRE luminance waveform driven directly by Venus Engine's `48×36` hardware spatial metering grid (`0x05EC5F78`) + live Display Pipe tone curve / NOVA Look / 3D LUT / Digital ND preview dimming; independent of Stock Histogram ON/OFF, `60+ fps` touch-draggable with Panasonic Amber-Yellow selection border & `[DISP.]`/double-tap snap reset, automatic Rear LCD (`864×480` @ `(658, 314)`) ↔ Rangefinder LVF (`1280×720` @ `(954, 524)`) mapping with 2-slot High-DDR save-under (`0x1B6A0000`), EVF Touchpad-AF pass-through, and `650 ms` pre-EVF nose/cheek swipe rollback. *(Full guide: **[docs/NATIVE_MENU_1.0.2A.md](docs/NATIVE_MENU_1.0.2A.md)**)*
26. **Built-in Single Pre-Flash (`Exposure & Shutter → Built-in 1-Preflash`: `OFF / ON`, default `ON`, *NEW in V1.0.2D*)**: Suppresses Panasonic GX9's redundant 2nd built-in xenon TTL pre-flash (`0x0424F3FC` / `0x0424F64C`) while keeping 100% of native TTL metering accuracy, slow-sync, and red-eye behavior intact — reducing built-in TTL capture to **1 metering pre-flash + 1 main flash** to prevent portrait subject eye-blinks across the ~133 ms CMOS metering interval.
27. **Universal Built-in & Hotshoe Flash Exposure Lock — FEL (`Exposure & Shutter → Flash Exp. Lock`: `OFF / Manual Key / Auto 1st Shot`, default `Manual Key`, *NEW in V1.0.2D*)**: Delivers **0-pre-flash, 1-frame zero-lag locked firing** across both the built-in pop-up xenon flash (penetrating Core-0's `S2`-latched `menu_cfg` copy and scaling the `0x0424DF9C` hardware IGBT duration LUT) and external M43 TTL hotshoe speedlights (`0x55 0x09` `1/8 EV` wire byte `0x0634F803`); coexists cleanly with `AF/AE LOCK` (short-press FEL when flash open vs. long-press 4-tab Floating Card), tracks native Flash Adjust (`±EV`) live, survives capacitor recharge windows, auto-unlocks on physical pop-down even with a charged 300V capacitor, and renders a top-bar `● FEL -- / 1/xx` capsule beneath `⚡` — paired with **`WFGD v1.0.7`** zero-reload 3D LUT / Waveform & FEL persistence across `[▶]` Photo Playback. *(Full guide: **[docs/NATIVE_MENU_1.0.2A.md](docs/NATIVE_MENU_1.0.2A.md)**)*

> [!WARNING]
> **⚠️ Important Note: `4:3 4K Video` (`3328×2496`) Crop & Still-Photo Live View Field of View**
> - When the camera's video quality is set to **`MP4 4K 30P`** and **`Video & Bitrate → 4:3 4K Video`** is enabled in NOVA, the sensor runs in **4:3 central 1:1 video standby readout (`3568×2676`, ~`1.56×` horizontal crop vs full sensor)** even in `P / A / S / M` standby so pressing Record starts `3328×2496` 4:3 30p immediately. When you press the shutter to take a still photo, firmware switches to **full 20 MP sensor readout (`5184×3888`, also 4:3, `1.0×` full wide angle)**. As a result, **saved `.JPG` stills have the exact same 4:3 aspect ratio as Live View, but show a wider field of view than the Live View preview**.
> - **Recommendation**: **Set `NOVA → Video & Bitrate → 4:3 4K Video` to `OFF` during everyday still photography** (then press Playback once and half-press shutter, or turn the Mode Dial once, to refresh the sensor mode) so Live View returns to 100% full-sensor uncropped framing matching saved JPEGs 1:1. Re-enable it only when shooting 4:3 4K 30p video (or anamorphic lenses).

---

## Removed or Simplified vs. Upstream GX80 NOVA

Every menu item that did not genuinely function on GX9 V1.5 hardware has been removed or streamlined so the camera menu contains **zero dead stubs**. See [docs/FEATURES_AND_CHANGES.md](docs/FEATURES_AND_CHANGES.md) for the full technical breakdown:

| Upstream GX80 NOVA Item | Status on GX9 | Reason |
|---|---|---|
| **Hidden quality (FHD ALL-I)** | Removed | GX9's FHD H.264 encoder is hardware-capped at Level 4.2 (62.5 Mbps), causing dropped frames at 100M/200M; native 4K 100M/125M & 4:3 4K 30p are superior. |
| **USB webcam** | Removed | GX9 cannot charge/power over USB while powered on, and the GX80 UVC driver is not ported. |
| **Lumix S9 Menu Theme (`-DNOVA_NO_S9`)** | Removed | Relies on GX80 private UI structures; removing it saves ~131 KB RAM and keeps native GX9 menus crisp. |
| **Ultraviolet** (`Video`) | Removed | GX80-specific 4:3 video UV workaround; not needed on GX9's native Mode-4 4:3 4K 30p path. |
| **Audio / Auto level control off** (`Video`) | Removed | Targeted a GX80 microphone RAM address (`0x1d6fd78`) that does not exist on GX9. |
| **Camera menu theme** (`Interface`) | Removed | Relied on GX80-specific palette/resource packs (`p_theme()` stub). |
| **NOVA Fn** (`Interface`) | Removed | Targeted GX80 Fn-key memory; screen lock is now handled natively by GX9's `Screen Lock`. |
| **Focus tab / AF point scope** | Removed | Entire tab depended on unported `NOVA Fn`; GX9 natively provides full MF Assist & Fn AF magnification. |
| **Grain type** (`Looks`) | Removed | GX9 uses Panasonic's native Venus Engine hardware grain stage directly. |
| **Look colour** (`Looks`) | Removed | Unwired stub on GX9; colour is controlled via 3D LUT, Colour Mixer, and Split Toning. |
| **Start-up indicator** (`Interface`) | Removed | Targeted GX80 top LED address (`0x243c2e`). |
| **Apply instantly** (`Looks`) | Removed (Forced ON) | `cfg.live` is now forced to `1` unconditionally so `Tone tuner` and curve looks always work out of the box. |
| **Save / restore camera settings** (`Tools`) | Removed | Replaced by GX9's working `Boot Default State` snapshot (`A:\GX9BOOT.BIN`). |
| **L.Monochrome D in Photo Style** (`Looks`) | Removed | GX9 already includes authentic `L.Monochrome D` natively in its stock Photo Style menu (internal `cfg.lmonod` is kept for the *Leica Mono* recipe). |
| **Cinelike D / V in Photo Style** (`Looks`) | Renamed | Renamed to **`Cinelike D 平坦曲线`** (`Cinelike D Flat Curve`) to accurately reflect applying the Cinelike D curve in NOVA rather than editing the stock Photo Style menu. |
| **4K 24p** (`Video`) | Simplified | Reduced from 4 redundant entries to **`Off` / `True 24.00p`** (the two genuine modes on GX9). |
| **Language** (`Interface`) | Simplified | Reduced from 20 entries (18 missing `NOVALANG.BIN`) to **`简体中文` / `English`** while keeping CJK glyphs resident so no `?` ever appears. |
| **About → Firmware / Version** | Fixed | Updated from GX80's hardcoded `"1.2 + loader v6"` / `"slim 1"` to **`"DC-GX9 V1.5"`** / **`"Ver.1.0.2D"`** (`"GX9 V1.0.2"` in classic card UI). |

---

## Hardware-Level GX9 QEMU Emulator (`emulator/`)

This repository also includes the **GX9 Virtual Camera Emulator** (`emulator/pvc02v.c` + 7 hardware peripheral modules) built for **QEMU 8.2.2**. Rather than mocking menus in a desktop app, it executes the **real, unmodified Panasonic LUMIX DC-GX9 V1.5 ARMv7 RTOS firmware** from bootrom through full shooting, recording, and playback:

- Full 4-stage boot chain (`loader1` → `loader2` → `loader3` → `program.bin` RTOS) on ARM Cortex-A7 with exact GX9 DDR/SRAM/GIC-400 memory map
- Real 12-bit Panasonic `.RW2` RAW sensor pipeline + live Venus virtual ISP driven by real firmware RAM registers and NOVA's `NLUT` 3D LUT mailbox
- Virtual Micro Four Thirds (M43) lens protocol (`LUMIX G VARIO 12-35mm F2.8`) with 4 GIC interrupts
- Pure-C ISO/IEC 10918-1 hardware JPEG encoder & decoder + AVIO dual-plane Live View / Playback / OSD compositor
- Capacitive I2C2 touchscreen, front/rear command dials, persistent NAND flash, and virtual FAT16 SD card

Read **[docs/EMULATOR.md](docs/EMULATOR.md)** for full architecture details and **macOS / Linux / Windows** build & launch instructions.

---

## Quick Start (Real DC-GX9 V1.5 Camera)

### Prerequisites
- Panasonic **LUMIX DC-GX9** (or **DC-GX7 Mark III**) running official **Firmware V1.5**
- Download the latest release files (`GX9LDR.BIN`, `NOVAZH.BIN`, `NOVALUTS.BIN`, and optionally `GX9_NOVA_Loader.apk`) from **GitHub Releases** (or build them from source below).

### Step 1: Copy Files to Your SD Card
Copy the following files to the **root directory** of your camera's SD card (next to `DCIM/`):
- `GX9LDR.BIN`
- `NOVAZH.BIN`
- `NOVALUTS.BIN`
- *(Optional)* Place any custom `.cube` 3D LUT files in the SD card root or `LUTS/`.

Safely eject the SD card and insert it into the GX9.

### Step 2: Enter Service Mode & Boot NOVA (RAM-Only)
1. Power the camera **OFF**.
2. Hold **[Playback (`▶`) + `AF/AE LOCK` + D-pad `Right`]** simultaneously and flip the power switch to **ON** to enter Service Mode.
3. Connect the camera via USB and run your preferred standalone loader from **GitHub Releases** (no Python or `libusb` required):
   - **Option A — Android Phone (Recommended in the field)**: Install `GX9_NOVA_Loader.apk`, enable OTG in Android settings, connect with a USB-OTG cable, grant USB permission, and tap **"一键加载 NOVA"** (see [docs/ANDROID_LOADER.md](docs/ANDROID_LOADER.md)).
   - **Option B — macOS (Apple Silicon & Intel Universal)**: Download `gx9-nova-loader-macos-universal`, make executable once (`chmod +x gx9-nova-loader-macos-universal`), and run `./gx9-nova-loader-macos-universal` (native IOKit — no Homebrew or `libusb` needed).
   - **Option C — Windows (x64)**: Download `gx9-nova-loader-windows-x64.exe` and double-click to inject (first-time Windows setup: bind `WinUSB` to `VID 04DA / PID 2370` once using [Zadig](https://zadig.akeo.ie/)).
   - **Option D — Linux (`x86_64` / `arm64` Static Binary)**: Download `gx9-nova-loader-linux-x64` (or `linux-arm64`), `chmod +x`, and run `sudo ./gx9-nova-loader-linux-x64` (or add a `04da:2370` udev rule).
   - *(Full desktop guide with macOS Gatekeeper unlock, 6-step Windows Zadig setup, Linux udev rule & CLI flags: [docs/DESKTOP_LOADER.md](docs/DESKTOP_LOADER.md))*
   - **Option E — Python Developer Script**:
     ```bash
     DYLD_LIBRARY_PATH=/opt/homebrew/lib python3 tools/gx9_ram_inject.py --inject
     ```
4. Once it reports success, **unplug the USB cable and tap the camera touchscreen once**. NOVA loads `A:\GX9LDR.BIN` into RAM and opens immediately.
5. In shooting mode, **long-press `MENU/SET`** (~0.6 s) to open or close NOVA anytime.

> **No Need to Re-Load After Powering Off**: Once loaded into RAM via PC or Android, **NOVA persists across normal power-switch `OFF` / `ON` cycles as long as the battery stays inserted** (thanks to the GX9's native DRAM self-refresh fast-wake). You only need to re-load after removing/swapping the battery or if the battery completely runs out.
>
> **Want Auto-Boot Even After Swapping Batteries?** Follow the optional clean-room local builder in **[perm_installer/README.md](perm_installer/README.md)** to install the **Permanent SD-Card Auto-Boot Base**. Once installed, future `GX9LDR.BIN` updates also need zero USB cable (just overwrite `GX9LDR.BIN` on the SD card, pull the battery for 5 s, and power ON), and `restore_stock` restores 100% bit-exact Panasonic factory firmware anytime without a PC.

### Updating `GX9LDR.BIN` or Returning to 100% Stock
- **Return to 100% Stock (Do NOT load NOVA)**: Power **OFF** → **remove the battery for 2–3 seconds** → reinsert the battery and power **ON** normally. Because NOVA is RAM-only, clearing DRAM self-refresh leaves a 100% stock camera even if `GX9LDR.BIN` remains on the SD card.
- **Updating to a newer `GX9LDR.BIN`**: Copy the new `GX9LDR.BIN` to the SD card root, **remove the battery for 2–3 seconds** to clear the old RAM-resident build from DRAM self-refresh, then re-run Step 2.
- **Safe Mode Skip**: Holding **`DISP.`** during initial stub load skips loading `GX9LDR.BIN`.

### Battery Standby & Runtime Impact
- **Switched `OFF` (Standby)**: **0% extra drain**. Stock GX9 V1.5 already keeps DDR in DRAM Self-Refresh for fast wake; CPU, ISP, SD, and timers are powered off and zero NOVA instructions run.
- **Auto Sleep (`ON` / Screen Off)**: **0% extra drain**. NOVA registers no background timers or wake sources.
- **Active Live View & Shooting**: **< 0.5% overhead**. LUTs, tone curves, grain, and JPEG quantization run on Venus Engine hardware; `NOVAZH.BIN` and `NOVALUTS.BIN` are preloaded once into RAM (zero continuous SD card reads).

---

## Using Panasonic Real-Time LUTs & Custom `.cube` LUTs (SD Card)

You can load official **Panasonic LUMIX Lab / LUMIX Club** Real-Time LUTs or any standard third-party 3D `.cube` LUT (`17×17×17`, `33×33×33`, or `65×65×65`, Rec.709 or V-Log) directly from your SD card — NOVA compiles them in-camera into Venus Engine's native 9×9×9 hardware 3D LUT with live preview, JPEG, and video support:

1. **Download LUTs**:
   - Download `.cube` files from **Panasonic LUMIX Lab / LUMIX Club** (note: if a package provides `.vlt` format, export/convert it to standard `.cube` first — `.cube` is directly supported), or use any standard creative/film `.cube` LUT.
2. **Prepare & Copy to SD Card**:
   - Create a **`LUTS`** folder in the SD card root (`A:\LUTS\`, next to `DCIM/`).
   - Copy your `.cube` files into `LUTS/` and **use short ASCII 8.3 filenames with `.CUB` extension** (max 8 English letters/digits + `.CUB`, no spaces or CJK characters — required by GX9's FAT 8.3 driver), e.g.:
     ```text
     SD_CARD/
     ├── DCIM/
     ├── GX9LDR.BIN
     ├── NOVAZH.BIN
     ├── NOVALUTS.BIN
     └── LUTS/
         ├── KODAK238.CUB
         ├── FUJICC.CUB
         └── VLOG709.CUB
     ```
   - *(Optional)* Pre-converted `.GX3` LUTs (`LUT01.GX3` – `LUT16.GX3`) can also be placed directly in the SD card root.
3. **Enable in NOVA**:
   - Open NOVA (**long-press `MENU/SET`**) → enter **`Live LUT`** (`实时 LUT`). NOVA automatically rescans `A:\LUTS\` every time the menu opens.
   - Scroll down to the **`Card`** (`SD 卡`) section at the bottom of the list and press **`SET`** to load your LUT (first-time conversion takes ~1–2 s and is cached in RAM).
   - **Select the matching Base** (press **`Left` / `Right`** on the LUT or check the right-hand info panel):
     - **Rec.709 / Photo Style LUTs** (most film & creative LUTs): use **`Camera style`** (`相机风格`).
     - **V-Log / V-Log L LUTs** (e.g., Panasonic V-Log → Rec.709 cinema LUTs): use **`V-Log L`** (NOVA auto-detects filenames/titles containing `VLOG`, `V-LOG`, or `V709`, and you can toggle it manually per LUT).
   - Adjust **Opacity** (`0–100%`) as needed — your custom LUT now runs live in the EVF/LCD, full-res JPEGs, and 4K / 4:3 4K video!

---

## Building from Source

1. Install **LLVM/Clang** (`armv7-none-eabi` target), **Python 3.10+** with **Pillow** (`pip install pillow`), and clone upstream **[frxncyyy/nova](https://github.com/frxncyyy/nova)** alongside this repository (expected path `nova-zh-cn/` in the parent workspace).
2. Run the build script (includes both `[Safety Gate]` for zero GX80 function pointers and `[Glyph Safety Gate]` for 100% CJK glyph coverage):
   ```bash
   bash tools/build_nova.sh
   ```
3. To build the Android USB-OTG Loader APK (requires JDK 17+ and Android SDK Build-Tools):
   ```bash
   bash android_loader/build_apk.sh
   ```
4. To build the standalone desktop loaders (`macOS Universal`, `Windows x64`, `Linux x64/arm64`; requires Apple Clang + `zig`):
   ```bash
   bash desktop_loader/build_desktop.sh
   ```

---

## Credits & Disclaimer

- **Upstream NOVA**: Built upon [frxncyyy/nova](https://github.com/frxncyyy/nova) by **frxncyyy** and contributors.
- **Community Inspiration & Acknowledgements**: Special thanks to **[FuchaZ/gx9-nova-lab](https://github.com/FuchaZ/gx9-nova-lab)** for pioneering ideas and exploration around clean viewfinder OSD (minimal level gauge & compact histogram) and live-view quick look switching on the DC-GX9 (all implemented clean-room from scratch in this repository).
- **No Proprietary Firmware**: This repository contains **only original source code, build scripts, and documentation** (including the zero-proprietary-byte local interoperability builder in `perm_installer/`, verifiable anytime via `python3 perm_installer/verify_cleanroom.py`). No Panasonic firmware images, ROM dumps, or copyrighted binaries are included or distributed.
- **Disclaimer**: Independent, non-commercial community project. Use at your own risk. "Panasonic" and "LUMIX" are registered trademarks of Panasonic Holdings Corporation; this project is not affiliated with, endorsed by, or sponsored by Panasonic.
- **License**: **MIT License + Commons Clause v1.0** (free for personal & community use; commercial sale prohibited — see [LICENSE](LICENSE)).
