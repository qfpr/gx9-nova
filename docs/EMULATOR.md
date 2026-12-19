# DC-GX9 Hardware-Level QEMU Virtual Camera Emulator

**English** | [简体中文](zh/EMULATOR.md)

The `emulator/` directory contains a **full-system, hardware-level QEMU 8.2.2 machine emulator** (`pvc02v`) for the **Panasonic LUMIX DC-GX9 (DC-GX7 Mark III)**.

Unlike a UI mockup or desktop simulator, this emulator executes the **real, unmodified Panasonic LUMIX DC-GX9 V1.5 ARMv7 RTOS firmware** directly on an emulated ARM Cortex-A7 CPU — booting from the very first instruction of `loader1` all the way through the real Panasonic shooting UI, Live View, shutter capture, SD card JPEG writing, in-camera Playback, and NOVA.

| Real GX9 Live View + Virtual `.RW2` ISP + Live 128-Bin Histogram | NOVA Running Live Inside the GX9 QEMU Emulator |
|---|---|
| ![GX9 Emulator Live View](images/06_emu_liveview.png) | ![NOVA Home in Emulator](images/01_nova_home.png) |

---

## How the Emulator Realistically Simulates a Real DC-GX9

Every major hardware subsystem of the GX9's Venus Engine (`pvc02v`) SoC is modeled at the **MMIO register, DMA buffer, and GIC interrupt level** so the real Panasonic RTOS drivers talk to virtual hardware without needing firmware hacks:

### 1. Real 4-Stage Firmware Boot Chain & Exact Memory Map (`emulator/pvc02v.c`)
The emulator boots Panasonic's actual multi-stage boot sequence on **ARMv7 Cortex-A7** with **GIC-400**:
```text
loader1 (NAND Flash @ 0x0)
  └─> loader2 (SRAM @ 0x60000000)
        └─> loader3 (SRAM)
              └─> program.bin (Panasonic RTOS @ cached DDR low alias 0x00000000)
```
- **512 MiB DDR** at `0x80000000` with the exact hardware cached low alias `0x00000000 .. 0x1FFFFFFF` where `program.bin` and NOVA execute.
- **1 MiB On-Chip SRAM** at `0x60000000` (`loader2`, `dram_sleep`, wake tables, `loader3`).
- **GIC-400** Distributor (`0x70001000`) & CPU Interface (`0x70002000`, stride `0x8000`) delivering real hardware interrupts for timers, SDIO, NAND, M43 lens, JPEG CODEC, JPEG Decoder, and external button/dial IRQs.
- **Boot-Window Remap Register** (`0x7C15024C`: writing `0xA00` remaps `0x0` to SRAM just like real silicon).

### 2. Real 12-Bit `.RW2` Virtual CMOS Sensor & Live Venus ISP (`emulator/pvc02v_raw_isp.inc`, `pvc02v_liveview.inc`)
Instead of displaying a static placeholder wallpaper, the emulator models a real imaging pipeline:
- **Real Panasonic `.RW2` RAW Sensor Input**: Decodes a real 12-bit Panasonic V4 compressed Bayer `.RW2` file into binned linear camera RGB (with a procedural fallback scene if no `.RW2` is provided).
- **Live Firmware-Driven Virtual ISP**: On every frame, the virtual ISP reads **live GX9 RTOS memory** directly from guest DDR and re-renders the `864×480` Live View frame in real time:
  - Exposure Compensation (`0x0613B76F`) and APEX AE-solved shutter/ISO
  - White Balance mode (`0x06138111`), Kelvin (`0x061387A8`), and Amber/Blue & Green/Magenta shift (`0x06138120` / `0x06138122`)
  - Stock Photo Style (`0x06138152`) + Contrast / Saturation / Filter / Hue / Grain
  - Aspect Ratio (`0x06138470`: `4:3`, `3:2`, `16:9`, `1:1`)
  - **NOVA Color Engine Mailbox (`NLUT` @ `0x11510000`)**: Applies NOVA's active 9×9×9 YCbCr 3D LUT, 42-byte tone curve, WB scaling, saturation, 8-band colour mixer, split toning, L.Monochrome D, and grain live on the virtual Live View and captured JPEGs!
