# GX9 NOVA `v1.0.2D` / `v1.0.2C` / `v1.0.2A` Deep-Dive Guide: Native Stock-Menu Fusion, Flash Enhancement Suite, Live Waveform & 60 Hz Smoothness

**English** | [简体中文](zh/NATIVE_MENU_1.0.2A.md)

This guide documents the architecture, 22-screenshot simulator tour, **Flash Enhancement Suite (`v1.0.2D`: Built-in Single Pre-Flash, Universal Built-in/Hotshoe FEL Lock & `WFGD v1.0.7` Playback-Safe Zero-Reload Persistence)**, **touch-draggable Live Luminance Waveform (`v1.0.2C`, Rear LCD + Rangefinder LVF)**, **closed-loop Left-Rail navigation handoff (`v1.0.2C`)**, byte-level slimming breakdown, `60 Hz` VBlank AVIO rendering pipeline, and complete UX/hierarchy changelog of **`gx9-nova v1.0.2D`, `v1.0.2C` & `v1.0.2A` (Native Panasonic Stock-Menu Fusion Edition)**.

---

## 0A. What's New in `v1.0.2D` (2026-12-30)

1. **#26 GX9-Exclusive Feature — Built-in Single Pre-Flash (`MENU → ✨ → Exposure & Shutter → Built-in 1-Preflash`: `OFF / ON`, default `ON`)**:
   - Suppresses stock GX9 V1.5's redundant 2nd built-in xenon TTL pre-flash (`0x0424F3FC` / `0x0424F64C`) while preserving 100% of native TTL metering accuracy, slow-sync, and red-eye logic — reducing built-in TTL capture from up to 3 pulses down to **1 metering pre-flash + 1 main flash** to prevent involuntary portrait eye-blinks across the ~8-frame (`~133 ms`) CMOS metering interval.
2. **#27 GX9-Exclusive Feature — Universal Built-in & Hotshoe Flash Exposure Lock (`MENU → ✨ → Exposure & Shutter → Flash Exp. Lock`: `OFF / Manual Key / Auto 1st Shot`, default `Manual Key`)**:
   - **0-Pre-Flash Instant Locked Firing Across Built-in Xenon & External M43 TTL Speedlights**:
     - **Built-in Xenon Flash**: Converts Shot #1's solved TTL Guide Number (`0x05F7DCD2`) into exact `Q8.8 EV` power ratio and routes Panasonic's Master `S2` Dispatcher (`0x04250CD8`) directly into the **0-pre-flash firing path (`0x0424EF94 → 0x0424F070`)**, penetrating Core-0's `S2`-latched `menu_cfg` copy (`[s2_pkt + 0x328][0xBF]`) and scaling the hardware IGBT discharge duration LUT (`0x0424DF9C`).
     - **External M43 TTL Hotshoe Speedlights (Panasonic / Olympus / Godox `0x55 0x09` protocol)**: Bypasses the 2-stage hotshoe pre-flash sequence (`0x0424D9CE`) and writes the locked `1/8 EV` power directly to the native M43 TTL main-flash wire byte (`0x0634F803 = (code << 1) | 1`).
   - **Zero-Conflict `AF/AE LOCK` Dual Action**: When flash is closed/off, short-pressing `AF/AE LOCK` passes 100% through to native AF/AE Lock; when flash is open & ready in TTL mode, **short-press (`< 0.40 s`)** toggles cyan armed **`● FEL --`** / amber locked **`● FEL 1/16`** centered directly beneath Panasonic's top-bar `⚡` flash icon (across both `864×480` LCD and `1280×720` LVF), while **long-press (`≥ 0.40 s`)** opens the 4-tab Floating Card without unlocking FEL; **`Auto 1st Shot`** auto-arms on flash open and locks automatically after Shot #1.
   - **Live Flash Adjust (`±EV`) Tracking & Hardware Safety Gates**: Adjusting stock Flash Adjust (`±1/3 EV` to `±3 EV`) scales output and HUD readout (`● FEL 1/16+0.3` → `● FEL 1/8`) in real time; survives xenon recharge windows, auto-unlocks within `~200 ms` on physical pop-down (even while the 300V capacitor remains charged `0x83`) or hotshoe power-off, and pauses/hides automatically in Electronic Shutter `[E]` / Silent Mode.
