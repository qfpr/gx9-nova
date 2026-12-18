package com.lumix.gx9novaloader;

import android.hardware.usb.UsbConstants;
import android.hardware.usb.UsbDevice;
import android.hardware.usb.UsbDeviceConnection;
import android.hardware.usb.UsbEndpoint;
import android.hardware.usb.UsbInterface;
import android.hardware.usb.UsbManager;

import java.io.ByteArrayOutputStream;
import java.io.Closeable;
import java.io.IOException;
import java.util.Arrays;

/**
 * Android USB Host transport for Panasonic LUMIX DC-GX9 Service Mode (04DA:2370).
 */
public final class Gx9UsbTransport implements Closeable {

    public interface ProgressCallback {
        void onStep(int done, int total);
    }

    private static final int TIMEOUT_MS = 1500;

    private final UsbDeviceConnection conn;
    private final UsbInterface intf;
    private final UsbEndpoint epOut;
    private final UsbEndpoint epIn;

    public Gx9UsbTransport(UsbManager mgr, UsbDevice device) throws IOException {
        if (device.getInterfaceCount() < 1) {
            throw new IOException("USB 设备无可用接口");
        }
        UsbInterface candidate = device.getInterface(0);
        UsbEndpoint out = null;
        UsbEndpoint in = null;
        for (int i = 0; i < candidate.getEndpointCount(); i++) {
            UsbEndpoint ep = candidate.getEndpoint(i);
            if (ep.getType() == UsbConstants.USB_ENDPOINT_XFER_BULK) {
                if (ep.getDirection() == UsbConstants.USB_DIR_OUT && ep.getAddress() == 0x01) {
                    out = ep;
                } else if (ep.getDirection() == UsbConstants.USB_DIR_IN && ep.getAddress() == 0x82) {
                    in = ep;
                }
            }
        }
        if (out == null || in == null) {
            throw new IOException("未找到 0x01/0x82 Bulk 端点（请确认相机处于工程模式）");
        }
        UsbDeviceConnection c = mgr.openDevice(device);
        if (c == null) {
            throw new IOException("无法打开 USB 设备（请重新插拔或授予 USB 权限）");
        }
        if (!c.claimInterface(candidate, true)) {
            c.close();
            throw new IOException("无法独占 USB 工程接口 0");
        }
        this.conn = c;
        this.intf = candidate;
        this.epOut = out;
        this.epIn = in;
    }

    private void prepare(int index) throws IOException {
        int rc = conn.controlTransfer(0x40, 0, 0, index, null, 0, TIMEOUT_MS);
        if (rc != 0) {
            throw new IOException("controlTransfer(" + index + ") 失败: rc=" + rc);
        }
    }

    private void bulkWrite(byte[] data) throws IOException {
        int off = 0;
        while (off < data.length) {
            int n = conn.bulkTransfer(epOut, data, off, data.length - off, TIMEOUT_MS);
            if (n <= 0) {
                throw new IOException("USB Bulk 写入失败: n=" + n);
            }
            off += n;
        }
    }

    private byte[] bulkRead(int size) throws IOException {
        byte[] buf = new byte[size];
        int off = 0;
        while (off < size) {
            int n = conn.bulkTransfer(epIn, buf, off, size - off, TIMEOUT_MS);
            if (n <= 0) {
                throw new IOException("USB Bulk 读取失败: n=" + n + " (" + off + "/" + size + ")");
            }
            off += n;
        }
        return buf;
    }

    private byte[] exchange(byte[] req, int respType, int respSize, int delayMs) throws IOException {
        prepare(0);
        bulkWrite(req);
        try {
            Thread.sleep(delayMs);
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
            throw new IOException("操作被中断", e);
        }
        prepare(1);
        byte[] typeByte = bulkRead(1);
        if ((typeByte[0] & 0xFF) != respType) {
            throw new IOException(String.format("服务响应类型异常: 0x%02x (期望 0x%02x)", typeByte[0] & 0xFF, respType));
        }
        prepare(1);
        return bulkRead(respSize);
    }

    public byte[] ramRead(int addr, int len) throws IOException {
        long start = Gx9Protocol.SERVICE_BASE + (addr & 0xFFFFFFFFL);
        long aligned = start & ~0x3FFL;
        long end = start + len;
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        for (long a = aligned; a < end; a += 1024L) {
            byte[] rep = exchange(Gx9Protocol.buildRead1KPacket(a), 0x01, 1030, 50);
            out.write(Gx9Protocol.parseRead1KReply(rep));
        }
        byte[] full = out.toByteArray();
        int sliceOff = (int) (start & 0x3FFL);
        return Arrays.copyOfRange(full, sliceOff, sliceOff + len);
    }

    public void ramWriteBytes(int addr, byte[] rawData, ProgressCallback cb, int stepOffset, int totalSteps) throws IOException {
        if ((addr & 1) != 0) {
            throw new IllegalArgumentException("RAM write address must be 2-byte aligned");
        }
        byte[] data = rawData;
        if ((data.length & 1) != 0) {
            data = Arrays.copyOf(rawData, rawData.length + 1);
        }
        long base = Gx9Protocol.SERVICE_BASE + (addr & 0xFFFFFFFFL);
        for (int i = 0; i < data.length; i += 2) {
            int val = (data[i] & 0xFF) | ((data[i + 1] & 0xFF) << 8);
            byte[] ack = exchange(Gx9Protocol.buildWriteHalfwordPacket(base + i, val), 0x08, 16, 80);
            Gx9Protocol.verifyWriteAck(ack);
            if (cb != null) {
                cb.onStep(stepOffset + (i / 2) + 1, totalSteps);
            }
        }
    }

    @Override
    public void close() {
        try {
            conn.releaseInterface(intf);
        } catch (Exception ignored) {
        }
        try {
            conn.close();
        } catch (Exception ignored) {
        }
    }
}
