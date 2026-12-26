package com.lumix.gx9novaloader;

import android.app.Activity;
import android.app.PendingIntent;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.hardware.usb.UsbDevice;
import android.hardware.usb.UsbManager;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.text.SimpleDateFormat;
import java.util.Arrays;
import java.util.Date;
import java.util.Locale;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

public class MainActivity extends Activity {

    private static final String ACTION_USB_PERMISSION = "com.lumix.gx9novaloader.USB_PERMISSION";

    private UsbManager usbManager;
    private final Handler mainHandler = new Handler(Looper.getMainLooper());
    private final ExecutorService worker = Executors.newSingleThreadExecutor();
    private final SimpleDateFormat timeFmt = new SimpleDateFormat("HH:mm:ss", Locale.US);

    private TextView statusPill;
    private TextView bannerView;
    private TextView progressLabel;
    private ProgressBar progressBar;
    private Button btnInject;
    private Button btnCheck;
    private Button btnRefresh;
    private TextView logText;
    private ScrollView logScroll;

    private volatile boolean busy = false;
    private boolean receiverRegistered = false;

    private final BroadcastReceiver usbReceiver = new BroadcastReceiver() {
        @Override
        public void onReceive(Context context, Intent intent) {
            String action = intent.getAction();
            if (ACTION_USB_PERMISSION.equals(action)) {
                UsbDevice dev = findGx9Device();
                if (dev != null && usbManager.hasPermission(dev)) {
                    appendLog("已获得 USB 访问权限，相机就绪 (04DA:2370)");
                } else {
                    appendLog("未获得 USB 权限，请重新点击「连接 / 刷新 USB」并在弹窗中点确定");
                }
                refreshUsbState(false);
            } else if (UsbManager.ACTION_USB_DEVICE_ATTACHED.equals(action)) {
                appendLog("检测到 USB 设备接入");
                refreshUsbState(true);
            } else if (UsbManager.ACTION_USB_DEVICE_DETACHED.equals(action)) {
                appendLog("USB 数据线已拔出");
                refreshUsbState(false);
            }
        }
    };

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        usbManager = (UsbManager) getSystemService(Context.USB_SERVICE);