3. **`WFGD v1.0.7` — Playback-Safe Zero-Reload 3D LUT & FEL Persistence**:
   - Whitelists genuine Wi-Fi screens (`0x7001 / 0x7024 / 0x707C / 0x70A0`) under `top_state == 2` so dual-core `REC ↔ PLAY` transitions when pressing `[▶]` Photo Playback trigger **`0` unloads, `0 ms` instant 3D LUT & Live Waveform return, and 100% FEL lock retention**, while genuine Wi-Fi, BLE `Remote Wakeup` / sleep (`top_state` `{7, 8, 9}`), and soft power-off still restore all hooks (including all 10 flash callsites) byte-for-byte in `< 150 ms`.

| `Exposure & Shutter → Built-in 1-Preflash & Flash Exp. Lock` (`v1.0.2D`) | Pre-Shot Armed `● FEL --` Cyan Capsule Beneath Top-Bar `⚡` Icon |
|---|---|
| ![Flash Suite Menu](images/37_v102d_menu_flash_suite.png) | ![Live View FEL Armed Capsule](images/38_v102d_liveview_fel_armed.png) |

| Locked `● FEL 1/16` Amber Capsule (0-Preflash Instant Firing + Live `±EV`) | Factory Pure-Black `Version & Body Info [Ver.1.0.2D]` Screen |
|---|---|
| ![Live View FEL Locked Capsule](images/39_v102d_liveview_fel_locked.png) | ![Version & Body Info Ver.1.0.2D](images/40_v102d_version_body_info.png) |

---

## 0B. What's New in `v1.0.2C` (2026-12-29)

1. **#25 GX9-Exclusive Feature — Touch-Draggable Lumix-Native Live Luminance Waveform (`MENU → ✨ → Viewfinder & Display → Live Waveform`: `OFF / ON`)**:
   - **Zero-Frame-Drop Hardware `48×36` Spatial Grid**: Directly reads Venus Engine's `48×36` (`1,728`-zone) hardware spatial metering buffer (`0x05EC5F78` `+0x0880` Y / `+0x1600..+0x3100` RGB, honoring active `4:3 / 3:2 / 16:9 / 1:1` aspect ratio `0x06138470`) with **zero CPU YUV frame scanning** and **0% Live-View frame drop**, evaluated through the live Venus Display Pipe (`type == 0`) 28-segment tone curve (`gx9_ip_push_hook`) or active NOVA Look, `Cinelike D / V`, Tone Tuner, 9×9×9 hardware 3D LUT, B&W Optical Filter, and Digital ND preview dimming (`144` columns × `80` IRE rows, `0 / 25 / 50 / 75 / 100%` IRE graticule).
   - **100% Independent of Stock Histogram + `60+ fps` Touch Dragging**: Right-angled `158×92 px` semi-transparent smoked-black monitor (`RGB(100,100,100)` gray border when idle, Panasonic Amber-Yellow `RGB(255,192,0)` border when touched); works whether Panasonic's stock Histogram is **`ON` or `OFF`**, tracks Shooting OSD `g_disp_mode` (`0x07FD8226`), supports smooth rear-LCD dragging (`x=24..658, y=48..326`, zero `EVM Pool 0x44` leaks), and resets to default `(658, 314)` via **`[DISP.]`** or **double-tap** while the yellow border is lit (`~1.5 s`), persisting to `A:\GX9NM.CFG` & `A:\GX9BOOT.BIN`.
   - **Dual-Canvas Rear LCD (`864×480`) ↔ Rangefinder LVF (`1280×720`) Auto-Mapping & Cheek/Nose Guard**: Automatically maps `(658, 314)` on the `864×480` rear LCD to lower-right **`(954, 524)`** inside the `1280×720` rangefinder LVF `4:3` frame via live AVIO Plane-6 descriptor inspection (`0x05F8D890` / `0x05F8D9A0`) and a pixel-exact 2-slot High-DDR save-under compositor (`0x1B6A0000`), releases 100% of rear-LCD touches for **EVF Touchpad AF** (`0x05EC4158` / `0x05EC4168` / `0x05EC4650` / `gs[0x3C]`), and rolls back accidental nose/cheek swipes within `650 ms` before eye-sensor switchover.
