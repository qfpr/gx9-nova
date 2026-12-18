# 安卓 USB-OTG 手机引导器（`GX9 NOVA Loader`）

[English](../ANDROID_LOADER.md) | **简体中文**

> [!IMPORTANT]
> **免刷机 · 不修改原始固件 · 零变砖风险**：本 App 仅通过 USB-OTG 向相机易失性内存写入极小引导桩，**绝不刷写、修改或擦除相机原始固件与内部 NAND 闪存**。随时抠电池 2~3 秒即可恢复 100% 纯原厂状态。

`android_loader/` 是一个仅 **29 KB**、零第三方依赖的独立安卓 App（支持 Android 7.0 ~ 15+），外出无需电脑即可用手机一键引导启动 `gx9-nova`。

---

## 协议原理（与电脑版 `gx9_ram_inject.py` 100% 字节级一致）

1. 连接松下工程模式 USB 设备（`04DA:2370`，Vendor Class `0xFF / 0xA0 / 0xB0`，Bulk OUT `0x01` / Bulk IN `0x82`）。
2. 自动校验机身内存 `0x041B5C12` 与 `0x03F6D3E8` 是否匹配原厂 **DC-GX9 V1.5**（不匹配则直接拒绝写入，防止跨版本误操作）。
3. 将 492 字节 `loader_stub.bin` 写入空闲 RAM `0x04760000`、`cold_boot.bin` 写入 `0x04760E00`，并逐字节回读校验。
4. 挂接 0-Hz 触控冷入口（`0x03F6D3E8`），避免 USB 写入与 100-Hz 按键扫描竞争。
5. 全程绝不触碰 NAND Flash。

---

## 手机端使用步骤

1. 从 GitHub **Releases** 下载并安装 **`GX9_NOVA_Loader.apk`**（允许安装未知来源应用）。
2. 确保相机 SD 卡根目录已放好 `GX9LDR.BIN`、`NOVAZH.BIN`、`NOVALUTS.BIN`。
3. **重要（vivo / OPPO / 一加 / 真我等手机）**：先在手机 **系统设置 → 其他网络与连接（或更多设置）→ 打开「OTG」开关**。
4. 相机先关机，同时按住 **【回放（`▶`）+ `AF/AE LOCK` + 方向键右】** 拨动开关开机进入工程模式。
5. 用 **USB-C 转 Micro-USB OTG 线**（或 USB-C OTG 转接头 + 数据线）连接手机与相机。
6. 手机弹出 USB 授权提示点击 **确定** → 点击 **「一键加载 NOVA」**（也可点 **「检测相机状态」** 查看实时状态）。
7. 提示成功后**拔掉数据线，在相机屏幕上轻点一下**即可启动 NOVA。

> **只要不拔电池，正常开关机不会丢失 NOVA**：手机引导一次后，日常拨开关关机再开机都会保留 NOVA，无需每次都插线，只有换电池或拔电池后才需要重新点一次。
>
> **小贴士**：GX9 开机插 USB 不支持充电，提示加载成功后请及时拔掉 OTG 线。

---

## 从源码自行编译 APK

需要环境：
- **JDK 17+**（`javac`、`keytool`）
- **Android SDK Build-Tools**（含 `aapt`、`d8`、`zipalign`、`apksigner`、`android.jar`）
- 先通过 `bash tools/build_nova.sh` 生成 `loader_stub.bin`

```bash
bash android_loader/build_apk.sh
```

脚本会自动编译并运行 `Gx9ProtocolSelfTest.java` 校验 USB 协议帧与 Thumb-2 跳转编码，随后打包、对齐并完成 V2 + V3 签名。
