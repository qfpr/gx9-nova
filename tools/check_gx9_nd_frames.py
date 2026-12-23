"""Run GX9 V1.5's frame continuation and M5 selection in RAM-only QEMU."""
import struct
from gx9_nd_qemu import run, symbols

# Test the stock 0x700 continuation routine after capture type selection.
# Deliberately change the menu after starting each group. The last case
# simulates an external stop after one frame with seven initially requested.
# (mode, choice, latched type, early stop, expected number of frames)
cases = [(mode, c, 0x700, 0, c*2+1 if c else 6) for mode in (0x64, 0x10) for c in (1, 2, 3, 4, 0)]
cases += [(0x10, 4, 0x700, 1, 1)]
cases += [(0x64, 1, 0x100, 0, 6), (0x12, 2, 0x700, 0, 6), (0x64, 3, 0x700, 1, 1)]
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
    volatile unsigned *r = (unsigned *)0x30000;
    CALL({symbols['gx9_nd_install']});
    for (unsigned k=0; k<{len(cases)}; ++k, c+=5) {{
        B(0x613810c) = c[0];
        W({symbols['gx9_nd_choice']}) = c[1];
        CALL({symbols['gx9_nd_select']});
        ((void(*)(unsigned)){symbols['gx9_nd_group_start']})(c[2]);
        W({symbols['gx9_nd_choice']}) = c[1] ? 0 : 1;
        CALL({symbols['gx9_nd_select']});
        W(0x5ec75d0) = W(0x6144438) = 0x700;
        /* First capture queued. Reproduce SCN17 (R1 camera) and A (QEMU)
         * continuation flags, including the shared 0x80 bit. */
        B(0x5ec9848) = 1;
        H(0x5ec9852) = c[3] ? 0 : (c[0] == 0x64 ? 0x81 : 0x80);
        W(0x5ec9858) = W(0x5ec985c) = 1;
        for (unsigned i=1; i<=c[4]; ++i) {{
            W(0x60) = 0;
            CALL(0x4190735);
            *r++ = W(0x60);
            *r++ = B(0x5ec9848);
            *r++ = B(0x5ec984c);
            *r++ = H(0x5ec9852);
            *r++ = H(0x613c20a);
            *r++ = W(0x5ec985c);
        }}
        /* Replay the final IPC in the receiver. State 3 means it saw
         * 0x2c11d and is waiting for another capture or a stop. */
        W(0x5ecd690) = 3;
        W(0x5ec63f4) = 0;
        unsigned *msg = (unsigned *)0x21000;
        msg[1] = 0xe8;
        msg[2] = W(0x60);
        unsigned action = ((unsigned (*)(unsigned *))0x40b704d)(msg);
        ((void (*)(unsigned,unsigned *))0x40b6fe3)(action,msg);
        *r++ = W(0x5ecd690);
        *r++ = W(0x5ec63f4);
        if (!c[3]) {{
            unsigned size[2] = {{5184,3888}};
            ((void(*)(unsigned*,unsigned))0x41bb285)(size,3200);
            *r++ = B(0x6351086);
            *r++ = H(0x6350f9c);
        }}
    }}
    /* Feed all 9 motion results. Only 5 pairs fit the stock selector. */
    B(0x613810c)=0x10; W({symbols['gx9_nd_choice']})=4;
    CALL({symbols['gx9_nd_select']});
    ((void(*)(unsigned)){symbols['gx9_nd_group_start']})(0x700);
    H(0x5ecdf88)=0; W(0x5ecdf8c)=1;
    W(0x63514c0)=0xdec0de;
    for (unsigned i=0;i<9;++i) CALL(0x41bb371);
    *r++=H(0x5ecdf88);
    for (unsigned i=0;i<5;++i) *r++=H(0x6351088+i*216);
    *r++=W(0x63514c0);
    *r=0xdec0de;
    for (;;) {{}}
}}
"""

# Mock IPC, unrelated side effects and the lock around the sensor stop flag.
patches = {addr:bytes.fromhex('7047') for addr in
           (0x41afdd2, 0x41f2dba, 0x417ebee, 0x41f01e4, 0x418c3a4,
            0x408dd54, 0x41b1b50, 0x41b1b5c)}
patches[0x421acf4] = bytes.fromhex('0098602108607047')
patches[0x41bb360] = bytes.fromhex('7047')    # skip hardware wait
patches[0x41f01cc] = bytes.fromhex('5521018101207047')  # raw[4]=85; return 1
# Steady motion estimates, 12 valid regions per adjacent pair.
records = struct.pack('<9h', 0,0,500,10,0,50,50,50,50)*60
inputs = {0x20000:b''.join(struct.pack('<5I',*c) for c in cases),
          0x6350fbe:struct.pack('<H',4266), 0x6351088:records}
result = run(driver, language='c', patches=patches, inputs=inputs, size=4096)
data = iter(struct.unpack('<1024I',result))
for case in cases:
    n = case[4]
    flags = 0x81 if case[0] == 0x64 else 0x80
    for i in range(1,n+1):
        got = tuple(next(data) for _ in range(6))
        want = (0x2c305,1,i,flags if i+1 < n else 0,i+1,i+1) if i<n else (0x2c223,0,0,0,1,n)
        assert got == want, (case, i, got, want)
    assert (next(data),next(data)) == (0,1), case
    if not case[3]:
        selected = min(n,6)
        assert (next(data),next(data)) == (selected,(selected-1)<<8), case
assert next(data)==6
assert [next(data) for _ in range(5)]==[85]*5
assert next(data)==0xdec0de
assert next(data) == 0xdec0de
print(f'  [ND frames] {len(cases)} groups verified, including last-frame stop, cleanup and M5 selection. IPC mocked.')
