package com.lumix.gx9novaloader;

import java.util.Arrays;

/**
 * Pure-Java protocol helpers for LUMIX DC-GX9 V1.5 USB Service Mode (04DA:2370).
 * Zero Android dependencies so it can be cross-verified byte-for-byte on host JVM.
 */
public final class Gx9Protocol {

    public static final int VID = 0x04DA; // 1242
    public static final int PID = 0x2370; // 9072
    public static final long SERVICE_BASE = 0x80000000L;

    public static final int COLD_ENTRY_ADDR = 0x03F6D3E8;
    public static final byte[] COLD_ORIG_BYTES = new byte[] {
        0x12, (byte) 0xF3, 0x5F, (byte) 0xFD
    };

    public static final int KEY_ENTRY_ADDR = 0x041B5C12;
    public static final byte[] KEY_ORIG_BYTES = new byte[] {
        (byte) 0xFF, (byte) 0xF7, 0x48, (byte) 0xFE
    };

    public static final int STUB_ADDR      = 0x04760000;
    public static final int PERM_STUB_ADDR = 0x04762000;
    public static final int COLD_BOOT_ADDR = 0x04760E00;
    public static final int STUB_STAT_ADDR = 0x047601F0;
    public static final int MBOX_ISP_ADDR  = 0x11510000;
    public static final int MBOX_IO_ADDR   = 0x11518000;

    /* 8-byte Thumb-2 veneer @ 0x04760000 -> 0x04762001 so cold_boot.bin never collides with 0x04760200 veneers */
    public static final byte[] STUB_JUMP_V2 = new byte[] {
        (byte) 0xDF, (byte) 0xF8, 0x00, (byte) 0xF0,
        0x01, 0x20, 0x76, 0x04
    };

    public static final byte[] WRITE_ACK = new byte[] {
        0x08, 0x00, (byte) 0xFF, 0x01,
        0, 0, 0, 0,
        0, 0, 0, 0,
        0, 0, 0, 0
    };

    private Gx9Protocol() {}

    public static void putU16LE(byte[] buf, int off, int val) {
        buf[off]     = (byte) (val & 0xFF);
        buf[off + 1] = (byte) ((val >>> 8) & 0xFF);
    }

    public static void putU32LE(byte[] buf, int off, long val) {
        buf[off]     = (byte) (val & 0xFF);
        buf[off + 1] = (byte) ((val >>> 8) & 0xFF);
        buf[off + 2] = (byte) ((val >>> 16) & 0xFF);
        buf[off + 3] = (byte) ((val >>> 24) & 0xFF);
    }

    public static int getU32LE(byte[] buf, int off) {
        return (buf[off] & 0xFF)
            | ((buf[off + 1] & 0xFF) << 8)
            | ((buf[off + 2] & 0xFF) << 16)
            | ((buf[off + 3] & 0xFF) << 24);
    }

    public static String toHex(byte[] data) {
        StringBuilder sb = new StringBuilder(data.length * 2);
        for (byte b : data) {
            sb.append(Character.forDigit((b >>> 4) & 0xF, 16));
            sb.append(Character.forDigit(b & 0xF, 16));
        }
        return sb.toString();
    }

    /**
     * Encode Thumb-2 unconditional BL from pcAddr to targetAddr (4 bytes, little-endian halfwords).
     */
    public static byte[] encodeThumbBl(int pcAddr, int targetAddr) {
        int disp = targetAddr - (pcAddr + 4);
        int u = disp & 0x1FFFFFF;
        int s = (u >>> 24) & 1;
        int i1 = (u >>> 23) & 1;
        int i2 = (u >>> 22) & 1;
        int j1 = (1 - i1) ^ s;
        int j2 = (1 - i2) ^ s;
        int imm10 = (u >>> 12) & 0x3FF;
        int imm11 = (u >>> 1) & 0x7FF;
        int hw1 = 0xF000 | (s << 10) | imm10;
        int hw2 = 0xD000 | (j1 << 13) | (j2 << 11) | imm11;
        byte[] out = new byte[4];
        putU16LE(out, 0, hw1);
        putU16LE(out, 2, hw2);
        return out;
    }

    /**
     * Build 1030-byte 1 KiB RAM read command (opcode 0x5C).
     */
    public static byte[] buildRead1KPacket(long alignedServiceAddr) {
        if ((alignedServiceAddr & 0x3FFL) != 0L) {
            throw new IllegalArgumentException("Address must be 1 KiB aligned");
        }
        byte[] p = new byte[1030];
        p[0] = 0x01;
        p[1] = 0x00;
        p[2] = (byte) 0xFF;
        p[3] = 0x5C;
        putU32LE(p, 4, alignedServiceAddr);
        putU32LE(p, 8, alignedServiceAddr + 1024L);
        int sum = 0;
        for (int i = 1; i <= 1027; i++) {
            sum += (p[i] & 0xFF);
        }
        p[1028] = (byte) (sum & 0xFF);
        p[1029] = 0x00;
        return p;
    }

    /**
     * Validate 1030-byte read reply and return 1024-byte payload.
     */
    public static byte[] parseRead1KReply(byte[] rep) {
        if (rep == null || rep.length != 1030) {
            throw new IllegalArgumentException("Invalid read reply length: " + (rep == null ? -1 : rep.length));
        }
        if (rep[0] != 0x01 || rep[1] != 0x00 || (rep[2] & 0xFF) != 0xFF || rep[3] != 0x05) {
            throw new IllegalArgumentException("Unexpected read reply header");
        }
        int sum = 0;
        for (int i = 1; i <= 1027; i++) {
            sum += (rep[i] & 0xFF);
        }
        if ((rep[1028] & 0xFF) != (sum & 0xFF) || rep[1029] != 0x00) {
            throw new IllegalArgumentException("Read reply checksum/terminator mismatch");
        }
        return Arrays.copyOfRange(rep, 4, 1028);
    }

    /**
     * Build 16-byte service halfword write command (opcode 0x9C).
     */
    public static byte[] buildWriteHalfwordPacket(long serviceAddr, int u16Val) {
        byte[] p = new byte[16];
        p[0] = 0x08;
        p[1] = 0x00;
        p[2] = (byte) 0xFF;
        p[3] = (byte) 0x9C;
        putU32LE(p, 4, serviceAddr);
        putU16LE(p, 8, u16Val & 0xFFFF);
        int sum = 0;
        for (int i = 1; i <= 13; i++) {
            sum += (p[i] & 0xFF);
        }
        p[14] = (byte) (sum & 0xFF);
        p[15] = 0x00;
        return p;
    }

    public static void verifyWriteAck(byte[] ack) {
        if (!Arrays.equals(ack, WRITE_ACK)) {
            throw new IllegalArgumentException("Write ACK mismatch: " + (ack == null ? "null" : toHex(ack)));
        }
    }
}
