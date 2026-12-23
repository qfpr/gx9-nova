"""Exercise the linked R7 UI tick on two OSD pages in RAM-only QEMU."""
import struct
from gx9_nd_qemu import run, symbols

driver = f"""
#define B(a) (*(volatile unsigned char *)(a))
#define H(a) (*(volatile unsigned short *)(a))
#define W(a) (*(volatile unsigned *)(a))
#define CALL(a) ((void(*)(void))(a))()
#define FRONT W(0x5f8d89c)
#define ISSUED H(0x614445c)
#define PENDING W(0x5ec985c)
#define PIX(page,x,y) W((page)+4*((240+(y))*1280+432+(x)))
#define TICK() CALL({symbols['gx9_nd_progress_tick']})
#define A 0x19a2c800
#define B2 0x19db0800
#define MARK 0xff9000ff
#define TRACE(i) W({symbols['gx9_nd_progress_trace']}+4*(i))
__attribute__((naked,section(".text.entry"))) void entry(void) {{
    __asm__("mov sp,#0x700000; mrc p15,0,r0,c1,c0,2; orr r0,r0,#0xf00000;"
            "mcr p15,0,r0,c1,c0,2; isb; mov r0,#0x40000000; vmsr fpexc,r0; b run");
}}
static void group(unsigned n) {{
    B(0x613810c)=n==6 ? 0x64 : 0x10;
    W({symbols['gx9_nd_choice']})=n/2;
    CALL({symbols['gx9_nd_select']});
    ((void(*)(unsigned)){symbols['gx9_nd_group_start']})(0x700);
}}
static unsigned mask(void) {{
    static const int dx[]={{0,16,23,16,0,-16,-23,-16}};
    static const int dy[]={{-23,-16,0,16,23,16,0,-16}};
    unsigned bits=0;
    for (int i=0;i<8;i++) if (PIX(FRONT,dx[i],dy[i])) bits |= 1u<<i;
    return bits;
}}
void run(void) {{
    volatile unsigned *r=(void *)0x30000;
    CALL({symbols['gx9_nd_install']});
    H(0x5ec0b4c)=0x1001;
    W(0x5ec75d0)=W(0x6144438)=0x700;
    FRONT=A;
    for (unsigned n=2; n<=8; n+=2) {{
        group(n);
        ISSUED=1; PENDING=0; TICK(); *r++=mask();
        PENDING=1; TICK(); *r++=mask(); *r++=PIX(A,0,0); *r++=PIX(A,0,46);
        /* Keep all petals through the settling exposure. */
        ISSUED=2; PENDING=2; TICK(); *r++=TRACE(1);
        PENDING=1; TICK(); *r++=TRACE(1); *r++=mask();
        for (unsigned i=1;i<n;i++) {{
            /* A queued successor does not retire its predecessor. */
            ISSUED=i+2; PENDING=2; TICK(); *r++=TRACE(1);
            PENDING=1; TICK();
            if (n==8 && i==1) *r++=PIX(FRONT,0,-23);
            for (int j=0;j<10;j++) TICK();
            *r++=mask(); *r++=TRACE(1);
            FRONT=FRONT==A ? B2 : A; TICK(); *r++=mask();
        }}
        *r++=TRACE(2);
        PENDING=0; TICK(); *r++=TRACE(1);
        for (int page=0;page<2;page++) {{
            FRONT=page ? B2 : A;
            unsigned dirty=0;
            for (int y=-38;y<73;y++) for (int x=-61;x<61;x++)
                dirty |= PIX(FRONT,x,y);
            *r++=dirty;
        }}
        FRONT=A;
    }}
    group(0); ISSUED=PENDING=1; TICK(); *r++=mask();
    group(8); FRONT=0x10e00000; TICK(); *r++=mask(); *r++=TRACE(0);
    FRONT=A; B(0x61381b6)=1; TICK(); *r++=mask(); B(0x61381b6)=0;
    W(0x6144438)=0x100; TICK(); *r++=mask(); W(0x6144438)=0x700;
    /* Stock graphics painted before and during capture must survive abort. */
    PIX(A,0,23)=MARK; TICK(); *r++=PIX(A,0,23); *r++=mask();
    PIX(A,0,-23)=MARK; PIX(A,0,46)=MARK;
    H(0x5ec0b4c)=0x300a; TICK();
    *r++=mask(); *r++=PIX(A,0,46); *r++=TRACE(1);
    H(0x5ec0b4c)=0x1001; FRONT=B2; TICK(); *r++=mask();
    PENDING=0; TICK(); *r++=mask();
    *r=0xdec0de;
    for (;;) {{}}
}}
"""
data = iter(struct.unpack('<256I', run(driver, language='c', size=1024, ram_size='512M')))
for n in (2, 4, 6, 8):
    assert [next(data) for _ in range(3)] == [0, 255, 0], n
    assert next(data) != 0, n
    assert [next(data) for _ in range(3)] == [n, n, 255], n
    for done in range(1, n):
        assert next(data) == n-done+1, (n, done)
        if (n, done) == (8, 1):
            assert 0 < next(data) & 255 < 204
        left = n-done
        petals = (left*8+n//2)//n
        mask = 256-(1 << (8-petals))
        assert [next(data) for _ in range(3)] == [mask, left, mask], (n, done)
    assert [next(data) for _ in range(4)] == [(1 << n)-1, 0, 0, 0], n
assert [next(data) for _ in range(5)] == [0, 0, 4, 0, 0]
assert [next(data) for _ in range(8)] == [0xff9000ff, 255, 17, 0xff9000ff, 0, 255, 0, 0xdec0de]
print('  [ND progress] 2/4/6/8, pending pairs, fade, abort, guards and both OSD pages verified in RAM.')