2. **Closed-Loop Left-Rail `◀` + `▲/▼` Root-Tab Navigation Fix**:
   - Proactively pulses background `K_LEFT` while resting on NOVA's Left Root Rail (`NM_F_RAIL`) and verifies stock menu RAM state (`INLIST @ 0x07FD497C == 0 && STATE @ 0x07FD4976 == 27 && TAB @ 0x07FD4975 == target`) before releasing Plane 6 — permanently fixing the `v1.0.2A` bug where pressing `◀` onto `✨` then `▲` after a position-memory re-entry skipped `Playback (▶)` and entered `My Menu Setting`.

| `Viewfinder & Display → Live Waveform` (`v1.0.2C`) | Live Luminance Waveform on Shooting OSD (Stock Histogram OFF) |
|---|---|
| ![Live Waveform Menu Item](images/33_v102c_menu_waveform.png) | ![Live View Semi-Transparent Waveform](images/34_v102c_liveview_waveform.png) |

| `60+ fps` Touch-Drag Repositioning (Amber-Yellow Selection Border) | Factory Pure-Black `Version & Body Info [Ver.1.0.2C]` Screen |
|---|---|
| ![Touch Dragging Live Waveform](images/35_v102c_waveform_touch_drag.png) | ![Version & Body Info Ver.1.0.2C](images/36_v102c_version_body_info.png) |

---

## 1. Why `v1.0.2A`?

In `v1.0.0 – v1.0.2`, NOVA used the standalone full-screen card overlay UI and 3D physical film-canister shelf inherited from upstream GX80 NOVA. While functional, everyday shooting on real DC-GX9 hardware exposed four clear friction points:
1. **Visual & Interaction Disconnect**: Separate card typography, spacing, and extra launcher-home navigation felt foreign next to Panasonic's crisp stock LUMIX menu;
2. **Legacy Asset Bloat**: Carried ~360 KB of multi-layer card UI code, 3D film canister textures, unused Lumix S9 skin pictograms, and 10 unused font sizes;
3. **Input Latency (`7.04 Hz` / `142 ms` Cadence)**: Multi-pass offscreen blending followed by a full-screen `g_to_osd` format conversion and reliance on Panasonic's `7.04 Hz` periodic OSD timer introduced noticeable lag during rapid D-pad scrolling;
4. **Right-Column Status Clutter**: Category rows with icons still displayed trailing `ON`/value strings, `None / No LUT` rows displayed a misleading `ON`, and set-and-forget toggles (`Open NOVA with`, `Touch control`) occupied menu rows unnecessarily.

**`v1.0.2A` solves all four at once — fusing NOVA directly into Panasonic's stock `MENU` as the 7th Left-Rail Root Tab (`✨`)** while preserving **100% of `v1.0.2`'s 24 GX9-exclusive imaging, Digital ND, Half-Press Shake HUD, Gyro Valley Shutter, `AF/AE LOCK` Smoked-Glass Quick Floating Card, and Live-View USB Service Mode features**.

| Dimension | `v1.0.2` (Classic Standalone Card Edition) | `v1.0.2A` (Native Stock-Menu Fusion Edition) |
|---|---|---|
| **Menu Entry & Feel** | Separate full-screen card overlay starting on a 7-tab launcher home screen | **Integrated directly into Panasonic's stock `MENU` as the 7th root icon `✨`**, expanding 6 second-level categories immediately (plus Hold `MENU` ~0.55 s & position memory) |
| **Film Stock Picker** | 3D physical film canister shelf | **Fast, clean zebra-row text list** (consistent with `▶ Live LUT`; tap or press `SET` to apply) |
| **UI Footprint & Slimming** | Bundles `menu.o` + `can.o` + `ui.o` (`~162 KB`) + unpruned font/icon packs | **Strips `~360 KB` of legacy card code & unused fonts/icons**, embedding a self-contained `457`-glyph `34 px` factory-matched CJK+ASCII font |
| **Font & Icon Proportions** | Custom card font sizes & mixed-scale icons | **1:1 pixel-calibrated to stock GX9** (`34 px` menu font, `46×37` rail `✨`, `41–48×36–38` category icons, `34×33` `▶` submenu triangles) |
| **Frame Time & Flip Latency** | Multi-pass blend + full-screen `g_to_osd` + `7.04 Hz` (`142 ms`) stock timer | **`< 1.5 ms` single-pass direct `0xRRGGBBAA` draw + immediate `60 Hz` VBlank hardware latch**, zero flash, zero garble, zero SD stalls |
| **Hierarchy & Status Rules** | 7 tabs + nested cards + redundant right-side `ON` labels | **6 high-cohesion categories** (top-used pages fit 8 rows on 1 screen), strictly obeying Panasonic's *"icon / `▶` rows show no status; `None / No LUT / No recipe` show no `ON`"* rules |