- **Closed-Loop Hardware Metering & 128-Bin Histogram**: Computes a real 128-bin luminance histogram and APEX AE metering from the rendered RAW scene + live camera dials, writing the results straight back into:
  - **AVIO Hardware Histogram SRAM (`0x7C056800..0x7C0568FF`)** — driving both Panasonic's native live histogram graph and NOVA's ETTR Highlight Protection!
  - **AE IPC & HUD Telemetry** (`0x05F7DC08`, `0x05ED9D14`, `0x05EDA0A8`, `0x06137C90`)
  - **Highlight Zebra / Blinking Warning** (`0x05EC419C` / `0x05EC41A4`)

### 3. Virtual Micro Four Thirds (M43) Lens Protocol (`emulator/pvc02v_lens.inc`)
Emulates a physical **Panasonic LUMIX G VARIO 12–35mm F2.8** lens attached to the mount:
- Mapped at the real GX9 lens controller MMIO (`0x7C080A00`, size `0x200`) with all 4 real GIC interrupts (**INTID 273** RX Bank 0, **274** RX Bank 1, **275** TX Ready, **278** Transaction Done) and realistic 100 µs virtual-time IRQ latency.
- Implements the full 2-phase bank-switched M43 serial protocol: wake/reset handshake, optical specification block (`0xC0F0`), periodic status packets (`0xC0F3` / `0xC0F1` / `0x80F1`), and iris/focus motor drive acknowledgements — so the GX9 firmware believes a genuine F2.8 lens is mounted, allowing real aperture adjustments, AF confirmation, and full shooting mode operation.

### 4. Still Capture & Pure-C Hardware JPEG Encoder (`emulator/pvc02v_capture.inc`)
Emulates the dual-channel Venus Hardware JPEG CODEC:
- **CODEC-ch0** (`0x7C060000`, GIC INTID 234) and **CODEC-ch1** (`0x7C070000`, GIC INTID 240), including top control, stream status, and JPEG core registers (`kick`, subsampling, dimensions, encoded byte count).
- Contains a **self-contained pure-C ISO/IEC 10918-1 Baseline DCT (`SOF0`) JPEG encoder** supporting both YUV 4:2:2 (`0x21`) and YUV 4:2:0 (`0x22`) plus a `160×120` Stream-1 EXIF thumbnail.
- Pressing the shutter in QEMU triggers the real Panasonic RTOS capture state machine, encodes the live ISP frame (including active EV & NOVA looks) into guest DDR, and lets the GX9 RTOS write a real, standard `.JPG` file to `DCIM/` on the virtual FAT16 SD card!

### 5. Hardware JPEG Decoder & In-Camera Playback (`emulator/pvc02v_playback.inc`)
- Emulates the **Venus Hardware JPEG Decoder** (`0x7C156000..0x7C157FFF`, GIC INTIDs 145 / 148 / 150) with a pure-C baseline JPEG decoder (`SOF0`/`SOF1` → Y + NV16/NV12/444 planes in guest DDR).
- Implements the **AVIO Playback Video Plane Renderer** reading live `PicSource` descriptors (`0x05F8DC10` / `0xDC60` / `0xDCB0`) whenever the firmware enters Playback mode (`[0x05EC7098] == 2`).
- Photos you shoot inside the emulator can be reviewed, browsed, and zoomed inside the GX9's real Playback screen.

### 6. Capacitive Touchscreen, Front/Rear Command Dials & Buttons (`emulator/pvc02v_input_ext.inc`)
- Emulates **External IRQ Banks 0 & 1** (`0x7F0DD400`, `0x7F0DE400`) and the ADC/GPIO key scanner matrix.
- Emulates **Front & Rear rotary command dials** with realistic 40 ms virtual pacing.
- Emulates the **capacitive touchscreen over I2C Bus 2 (slave `0x02`)**, mapping host mouse clicks, drags, and scroll-wheel events directly into real GX9 touch coordinates so both Panasonic's Touch UI / Q.Menu and NOVA's touch menu work naturally.

### 7. Persistent NAND Flash & Virtual SD Card (`emulator/pvc02v_nand_persist.inc`)
- Emulates full NAND read / program / erase cycles backed by `mmap` + `msync` (macOS/Linux) or `FlushViewOfFile` (Windows), so camera settings changed in Panasonic's stock menu persist across emulator restarts.
- Pairs with a virtual FAT16 SD card image (`emulator/scripts/mk_gx9_sdcard.py`) containing `A:\GX9LDR.BIN`, `A:\NOVAZH.BIN`, `A:\NOVALUTS.BIN`, and `DCIM/`.

