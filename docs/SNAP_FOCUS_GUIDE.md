# GX9 NOVA Ver.1.0.5A — Ricoh GR-Style Snap Focus Guide

> Menu Path: **`MENU → ✨ → Exposure & Shutter → Snap Focus`**

## 1. Overview

In street photography, contrast-detect AF (`AFS/AFC`) can hunt in backlit, low-light, or fast-moving scenes. Ricoh GR-style **Snap Focus** pre-locks the lens focus group to a chosen distance (or live hyperfocal distance) and fires the shutter with **zero AF delay**, while displaying the **live Depth-of-Field (DOF) sharp zone** on screen as you turn the aperture dial.

GX9 NOVA `Ver.1.0.5A` implements hardware-closed-loop Snap Focus on LUMIX DC-GX9 V1.5:
1. **Virtual `MF` Shutter Release**: Overrides the focus-lever ADC channel (`buf+0x2A`) to factory EEPROM `MF_cal` (`0x03F191B8 = 0x0200`) inside the existing key hook (zero new ROM hooks).
2. **Closed-Loop M43 Lens Motor Lock**: Uses Panasonic's native `MF` protocol (`0x0B` unlock → `0x1F` fast absolute step supporting both `0x03` and `0x23` M43 wire opcodes → closed-loop refinement against lens distance telemetry `0x0621A2BE * 5 mm` to `±3%` / `1` pulse → `0x0B` relock).
3. **Pure-Integer Live DOF Tracking (`0` VFP)**: Reads live aperture `GX9_AV_CUR` (`0x061381FA`) and computes M43 (`CoC = 0.015 mm`) hyperfocal & near/far DOF bounds in `< 10 ms`.

## 2. Presets & Recommended Usage

| Preset | Example HUD (14mm F5.6) | Best For |
|---|---|---|
| **`OFF`** | Hidden | Normal physical `AFS / AFF / AFC / MF` lever operation |
| **`Hyperfocal`** | `[SNAP] H2.3m 1.2-INF` | **All-purpose street mode**: locks to live hyperfocal `H` (`H/2` to `INF` sharp); auto-adjusts `150 ms` after aperture dial changes |
| **`1.0m`** | `[SNAP] 1.0m 0.7-1.8m` | Close street / café / foreground shots |
| **`1.5m`** | `[SNAP] 1.5m 0.9-4.1m` | Narrow alleys / close passing subjects |
| **`2.0m`** | `[SNAP] 2.0m 1.1-13m` | Classic 28mm/35mm-eq street sweet spot |
| **`2.5m`** | `[SNAP] 2.5m 1.2-INF` | Mid-distance street & full-body framing |
| **`5.0m`** | `[SNAP] 5.0m 1.6-INF` | Across-the-street & architecture |
| **`Infinity`** | `[SNAP] INF 2.3-INF` | Landscapes, skylines, fireworks, astrophotography |

## 3. HUD Badge Colors & `[PEAK]` Anti-Overlap

- **White `[SNAP]`**: Lens motor seeking / calibrating (`< 0.3 s`).
- **Amber `[SNAP]`**: Closed-loop locked and ready for instant zero-lag shooting.
- **Red `[SNAP] NO LENS`**: No electronic M43 lens mounted (manual adapted lens without contacts).
- **Smart `[PEAK] L/H` Handling (LCD & EVF)**: Automatically hides redundant `[PEAK] L/H` while Snap Focus is active; when Snap Focus is `OFF` and you physically switch the top lever to `MF` with a LUT/Film active, `[PEAK] L/H` is losslessly relocated directly beneath the LUT/Film name (`y = 99`).
