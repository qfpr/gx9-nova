"""Run the linked IS sampler against synthetic volatile RAM and a mock timer."""
import csv
import struct
import tempfile
from pathlib import Path
from gx9_nd_qemu import IS_TEST, loader, run, symbols
from gx9_is_trace import capture, export, FIELDS, ROW, SLOTS, VERSION

addr = int(symbols['gx9_is_trace'], 16)
size = 1024 + 2*SLOTS*ROW.size
assert IS_TEST and VERSION in loader and len(loader) <= 0x200000
assert addr % 1024 == 0 and 0x800000 <= addr <= 0x800000+len(loader)-size
assert not any(loader[addr-0x800000:addr-0x800000+size])
assert ROW.size == 96 and len(FIELDS) == len(ROW.unpack(bytes(96)))
alias = addr | 0x10000000
driver = f"""
#define B(a) (*(volatile unsigned char *)(a))
#define H(a) (*(volatile unsigned short *)(a))
#define W(a) (*(volatile unsigned *)(a))
#define CLOCK W(0x7f020024)
#define FLAGS W(0x05fa2dc8)
#define CURSOR B(0x05fa2e5d)
#define SAMPLE() ((void (*)(void)){symbols['gx9_is_sample']})()
__attribute__((naked,section(".text.entry"))) void entry(void) {{
    __asm__("mov sp,#0x700000; b run");
}}
static void ticks(unsigned n) {{
    while (n--) {{ SAMPLE(); CLOCK -= 16875; }}
}}
void run(void) {{
    ((void (*)(void)){symbols['gx9_nd_install']})();
    SAMPLE(); /* uninitialized timer table */
    W(0x05eca9f4) = 0x7f020020;
    CLOCK = 16875u*2111u;
    B(0x062191a8) = 0xf1;
    W(0x06350228) = -1801; W(0x0635022c) = 1242;
    H(0x063501b4) = 70; H(0x063501b8) = 0x1033;
    B(0x06352e24) = 1; B(0x0613810c) = 0x11; H(0x05ec0b4c) = 0x1001;
    H(0x05fa2e22) = 560; H(0x05fa2e24) = 750;
    H(0x05fa2e26) = 793; H(0x05fa2e28) = 244;
    for (unsigned i=0; i<19; i++) H(0x05fa2e60+29*38+i*2) = i-12;
    CURSOR = 0; ticks(2100); /* slot 29, pre-trigger ring wrap */
    FLAGS = 512; W(0x05fa2dd0) = 7; W(0x05fa2dd4) = 2; ticks(100);
    FLAGS = 0; ticks(99);
    if (W({alias})) return;
    ticks(1);
    if (W({alias}) != 1) return;
    CURSOR = 255; ticks(1);
    CURSOR = 11; H(0x05fa2e60+10*38+30) = -987;
    W({symbols['gx9_nd_choice']}) = 4;
    ((void (*)(void)){symbols['gx9_nd_select']})();
    W(0x05ec75d0) = W(0x06144438) = 0x700;
    W(0x05ec985c) = 1;
    for (unsigned i=1; i<=9; i++) {{ H(0x0614445c) = i; ticks(12); }}
    W(0x05ec985c) = 0; ticks(100);
    for (;;) {{}}
}}
"""
# Allocate RAM up through the free-running counter address, no peripherals.
blob = run(driver, language='c', ram_size='2048M', output=alias, size=size)
serial, ticks = struct.unpack_from('<II', blob)
assert (serial, ticks) == (2, 2509), (serial, ticks)

def saved(n):
    image = struct.pack('<I', n) + blob[4:]
    return capture(lambda a, length: image[a:a+length], 0)

_, first, rows = saved(1)
assert first == 2101 and len(rows) == 450
r = rows[250]
assert (r['keys'], r['flags'], r['mask'], r['mode']) == (1, 512, 7, 2)
assert (r['base'],r['roll_limit'],r['radius'],r['lens_limit']) == (560,750,793,244)
assert (r['lens_id'],r['focal_x2'],r['lens_x'],r['lens_y']) == (0x1033,70,-1801,1242)
assert tuple(r.values())[6:25] == tuple(range(-12,7))
with tempfile.TemporaryDirectory() as d:
    path = Path(d)/'wrap.csv'
    export(path, first, rows)
    with path.open() as f:
        assert [int(r['relative_us']) for r in csv.DictReader(f)] == list(range(-2500000,2000000,10000))
_, first, rows = saved(2)
assert first == 2 and len(rows) == 209
assert rows[0]['cursor'] == 255 and not any(tuple(rows[0].values())[6:25])
assert all(r['a'] == -987 and r['nd'] == 8 for r in rows[1:])
assert [r['issued'] for r in rows if r['pending']] == [i//12+1 for i in range(108)]
print('  [IS] Clock wrap, slot bounds, pre-trigger wrap, tail, both banks and ND8 verified in RAM.')