---

## 2. Full GX9 QEMU Simulator Screenshot Tour (`v1.0.2A`)

> All 14 `864×480` screenshots below were captured directly from the 3-core Cortex-A7 GX9 QEMU hardware emulator executing genuine Panasonic DC-GX9 V1.5 firmware + `v1.0.2A` (`GX9LDR.BIN`).

### 1. Native Stock-Menu Rail Integration & Direct 6-Category Expansion

| Stock Panasonic `Rec` Menu with 7th Root Icon `✨` Stamped on Rail | Left Root Rail Focused on `✨` (Yellow Cutout) Directly Expanding 6 Categories |
|---|---|
| ![Stock Rail with NOVA Icon](images/19_v102a_stock_rail_nova_icon.png) | ![Rail Focus Expanding 6 Categories](images/20_v102a_rail_focus_6cats.png) |

| 2nd-Level Category Focus (Lumix `#FFB316` Amber Bar, Zero Right-Side `ON` Clutter) | 100% English Native Stock-Menu UI (`Colour & Film` – `Operation & System`) |
|---|---|
| ![Category Amber Highlight](images/21_v102a_cat_focus_amber.png) | ![100% English Native Menu](images/30_v102a_english_6cats.png) |

### 2. Colour & Film, Direct Text Film Picker, Flattened Recipes & Native Slider

| `Colour & Film` (Single-Page 8 Rows, 1:1 `34×33` `▶` Triangles & Linked Dimming) | `▶ Look` Direct Text List (3D Canister Art Removed; `无风格` Clean Without `ON`) |
|---|---|
| ![Colour & Film Single Page](images/22_v102a_cat0_colour_film.png) | ![Direct Text Film List](images/23_v102a_film_direct_list.png) |

| `▶ Film Recipes` Flattened 1-Tap List (6 Presets + Custom 1/2 Load & Save) | Native Panasonic Horizontal Slider Popup (Touch Drag, D-Pad & Dual Dials) |
|---|---|
| ![Flattened Film Recipes](images/24_v102a_recipes_flat.png) | ![Panasonic Horizontal Slider](images/28_v102a_slider_popup.png) |

### 3. Tone & Grain, Video, Native Choice Popups, Viewfinder & Version Info

| `Tone & Grain` (Submenus Grouped at Top + `1/2` Pill Scrollbar) | `Video & Bitrate` (Single-Page 8 Rows; `Frequency` Auto-Dimmed When Synchro Scan is OFF) |
|---|---|
| ![Tone & Grain](images/25_v102a_cat1_tone_grain.png) | ![Video & Bitrate](images/26_v102a_cat2_video_bitrate.png) |

| `Exposure & Shutter` + `Gyro Valley Shutter` Native Choice Popup (`ND alignment` Dimmed) | `Viewfinder & Display` (Frame Guides, Shake HUD, Clean OSD & Battery Readout) |
|---|---|
| ![Exposure Choice Popup](images/27_v102a_expo_choice_popup.png) | ![Viewfinder & Display](images/29_v102a_cat4_viewfinder.png) |

| `Operation & System` + `USB Mode` Popup (Redundant Trigger/Touch Rows Pruned) | `Version & Body Info` (Factory Pure-Black `Version Disp.` Style: `Ver.1.0.2A`) |
|---|---|
| ![Operation & System USB Popup](images/31_v102a_system_usb_popup.png) | ![Version & Body Info Ver.1.0.2A](images/32_v102a_version_body_info.png) |

---

## 3. Native Stock-Menu Interaction & 1:1 Pixel Calibration

