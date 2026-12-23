# In-Camera Hardware Digital ND (`ND2` – `ND8`) Guide

**English** | [简体中文](zh/DIGITAL_ND.md)

Introduced in **`GX9 NOVA V1.0.1`**, **Digital ND** brings genuine in-camera multi-frame slow-shutter simulation and motion smoothing to the **Panasonic LUMIX DC-GX9 (Firmware V1.5)** — running **100% in volatile RAM** with **zero firmware flashing** and **100% native Venus Engine hardware accumulation**.

| `Exposure → Digital ND` (`NEW` in V1.0.1) | Live View Dimming, `• ND8` Capsule & 8-Petal Progress HUD |
|---|---|
| ![Digital ND Menu](images/15_nova_digital_nd_menu.png) | ![Digital ND Live View Progress](images/16_emu_digital_nd_petals.png) |

---

## 1. How to Use Digital ND

### 1.1 Supported Camera Settings & Activation Rules
To protect normal shooting workflows and prevent conflicts with incompatible stock pipelines, Digital ND activates **only** when all of the following conditions are met:

- **Exposure Mode**:
  - **Aperture-Priority (`A` mode)** *(primary everyday entry)*, **OR**
  - **Scene Guide `SCN 17`** (*Handheld Night Shot*, retaining native self-timer behavior).
- **Image Quality**: **`JPEG` only** (`Fine` or `Standard`; **`4:3 L` `5184×3888` Fine JPEG** strongly recommended, and required for `Background` alignment). *Automatically bypassed if `RAW` or `RAW+JPEG` is selected.*
- **Drive Mode**: **Single Shot** *(automatically bypassed in Burst `H/M/L`, 4K Photo, Post Focus, Auto Bracket, or stock Multiple Exposure)*.
- **Shutter & Flash**: **Electronic Shutter (`ESHTR`)** recommended; **built-in/external flash closed/off**; not recording video.
- **Stabilization**: **Keep stock Dual I.S. / B.I.S. turned `ON`**.
- **Open Gate Check**: Make sure **`NOVA → Video → Open Gate`** is set to **`Off`** so still-photo Live View previews the full uncropped `5184×3888` 4:3 sensor field of view.

### 1.2 Step-by-Step Shooting Workflow
1. Set the camera dial to **`A`**, select **Single Shot**, **Electronic Shutter**, and **`4:3 L` Fine JPEG** (optionally pair with `NOVA → Looks → JPEG Quality: Super-Fine 98%`).
2. Long-press **`MENU/SET`** (~0.6 s) to open NOVA, then navigate to **`Exposure → Digital ND`** (`曝光 → 数字 ND`):
   - Choose **`ND2`**, **`ND4`**, **`ND6`**, or **`ND8`**.
   - **Important**: The number indicates the **exact target merged frame count (`2`, `4`, `6`, or `8` frames)** — equivalent to **`~1 / 2 / 2.6 / 3 EV`** of motion smoothing and shadow-noise reduction.
3. Directly below it, set **`ND alignment`** (`ND 对齐`) for your support and scene:
   - **`Handheld`** (`手持`, default) — everyday handheld shooting with static majority background;
   - **`Tripod`** (`三脚架`) — tripod, clamp, or solid surface (zero translation crop);
   - **`Background`** (`背景优先`, calibrated for `4:3 L` `5184×3888`) — scenes with large areas of flowing water, waves, or moving crowds alongside textured static rocks/shore.
4. Close the NOVA menu:
   - Live View **dims automatically** via GX9's hardware AVIO display gamma LUT (`n^(-1/2.2)`) to preview the multi-frame density cue (menus, the Quick LUT Card, Playback `▶`, Night Mode, and Before/After bypass automatically restore normal display brightness).
   - Confirm the **`• ND2 / ND4 / ND6 / ND8`** status capsule at the top-left of Live View.
5. Half-press the shutter to focus, then **press the shutter once** and hold your framing steady until the **central 8-petal translucent progress indicator (`Hold steady` / `请保持稳定`)** finishes counting down:
   - **`N + 1` Capture, Frame-1 Settling Discard**: The camera captures **`3 / 5 / 7 / 9` physical frames**, discards the **1st settling exposure** (absorbing shutter-button press vibration and initial O.I.S./IBIS transition), and hardware-merges **Frames `2 .. N+1`** (`2 / 4 / 6 / 8` frames) into a single JPEG (`MergedImages = N` in EXIF MakerNotes).
   - **Single Iris Cycle & Single Shutter Click**: When stopped down on compatible M43 lenses, the aperture blades stop down **once** before Frame 1 and reopen **once** after Frame `N+1` (eliminating per-frame iris chatter). Electronic shutter plays **only the first shutter sound** and mutes the remaining exposures.
