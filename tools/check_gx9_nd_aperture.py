"""Exercise GX9 capture-type preparation, timer 5 dispatch and M5 motion gates."""
import struct
from gx9_nd_qemu import run, symbols

# mode, choice, drive, quality, multi, video, alternate, stock override, expected type
cases = [(0x10, c, 0, 0, 0, 0, 0, 0, 0x700 if c else 0x100) for c in (1, 2, 3, 4, 0)]
cases += [
    (0x10, 3, 0, 1, 0, 0, 0, 0, 0x700), (0x10, 3, 0, 4, 0, 0, 0, 0, 0x100),
    (0x10, 2, 1, 0, 0, 0, 0, 0, 0x200), (0x10, 2, 0, 0, 1, 0, 0, 0, 0x100),
    (0x10, 2, 0, 0, 0, 1, 0, 0, 0x100), (0x11, 2, 0, 0, 0, 0, 0, 0, 0x100),
    (0x10, 2, 0, 0, 0, 0, 1, 0, 0x100), (0x10, 2, 0, 0, 0, 0, 0, 1, 0x104),
    (0x10, 2, 0, 0, 0, 0, 0, 2, 0x101), (0x64, 0, 0, 0, 0, 0, 0, 0, 0x700),
    (0x64, 1, 0, 0, 0, 0, 1, 0, 0x700), (0x64, 2, 0, 0, 0, 0, 0, 0, 0x700),
]
driver = f"""
#define B(a) (*(volatile unsigned char *)(a))
#define H(a) (*(volatile unsigned short *)(a))
#define W(a) (*(volatile unsigned *)(a))
#define CALL(a) ((unsigned(*)(void))(a))()
#define CALL1(a,b) ((unsigned(*)(unsigned))(a))(b)
__attribute__((naked,section(".text.entry"))) void entry(void) {{
    __asm__("mov sp,#0x700000; mrc p15,0,r0,c1,c0,2; orr r0,r0,#0xf00000;"
            "mcr p15,0,r0,c1,c0,2; isb; mov r0,#0x40000000; vmsr fpexc,r0; b run");
}}
void run(void) {{
    unsigned *c=(unsigned *)0x20000;
    volatile unsigned *r=(unsigned *)0x30000;
    CALL({symbols['gx9_nd_install']});
    B(0x613b584)=5;
    W(0x5ecaa04)=0x40000; W(0x5ecaa6c)=41; /* SP804 timer 5 in scratch RAM */
    for (unsigned i=0; i<{len(cases)}; ++i, c+=8) {{
        B(0x613810c)=B(0x6352e08)=c[0];
        W({symbols['gx9_nd_choice']})=c[1];
        B(0x613811e)=c[2]; B(0x6138114)=c[3]; B(0x6138220)=c[4]; B(0x61381b6)=c[5];
        W(0x613b594)=(c[7]==1)<<24;
        B(0x5ec6952)=c[7]==2;
        H(0x613b598)=(c[7]==2)<<8;
        CALL({symbols['gx9_nd_select']});
        ((void(*)(unsigned))(c[6] ? 0x4239283 : 0x4239051))(0);
        *r++=B(0x613810c); *r++=B(0x6352e08);
        *r++=W(0x6144438); *r++=W(0x5ec75d0);
        *r++=W(0x6144440); *r++=W(0x6144444);
        *r++=CALL(0x4191f77);
        H(0x6350fbe)=4266;
        *r++=CALL(0x41bb25d);
        W(0x5ec985c)=1;
        CALL(0x40ae061);
        *r++=W(0x5ecdf8c);
        *r++=CALL(0x402d4cb); *r++=CALL(0x40d4de5); *r++=CALL(0x40a6501);
        if (W(0x6144438)==0x700) {{
            B(0x5ec9848)=1; H(0x5ec9852)=0xa0; W(0x5ec9858)=1;
            for (unsigned k=0; k<(c[1] ? 2*c[1]+1 : 6); ++k) {{
                /* Simulate the two timer edges. Dispatch both IPC messages
                 * synchronously, using the original ISR and event decoders. */
                W(0x80)=0; H(0x5ec6332)=0; W(0x5ece2c0)=1;
                CALL1(0x41bd103,H(0x3f18952));
                *r++=W(0x40000); *r++=W(0x40008);
                CALL(0x3f6ec61);
                *r++=W(0x5ece2c0); *r++=W(0x5fee020);
                unsigned cmd=CALL1(0x40b704d,0x5fee018);
                *r++=cmd;
                ((void(*)(unsigned,unsigned))0x40b6fe3)(cmd,0x5fee018);
                *r++=W(0x68); *r++=W(0x6c);
                CALL1(0x409ff83,0x60);
                *r++=W(0x80); *r++=B(0x5ec984c); *r++=W(0x5ec985c);
                CALL(0x3f6ec61);
                *r++=W(0x5ece2c0); *r++=W(0x5fee034);
            }}
        }}
        W(0x5ec985c)=0;
        *r++=CALL(0x41bb25d);
        if (W(0x6144438)==0x700) {{
            unsigned size[2]={{5184,3888}};
            ((void(*)(unsigned*,unsigned))0x41bb285)(size,3200);
            *r++=B(0x6351086);
        }} else *r++=0;
        *r++=W(0x5ecdf8c);
        *r++=CALL(0x41bb25d);
    }}
    *r=0xdec0de;
    for (;;) {{}}
}}
"""