### 8. Dual-Plane AVIO Display Compositor (`emulator/pvc02v.c`)
- Composites the `864×480` Live View / Playback video plane beneath the real GX9 32-bit RGBA OSD plane (`0x05F8D89C`) and NOVA's menu / transparent HUD overlays (`NTCH` mailbox @ `0x11518000`) at interactive frame rates in a native QEMU window (`-display cocoa` on macOS, `-display sdl`/`gtk` on Linux/Windows) or headless with GDB (`-display none -gdb tcp:...`) for automated testing!

---

## Setting Up & Running the Emulator

> **Note**: This repository does **not** include any Panasonic firmware binaries or QEMU upstream source trees. You must supply your own official **Panasonic DC-GX9 V1.5** firmware update file (`GX9__V15.bin`) and compile against **QEMU 8.2.2**.

### 1. Integrate `pvc02v` into QEMU 8.2.2 (macOS / Linux)
1. Download and extract QEMU **8.2.2** source code (`https://download.qemu.org/qemu-8.2.2.tar.xz`) into `_build/qemu-8.2.2`.
2. Copy `emulator/pvc02v.c` and all `emulator/pvc02v_*.inc` files into `_build/qemu-8.2.2/hw/arm/`.
3. Register `CONFIG_PVC02V` in QEMU:
   - Append to `_build/qemu-8.2.2/hw/arm/Kconfig`:
     ```text
     config PVC02V
         bool
         default y
         depends on TCG && ARM
         select ARM_GIC
         select ARM_TIMER
         select SD
     ```
   - Add `CONFIG_PVC02V=y` to `_build/qemu-8.2.2/configs/devices/arm-softmmu/default.mak`.
   - Add `arm_ss.add(when: 'CONFIG_PVC02V', if_true: files('pvc02v.c'))` to `_build/qemu-8.2.2/hw/arm/meson.build`.
4. Build `qemu-system-arm`:
   ```bash
   cd _build/qemu-8.2.2
   ./configure --target-list=arm-softmmu --enable-cocoa   # use --enable-sdl on Linux
   ninja -C build qemu-system-arm
   cd ../..
   ```

### 2. Building & Running on Windows (Windows 10 / 11, 64-bit)

`emulator/pvc02v.c` and `emulator/pvc02v_nand_persist.inc` include **first-class native Win32 support (`#ifdef _WIN32`)** out of the box — using `CreateFileMappingW` / `MapViewOfFile` / `FlushViewOfFile` for persistent NAND flash and GLib `g_fopen` so Windows UTF-8 / CJK folder paths work without path encoding issues.

You can build and run the emulator on Windows in two ways:

#### Option A: Native Windows `.exe` via MSYS2 MinGW-w64 UCRT64 (Recommended)
Produces a native Windows `qemu-system-arm.exe` with hardware-accelerated SDL2 windowing and zero VM overhead.

1. **Install MSYS2**: Download and install MSYS2 from https://www.msys2.org/, then open the **MSYS2 UCRT64** terminal (`ucrt64.exe`).
2. **Install build dependencies & ARM cross-compiler**:
   ```bash
   pacman -Syu
   pacman -S --needed base-devel mingw-w64-ucrt-x86_64-toolchain \
     mingw-w64-ucrt-x86_64-python mingw-w64-ucrt-x86_64-meson \
     mingw-w64-ucrt-x86_64-ninja mingw-w64-ucrt-x86_64-pkgconf \
     mingw-w64-ucrt-x86_64-glib2 mingw-w64-ucrt-x86_64-pixman \
     mingw-w64-ucrt-x86_64-SDL2 mingw-w64-ucrt-x86_64-gtk3 \
     mingw-w64-ucrt-x86_64-arm-none-eabi-toolchain git curl tar xz
   ```
