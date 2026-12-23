"""Read the latest completed GX9 IS T01 capture, without live USB polling."""
import csv
import re
import struct
import sys
from pathlib import Path
from statistics import median

BUILD = Path(__file__).resolve().parents[1] / '_build'
OUT = BUILD / 'gx9_is_test'
VERSION = b'GX9 IS T01'
SLOTS = 2048
ROW = struct.Struct('<IIIiiI19h7H10BHII')
FIELDS = ('seq clock flags lens_x lens_y shutter '
          'yaw0 yaw1 yaw2 yaw3 pitch0 pitch1 pitch2 pitch3 roll0 roll1 roll2 roll3 '
          'bias_x bias_y bias_roll a b c roll_cdeg base roll_limit radius lens_limit '
          'focal_x2 issued lens_id keys mask mode stable cursor cursor_end pending nd '
          'enabled dial view flags_end clock_end').split()


def capture(read, address):
    """Reassemble the last frozen bank, including up to 250 pre-trigger ticks."""
    serial, ticks, *meta = struct.unpack('<8I', read(address, 32))
    if not serial:
        raise ValueError(f'No completed capture yet ({ticks} ticks)')
    bank = (serial - 1) & 1
    first, last, count = meta[3*bank:3*bank+3]
    if not (1 <= first <= last and count - last == 100):
        raise ValueError('Invalid capture header')
    start = max(1, first - 250, count - SLOTS + 1)
    if start > first:
        raise ValueError('Capture exceeded the ring, first exposure lost')
    base = address + 1024 + bank*SLOTS*ROW.size
    pos = (start - 1) % SLOTS
    n = count - start + 1
    head = min(SLOTS - pos, n)
    data = read(base + pos*ROW.size, head*ROW.size)
    if head < n:
        data += read(base, (n - head)*ROW.size)
    if struct.unpack('<I', read(address, 4))[0] != serial:
        raise ValueError('A newer capture completed during transfer, read again')
    rows = [dict(zip(FIELDS, row)) for row in ROW.iter_unpack(data)]
    if [r['seq'] for r in rows] != list(range(start, count+1)):
        raise ValueError('Incomplete or stale capture')
    return serial, first, rows


def export(path, first, rows):
    # 041F2F94 converts the down-counter delta to microseconds via *32 / 54.
    # Keep raw counts as well. QEMU uses a different input frequency.
    origin = rows[first - rows[0]['seq']]['clock']
    with path.open('x', newline='') as out:
        writer = csv.writer(out)
        writer.writerow(['relative_us', 'valid_slot', *FIELDS])
        for r in rows:
            diff = ((origin - r['clock'] + 2**31) % 2**32) - 2**31
            valid = (r['cursor'] == r['cursor_end'] < 30 and r['flags'] == r['flags_end'])
            writer.writerow([round(diff*32/54), int(valid), *r.values()])


def main():
    # Reuse the R13 lab's read-only transport. No camera setup or RAM writes.
    sys.path.insert(0, str(BUILD / 'gx9_is_assist'))
    import sample as usb
    binary = (OUT / 'GX9LDR.BIN').read_bytes()
    version = 0x800000 + binary.index(VERSION)
    symbols = dict(re.findall(r'^\s+(\w+)\s+= (0x\w+)$', (OUT/'obj/nova.map').read_text(), re.M))
    address = int(symbols['gx9_is_trace'], 16)
    usb.u = usb.lib.gx9_ro_open()
    if not usb.u:
        sys.exit('GX9 not connected')
    try:
        if usb.read(version, len(VERSION)) != VERSION:
            sys.exit('Camera does not match the IS T01 build')
        print('IS T01, capture and ticks', struct.unpack('<II', usb.read(address, 8)),
              'lens', hex(usb.val(0x063501b8, 2)), 'mm', usb.val(0x063501b4, 2)/2,
              'IS', usb.val(0x06352e24, 1), 'ND', usb.val(int(symbols['gx9_nd_choice'],16))*2,
              'shutter', usb.val(0x03eb5a04), 'exception', hex(usb.val(0x047601fc)))
        if len(sys.argv) == 1:
            return
        usb.lib.set_poll_wait(8)
        serial, first, rows = capture(usb.read, address)
    finally:
        usb.lib.gx9_ro_close(usb.u)
    export(Path(sys.argv[1]), first, rows)
    intervals = [((a['clock']-b['clock']) % 2**32)*32/54000 for a,b in zip(rows, rows[1:])]
    print('capture', serial, 'samples', len(rows), 'median/max ms',
          round(median(intervals), 3), round(max(intervals), 3))


if __name__ == '__main__':
    main()
