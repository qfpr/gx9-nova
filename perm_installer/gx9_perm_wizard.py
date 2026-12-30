#!/usr/bin/env python3
"""Interactive Guided Installer Wizard (中文 / English) for LUMIX DC-GX9 V1.5 Permanent SD-Boot.

Automates:
  1. Selecting the native zero-dependency USB helper binary for the current OS (macOS / Windows / Linux)
  2. Verifying the connected DC-GX9 V1.5 over USB, exporting local camera material, and unlocking RAM 0x04622BAA
  3. Building & verifying the 3 local firmware packages from the owner's official GX9__V15.bin
  4. Guiding the owner through SD-card flashing and archiving restore_stock/GX9__V15.bin
"""
from __future__ import annotations

import platform
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
BIN_DIR = HERE / "bin"
MATERIAL_PATH = HERE / "gx9_camera_material.local.json"
OUT_DIR = HERE / "out"


def detect_usb_tool() -> Path:
    sys_name = platform.system().lower()
    mach = platform.machine().lower()
    if sys_name == "darwin":
        p = BIN_DIR / "gx9-perm-tool-macos-universal"
    elif sys_name == "windows":
        p = BIN_DIR / "gx9-perm-tool-windows-x64.exe"
    elif sys_name == "linux":
        if mach in ("aarch64", "arm64"):
            p = BIN_DIR / "gx9-perm-tool-linux-arm64"
        else:
            p = BIN_DIR / "gx9-perm-tool-linux-x64"
    else:
        raise SystemExit(f"Unsupported OS: {sys_name} ({mach})")
    if not p.is_file():
        raise SystemExit(f"Missing USB tool binary: {p}")
    return p


def main() -> int:
    print("======================================================================")
    print("  LUMIX DC-GX9 V1.5 永久 SD 卡自启动本地构建与安装向导 (V2 Clean-Room)")
    print("  Clean-Room BYOF Permanent SD-Boot Local Builder & Guided Wizard")
    print("======================================================================\n")
    print("[重要声明 / IMPORTANT]")
    print("  1. 本工具不包含任何松下固件或松下密钥，仅从你自己的相机与你自行下载的官方包本地生成。")
    print("  2. 刷写机身固件请务必使用【满电电池】，刷机中途严禁断电或拔卡。")
    print("  3. 生成的 out/restore_stock/GX9__V15.bin 可随时免电脑一键恢复 100% 官方出厂状态。\n")

    ans = input("确认已阅读并继续？Type 'YES' to continue: ").strip()
    if ans.upper() != "YES":
        print("已取消 / Cancelled.")
        return 0

    usb_tool = detect_usb_tool()

    print("\n--- 第 1 步：连接相机工程模式解锁内存验签公钥 (RAM Only) ---")
    print("  1. 相机装入【满电电池】，电源拨至 OFF")
    print("  2. 同时按住 [回放 ▶] + [AF/AE LOCK] + [方向键右] 不放，拨至 ON 开机")
    print("     （若机身已在运行 NOVA v1.0.2 ~ v1.0.2D，也可直接在菜单开启 USB 工程模式，退回取景直接插线）")
    print("  3. 用 USB 数据线将相机连接至电脑")
    input("连接好后按回车继续 / Press Enter when connected...")

    rc = subprocess.call([str(usb_tool), "--unlock", "--material", str(MATERIAL_PATH)])
    if rc != 0:
        print("\n[停止] USB 解锁未完成，未做任何闪存改动。请检查连接后重试。")
        return rc

    print("\n--- 第 2 步：基于你下载的松下官方 GX9__V15.bin 本地构建重签固件 ---")
    official_arg: list[str] = []
    default_found = False
    for d in (HERE, Path.cwd(), Path.home() / "Downloads", Path.home() / "Desktop"):
        if d.is_dir() and any(
            p.name.upper() in ("GX9__V15.BIN", "GX7MK3V15.BIN") for p in d.iterdir() if p.is_file()
        ):
            default_found = True
            break
    if not default_found:
        upath = input("请输入你下载的松下官方 GX9__V15.bin (或 .zip) 文件路径: ").strip().strip('"').strip("'")
        if upath:
            official_arg = ["--official", upath]

    cmd = [sys.executable, str(HERE / "build_gx9_firmware.py"), "--material", str(MATERIAL_PATH), "--out", str(OUT_DIR)]
    cmd.extend(official_arg)
    rc = subprocess.call(cmd)
    if rc != 0:
        return rc

    print("\n======================================================================")
    print("  本地固件包构建与校验全部通过！接下来请在相机上完成升级：")
    print("======================================================================")
    print("  1. 【保持相机开机不断电】，拔掉 USB 数据线（断电会让内存公钥失效，需重跑第 1 步）")
    print("     （提示：GX9 的 SD 卡槽位于底部电池仓盖内，打开仓盖本身不会断电，切勿拨开蓝色电池锁扣或拨 OFF 开关）")
    print("  2. 准备一张空的 FAT32/exFAT SD 卡（刷机时卡根目录【不要】放 GX9LDR.BIN）：")
    print(f"     将 {OUT_DIR / 'step1_key' / 'GX9__V15.bin'} 拷入 SD 卡根目录并安全弹出")
    print("     插入相机 -> 按回放键 [▶] -> 选择「是」完成第 1 次升级（固化自定义验签公钥）")
    print("  3. 第 1 次升级完成关机后，将 SD 卡插回电脑替换根目录的 GX9__V15.bin 为：")
    print(f"     {OUT_DIR / 'step2_loader' / 'GX9__V15.bin'}")
    print("     安全弹出插回相机 -> 开机按回放键 [▶] -> 选择「是」完成第 2 次升级（写入 V2 SD 引导桩）")
    print("  4. 升级完成后删掉 SD 卡上的 GX9__V15.bin，拷入 NOVA 三件套（最新 v1.0.2D / v1.0.2C / v1.0.2A / v1.0.2）：")
    print("     GX9LDR.BIN + NOVAZH.BIN + NOVALUTS.BIN -> 以后无论换电池还是开关机均自动加载！")
    print(f"  5. 请妥善备份 {OUT_DIR / 'restore_stock' / 'GX9__V15.bin'}（随时放卡按 [▶] 一键还原 100% 官方原厂）。")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