3. **Download QEMU 8.2.2 and inject the `pvc02v` GX9 board**:
   *(Run from the root of your `gx9-nova` folder inside the MSYS2 UCRT64 shell)*
   ```bash
   mkdir -p _build
   curl -L https://download.qemu.org/qemu-8.2.2.tar.xz -o _build/qemu-8.2.2.tar.xz
   tar -xf _build/qemu-8.2.2.tar.xz -C _build

   cp emulator/pvc02v.c emulator/pvc02v_*.inc _build/qemu-8.2.2/hw/arm/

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
4. **Compile native `qemu-system-arm.exe`**:
   ```bash
   cd _build/qemu-8.2.2
   ./configure --target-list=arm-softmmu --enable-sdl --disable-werror
   ninja -C build qemu-system-arm.exe
   cd ../..
   ```
5. **Run on Windows** (use **`-display sdl`** instead of macOS's `-display cocoa`):
   - **From MSYS2 UCRT64 terminal**:
     ```bash
     QEMU=$PWD/_build/qemu-8.2.2/build/qemu-system-arm.exe bash tools/run_nova.sh -display sdl
     # Or with your own .RW2 RAW photo:
     PVC02V_RAW=/c/photos/my_gx9.RW2 QEMU=$PWD/_build/qemu-8.2.2/build/qemu-system-arm.exe bash tools/run_nova.sh -display sdl
     ```
   - **Directly from Windows PowerShell** (once `_build/` images are generated; add `C:\msys64\ucrt64\bin` to `PATH` or copy its required `.dll`s next to `qemu-system-arm.exe`):
     ```powershell
     $env:PATH = "C:\msys64\ucrt64\bin;" + $env:PATH
     $env:PVC02V_FLASH = "$PWD\_build\gx9_nova\gx9_flash_nova.bin"
     $env:PVC02V_RAW   = "C:\photos\my_gx9.RW2"   # optional .RW2 RAW input
     .\_build\qemu-8.2.2\build\qemu-system-arm.exe -M pvc02v -smp 4 -cpu cortex-a7 -m 1024 `
       -drive "if=sd,format=raw,file=_build/gx9_nova/gx9_sdcard_nova.img" `
       -device "loader,file=_build/gx9_full/loader1_patched.bin,addr=0x0" `
       -device "loader,file=_build/gx9_full/loader2.bin,addr=0x60000000" `
       -device "loader,file=_build/gx9_full/dram_sleep.bin,addr=0x60008000" `
       -device "loader,file=_build/gx9_full/loader3.bin,addr=0x6000a000" `
       -device "loader,file=_build/gx9_nova/program_nova.bin,addr=0x03e80000" `
       -display sdl
     ```
   - *(Tip — Standalone Portable Folder)*: To run `qemu-system-arm.exe` on another Windows PC without MSYS2 installed, bundle its UCRT64 runtime DLLs into the same directory:
     ```bash
     ldd _build/qemu-8.2.2/build/qemu-system-arm.exe | awk '/\/ucrt64\/bin\// {print $3}' | xargs -I{} cp -n {} _build/qemu-8.2.2/build/
     ```

#### Option B: Windows 11 WSL2 (Ubuntu + WSLg GUI)
If you already use **WSL2** on Windows 11 (which includes built-in WSLg graphical window support):
```bash
sudo apt update
sudo apt install -y build-essential git curl xz-utils python3 python3-venv \
  ninja-build meson pkg-config libglib2.0-dev libpixman-1-dev libsdl2-dev \
  gcc-arm-none-eabi
```
Follow the exact same QEMU 8.2.2 injection steps as Linux (`./configure --target-list=arm-softmmu --enable-sdl --disable-werror && ninja -C build qemu-system-arm`), then launch directly onto your Windows desktop with:
```bash
bash tools/run_nova.sh -display sdl
```

### 3. Prepare Virtual Flash & SD Card Images
Using your own official `GX9__V15.bin`:
1. Unpack the firmware partitions into `_build/gx9_full/` and build the virtual NAND flash image using `emulator/scripts/mk_gx9_flash_full.py`.
2. Build a base FAT16 virtual SD card image using `emulator/scripts/mk_gx9_sdcard.py`.
3. Run `bash tools/build_nova.sh` to compile `GX9LDR.BIN` and generate the NOVA-enabled virtual flash (`_build/gx9_nova/gx9_flash_nova.bin`) and SD card (`_build/gx9_nova/gx9_sdcard_nova.img`) images.

### 4. Launch the Virtual DC-GX9
```bash
# Interactive GUI window (macOS: -display cocoa | Windows & Linux: -display sdl)
bash tools/run_nova.sh -display cocoa

# Pure stock DC-GX9 V1.5 (without NOVA)
bash emulator/run_pvc02v.sh -display cocoa

# Headless with GDB stub for automated firmware & NOVA debugging
bash tools/run_nova.sh -display none -serial none -monitor none -gdb tcp:127.0.0.1:1234
```

### 5. Supplying Your Own `.RW2` RAW Sensor Scene (Optional)
No `.RW2` photos are bundled in this repository (to protect personal photo/EXIF privacy and keep the repo lightweight). Without a `.RW2` file, the emulator automatically renders a built-in procedural Live View scene.