        buildUi();
        registerUsbReceiver();
        refreshUsbState(true);
    }

    @Override
    protected void onResume() {
        super.onResume();
        refreshUsbState(false);
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        refreshUsbState(true);
    }

    @Override
    protected void onDestroy() {
        super.onDestroy();
        if (receiverRegistered) {
            try {
                unregisterReceiver(usbReceiver);
            } catch (Exception ignored) {
            }
            receiverRegistered = false;
        }
        worker.shutdownNow();
    }

    private void registerUsbReceiver() {
        IntentFilter filter = new IntentFilter();
        filter.addAction(ACTION_USB_PERMISSION);
        filter.addAction(UsbManager.ACTION_USB_DEVICE_ATTACHED);
        filter.addAction(UsbManager.ACTION_USB_DEVICE_DETACHED);
        if (Build.VERSION.SDK_INT >= 33) {
            registerReceiver(usbReceiver, filter, Context.RECEIVER_EXPORTED);
        } else {
            registerReceiver(usbReceiver, filter);
        }
        receiverRegistered = true;
    }

    private int dp(int v) {
        return (int) TypedValue.applyDimension(
            TypedValue.COMPLEX_UNIT_DIP, v, getResources().getDisplayMetrics());
    }

    private GradientDrawable roundRect(int fillColor, int strokeColor, int strokePx, int radiusDp) {
        GradientDrawable d = new GradientDrawable();
        d.setColor(fillColor);
        d.setCornerRadius(dp(radiusDp));
        if (strokePx > 0) {
            d.setStroke(strokePx, strokeColor);
        }
        return d;
    }

    private void buildUi() {
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setBackgroundColor(Color.parseColor("#101014"));
        root.setPadding(dp(18), dp(22), dp(18), dp(18));

        // Header
        TextView title = new TextView(this);
        title.setText("GX9 NOVA 引导器 v1.2 (V2)");
        title.setTextColor(Color.parseColor("#F4F4F7"));
        title.setTextSize(TypedValue.COMPLEX_UNIT_SP, 24);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        root.addView(title);

        TextView sub = new TextView(this);
        sub.setText("LUMIX DC-GX9 V1.5 · 免刷机纯内存 USB OTG 启动工具 (V2 @ 0x04762000)");
        sub.setTextColor(Color.parseColor("#9696A4"));
        sub.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13);
        sub.setPadding(0, dp(4), 0, dp(12));
        root.addView(sub);

        statusPill = new TextView(this);
        statusPill.setTextColor(Color.parseColor("#E6E6EB"));
        statusPill.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13);
        statusPill.setTypeface(Typeface.DEFAULT_BOLD);
        statusPill.setPadding(dp(14), dp(10), dp(14), dp(10));
        statusPill.setBackground(roundRect(Color.parseColor("#1B1B24"), Color.parseColor("#323242"), dp(1), 10));
        root.addView(statusPill);

        // Quick 3-step guide
        LinearLayout guide = new LinearLayout(this);
        guide.setOrientation(LinearLayout.VERTICAL);
        guide.setPadding(dp(14), dp(12), dp(14), dp(12));
        guide.setBackground(roundRect(Color.parseColor("#17171F"), Color.parseColor("#2A2A36"), dp(1), 12));
        LinearLayout.LayoutParams guideLp = new LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        guideLp.topMargin = dp(12);
        guide.setLayoutParams(guideLp);

        TextView guideTitle = new TextView(this);
        guideTitle.setText("使用步骤（绝不改写相机 Flash，扣电池即还原）");
        guideTitle.setTextColor(Color.parseColor("#FFC400"));
        guideTitle.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13);
        guideTitle.setTypeface(Typeface.DEFAULT_BOLD);
        guide.addView(guideTitle);

        TextView guideBody = new TextView(this);
        guideBody.setText(
            "1. SD 卡根目录放好 GX9LDR.BIN / NOVAZH.BIN / NOVALUTS.BIN\n" +
            "2. 按住【回放 + AF/AE LOCK + 方向键右】开机进工程模式，插上手机 OTG 线（vivo 需在系统设置打开 OTG）\n" +
            "3. 点下方「一键加载 NOVA」，拔线后在标准取景画面轻点屏幕并保持静止约 2 秒完成启动（V1.0.2A 按 MENU 见第 6 个 ✨ 图标）");
        guideBody.setTextColor(Color.parseColor("#C8C8D2"));
        guideBody.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        guideBody.setLineSpacing(dp(3), 1.0f);
        guideBody.setPadding(0, dp(6), 0, 0);
        guide.addView(guideBody);
        root.addView(guide);

        // Success / Action banner (hidden initially)
        bannerView = new TextView(this);
        bannerView.setVisibility(View.GONE);
        bannerView.setTextColor(Color.parseColor("#D9FFE8"));
        bannerView.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
        bannerView.setTypeface(Typeface.DEFAULT_BOLD);
        bannerView.setPadding(dp(14), dp(12), dp(14), dp(12));
        bannerView.setBackground(roundRect(Color.parseColor("#133824"), Color.parseColor("#2E8B57"), dp(1), 12));
        LinearLayout.LayoutParams banLp = new LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        banLp.topMargin = dp(12);
        bannerView.setLayoutParams(banLp);
        root.addView(bannerView);

        // Progress bar + label
        progressLabel = new TextView(this);
        progressLabel.setText("等待连接相机...");
        progressLabel.setTextColor(Color.parseColor("#A8A8B6"));
        progressLabel.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        LinearLayout.LayoutParams plLp = new LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        plLp.topMargin = dp(12);
        progressLabel.setLayoutParams(plLp);
        root.addView(progressLabel);

        progressBar = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        progressBar.setMax(100);
        progressBar.setProgress(0);
        LinearLayout.LayoutParams pbLp = new LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, dp(8));
        pbLp.topMargin = dp(6);
        progressBar.setLayoutParams(pbLp);
        root.addView(progressBar);

        // Primary button
        btnInject = new Button(this);
        btnInject.setText("一键加载 NOVA");
        btnInject.setTextColor(Color.parseColor("#141000"));
        btnInject.setTextSize(TypedValue.COMPLEX_UNIT_SP, 16);
        btnInject.setTypeface(Typeface.DEFAULT_BOLD);
        btnInject.setAllCaps(false);
        btnInject.setBackground(roundRect(Color.parseColor("#FFC400"), 0, 0, 12));
        LinearLayout.LayoutParams injLp = new LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, dp(50));
        injLp.topMargin = dp(14);
        btnInject.setLayoutParams(injLp);
        btnInject.setOnClickListener(v -> runInject());
        root.addView(btnInject);

        // Secondary buttons row
        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        LinearLayout.LayoutParams rowLp = new LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        rowLp.topMargin = dp(10);
        row.setLayoutParams(rowLp);

        btnCheck = new Button(this);
        btnCheck.setText("检测相机状态");
        btnCheck.setTextColor(Color.parseColor("#E8E8EE"));
        btnCheck.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13);
        btnCheck.setAllCaps(false);
        btnCheck.setBackground(roundRect(Color.parseColor("#242430"), Color.parseColor("#383848"), dp(1), 10));
        LinearLayout.LayoutParams cLp = new LinearLayout.LayoutParams(0, dp(44), 1.0f);
        cLp.rightMargin = dp(6);
        btnCheck.setLayoutParams(cLp);
        btnCheck.setOnClickListener(v -> runCheck());
        row.addView(btnCheck);

        btnRefresh = new Button(this);
        btnRefresh.setText("连接 / 刷新 USB");
        btnRefresh.setTextColor(Color.parseColor("#E8E8EE"));
        btnRefresh.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13);
        btnRefresh.setAllCaps(false);
        btnRefresh.setBackground(roundRect(Color.parseColor("#242430"), Color.parseColor("#383848"), dp(1), 10));
        LinearLayout.LayoutParams rLp = new LinearLayout.LayoutParams(0, dp(44), 1.0f);
        rLp.leftMargin = dp(6);
        btnRefresh.setLayoutParams(rLp);
        btnRefresh.setOnClickListener(v -> {
            appendLog("手动刷新 USB 设备列表...");
            refreshUsbState(true);
        });
        row.addView(btnRefresh);
        root.addView(row);

        // Log console
        logScroll = new ScrollView(this);
        logScroll.setBackground(roundRect(Color.parseColor("#0B0B0E"), Color.parseColor("#252530"), dp(1), 10));
        logScroll.setPadding(dp(10), dp(10), dp(10), dp(10));
        LinearLayout.LayoutParams lsLp = new LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, 0, 1.0f);
        lsLp.topMargin = dp(12);
        logScroll.setLayoutParams(lsLp);

        logText = new TextView(this);
        logText.setTextColor(Color.parseColor("#B6F0C8"));
        logText.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11);
        logText.setTypeface(Typeface.MONOSPACE);
        logText.setGravity(Gravity.TOP | Gravity.START);
        logScroll.addView(logText);
        root.addView(logScroll);

        setContentView(root);
        appendLog("GX9 NOVA 引导器已就绪 (等待 04DA:2370)");
    }

    private UsbDevice findGx9Device() {
        if (usbManager == null) return null;
        for (UsbDevice dev : usbManager.getDeviceList().values()) {
            if (dev.getVendorId() == Gx9Protocol.VID && dev.getProductId() == Gx9Protocol.PID) {
                return dev;
            }
        }
        return null;
    }

    private void requestUsbPermission(UsbDevice dev) {
        Intent piIntent = new Intent(ACTION_USB_PERMISSION);
        piIntent.setPackage(getPackageName());
        int flags = (Build.VERSION.SDK_INT >= 31)
            ? (PendingIntent.FLAG_MUTABLE | PendingIntent.FLAG_UPDATE_CURRENT)
            : PendingIntent.FLAG_UPDATE_CURRENT;
        PendingIntent pi = PendingIntent.getBroadcast(this, 0, piIntent, flags);
        usbManager.requestPermission(dev, pi);
    }

    private void refreshUsbState(boolean requestIfNeeded) {
        UsbDevice dev = findGx9Device();
        if (dev == null) {
            statusPill.setText("⚪ 未检测到 GX9 工程模式 (04DA:2370)");
            statusPill.setBackground(roundRect(Color.parseColor("#1B1B24"), Color.parseColor("#323242"), dp(1), 10));
            if (!busy) {
                progressLabel.setText("请用 OTG 线连接处于工程模式的 GX9（vivo 请在系统设置打开 OTG）");
            }
        } else if (!usbManager.hasPermission(dev)) {
            statusPill.setText("🟡 已检测到 GX9，等待 USB 授权");
            statusPill.setBackground(roundRect(Color.parseColor("#2B2310"), Color.parseColor("#8A6D1B"), dp(1), 10));
            if (requestIfNeeded) {
                appendLog("正在向系统请求 USB 权限...");
                requestUsbPermission(dev);
            }
        } else {
            statusPill.setText("🟢 已连接 GX9 工程模式 (04DA:2370)");
            statusPill.setBackground(roundRect(Color.parseColor("#122B1D"), Color.parseColor("#2E8B57"), dp(1), 10));
            if (!busy) {
                progressLabel.setText("相机已就绪，可点击「一键加载 NOVA」或「检测相机状态」");
            }
        }
    }

    private void setBusy(boolean b) {
        busy = b;
        mainHandler.post(() -> {
            btnInject.setEnabled(!b);
            btnCheck.setEnabled(!b);
            btnRefresh.setEnabled(!b);
            btnInject.setAlpha(b ? 0.5f : 1.0f);
        });
    }

    private void setBanner(boolean show, String text, boolean ok) {
        mainHandler.post(() -> {
            if (!show) {
                bannerView.setVisibility(View.GONE);
                return;
            }
            bannerView.setVisibility(View.VISIBLE);
            bannerView.setText(text);
            if (ok) {
                bannerView.setTextColor(Color.parseColor("#D9FFE8"));
                bannerView.setBackground(roundRect(Color.parseColor("#133824"), Color.parseColor("#2E8B57"), dp(1), 12));
            } else {
                bannerView.setTextColor(Color.parseColor("#FFDADA"));
                bannerView.setBackground(roundRect(Color.parseColor("#3B1618"), Color.parseColor("#A8383B"), dp(1), 12));
            }
        });
    }

    private void setProgressUi(int pct, String label) {
        mainHandler.post(() -> {
            progressBar.setProgress(pct);
            progressLabel.setText(label);
        });
    }

    private void appendLog(String msg) {
        String line = "[" + timeFmt.format(new Date()) + "] " + msg + "\n";
        mainHandler.post(() -> {
            logText.append(line);
            logScroll.post(() -> logScroll.fullScroll(View.FOCUS_DOWN));
        });
    }

    private byte[] readAsset(String name) throws IOException {
        try (InputStream in = getAssets().open(name);
             ByteArrayOutputStream out = new ByteArrayOutputStream()) {
            byte[] buf = new byte[4096];
            int n;
            while ((n = in.read(buf)) >= 0) {
                out.write(buf, 0, n);
            }
            return out.toByteArray();
        }
    }

    private UsbDevice ensureReadyDevice() {
        UsbDevice dev = findGx9Device();
        if (dev == null) {
            appendLog("❌ 未检测到 GX9 (04DA:2370)，请检查 OTG 开关和工程模式");
            setBanner(true, "未检测到 GX9 工程模式 (04DA:2370)，请检查 OTG 线和开机组合键。", false);
            return null;
        }
        if (!usbManager.hasPermission(dev)) {
            appendLog("尚无 USB 权限，正在弹出授权框...");
            requestUsbPermission(dev);
            return null;
        }
        return dev;
    }

    private void runCheck() {
        if (busy) return;
        UsbDevice dev = ensureReadyDevice();
        if (dev == null) return;
        setBusy(true);
        setBanner(false, "", true);
        setProgressUi(10, "正在读取 GX9 内存状态...");

        worker.execute(() -> {
            try (Gx9UsbTransport usb = new Gx9UsbTransport(usbManager, dev)) {
                byte[] stub = readAsset("loader_stub_perm.bin");
                byte[] cold = readAsset("cold_boot.bin");
                if ((stub.length & 1) != 0) stub = Arrays.copyOf(stub, stub.length + 1);
                if ((cold.length & 1) != 0) cold = Arrays.copyOf(cold, cold.length + 1);
                byte[] coldBl   = Gx9Protocol.encodeThumbBl(Gx9Protocol.COLD_ENTRY_ADDR, Gx9Protocol.COLD_BOOT_ADDR);
                byte[] permBlV2 = Gx9Protocol.encodeThumbBl(Gx9Protocol.KEY_ENTRY_ADDR, Gx9Protocol.PERM_STUB_ADDR);

                byte[] keyCur  = usb.ramRead(Gx9Protocol.KEY_ENTRY_ADDR, 4);
                byte[] coldCur = usb.ramRead(Gx9Protocol.COLD_ENTRY_ADDR, 4);
                byte[] jmpCur  = usb.ramRead(Gx9Protocol.STUB_ADDR, Gx9Protocol.STUB_JUMP_V2.length);
                byte[] stubCur = usb.ramRead(Gx9Protocol.PERM_STUB_ADDR, stub.length);
                byte[] cbtCur  = usb.ramRead(Gx9Protocol.COLD_BOOT_ADDR, cold.length);
                byte[] mbox    = usb.ramRead(Gx9Protocol.MBOX_IO_ADDR, 32);
                byte[] exc     = usb.ramRead(Gx9Protocol.STUB_STAT_ADDR, 16);

                boolean isPermV2 = Arrays.equals(keyCur, permBlV2);
                boolean isV2Armed = Arrays.equals(coldCur, coldBl)
                    && Arrays.equals(jmpCur, Gx9Protocol.STUB_JUMP_V2)
                    && Arrays.equals(stubCur, stub)
                    && Arrays.equals(cbtCur, cold);

                String keyState  = Arrays.equals(keyCur, Gx9Protocol.KEY_ORIG_BYTES) ? "ORIG (原厂)"
                                 : isPermV2 ? "PERM_V2 (已刷永久底座 @ 0x04762000)" : Gx9Protocol.toHex(keyCur);
                String coldState = Arrays.equals(coldCur, Gx9Protocol.COLD_ORIG_BYTES) ? "ORIG (原厂)"
                                 : Arrays.equals(coldCur, coldBl) ? "ARMED (待轻触屏幕启动)" : Gx9Protocol.toHex(coldCur);
                int ntchMagic = Gx9Protocol.getU32LE(mbox, 0);
                int gx9Exc    = Gx9Protocol.getU32LE(exc, 12);

                appendLog(String.format(Locale.US, "0x%08X (key ) : %s", Gx9Protocol.KEY_ENTRY_ADDR, keyState));
                appendLog(String.format(Locale.US, "0x%08X (cold) : %s", Gx9Protocol.COLD_ENTRY_ADDR, coldState));
                appendLog(String.format(Locale.US, "0x%08X (  8B): %s", Gx9Protocol.STUB_ADDR,
                    Arrays.equals(jmpCur, Gx9Protocol.STUB_JUMP_V2) ? "V2_TRAMPOLINE" : "EMPTY/OTHER"));
                appendLog(String.format(Locale.US, "0x%08X (%dB): %s", Gx9Protocol.PERM_STUB_ADDR, stub.length,
                    Arrays.equals(stubCur, stub) ? "LOADED (V2)" : "EMPTY/OTHER"));
                appendLog(String.format(Locale.US, "0x%08X (%dB): %s", Gx9Protocol.COLD_BOOT_ADDR, cold.length,
                    Arrays.equals(cbtCur, cold) ? "LOADED" : "EMPTY/OTHER"));
                appendLog(String.format(Locale.US, "NTCH=0x%08X  GX9EXC=0x%08X", ntchMagic, gx9Exc));

                for (int off = 0; off + 32 <= stubCur.length; off += 4) {
                    if (Gx9Protocol.getU32LE(stubCur, off) == 0x54534C47) {
                        int glstSt  = Gx9Protocol.getU32LE(stubCur, off + 4);
                        int glstErr = Gx9Protocol.getU32LE(stubCur, off + 16);
                        int glstSz  = Gx9Protocol.getU32LE(stubCur, off + 20);
                        appendLog(String.format(Locale.US, "GLST state=%d last_err=%d size=%d", glstSt, glstErr, glstSz));
                        break;
                    }
                }

                if (ntchMagic == 0x4843544E) {
                    setBanner(true, "✅ NOVA 已在相机内存中运行！可直接拔线使用。", true);
                } else if (isPermV2) {
                    setBanner(true, "✅ 相机已刷入永久 SD 启动固件 (V2 @ 0x04762000)，无需 OTG 注入！直接拔线开机即可自动加载。", true);
                } else if (isV2Armed) {
                    setBanner(true, "✅ V2 引导已就绪！拔线后在标准取景画面轻点屏幕并保持静止约 2 秒即可启动 NOVA。", true);
                } else if (Arrays.equals(keyCur, Gx9Protocol.KEY_ORIG_BYTES) &&
                           Arrays.equals(coldCur, Gx9Protocol.COLD_ORIG_BYTES)) {
                    setBanner(true, "✅ 相机处于标准 GX9 V1.5 原厂工程模式，可点击「一键加载 NOVA」。", true);
                }
                setProgressUi(100, "检测完成");
            } catch (Exception e) {
                appendLog("❌ 检测失败: " + e.getMessage());
                setBanner(true, "检测失败：" + e.getMessage(), false);
                setProgressUi(0, "检测失败");
            } finally {
                setBusy(false);
            }
        });
    }

    private void runInject() {
        if (busy) return;
        UsbDevice dev = ensureReadyDevice();
        if (dev == null) return;
        setBusy(true);
        setBanner(false, "", true);
        setProgressUi(0, "准备校验相机固件状态...");

        worker.execute(() -> {
            try (Gx9UsbTransport usb = new Gx9UsbTransport(usbManager, dev)) {
                byte[] stub = readAsset("loader_stub_perm.bin");
                byte[] cold = readAsset("cold_boot.bin");
                if ((stub.length & 1) != 0) stub = Arrays.copyOf(stub, stub.length + 1);
                if ((cold.length & 1) != 0) cold = Arrays.copyOf(cold, cold.length + 1);
                byte[] coldBl   = Gx9Protocol.encodeThumbBl(Gx9Protocol.COLD_ENTRY_ADDR, Gx9Protocol.COLD_BOOT_ADDR);
                byte[] permBlV2 = Gx9Protocol.encodeThumbBl(Gx9Protocol.KEY_ENTRY_ADDR, Gx9Protocol.PERM_STUB_ADDR);

                byte[] keyCur  = usb.ramRead(Gx9Protocol.KEY_ENTRY_ADDR, 4);
                byte[] coldCur = usb.ramRead(Gx9Protocol.COLD_ENTRY_ADDR, 4);
                byte[] jmpCur  = usb.ramRead(Gx9Protocol.STUB_ADDR, Gx9Protocol.STUB_JUMP_V2.length);
                byte[] stubCur = usb.ramRead(Gx9Protocol.PERM_STUB_ADDR, stub.length);
                byte[] cbtCur  = usb.ramRead(Gx9Protocol.COLD_BOOT_ADDR, cold.length);

                if (Arrays.equals(coldCur, coldBl) &&
                    Arrays.equals(jmpCur, Gx9Protocol.STUB_JUMP_V2) &&
                    Arrays.equals(stubCur, stub) &&
                    Arrays.equals(cbtCur, cold)) {
                    appendLog("V2 引导钩子已完整挂载，无需重复写入");
                    setProgressUi(100, "V2 引导已就绪");
                    setBanner(true, "✅ V2 引导已就绪！请拔掉 OTG 线，在标准取景画面轻点屏幕并保持静止约 2 秒即可启动 NOVA。", true);
                    return;
                }
                if (Arrays.equals(keyCur, permBlV2)) {
                    appendLog("检测到相机已刷入永久 SD 启动固件 (V2 @ 0x04762000)，无需再通过手机注入内存");
                    setProgressUi(100, "已安装永久启动 V2");
                    setBanner(true, "✅ 相机已刷入永久 SD 启动固件 (V2 @ 0x04762000)，无需手机注入！直接拔线开机即可自动加载。", true);
                    return;
                }
                if (!Arrays.equals(keyCur, Gx9Protocol.KEY_ORIG_BYTES) ||
                    !Arrays.equals(coldCur, Gx9Protocol.COLD_ORIG_BYTES)) {
                    byte[] mbox = usb.ramRead(Gx9Protocol.MBOX_IO_ADDR, 8);
                    int ntch = Gx9Protocol.getU32LE(mbox, 0);
                    if (ntch == 0x4843544E) {
                        appendLog("检测到 NOVA 已在运行中 (NTCH=0x4843544E)");
                        setProgressUi(100, "NOVA 已运行");
                        setBanner(true, "✅ NOVA 已在运行中，无需重复加载！可直接拔线使用。", true);
                        return;
                    }
                    String msg = String.format(Locale.US,
                        "目标指令与 GX9 V1.5 原厂不一致，已安全中止（如已加载过请先扣电池 2 秒清空内存）！key=%s cold=%s",
                        Gx9Protocol.toHex(keyCur), Gx9Protocol.toHex(coldCur));
                    appendLog("❌ " + msg);
                    setBanner(true, msg, false);
                    setProgressUi(0, "已安全中止");
                    return;
                }

                int jmpLen = Gx9Protocol.STUB_JUMP_V2.length;
                int totalHalfwords = (stub.length + jmpLen + cold.length + coldBl.length) / 2;
                Gx9UsbTransport.ProgressCallback cb = (done, total) -> {
                    int pct = Math.min(99, (done * 100) / total);
                    setProgressUi(pct, String.format(Locale.US, "正在写入 V2 隔离内存引导 (%d / %d)...", done, total));
                };

                int stepOff = 0;
                appendLog("[1/4] 写入 V2 loader_stub_perm.bin (" + stub.length + "B -> 0x04762000 + 8B 跳板 -> 0x04760000) ...");
                usb.ramWriteBytes(Gx9Protocol.PERM_STUB_ADDR, stub, cb, stepOff, totalHalfwords);
                stepOff += stub.length / 2;
                usb.ramWriteBytes(Gx9Protocol.STUB_ADDR, Gx9Protocol.STUB_JUMP_V2, cb, stepOff, totalHalfwords);
                stepOff += jmpLen / 2;
                if (!Arrays.equals(usb.ramRead(Gx9Protocol.PERM_STUB_ADDR, stub.length), stub) ||
                    !Arrays.equals(usb.ramRead(Gx9Protocol.STUB_ADDR, jmpLen), Gx9Protocol.STUB_JUMP_V2)) {
                    throw new IOException("V2 loader_stub / 8B 跳板回读校验失败");
                }

                appendLog("[2/4] 写入 cold_boot.bin (" + cold.length + "B -> 0x04760E00) ...");
                usb.ramWriteBytes(Gx9Protocol.COLD_BOOT_ADDR, cold, cb, stepOff, totalHalfwords);
                stepOff += cold.length / 2;
                if (!Arrays.equals(usb.ramRead(Gx9Protocol.COLD_BOOT_ADDR, cold.length), cold)) {
                    throw new IOException("cold_boot 回读校验失败");
                }

                appendLog("[3/4] 挂载 0-Hz 触摸冷入口 0x03F6D3E8 (" + Gx9Protocol.toHex(coldBl) + ") ...");
                usb.ramWriteBytes(Gx9Protocol.COLD_ENTRY_ADDR, coldBl, cb, stepOff, totalHalfwords);
                if (!Arrays.equals(usb.ramRead(Gx9Protocol.COLD_ENTRY_ADDR, 4), coldBl)) {
                    throw new IOException("冷入口回读校验失败");
                }

                appendLog("[4/4] 🎉 V2 隔离引导写入并逐字节回读校验通过！（Flash 全程未触碰）");
                setProgressUi(100, "加载成功！请拔线并在取景画面轻点屏幕");
                setBanner(true, "🎉 V2 引导加载成功！\n请拔掉 OTG 数据线，在标准取景画面轻点一下触摸屏并保持静止约 2 秒完成启动（V1.0.2A 按 MENU 见左下第 6 个 ✨ 图标）！", true);
            } catch (Exception e) {
                appendLog("❌ 加载失败: " + e.getMessage());
                setBanner(true, "加载失败：" + e.getMessage(), false);
                setProgressUi(0, "加载失败");
            } finally {
                setBusy(false);
            }
        });
    }
}
