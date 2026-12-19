# Standalone Desktop RAM Loaders (macOS / Windows / Linux)

**English** | [简体中文](zh/DESKTOP_LOADER.md)

> [!IMPORTANT]
> **100% RAM-Only · Zero Flashing · Zero Brick Risk**
> - All desktop loaders embed the exact same verified RAM payloads (`loader_stub.bin` + `cold_boot.bin`) and execute the exact same tear-free USB Service Mode (`04DA:2370`) protocol with byte-for-byte readback verification as the Android USB-OTG app (`GX9_NOVA_Loader.apk`).
> - They **never modify firmware or NAND Flash**. Once injected, NOVA persists across normal power-switch `OFF`/`ON` cycles until the battery is removed for 2–3 seconds.

---

## Pre-Built Standalone Binaries (GitHub Releases)

Zero Python and zero `libusb` required — download the single binary for your platform from **GitHub Releases**:

| Platform | Filename | Size | Architecture / Native USB Backend | External Dependencies |
|---|---|---|---|---|
| **macOS (Universal)** | `gx9-nova-loader-macos-universal` | ~83 KB | Universal 2 (`arm64` + `x86_64`), native `IOKit` | None (macOS system frameworks only) |
| **Windows (x64)** | `gx9-nova-loader-windows-x64.exe` | ~86 KB | `PE32+ x86-64`, native `SetupAPI + WinUSB` | None (built-in Windows DLLs only) |
| **Linux (x64)** | `gx9-nova-loader-linux-x64` | ~43 KB | Static `musl ELF x86-64`, native `usbdevfs` | None (100% static binary) |
| **Linux (ARM64)** | `gx9-nova-loader-linux-arm64` | ~52 KB | Static `musl ELF aarch64`, native `usbdevfs` | None (100% static binary) |

---

## Before You Start (All Platforms)

1. Make sure `GX9LDR.BIN`, `NOVAZH.BIN`, and `NOVALUTS.BIN` are copied to the **root directory** of your camera's SD card (next to `DCIM/`).
2. Switch the GX9 **OFF**.
3. Hold **[Playback (`▶`) + `AF/AE LOCK` + D-pad `Right`]** simultaneously and flip the power switch to **ON** to enter Service Mode.
4. Connect the camera to your computer with a USB data cable.

---

## macOS (Apple Silicon M1–M4 & Intel Universal)

**No drivers, no Zadig, no Homebrew, no `libusb`, and no Python required.** The Universal 2 binary talks directly to macOS's built-in `IOKit` USB framework on both Apple Silicon and Intel Macs.

1. Download `gx9-nova-loader-macos-universal` from **GitHub Releases**.
2. Open **Terminal** in the download folder and grant execute permission once (also clear macOS Gatekeeper quarantine if prompted):
   ```bash
   chmod +x gx9-nova-loader-macos-universal
   xattr -d com.apple.quarantine gx9-nova-loader-macos-universal
   ```
3. Run the loader:
   ```bash
   ./gx9-nova-loader-macos-universal
   ```
4. Wait ~3–5 seconds for `SUCCESS!`, then **unplug the USB cable and tap the camera touchscreen once** — NOVA boots immediately.

> **Tip**: If `USBDeviceOpen` reports exclusive access error, close apps that auto-claim cameras (such as Apple **Photos**, **Image Capture**, or **Lightroom**) and run again.

---

## Windows (x64)

### Why Windows Needs a One-Time `WinUSB` Driver Binding (15 Seconds, Once Per PC)
Unlike macOS, Linux, and Android, the Windows kernel blocks all user-mode applications (including C/WinUSB, Python/`libusb`, or any compiled `.exe`) from sending raw USB bulk transfers to Panasonic's Service Mode port (`VID 04DA / PID 2370`) until Windows associates it with its built-in **WinUSB** driver.
- This only affects **Service Mode (`PID 2370`)**. Normal camera USB storage / MTP photo transfer uses a different PID and remains **100% unaffected**.

### First-Time Setup with Zadig (6 Simple Steps)
1. Put the GX9 into **Service Mode** (`Playback + AF/AE LOCK + Right` + power `ON`) and plug it into your Windows PC via USB.
2. Download and run the free, single-file utility **[Zadig](https://zadig.akeo.ie/)** (no installation required).
3. In Zadig's top menu, click **`Options`** → check **`List All Devices`**.
4. In the dropdown list, select the device whose **USB ID** shows **`04DA` `2370`** (typically listed as `LUMIX`, `DC-GX9`, or an unknown USB device).
5. Verify that the target driver box to the right of the green arrow says **`WinUSB`** (the default).
6. Click **`Install Driver`** (or `Replace Driver`) and wait ~5 seconds until it reports success, then close Zadig.

### Everyday Injection on Windows
- Simply **double-click `gx9-nova-loader-windows-x64.exe`** (or run it in PowerShell / Command Prompt).
- Once it prints `SUCCESS!`, **unplug the USB cable and tap the camera touchscreen once** to launch NOVA.

---

## Linux (`x86_64` & `ARM64` Static Binaries)

**No drivers and no `libusb` package required.** The binaries are 100% statically linked against `musl` and communicate directly via Linux's built-in `/dev/bus/usb` (`usbdevfs`).

1. Download `gx9-nova-loader-linux-x64` (or `gx9-nova-loader-linux-arm64` for ARM Linux / Raspberry Pi).
2. Make it executable and run:
   ```bash
   chmod +x gx9-nova-loader-linux-x64
   sudo ./gx9-nova-loader-linux-x64
   ```
3. *(Optional)* Add a `udev` rule once so you can run without `sudo`:
   ```bash
   echo 'SUBSYSTEM=="usb", ATTR{idVendor}=="04da", ATTR{idProduct}=="2370", MODE="0666"' \
     | sudo tee /etc/udev/rules.d/99-lumix-gx9.rules
   sudo udevadm control --reload-rules && sudo udevadm trigger
   ```

---

## Command-Line Options (All Platforms)

| Command | Description |
|---|---|
| *(no arguments / double-click)* | Auto-inject NOVA into RAM and pause at the end so the window stays readable |
| `--inject` | Pure-RAM tear-free inject without interactive pause (ideal for scripts/CLI) |
| `--check` | Read-only check of GX9 V1.5 target RAM instructions and payload slots |
| `--status` | Read live NOVA mailboxes (`0x11518000`) and AVIO / ISP / Touch hook counters |
| `--self-test` | Offline verification of USB packet framing, Thumb-2 `BL` encoding, and embedded payload integrity |
| `--help` / `-h` | Display usage help |

---

## Troubleshooting

- **"Target instructions do not match stock GX9 V1.5"**: NOVA is already loaded in RAM (or the camera isn't on official Firmware V1.5). Power **OFF**, **pull the battery for 2–3 seconds** to clear DRAM self-refresh, reinsert the battery, re-enter Service Mode, and run the loader again.
- **"NOVA already armed"**: The payloads are already in RAM — simply unplug USB and tap the camera screen once.

---

## Building From Source

All 4 desktop binaries can be cross-compiled in one command on macOS (requires Apple Clang + [Zig](https://ziglang.org/) 0.14+):

```bash
bash desktop_loader/build_desktop.sh
```