To feed a **real 12-bit Panasonic `.RW2` photo** (e.g. shot on your own DC-GX9) into the virtual CMOS sensor & Venus ISP, use either method:

- **Method 1 — Pass `PVC02V_RAW` at launch (Recommended, works with any filename/path)**:
  ```bash
  PVC02V_RAW=/path/to/your_gx9_photo.RW2 bash tools/run_nova.sh -display cocoa
  # Or with pure stock firmware:
  PVC02V_RAW=/path/to/your_gx9_photo.RW2 bash emulator/run_pvc02v.sh -display cocoa
  ```
- **Method 2 — Auto-discovery default filename**:
  Place your `.RW2` file in the working directory (or the parent folder of `PVC02V_FLASH`) named **`P1021104.RW2`** — the emulator will detect and load it automatically with no extra flags.
- **Method 3 — Use a regular JPG/PNG photo instead of `.RW2`**:
  Convert any image into an `864×480` PPM via `set_liveview_image.py` and pass `PVC02V_LV_IMAGE`:
  ```bash
  python3 emulator/scripts/set_liveview_image.py my_photo.jpg /tmp/lv_scene.ppm
  PVC02V_LV_IMAGE=/tmp/lv_scene.ppm bash tools/run_nova.sh -display cocoa
  ```
- **Optional ISP / AE launch flags** (supported by `emulator/run_pvc02v.sh`):
  - `--ae=native` or `--ae=apex` (selects AE metering mode via `PVC02V_AE_MODE`)
  - `--lut=/path/to/look.cube` (applies a host `.cube` 3D LUT via `PVC02V_LUT`)

---

## Interactive Controls (Keyboard & Mouse)

All camera buttons, rotary dials, mode dial, focus lever, and the capacitive touchscreen are mapped directly inside the QEMU window (defined in `emulator/pvc02v.c`):

| Host Input | Emulated DC-GX9 Control |
|---|---|
| **Left Click / Drag** | Capacitive Touchscreen (I2C Bus 2 — works in both stock UI and NOVA) |
| **Mouse Wheel** | Rotary Command Dial |
| **`F`** or **`F4`** | **Open / Close NOVA Menu** (`Fn`) |
| **`M`** or **`Enter`** | `MENU / SET` (Center) |
| **`↑` `↓` `←` `→`** | 4-Way D-Pad |
| **`Backspace`** or **`Delete`** | Back / Delete (`Fn2`) |
| **`Q`** or **`Esc`** | `Q.MENU` |
| **`D`** | `DISP.` |
| **`P`** | Playback (`▶`) |
| **`A`** | Shutter Half-Press (AF / Metering) |
| **`Space`** | Shutter Full-Press (Captures a real `.JPG` into virtual SD `DCIM/`) |
| **`R`** or **`Tab`** | Movie Record (`●`) |
| **`E`** | Exposure Compensation button (`+/-`) |
| **`I`** | `Fn1` / LVF |
| **`G`** | `AF/AE LOCK` (Short-press AF/AE lock; hold ~0.4s in Live View to open Quick Film/LUT Floating Card) |
| **`,` / `.`** | Rear Rotary Dial (`-` / `+`) |
| **`;` / `'`** | Front Rotary Dial (`-` / `+`) |
| **`1`–`9`, `0`** or **`[` / `]`** | Top Mode Dial (`P / A / S / M / Creative Video / C1 / C2 ...`) |
| **`-` / `=`** | Physical Exposure Compensation Dial (`-3` to `+3 EV`) |
| **`L`** | Focus Mode Lever (`AFS/AFF` → `AFC` → `MF`) |
| **`O`** or **`F12`** | Soft Power-Off (flushes persistent NAND settings cleanly) |

### Helper Scripts (`emulator/scripts/`)
- `mk_gx9_flash_full.py`: Assembles a bootable virtual GX9 NAND flash image from user-supplied V1.5 partitions.
- `mk_gx9_sdcard.py`: Generates a clean FAT16 SD card image compatible with GX9's RTOS filesystem driver.
- `set_liveview_image.py`: Injects a custom host image or `.RW2` RAW scene into the virtual Live View sensor.
- `inspect_sdcard_dcim.py`: Extracts and inspects `.JPG` files written to `DCIM/` by the emulated GX9 shutter.