6. When finished with slow-shutter photography, set **`Exposure → Digital ND`** back to **`Off`**.
   - *Boot Safety*: Digital ND resets to **`Off`** on a fresh RAM boot (after battery removal) or `Reset NOVA settings` so you never accidentally shoot 9-frame bursts; it stays active across normal power-switch `OFF`/`ON` cycles while the battery remains inserted.

---

## 2. Recommended Settings & Best Practices

### 2.1 The Golden Shutter Window for Silky Waterfalls & Streams (`1/15s – 1/50s`)
The single most important factor for smooth, continuous water trails is **per-frame shutter speed (`Tv`) relative to the GX9's `~90–96 ms` full-sensor readout interval**:

| Shooting Scenario | Recommended Camera Settings | Per-Frame `Tv` | `ND8` Equivalent Motion | Expected Visual Result |
|---|---|---|---|---|
| **Forest Streams, Waterfalls, Fountains, Waves** *(Golden Sweet Spot)* | `A` mode · **`ISO 100–200`** · **`F8 – F14`** *(shade / overcast / canyon / golden hour)* | **`1/15s – 1/50s`** (`20–66 ms`) | **`~0.2s – 0.5s`** | **Smooth, silky continuous water ribbons**: each frame stretches droplets enough to bridge the sensor readout gap, while Dual I.S. keeps single frames crisp. |
| **Dusk / Blue Hour / Moving Clouds / Crowds** | `A` mode · `ISO 100–400` · `F5.6 – F11` *(brace elbows or use railing/tripod)* | **`1/4s – 1/15s`** | **`~0.5s – 2.0s`** | **Misty water & smoothed pedestrians/clouds** (`Tripod` + 2s timer recommended below `1/8s`). |
| **Static Low-Light / High-ISO Shadow Denoising** | `A` mode · `ND4` or `ND8` · `Organic IQ` + `Super-Fine JPEG 98%` | **`1/20s – 1/80s`** | `4` or `8` frame stack | **`1.0 – 1.5 EV` cleaner shadows** ($\sqrt{N}$ random noise reduction) without tripod setup. |
| **Harsh Midday Sun Without Glass ND** *(Avoid for Waterfalls)* | Even at `ISO 100 + F16`, bright sun forces `1/500s – 1/2000s` | `1/500s – 1/2000s` (`0.5–2 ms`) | Only `4–16 ms` total light over `~0.75 s` | **Stroboscopic stepped droplets** (see [Limitations](#3-limitations--physical-boundaries) — add a light optical filter or wait for shade). |

### 2.2 Choosing the Right `ND Alignment` Mode

| Alignment Mode | When to Use It | How It Works |
|---|---|---|
| **`Handheld` (`手持`)** *(Default)* | Everyday handheld scenes where **static background occupies >50% of the frame** (streets, architecture, distant streams, clouds) or intentional gentle panning. | Aligns adjacent retained frames (`2..N+1`) using 12-zone hardware motion vectors (2D consensus, X-only horizontal fallback, and 2D medoid recovery on moderate `2–12 px` shifts), fitted inside the ISP's `X ±129 px, Y ±97 px` crop margin (`4:3 L`). |
| **`Background` (`背景优先`)** | **Waterfalls, surf, or wide streams (`4:3 L` `5184×3888`)** where moving water covers up to ~65–75% of the frame, either **handheld (`ND8`)** or resting on a **fixed support with the `12-35mm F2.8`**. | 1. On **`ND8` (`4:3 L`)**, separates a slower minority static-rock layer from a dominant horizontal water layer across ≥5 consistent pairs.<br>2. On **`DG 12-35mm F2.8` (`ID 0x1033`)** when stationary, cross-checks 3-axis gyro ring slots, `1.6875 MHz` hardware clock, body roll, lens O.I.S. span, and persistent stationary zone IDs to **veto false whole-frame water tracking** across `ND2 / ND4 / ND6 / ND8` (including reversing surf). |
| **`Tripod` (`三脚架`)** | **Any tripod, clamp, wall, or tabletop shot** (pair with **2-second self-timer**), especially with lenses other than `12-35mm F2.8`, ultra-slow exposures (`≥ 0.8s`), or >85% water fill. | Forces exact **`(0, 0)` zero-shift accumulation** across all `N` frames — 100% immune to foreground motion mis-tracking on every lens and shutter speed. |

### 2.3 Practical Framing & Colour Tips
- **Include ~25–30% Textured Static Anchors**: When shooting handheld or in `Background` mode, compose so textured rocks, tree bark, moss, or brickwork sit inside part of the frame. Avoid filling 95% of the frame with featureless white water when not in `Tripod` mode.
- **Stack with Film Recipes, Real-Time `.cube` LUTs & `JPEG 98%`**: Digital ND runs upstream in the Venus M5 YUV compositor, so **all 87 built-in Film Stocks, SD-card `.cube` Real-Time LUTs, Split Toning, B&W Filters, Organic IQ, and Super-Fine JPEG 98%** apply seamlessly to the final merged image.
- **Protect Bright Foam with `ETTR Highlight Protect`**: White waterfall foam clips easily in daylight; enabling `Exposure → Highlight Protect (Light / Standard)` automatically biases exposure down by `-0.7` to `-1.0 EV` when the 128-bin hardware histogram detects near-clipping highlights.

---

## 3. Limitations & Physical Boundaries

1. **Does Not Block Per-Frame Photons Like Optical Glass ND**:
   - Digital ND averages `N` standard exposures; it cannot prevent an overexposed single frame from clipping to white. Under midday sun, stop down (`F8–F16`) and use `ISO 100` (electronic shutter reaches `1/16000s`). If a single frame still clips or is forced past `1/250s` while you want silky water, pair Digital ND with a light physical CPL or ND8 filter.
2. **Readout Cadence (`~90–96 ms`/frame) & Fast-Shutter Stroboscopic Gaps (`1/500s – 1/2000s`)**:
   - Full-sensor 20 MP electronic-shutter readout + Venus pipeline transfer takes **`~90–96 ms` per frame** (~10.5 fps).
   - Raising shutter speed from `1/100s` (`10 ms`) to `1/1000s` (`1 ms`) eliminates single-frame blur, **but 9 physical frames still span `~0.75 s` total** (`8` readout intervals).
   - At `1/500s – 1/2000s`, the sensor only collects light for `1–2%` of that `0.75 s` window and is blind for `~88–94 ms` between frames. Fast droplets or car taillights will render as **8 discrete frozen beads / stepped echoes** rather than a continuous streak — the same sampling physics seen on commercial multi-frame Live ND cameras at high shutter speeds.
3. **JPEG-Only Output (`RAW` Bypassed)**:
   - Hardware multi-frame blending uses Panasonic's Venus M5 YUV domain engine; `RAW` and `RAW+JPEG` automatically fall back to normal single-frame capture. Use `4:3 L` Fine JPEG + `NOVA → Looks → JPEG Quality: 98%` for maximum tonal smoothness.
4. **Fixed `N`-Frame Policy & Global 2D Translation Alignment Limits**:
   - By design, Digital ND **always merges the exact `N` frames selected** (`2 / 4 / 6 / 8`) and never silently drops frames behind your back.
   - Inter-frame alignment adjusts **global 2D `(X, Y)` crop offsets** within the native ISP overscan margin (`X ±129 px, Y ±97 px` at `5184×3888, zoom ≈ 4301`). It **cannot correct**:
     - Single-frame intra-exposure motion blur (hand shake exceeding Dual I.S. during one exposure);
     - In-plane camera roll rotation (`Δθ`) or perspective/parallax shear between near foreground and far background;
     - Unbraced hand jumps or repetitive 1D textures (e.g., pure vertical bars with no horizontal landmarks) where fewer than half of the 12 zones reach consensus — unaligned pairs retain zero relative step and leave double-edge ghosting on static edges.
5. **Current Calibration Scope of `Background` Mode**:
   - `Background` alignment is calibrated exclusively for **full-resolution `4:3 L` (`5184×3888`)** output (smaller sizes or other aspect ratios fall back to standard alignment).
   - Two-layer relative motion separation (`gx9_nd_background`) targets **`ND8` horizontal motion** where ≥2 static zones and a consistent slower layer exist across ≥5 pairs.
   - Read-only gyro + lens O.I.S. stationary-mount veto (`gx9_nd_still.inc`) is currently calibrated and enabled only for **`LUMIX G X VARIO 12-35mm F2.8` / `II` (`Lens ID 0x1033`, `12–35 mm`)** in `A` mode with inter-callback intervals **`≤ 800 ms`** (single-frame shutter faster than `~0.75 s`, bounded by the firmware's 30-slot `960 ms` gyro ring buffer) and either unidirectional drift or clear bidirectional `±192`-unit reversals (`≥ 12 px`) with ≥2 persistent stationary region IDs (small continuous sub-threshold oscillations `< 12 px` may still be followed). For all other lenses or `≥ 0.8 s` exposures on a fixed support, select **`Tripod`** mode directly.

---

## 4. Engineering Difficulty & Reverse-Engineering Deep Dive (`★★★★☆` High Complexity)

Implementing **real, hardware-accelerated Digital ND** on the DC-GX9 V1.5 — inside **100% volatile RAM**, with **zero firmware symbols, zero Panasonic SDK, and zero NAND modification** — was by far the hardest engineering challenge in `gx9-nova`, requiring **17 iterative builds (`T1–T2`, `R1–R15`)**, custom QEMU Cortex-A7 + virtual ISP test harnesses, and **hundreds of instrumented real-camera test exposures**.

Below are the **six core technical barriers** that make genuine in-camera Digital ND vastly harder than a menu/HUD mock or an uncompressed desktop frame stacker:

### 4.1 Why CPU Pixel Stacking Is Impossible — Unlocking the Venus `M5` Hardware Compositor
- On GX9's closed-source ThreadX SMP RTOS (`program.bin`, base `0x03E80000`), full-resolution capture buffers reside in Venus Engine ASIC memory (`Bank-5/6`, `0x50000000` / `0x60000000`) in proprietary packed RAW / tiled YUV layouts. Summing `8 × 20 MP` images on the ARM Cortex-A7 CPU would corrupt tiled planes, thrash caches, and stall the camera for seconds.
- **Solution**: We reverse-engineered Panasonic's internal **`M5` hardware multi-frame compositor** (used internally by `SCN 17`) and hooked its 6-slot asynchronous hardware submission queue (`0x040EB238` $\to$ `0x040EB250`, `0x84`-byte parameter descriptors). Stock `M5` applies a nonlinear ghost-rejection ramp (`p[12..20] = {0, 32, 64, ..., 256}`) that **erases moving objects** — the exact opposite of an ND filter! By verifying the sequential running-average weight schedule $p[10] = 256 - \lfloor 256/m \rfloor \in \{128, 171, 192, 205, 214, 220, 224\}$ and flattening the primary blend curve to `{256 × 9}`, we turned Venus `M5` into a **true linear equal-weight `1/N` hardware accumulator** that preserves silky motion trails at full 20 MP speed.

### 4.2 Direct `A`-Mode Entry, Breaking the 6-Frame Ceiling to `1 + 8 = 9` Frames, & Frame-1 Discard
- Stock `A` mode (`capture type 0x100`) never invokes `M5` (`0x700`), while stock `M5` hardcodes a **6-frame ceiling** across shutter limits, motion-tracker counters (`0x05ECDF88` saturates at `6`), and crop-offset arrays — and freely discards frames whenever shake occurs (sometimes merging only 2 frames when the user asked for 6).
- Furthermore, real-camera optical telemetry (`R8`) revealed that **Frame 1 $\to$ Frame 2 suffers severe initial displacement** from shutter-button finger release and exposure-start Dual I.S. re-centering.
- **Solution**:
  - Upgraded eligible `A`-mode single captures to `0x700` on the fly (`0x04239056`), expanding the physical capture count to **`N + 1` (`3 / 5 / 7 / 9` frames)** via `0x041905D4/5F6`;
  - Configured the `M5` selector (`0x041DC192`) to **skip index `0` (Frame 1)** and force exact contiguous retention `[1, N]` (letting stock cleanup safely free handle `0`);
  - Drained all 9 hardware tracker callbacks before `0x05ECDF88` saturation could drop pairs `6→7`, `7→8`, and `8→9`, and injected a naked Thumb-2 pointer-redirection shim at `0x041E8A26` (`gx9_nd_shift_source`) because stock `params + 0x0A` only has room for 6 `(X, Y)` pairs before colliding with the `zoom` scale halfword at `params + 0x22`!

### 4.3 Mechanical Iris Burst Hold (`1/1` vs `9/9`), Dual I.S. / APU Servo Coexistence, & Single Shutter Sound
- In `A` mode stopped down to `F5.6–F11`, stock firmware drove the lens aperture motor shut (`B0D2/B2D2`) and wide open (`B0D7/B2D7`) on **every single exposure (`9/9` cycles)** — causing loud mechanical clatter, mechanical vibration, and `~1.7–2.2×` slower frame intervals.
- **Solution & Deep Stabilizer Audit**:
  - Hooked the M43 lens-script burst-hold predicates (`0x0406315A` / `0x040E2116`) after validating protocol support (`D6A8` / `D932`, including `14-42 II` unpacked transition after `B189`) so stopped-down bursts execute **1 iris stop-down and 1 iris reset** across all `N+1` frames, while muting electronic shutter audio requests `2..N+1`.
  - Reverse-engineered both the dedicated **`APU` fixed-point IBIS coprocessor** (`MMIO 0x7C1C0000`) and the lens O.I.S. burst latch (`0x05ECB310`): proved in ARM RAM QEMU (`R13_hold`) that while aperture hold transitions Dual I.S. `< 100 mm` retained frames from `(mask=7, mode=2)` to `(mask=4, mode=0)` (pinning Body X/Y dynamic translation to `< 2 µm` so Lens O.I.S. runs continuously across frames without per-frame exposure-start centering jumps, while `APU_CMD 0x70658 = 7` keeps all 3 voice-coil requests active and Body Roll + Lens O.I.S. continue compensating), non-OIS primes (`[0x06352E24] = 4`) retain full 5-axis `mask = 7` throughout. Preserving native servo ownership avoided double-compensation blur and lens UART desync.

### 4.4 Anisotropic `2:1` Motion-Tracker Calibration & 2D Medoid Consensus Recovery
- Reverse-engineering `0x041BB37C` / `0x041C6682` uncovered a subtle hardware trap: although stock `0x041BB274` reports `(2, 2)` scale factors on both axes, live slant-edge calibration (`R10–R11`) proved that at full `5184×3888` resolution Venus outputs **`16` raw tracker units per pixel on X vs `32` raw units per pixel on Y** (a **2:1 horizontal anisotropy**!), requiring exact inverse Q10 gain rounding (`0x041E89EE`) to prevent 50% horizontal under-correction.
- In addition, stock 1D marginal medians `(median X, median Y)` fail whenever 2–3 vertical-edge zones hit 1D aperture ambiguity (skewing `median Y` away from a valid 5/8 majority cluster). `R15` added post-rejection **2D medoid consensus recovery** (`±96` box around actual 2D vectors, requiring invariant re-median membership and aborting if ≥3 remaining zones form a competing motion layer).

### 4.5 Separating Flowing Water from Camera Shake via Zero-Thread `1.6875 MHz` Gyro & O.I.S. Telemetry
- When moving water fills >65% of the frame on a stationary camera, visual majority voting locks onto the water and shifts static rocks by `80–111 px` (`6–7` ghost peaks!). Yet when stationary rocks occupy only 1–2 tracker zones (`R13` shot `1198`: `0/1/0/0/1` stationary zones across 5 pairs), visual vectors alone are mathematically indistinguishable from a panning camera.
- **Solution (`R13–R15`)**:
  - For handheld/general `ND8`, `gx9_nd_background` identifies two coherent horizontal velocity layers sharing vertical camera motion across ≥5 pairs and tracks the slower minority layer.
  - When 2-layer splitting cannot trigger, `gx9_nd_still.inc` reads completed 3-axis MEMS gyro slots (`0x05FA2E60`, `4` sub-samples × `3` axes minus slow zero-bias per `32 ms` slot — summing `|v - bias|` *before* averaging so high-frequency shake cannot self-cancel!), cross-validates slot count against GX9's **`1.6875 MHz` hardware down-counter (`0x7F020024`)**, checks Body Roll centi-degree span and Lens O.I.S. (`0x06350228`) excursion, and tracks **original pre-compaction 12-zone bitmasks** to veto false foreground tracking across `ND2–ND8` (including bidirectional wave reversals) — with **zero background polling threads** and **zero false triggers across 500+ handheld replay windows**.

### 4.6 Hardware AVIO Display Dimming & Live 8-Petal Progress HUD
- Live View optical density preview scales GX9's 16-segment hardware AVIO display gamma tables (`0x05EC3E40` / `g_night_orig`) by `round(256 * n^(-1/2.2))` (`187 / 136 / 113 / 99` for `ND2 / 4 / 6 / 8`), cleanly restoring neutral gamma the instant any menu, floating card, playback view, or Before/After comparison opens, while `gx9_nd_progress.inc` renders a tear-free 8-petal progress ring synchronized to live capture progress.
