# GX9 NOVA V1.0.2 Deep Dive: Shake HUD, Valley Shutter & USB Service Mode

**English** | [简体中文](zh/STEADY_AND_USB_SERVICE.md)

This guide covers the three GX9-exclusive features added under **`NOVA → Tools`** in **`gx9-nova V1.0.2`** (**Half-Press Shake HUD**, **Gyro Valley Shutter**, and **Live-View USB Service Mode**), along with the root-cause fix for the **`v1.0.0–v1.0.1` NOVA menu touch freeze**.

| Three New `Tools` Entries (`V1.0.2 NEW`) | Left-Pillarbox Two-Stage HUD (Stable White / Exceeded Red / Valley Armed Green) |
|---|---|
| ![Tools Menu V1.0.2](images/17_nova_v102_tools_menu.png) | ![1A/1B HUD Three States](images/18_emu_steady_1a_1b_hud.png) |

---

## 1. Half-Press Shake HUD

### Hardware Design
- **100% Read-Only (Zero IBIS/VCM Interference)**: Never writes to any IBIS voice-coil or Hall-sensor control register; coexists seamlessly with stock **Dual I.S. 2**.
- **Focal-Normalized Physical Pixel Velocity**: Reads the GX9's native 480 Hz 3-axis gyro ring buffer (`0x05FA2E60`, with live bias subtraction) and current focal length (`0x063501B4`) to compute real-time angular velocity scaled to sensor-plane pixel speed:
  - Electronic M43 lenses automatically tighten sensitivity as you zoom in;
  - Unchipped manual lenses automatically fall back to a **`25 mm`** baseline and display a **split top cap** on the HUD.
- **Native Lumix Two-Stage Right-Angled Meter**:
  - Geometry: `24×136 px @ x=12..35, y=172..308`, sitting **completely outside the `4:3` image frame** (`x=46..47`) inside the left pillarbox;
  - Semi-transparent AVIO Plane 6 overlay visible only in plain Live View while half-pressing `S1` (or waiting in Valley Shutter); automatically withdrawn in menus, playback, or video;
  - **Lower Box (White)**: Hand shake is within the safe threshold;
  - **Upper Box (Yellow / Red)**: Shake exceeds the focal-length threshold (Yellow caution, Red heavy shake).

### Modes (`Tools → Half-Press Shake HUD`)
| Mode | Recommended Use |
|---|---|
| **`Standard` (default)** | Everyday handheld shooting & slow shutters |
| **`Relaxed`** | Wide-angle street photography with looser tolerance |
| **`Sensitive`** | Telephoto lenses or extreme handheld slow shutters (`1/4s – 1/15s`) |
| **`Off`** | Disables HUD rendering completely |

> Persisted automatically to **`A:\GX9EXT.CFG`** (byte-compatible with `v1.0.1`) and **`A:\GX9BOOT.BIN`**.

---

## 2. Gyro Valley Shutter

### How It Improves Handheld Sharpness
Handheld slow-shutter blur typically comes from two moments:
1. **Initial finger-press shock** during the first `40–80 ms` after pressing `S2`;
2. **Pressing at a crest** of natural breathing/pulse micro-tremor.

**Gyro Valley Shutter** hooks the single `S2` convergence call in Task `0x08` (`0x041B5C2C`, `bl 0x041B5150`) to soft-gate `S2` while keeping `S1` AF/AE locked and immediately restoring `*ks = orig_ks`:
1. **Press-Shock Blank**: Ignores the first **`48 ms` (`80 ms` on telephoto/sensitive)** of shutter-button impact;
2. **Valley Trigger**: Fires the instant focal-normalized pixel velocity drops into a steady valley (with hysteresis and trend confirmation);
3. **Dual-Clock Hard Timeout & Zero Phantom Shots**: Guaranteed release within **`300 ms`** (`120 ms` in Short mode); releasing early cancels cleanly (**0 phantom shots**); mashing `S2` without pre-focusing `S1` passes through with **`0 ms` delay**;
4. **Green HUD Coupling**: While waiting in `ST1B_WAIT`, the top cap and center divider ticks on the left Shake HUD turn **Lumix Focus-Lock Green**.