### 1. Dual Entry + Smart Menu Position Memory (`A:\GX9NM.CFG`)
- **Circular Left-Rail Navigation**:
  - Open Panasonic's stock `MENU` — the Left Root Rail lists `Rec 📷`, `Video 🎥`, `Custom 🔧c`, `Setup 🔧`, `My Menu 👤★`, `Playback ▶`, and **`NOVA ✨`**.
  - Pressing `▼` from `Playback ▶` transitions seamlessly onto `NOVA ✨` and immediately expands NOVA's 6 categories; pressing `▲` from `NOVA ✨` steps cleanly back onto `Playback ▶` (with multi-tick `g_nm_swallow` key-hold protection across `60–160 ms` physical button presses so it never skips a tab); pressing `▼` from `NOVA ✨` wraps smoothly back to top `Rec 📷`.
  - Direct capacitive touch on any stock rail tab or `✨` switches tabs in a single tap.
- **Zero-Flash Position Memory (`A:\GX9NM.CFG`)**:
  - If you exited `MENU` while inside NOVA, pressing `MENU` again swaps Plane 6 to NOVA's pre-rendered framebuffer on the **very first stock Plane-6 commit (`0` frames of stock menu flash)**, restoring your exact category and row;
  - If you last exited from a stock Panasonic tab (`Rec`, `Setup`, etc.), short-pressing `MENU` opens that stock tab as usual;
  - Regardless of last position, **holding `MENU/SET` (~0.55 s)** in Live View always opens NOVA directly.
- **Live-View Quick Floating Card Preserved**:
  - Holding **`AF/AE LOCK` (~0.4 s)** in plain Live View continues to open the left Smoked-Glass Quick Film / LUT / Recipe Floating Card (short press = 100% native AF/AE Lock).

### 2. 1:1 Pixel Calibration Against Genuine Stock GX9 Screenshots

Every visual element in `v1.0.2A` was measured pixel-for-pixel against raw Plane-6 dumps of the stock DC-GX9 V1.5 firmware and calibrated via smooth bilinear resampling (`nm_resample_s9_bilinear`) and 4× vertical supersampling:

| UI Element | Stock GX9 Measured Size | `v1.0.2A` Calibrated Size | Implementation |
|---|---|---|---|
| **Menu Body Font** | Native vector gothic (`58 px` row pitch) | **`34 px` anti-aliased CJK+ASCII font** | Self-contained `457`-glyph 4-bit RLE table (`gx9_natmenu_font.inc`), O(1) ASCII + binary-search CJK |
| **Left Root Rail `✨` Icon** | `45–56 × 34–42 px` (centered at `x=60`) | **`46 × 37 px`** (`51×38` box at `y=385..422`) | Pre-baked 8-bit coverage mask; stamped in stock `RGB(100,100,100)` gray when inactive, bright white inside yellow cutout when active |
| **2nd-Level Category Icons (6)** | `43–53 × 34–38 px` (stock `[+/-] Exposure` = `43×36 px`) | **`41–48 × 36–38 px`** (`Exposure & Shutter` = exact **`43×36 px`**) | Per-icon optical fill calibration `{100%, 112%, 117%, 102%, 112%, 98%}` with bilinear resampling |
| **3rd-Level Leading `▶` Triangle** | `35 × 33 px` (`x=150..184`, text at `x=192`) | **`34 × 33 px`** (`x=150..183`, text at `x=192`) | 4× vertical subpixel supersampled triangle (`nm_osd_tri_right`) |

---

## 4. Byte-Level Slimming Breakdown (`~360 KB` Legacy Bloat Stripped)

`tools/build_gx9_natmenu.py` strips retired UI objects and prunes unused font/icon blobs at build time:

