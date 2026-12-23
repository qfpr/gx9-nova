"""Run the GX9 M5 merge loop and result writer in RAM-only QEMU."""
import struct
from check_gx9_nd_align import check_alignment
from gx9_nd_qemu import IS_TEST, run, symbols

# Mode, ND choice, list length, stock first/last, expected final count.
# Selection is inclusive. A complete ND group must skip exactly input 0.
cases = [(m,c,2*c+1,0,0,2*c) for m in (0x10,0x64) for c in (1,2,3,4)]
cases += [(0x10, 3, 7, 4, 5, 6), (0x10, 4, 9, 4, 5, 8),
          (0x64, 0, 6, 4, 5, 2), (0x11, 3, 6, 4, 5, 2),
          (0x10, 3, 3, 1, 2, 1), (0x10, 2, 1, 0, 3, 1),
          (0x10, 3, 0, 0, 5, 0), (0x10, 4, 7, 0, 5, 1),
          (0x10, 4, 6, 0, 5, 1), (0x10, 4, 0, 0, 5, 0),
          (0x10, 4, 10, 0, 5, 1)]
cases += [(0x10,c,2*c,0,0,1) for c in (1,2,3,4)]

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
    unsigned *c=(unsigned *)0x20000;
    volatile unsigned *r=(unsigned *)0x30000;
    unsigned list=0x6322530, p=0x41000, out=0x42000;
    CALL({symbols['gx9_nd_install']});
    W(0x40000)=0x40004; W(0x40008)=0x40011;
    for (unsigned k=0; k<{len(cases)}; ++k, c+=5) {{
        B(0x613810c)=c[0]; W({symbols['gx9_nd_choice']})=c[1];
        CALL({symbols['gx9_nd_select']});
        ((void(*)(unsigned)){symbols['gx9_nd_group_start']})(0x700);
        W({symbols['gx9_nd_choice']})=0; CALL({symbols['gx9_nd_select']});
        W(list)=c[2]; W(0x40004)=W(0x4000c)=0;
        for (unsigned i=0; i<c[2]; ++i) W(list+0x44+i*0xec)=0x40000;
        W(list+0x60)=W(p+0x6c)=5184+(3888<<16);
        B(p)=c[3]; B(p+1)=c[4]; H(p+0x22)=4191; B(p+0x78)=1;
        W(p+0x24)=0x12345678; H(p+0x28)=0xabcd;
        for (unsigned i=0; i<12; ++i) H(p+10+i*2)=8;
        W({symbols['gx9_nd_trace']})=W({symbols['gx9_nd_trace']}+12)=0;
        *r++=((unsigned(*)(unsigned,unsigned,unsigned))0x41dc18f)(list,p,out);
        *r++=W(out+0x2c); *r++=W(0x40004);
        *r++=H(p); *r++=H(p+0x22);
        *r++=W(p+0x24); *r++=H(p+0x28);
        *r++=W(0x4000c);
        unsigned shifts=0;
        for (unsigned i=0; i<12; ++i) shifts+=H(p+10+i*2);
        *r++=shifts;
        *r++=W({symbols['gx9_nd_trace']}); *r++=W({symbols['gx9_nd_trace']}+12);
    }}
    *r=0xdec0de;
    for (;;) {{}}
}}
"""
# Enter through the linked BL, retaining the stock crop, list cleanup, blend
# loop and +0x2c result. Stub buffers, ISP conversion, waits and transport.
# Record the last conversion's crop (+0x74) in the input object's +0x0c.
patches = {0x41dc18e:'10b500bf', 0x41dc196:'10bd',
           0x42037b2:'042000047047', 0x405c9f8:'4b6f086cc3600020506290627047',
           0x40eb2be:'0021016000207047', 0x403f4da:'412313607047'}
for addr in (0x41d0d40, 0x405b3ec, 0x41d90f8, 0x40eeb50, 0x41bb530, 0x41e88a6, 0x41e8fb0):
    patches[addr]='00207047'
result = run(driver, language='c', size=44*len(cases)+4,
             inputs={0x20000:b''.join(struct.pack('<5I',*c[:-1]) for c in cases),
                     0x40010:bytes.fromhex('4168013141607047')},  # release increments [object+4]
             patches={a:bytes.fromhex(v) for a,v in patches.items()})
assert struct.unpack_from('<I',result,len(result)-4)[0]==0xdec0de
for i, (mode,choice,n,first,last,used) in enumerate(cases):
    active = choice and mode in (0x10,0x64) and n
    mask = (1 << (used-1))-1 if active else 0
    # 4191/4096 zoom crops 60x45 pixels per side. The stock +8 quarter-pixel
    # displacement should still move the crop by 2 when ND is inactive.
    crop = (60 | 45<<16) if active else (62 | 47<<16) if n else 0
    want = (0 if n else 0xfffffffa, used, n+bool(n),
            ((1 + (used<<8)) if n>1 else 0) if active else first+(last<<8), 4191,
            0x12345678,0xabcd,crop,0 if active else 96, int(used>1), mask)
    got = struct.unpack_from('<11I',result,i*44)
    assert got == want, (cases[i],got,want)
print(f'  [ND merge] {len(cases)} M5 groups verified, including short lists and ND off. ISP mocked.')

check_alignment(patches)
if __name__ == '__main__' and not IS_TEST:
    from check_gx9_nd_still import check_recovery, check_still
    check_still(patches)
    check_recovery(patches)