### Modes (`Tools → Gyro Valley Shutter`)
| Mode | Behavior & Best Use |
|---|---|
| **`Smart Slow-SS` (default)** | Engages only when shutter speed is slow relative to focal length; **`0 ms` zero-latency passthrough** at fast shutter speeds |
| **`Always 300ms`** | Active at all shutter speeds (up to `300 ms` wait) for maximum low-light stability |
| **`Short 120ms`** | Up to `120 ms` wait — removes finger-press shock with virtually imperceptible lag |
| **`Off`** | Complete bypass (100% stock shutter timing) |

### Limitations
- Cannot replace a tripod for multi-second long exposures;
- For fast-moving subjects (sports, birds, cars), use **`Smart Slow-SS`** (auto-bypasses at fast shutter) or **`Off`**;
- Automatically yields when **Multiple Exposure (`MEXP`)** or **Digital ND** is active.

---

## 3. Live-View USB Service Mode

### One-Tap `04DA:2370` + Cable-Attached Return to `04DA:2372`
Previously, accessing `04DA:2370` required powering off and holding the 3-button combo (`AF/AE LOCK + Right + DISP.`), and exiting required a full power cycle.

**`Tools → USB Service Mode`** enables:
- **Unplugged Live-View Arming (`04DA:2370`)**: **While the USB cable is unplugged**, enable `USB Service Mode` (`Armed (Rec)`), **exit the NOVA menu back to plain Live View, and plug in the USB cable** to enumerate directly as **`04DA:2370`** (no power-off 3-button combo);
- **Safe Online Return Without Unplugging**: **While connected (`Device Responded`)**, toggle `USB Service Mode` off in `Tools` to asynchronously stop the engineering session and switch online to stock **`04DA:2372` PC Mass Storage (`/Volumes/LUMIX`)** (`R3_WAIT_STOP → top_state 1→3` on UI Task `0xC1`) without unplugging or rebooting;
- **100% Volatile**: Never touches EEPROM or NAND; power-cycling always restores 100% stock USB behavior.

### 9-Gate Safety Matrix
Switching is strictly gated on 9 conditions: plain idle Live View, not recording, Digital ND & MEXP idle, no active NOVA SD file writes, valid VBUS/USB state, valid route target, no lock/safe-mode conflict, automatic SD write isolation during transitions and `top_state == 3` (preventing FAT volume races on `NOVA.CFG` / `GX9EXT.CFG` / `GX9BOOT.BIN`), and `Reset NOVA settings` SD-remove protection while USB route is busy.

---

## 4. Critical Fix: NOVA Menu Touch Failure (`EVM Pool 0x44`)

### Live Hardware Root Cause
Direct `04DA:2370` inspection of **`mpfcb(0x44) @ 0x06216BA4`** on real GX9 hardware revealed that Panasonic's RTOS touch event pool (`EVM Pool 0x44`) has **only 33 fixed blocks (`0x21`, `0x60` B each)** across the entire camera. In `v1.0.0–v1.0.1`, `gx9_touch_dispatch_hook` (`0x03F6D3E8`) swallowed touch events for NOVA without calling stock `0x0426BEFA(ev)` (`rel_mpf(0x44, ev)`), exhausting all 33 blocks after ~30 drags/taps and freezing touch completely until reboot.

### Complete Fix & Real-Camera Verification
1. Added exact `0x0426BEFA(ev)` releases on every NOVA-swallowed touch branch;
2. Fixed `g_tp_fw_down` getting stuck at `1` during `LVF/MON AUTO` eye-sensor cut-offs and non-`1/2/3` cancel codes;
3. Expanded `g_tp_q` to `64` slots with SMP-safe 1-slot reservation for press/release (`st != 3`) and stationary move (`st == 3`) coalescing.

**Live Real-Camera `04DA:2370` Verification (`GX9 V1.0.2` baseline)**:
- `mpfcb(0x44) @ 0x06216BA4`: `33` total blocks, **`fblkcnt = 33 / 33` free after 22 intercepted NOVA menu touches (0 leaks, 0 waiters)**;
- Persistence verified across reboot (`1A = Sensitive (2)`, `1B = Always 300ms (1)`);
- `1A`: `854` ring updates with `0` torn reads, `0` zero-bias faults, `0` stalls;
- `1B`: `5` live intercepts — `4` valley fires (`press = 7.94 → valley fire at 81 ms = 5.31 <= 5.62`, **`-33.1%` shake reduction**), `0` timeouts, `1` early release cancel (`0` phantom shots);
- Static & QEMU Gates: **`2,385` Thumb-2 instructions audited (`0 VFP`, `0` forbidden calls)** and **`23/23` real-`program.bin` Cortex-A7 QEMU tests PASSED**.