| Component | Legacy Size | `v1.0.2A` Size | Reduction & Details |
|---|---|---|---|
| **Legacy Card UI + 3D Canister Shelf + S9 UI** (`menu.o` + `can.o` + `ui.o`) | `~162,000 B` (`102 KB + 40 KB + 20 KB`) | **`2,208 B`** (`ui_stubs.o`) | **`-98.6%` (`~160 KB` removed)**: Retires multi-layer card renderer, 3D film canister art, curve preview panels, and S9 skin code |
| **Primary Font & Icon Pack** (`asset_blob`) | `134,272 B` | **`35,165 B`** | **`-73.8%` (`99,107 B` removed)**: Strips 84 unused Material icons & 10 unused legacy fonts, keeping only 3 compact fonts for the Live-View Quick Card & HUD capsules |
| **S9 Vector Pictogram Pack** (`asset_blob_s9`) | `100,668 B` | **`3,020 B`** | **`-97.0%` (`97,648 B` removed)**: Strips 75 unused large pictograms, keeping only active rail & category vector icons |
| **Total Legacy UI Code & Graphics Pruned** | `~396.9 KB` | **`~40.4 KB`** | **`~356.5 KB` (`~360 KB`) of legacy UI & graphic bloat eliminated** |
| **New Native Stock-Menu Engine + Embedded `34 px` Font** | — | `gx9_natmenu.inc` + `457`-glyph `34 px` 4-bit RLE font (`~328 KB` `.rodata`) | Zero-SD-latency self-contained menu rendering while keeping total `GX9LDR.BIN` at a lean **`1,349,204 B` (`1.29 MB`)** |

- **Zero ThreadX Stack Bloat & Static `0 VFP` Hardware Safety Gate**:
  - Glyph/icon decode scratch buffers (`g_nm_glyph_buf`, `g_nm_icon_buf`) reside in static `.bss` (`0` large stack frames on `Task 0x08` or AVIO hooks);
  - All 17 object modules compile with `-mfloat-abi=soft` and pass an automated `arm-none-eabi-objdump -d` gate asserting **`0` VFP/NEON instructions**.

---

## 5. Performance Engineering: `< 1.5 ms` Single-Pass Render + `60 Hz` VBlank Flip

```mermaid
flowchart LR
    A["D-Pad / Dial / Touch Input"] --> B["Single-Pass Direct 0xRRGGBBAA Draw (<1.5 ms)"]
    B --> C["Per-FB Left-Rail Cache + x=124..863 DCCMVAC Only"]
    C --> D["0x0405F1BA Update Plane 6 + 0x0408D25C VBlank Latch + 0x0406122E(2) Kick"]
    D --> E["Tear-Free Display on Next 60 Hz VBlank (~16.7 ms)"]
```

1. **Single-Pass Direct `0xRRGGBBAA` OSD Rendering (`< 1.5 ms / frame`)**: Draws zebra rows, `#FFB316` highlight bars, and 8-bit anti-aliased glyphs directly into hardware Plane-6 format with zero intermediate canvas and zero `g_to_osd` conversion pass.
2. **Per-Framebuffer Rail Caching + Active-Column `DCCMVAC`**: Static left-rail pixels (`x=0..123`) are cached per buffer via `g_nm_fb_rail_tag[2]`, and D-cache clean (`DCCMVAC`, clean without invalidate) runs strictly over `x=124..863`, saving **`~1.22 MB`** of redundant writes per frame and keeping both buffers warm in L1/L2 cache.
3. **True `60 Hz` Hardware Plane-6 Latch (`0x0405F1BA + 0x0408D25C + 0x0406122E(2)`)**: Replicates Panasonic's full `AVIO_PLANE_SetOsdDisplaySource` (`0x0405F850`) sequence — updating the Plane-6 source bank, arming the VBlank hardware latch flags (`0x05EC40F0/F4/FC = 1`), and waking the AVIO VBlank task immediately rather than waiting up to `142 ms` for the `7.04 Hz` periodic stock timer.
4. **Physically Isolated High-DDR Framebuffers, Dual-Core SMP Hardening & Full Bluetooth/Wi-Fi Coexistence (`WFGD v1.0.5`)**:
   - `NOVA_FB0 (0x1B440000)` and `NOVA_FB1 (0x1B7D0000)` are physically isolated from Live-View `NOVA_HUD_PA (0x1B100000 / 0x1B2A0000)` in unused High DDR (`0x0AC00000..0x0BB53FFF`), 100% outside Core-3 Linux (`0x00200000..0x03DFFFFF`) for zero-conflict always-on Bluetooth (`蓝牙 ON`), BLE Remote Wakeup (`top_state` `{7, 8, 9}`), and automatic post-Wi-Fi hot-reload once Core-3 reaches `1/1/x/4`;
   - Removes the `g_nm_in_self_flip` bypass window across all 3 AVIO Plane-6 hooks so concurrent `7.04 Hz` stock commits on dual-core Cortex-A7 SMP can never leak a stock menu frame mid-scroll, and holds the clean NOVA frame via `g_nm_closing_ticks` until the exact VBlank where stock commits a clean Live-View OSD buffer.