# Return after the preparers have written type and subtype. Mock the 0x101
# permission and hardware tracker, preserving the stock initialization and cleanup.
patches = {0x42390b6: bytes.fromhex('69b0f0bd'), 0x4239302: bytes.fromhex('68b0bde8f081'),
           0x41a1ed8: bytes.fromhex('01207047'), 0x41ef796: bytes.fromhex('7047'),
           0x40ae060: bytes.fromhex('10b500bf')}
for site in (0x402d4cc, 0x40d4de6, 0x40a6502):
    patches[site-2] = bytes.fromhex('10b5')  # return the actual hooked predicate
    patches[site+4] = bytes.fromhex('10bd')
# Mock interrupt masking, unrelated task notifications, and IPC transports.
for addr in (0x41afdd2, 0x41f2dba, 0x417ebee, 0x418cfe0, 0x418c3a4, 0x41b1c0e,
             0x41b1bf0, 0x41b1b5c, 0x3ff53d2, 0x4203004, 0x41ab1a0, 0x4259d38, 0x425143e):
    patches[addr] = bytes.fromhex('7047')
for addr in (0x41b1b50, 0x40e8618, 0x41d4de8, 0x40e8fac, 0x41f7902):
    patches[addr] = bytes.fromhex('00207047')
patches[0x40eb318] = bytes.fromhex('682108604a6000207047')  # event and payload at 0x68
patches[0x421acf4] = bytes.fromhex('0098802108607047')  # continuation command at 0x80
inputs = {0x20000: b''.join(struct.pack('<8I',*c[:-1]) for c in cases)}
result = run(driver, language='c', patches=patches, inputs=inputs, size=4096)
data = iter(struct.unpack('<1024I', result))
for c in cases:
    mode,choice,kind=c[0],c[1],c[-1]
    active=int(kind==0x700)
    n = 2*choice+1 if choice else 6
    base=4266 if mode==0x64 else 4096
    want=(mode,mode,kind,0x100 if kind==0x101 else kind,
          3 if kind in (0x700,0x200) else 0,int(kind in (0x700,0x200)),
          active,base,active,active,active,active,4266 if active else 4096,
          min(n,6) if active else 0,0,base)
    got=tuple(next(data) for _ in range(12))
    if active:
        for k in range(1,n+1):
            request = (0x2c305,k,k+1) if k<n else (0,0,n)
            event = tuple(next(data) for _ in range(12))
            assert event == (1582,0xbb,2,0x2c11d,0x30000068,0xe8105,0x5ec6d5c,
                             *request,0,0x2c11c), (c,k,event)
    got+=tuple(next(data) for _ in range(4))
    assert got==want,(c,got,want)
assert next(data)==0xdec0de
print(f'  [ND aperture] {len(cases)} capture preparations, timer dispatch and M5 gates verified. IRQ timing and IPC mocked.')
