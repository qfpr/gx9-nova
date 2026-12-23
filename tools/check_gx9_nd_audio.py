"""Exercise the linked ND hooks and stock GX9 shutter sound path without devices."""
import struct
from gx9_nd_qemu import run, symbols

# Mode, ND choice, latched type, sound's sequence type, shutter, volume, tone, count.
tests = [(m,c,0x700,0x700,1,v,(c-1)%3,2*c+1)
         for m in (0x10,0x64) for c in (1,2,3,4) for v in (0,1,2)]
tests += [(0x64,0,0x700,0x700,1,1,0,6), (0x10,3,0x100,0x700,1,2,1,6),
          (0x10,3,0x700,0x200,1,2,2,4), (0x10,2,0x700,0x700,2,2,0,4)]
# ND choice, capture types, outstanding, mask, AE restriction, veto, Tv, expected.
ae_tests = [
    (1,0x700,0x700,0,3,0,0,1280,2),  # before first release
    (1,0x700,0x700,1,3,0,0,1280,1),
    (1,0x700,0x700,0,3,0,0,1280,2),  # completed, stale group latch
    (1,0x700,0x700,3,3,0,0,1280,1),
    (1,0x700,0x700,4,3,0,0,1280,2),  # invalid outstanding count
    (1,0x700,0x700,0xffffffff,3,0,0,1280,2),
    (2,0x700,0x700,2,3,0,0,1280,1),
    (3,0x700,0x700,1,3,0,0,1280,1),
    (4,0x700,0x700,8,3,0,0,1280,1),
    (4,0x700,0x700,9,3,0,0,1280,1),
    (4,0x700,0x700,10,3,0,0,1280,2),
    (3,0x700,0x700,1,3,1,0,1280,2),  # AE requires mechanical
    (3,0x700,0x700,1,3,0,1,1280,2),  # final mechanical veto
    (3,0x700,0x700,1,3,0,0,-256,2),
    (3,0x700,0x700,1,1,0,0,1280,2),
    (3,0x700,0x700,1,2,0,0,1280,1),
    (3,0x700,0x700,1,4,0,0,1280,0),
    (3,0x700,0x700,1,5,0,0,1280,2),
    (3,0x700,0x100,1,3,0,0,1280,2),
    (3,0x100,0x700,1,3,0,0,1280,2),
    (3,0x200,0x200,1,3,0,0,1280,2),
    (0,0x700,0x700,1,3,0,0,1280,2),
    (0,0x700,0x700,1,3,0,0,3328,1),  # native AUTO above Tv 12
]
driver = f"""
#define B(a) (*(volatile unsigned char *)(a))
#define H(a) (*(volatile unsigned short *)(a))
#define W(a) (*(volatile unsigned *)(a))
#define CALL(a) ((void(*)(void))(a))()
__attribute__((naked,section(".text.entry"))) void entry(void) {{
    __asm__("mov sp,#0x700000; mrc p15,0,r0,c1,c0,2; orr r0,r0,#0xf00000;"
            "mcr p15,0,r0,c1,c0,2; isb; mov r0,#0x40000000; vmsr fpexc,r0; b run");
}}
void run(void) {{
    unsigned *c = (unsigned *)0x20000;
    volatile unsigned *out = (unsigned *)0x30000;
    CALL({symbols['gx9_nd_install']});
    for (unsigned k=0;k<{len(tests)};++k,c+=8) {{
        B(0x0613810c) = c[0];
        W({symbols['gx9_nd_choice']}) = c[1];
        CALL({symbols['gx9_nd_select']});
        ((void(*)(unsigned)){symbols['gx9_nd_group_start']})(c[2]);
        unsigned slot = k % 16;
        unsigned seq = 0x0738be40 + slot * 0xa8;
        W(seq) = c[3];
        W(seq+0x60) = slot;
        H(0x05fee9e8) = c[4];
        B(seq+0x20) = c[5];
        B(0x06352edc) = c[6];
        for (unsigned i=0;i<c[7];++i) {{
            W(0x072c7394 + slot*64 + 0x28) = i;
            W(0x60) = 0;
            ((void(*)(unsigned,unsigned))0x0402d6bd)(0x40000,seq);
            unsigned msg = W(0x60);
            *out++ = msg;
            *out++ = msg && ((int(*)(unsigned,unsigned,unsigned))0x0408dc49)
                            ((msg>>8)&255,(msg>>16)&255,msg>>24);
        }}
    }}
    *out++ = W({symbols['gx9_nd_audio_trace']});
    *out++ = W({symbols['gx9_nd_audio_trace']}+4);
    W(0x50008) = W(0x52328) = 0x51000;  // AE settings
    W(0x5000c) = 0x52000;              // AE context
    B(0x5119e) = 1;                    // avoid exposure bracketing
    for (unsigned k=0;k<{len(ae_tests)};++k,c+=8) {{
        B(0x0613810c) = 0x10;
        W({symbols['gx9_nd_choice']}) = c[0];
        CALL({symbols['gx9_nd_select']});
        ((void(*)(unsigned)){symbols['gx9_nd_group_start']})(c[1]);
        W(0x05ec75d0) = c[1];
        W(0x06144438) = c[2];
        W(0x05ec985c) = c[3];
        W(0x5006c) = W(0x524bc) = c[4];
        B(0x511e4) = c[5];
        B(0x05f6288a) = ((unsigned(*)(unsigned))0x041fc691)(0x50000);
        typedef unsigned (*choose)(unsigned,unsigned,unsigned,unsigned,unsigned,
                                   unsigned,unsigned,unsigned,unsigned);
        *out++ = ((choose)0x04000633)(0x52000,0x05f62888,0,0,0,0,c[7],0,c[6]);
        *out++ = W(0x524bc);
    }}
    *out++ = W({symbols['gx9_nd_audio_trace']}+8);
    *out = 0xdec0de;
    for (;;) {{}}
}}
"""

# Record the stock queue message at 0x60. Stand in for burst notification,
# external sound state and queue I/O, retaining the real volume gate.
patches = {addr:bytes.fromhex('00207047') for addr in (0x4072068,0x407203e,0x4071f3c)}
patches[0x408dd4c] = bytes.fromhex('7047')
patches[0x40808d6] = bytes.fromhex('602001607047')
inputs = {0x20000:b''.join(struct.pack('<8I',*c) for c in tests) +
                  b''.join(struct.pack('<7Ii',*c[:-1]) for c in ae_tests)}
result = run(driver, language='c', patches=patches, inputs=inputs, size=2048)
data = iter(struct.unpack('<512I',result))
first = suppressed = 0
for case in tests:
    mode, choice, group, seq, shutter, vol, tone, count = case
    active = shutter == 1 and choice and group == seq == 0x700
    if active:
        first += 1
        suppressed += count-1
    for i in range(count):
        forward = shutter == 1 and (not active or i == 0)
        expected = ((tone+0x14)<<8 | vol<<16) if forward else 0
        got = (next(data),next(data))
        assert got == (expected,int(forward and vol > 0)), (case,i,got)
assert (next(data),next(data)) == (first,suppressed)
for case in ae_tests:
    got = (next(data),next(data))
    assert got == (case[-1],case[4]), (case,got)
assert (next(data),next(data)) == (6,0xdec0de)
print(f'  [ND audio] {len(tests)} sound groups and {len(ae_tests)} shutter choices verified. No speaker simulated.')