5. **Deferred Idle-Live-View SD Persistence**: Zero synchronous FAT writes ever occur while browsing or adjusting menus; dirty configs flush cleanly in the background after returning to idle Live View.

---

## 6. Complete Table of UX Adjustments & 6-Category Menu Map

### 1. Summary of Every UX & Logic Adjustment

| Adjustment Area | Previous Behavior | `v1.0.2A` Behavior |
|---|---|---|
| **Top-Level Structure** | Standalone 7-tab card UI | Reorganized into **6 high-cohesion 2nd-level categories** (`Colour & Film` and `Video & Bitrate` fit cleanly on **1 single 8-row screen** with zero paging) |
| **Right-Side Text on Category / `▶` Rows** | Showed `ON`, look names, or version strings next to category headers | **Removed completely** — matching Panasonic's strict rule that rows with a leading category icon or `▶` open a sub-page and never display right-side status |
| **`ON` Next to `None / No LUT / No recipe`** | Displayed `ON` next to `无风格` / `无 LUT` when disabled | **Removed** — disabled state is completely clean; `ON` appears exclusively next to an active preset |
| **Film Simulation Picker (`▶ Look`)** | 3D physical canister shelf | **Clean zebra-row text list** matching `▶ Live LUT` |
| **Film Recipes (`▶ Film Recipes`)** | Multi-level sub-pages | **Flattened 1-tap list** (`No recipe` + 6 built-in recipes + `Custom 1/2` + `Save to Custom 1/2`) with **strict 3-way mutual exclusion** across Look / Live LUT / Recipe |
| **`Open NOVA with` Row** | Dedicated menu setting | **Removed from menu; feature always active** (`MENU → ✨` + Hold `MENU` ~0.55 s both active) |
| **`Touch control` Row** | Dedicated toggle row | **Removed from menu; full touch enabled by default** (row tap, rail switch, scrollbar step, slider drag, `0` `EVM Pool 0x44` leaks) |
| **`USB Mode / Shake HUD / Valley Shutter`** | Blind tap-to-cycle rows | **Upgraded to native Panasonic vertical `IT_CHOICE` popups** showing all choices clearly |
| **Dependent Child Settings** | Always bright white even when parent feature was OFF | **Panasonic Linked Dimming**: grays out `ND alignment` (`Digital ND=OFF`), `Outside the frame` (`Frame guide=OFF`), `Frequency` (`Synchro Scan=OFF`), and `Film variant` (`--` when unavailable) with explanatory toast |
| **Hold `AF/AE LOCK` vs. Screen Lock** | Early slim draft collided with screen lock | **Cleanly separated + upgraded 4-Tab Live-View Floating Card**: Hold `AF/AE LOCK` (~0.4 s) opens `Recipe \| Film \| LUT \| Tone` (real-time WYSIWYG Live-View tuning for Tone Tuner, 8-Band HSV `±60°` Colour Mixer Saturation & Hue, Split Toning, B&W Filter, Texture & AWB Lock; redundant `DISP. Live Preview` removed from main-menu popups); `Screen & Key Lock` unlocks via **Hold `MENU` (~0.6 s)** |
| **`Version & Body Info`** | Occupied a separate top-level tab | Placed at the end of `Operation & System`, rendered in **authentic pure-black Panasonic `Version Disp.` style** with orange badges (`Ver.1.0.2A`, `Ver.1.5`, hardware shutter count, live battery `% + V`) |

### 2. Full 6-Category Menu Map (`v1.0.2D`)

| 2nd-Level Category | Items (Top to Bottom) |
|---|---|
| **1. `Colour & Film`** (`色彩与胶片`)<br>*(8 items — 1 single page)* | `▶ Look` · `▶ Live LUT` · `▶ Film Recipes` · `Strength` · `Film variant` · `Film WB` · `WB warmth` · `WB tint` |
| **2. `Tone & Grain`** (`影调与颗粒`)<br>*(11 items — submenus grouped at top)* | `▶ Tone tuner` · `▶ Colour mixer` · `▶ Split Toning` · `Cinelike curve (OFF / Cinelike D / Cinelike V)` · `B&W colour filter` · `Grain (photos)` · `ISO Grain Atten` · `Texture (video / live)` · `Organic IQ` · `Super-Fine JPEG (95%/98%)` · `Lock AWB` |
| **3. `Video & Bitrate`** (`视频与码率`)<br>*(8 items — 1 single page)* | `Remove 29:59 limit` · `4K bitrate (Stock 100M/125M/150M/200M)` · `FHD 60p bitrate (Stock 28M/42M)` · `Open Gate (4:3 30p)` · `4K 24p (True 24.00p)` · `V-Log View Assist` · `Synchro Scan` · `Frequency` |
| **4. `Exposure & Shutter`** (`曝光与快门`)<br>*(12 items)* | `Exposure comp. in M` · `ETTR Highlight Protect` · `Digital ND (ND2–ND8)` · `ND alignment (Handheld/Tripod/Background)` · `Gyro Valley Shutter (OFF/Smart Slow SS/Always 300ms/Short 120ms)` · `Min. shutter speed` · **`Built-in 1-Preflash (OFF/ON)`** *(`v1.0.2D`)* · **`Flash Exp. Lock (OFF/Manual Key/Auto 1st Shot)`** *(`v1.0.2D`)* · `ISO Auto min. (photo)` · `ISO Auto max. (photo)` · `ISO Auto max. (video)` · `▶ Exposure offset adjust` |
| **5. `Viewfinder & Display`** (`取景辅助与显示`)<br>*(13 items)* | `Frame guide` · `Outside the frame` · `Safe area` · `Composition Guides` · `Half-Press Shake HUD (OFF/Standard/Relaxed/Sensitive)` · **`Live Waveform (OFF/ON)`** *(`v1.0.2C`)* · `Battery Readout` · `Status chip in live view` · `Red frame while recording` · `Silent Shutter Flash` · `Clean level gauge` · `Compact histogram` · `▶ Night mode (LCD/EVF)` |
| **6. `Operation & System`** (`操作与系统`)<br>*(10 items)* | `Quick LUT card (Hold AF/AE LOCK)` · `Before/After (Hold DISP./Fn1)` · `Screen & Key Lock` · `Boot Default Mode` · `Save Current as Boot Default` · `Restore Boot Default` · `USB Mode (PC Storage/Service USB)` · `Language (简体中文/English)` · `Reset NOVA settings` · `▶ Version & Body Info (Ver.1.0.2D)` |

---

## 7. Installation, Upgrading & Running the Emulator

### 1. Installing or Upgrading on Real DC-GX9 V1.5 Hardware
1. Download **`GX9-NOVA-v1.0.2D.zip`** and copy `SD/GX9LDR.BIN`, `SD/NOVAZH.BIN`, and `SD/NOVALUTS.BIN` to the root of your SD card *(upgrading from `v1.0.1`, `v1.0.2`, `v1.0.2A`, or `v1.0.2C` only requires overwriting **`GX9LDR.BIN`**, `1,377,620` bytes, `SHA-256: 14bb323e4335773b6233c2065bbb8df5b1fe615921249c15e1785b0907204b85`; keep `NOVAZH.BIN` and `NOVALUTS.BIN` on the card as `NOVAZH.BIN` is used by the Live-View `AF/AE LOCK` Floating Card and HUD chips)*.
2. Power the camera **OFF**, **remove the battery for 5–10 seconds** to clear previous DRAM self-refresh state, reinsert the battery and SD card, and load NOVA once via the Android USB-OTG APK or Desktop RAM Loader *(V2 Permanent SD Auto-Boot Base users simply power ON after reinserting the battery — no PC/phone needed)*.
3. Press `MENU`, select the 7th root tab **`✨`**, verify **`NOVA Firmware [Ver.1.0.2D]`** under `Operation & System → Version & Body Info`; `Built-in 1-Preflash (ON)` and `Flash Exp. Lock (Manual Key)` under `Exposure & Shutter` are enabled out of the box.

### 2. Launching `v1.0.2D` in the GX9 QEMU Virtual Camera Emulator
```bash
./tools/run_nova_natmenu.sh
```
Runtime virtual NAND flash is refreshed automatically from a clean master image on each launch so force-closing the QEMU window never corrupts virtual EEPROM, while all NOVA settings and last menu cursor position persist automatically on the virtual SD card image.
