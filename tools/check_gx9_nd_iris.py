"""Replay the GX9 iris scripts and stock release path with the linked A-mode ND hooks."""
import struct
from gx9_nd_qemu import run, symbols

# First four simulate a full group, then end ND8 after its first exposure.
cases = ['ND2', 'ND4', 'ND6', 'ND8', 'early stop', 'no queue', 'wrong subtype',
         'wide open', 'target changed', 'packed', 'other script', 'missing drive',
         'already reset', 'SCN 17', 'off', 'native hold']
driver = """
#define B(a) (*(volatile unsigned char *)(a))
#define H(a) (*(volatile unsigned short *)(a))
#define W(a) (*(volatile unsigned *)(a))
#define F(a) ((unsigned(*)(unsigned))(a))
#define G 0x634fcb8
#define T 0x5feee4c
#define HOLD B(G+0x445)
#define TABLE W(0x5ecb4d8)
#define NOP 0x411c981
#define CMD H(0x621947c)
#define ARG H(0x621947e)
__attribute__((naked,section(".text.entry"))) void entry(void) {
    __asm__("mov sp,#0x700000; mrc p15,0,r0,c1,c0,2; orr r0,r0,#0xf00000;"
            "mcr p15,0,r0,c1,c0,2; isb; mov r0,#0x40000000; vmsr fpexc,r0; b run");
}
static unsigned route(unsigned op) {
    W(0x621a404)=0; W(0x20000)=op;
    return F(0x411dcfd)(0);
}
static unsigned step(void) {
    unsigned fn=W(TABLE);
    TABLE+=4; CMD=0; ARG=0;
    F(fn)(NOP);
    return CMD;
}
void run(void) {
    volatile unsigned *r=(void *)0x30000;
    F(INSTALL)(0);
    B(0x613b584)=5;
    W(G+0x4d0)=0x50000; W(G+0x4d4)=0x50100; W(0x6350f98)=0x50200; W(0x621a1a8)=0x50300;
    H(0x50216)=1536; H(G+0x500)=0x1018; H(G+0xb74)=2;
    W(0x5ecb4f8)=0x27; W(0x5ecb50c)=0x29; W(0x5ecb520)=0xff;
    for (unsigned i=0;i<COUNT;i++) {
        B(0x613810c)=B(0x6352e08)=i==13?0x64:0x10;
        W(CHOICE)=i==14?0:i<4?i+1:4;
        F(SELECT)(0); F(0x4239051)(0);
        W(T)=i==15?0x501:0x700; W(T+4)=i==6?2:3; W(T+8)=1;
        W(0x5ec985c)=i==5?0:1; H(0x05fee9e8)=1;
        W(0x5ece180)=1; W(G+0x5e0)=1;
        H(G+0x438)=1536; H(G+0xac6)=i==7?1536:1251; H(G+0xc50)=0x8000;
        W(0x5ecb2c4)=1; W(0x5ecb4dc)=1; W(G+0x630)=1;
        B(G+0xc2d)=1; B(0x5ecb4c7)=1;
        /* First 27 switches the 14-42 II out of packed mode via B189. */
        TABLE=route(0x27); *r++=TABLE;
        step(); step(); step();
        *r++=step(); F(W(0x621949c))(0); *r++=B(0x5ecb4c7);
        step(); step(); *r++=step(); *r++=ARG;
        W(0x90)=0;
        if (i!=11) F(0x411c931)(0x6219478);
        *r++=W(0x90);
        if (i==8) H(G+0x438)=1280;
        if (i==9) B(0x5ecb4c7)=1;
        if (i==10) { W(0x5ecb2c4)=0; B(G+0xc44)=1; }
        if (i==12) { W(0x621a400)=0x29; CMD=0xb0d7; F(0x411c931)(0x6219478); }
        unsigned n=i<4?2*(i+1)+1:1;
        for (unsigned k=0;k<n;k++) {
            W(0x5ece224)=1; W(0x5ece22c)=1;
            unsigned action=F(0x4062e9f)(0);
            *r++=action; *r++=HOLD; *r++=W(0x5ece110);
            F(0x4062879)(action); *r++=W(G+0x43c);
            W(0x621a400)=0x29;
            *r++=F(0x411d6a9)(0); *r++=F(0x411d933)(0);
            F(0x40e1f1d)(0);
            TABLE=0x461f5f4; F(0x4181c5d)(NOP); *r++=TABLE;
        }
        /* Simulate the shutter task going idle, even on the shortened group. */
        W(G+0x5e0)=0; W(0x5ec985c)=0;
        unsigned action=F(0x4062e9f)(0);
        *r++=action; *r++=HOLD;
        if (action==3) { F(0x4062879)(action); F(0x40e1f1d)(0); }
        *r++=W(0x5ece110); *r++=F(0x411d6a9)(0); *r++=F(0x411d933)(0);
        *r++=W(G+0x43c);
        B(G+0xc44)=0;
    }
    *r=0xdec0de;
    for(;;){}
}
"""
for token, key in [('INSTALL','gx9_nd_install'),('CHOICE','gx9_nd_choice'),('SELECT','gx9_nd_select')]:
    driver = driver.replace(token,symbols[key])
driver = driver.replace('COUNT',str(len(cases)))
# Stub lens transport, unrelated queue/timer services and return after type preparation.
patches = {a:bytes.fromhex('00207047') for a in
           (0x411e5a0,0x40a28e2,0x4156566,0x4156590,0x4119062,0x411c760,0x4119168)}
patches.update({a:bytes.fromhex('7047') for a in (0x411c980,0x4037e18,0x4038942,0x4038912,0x410aa58)})
patches.update({0x411dbc6:bytes.fromhex('4ff400307047'), 0x42390b6:bytes.fromhex('69b0f0bd'),
                0x411c930:bytes.fromhex('10b5'), 0x411c936:bytes.fromhex('10bd'),
                0x4038466:bytes.fromhex('902108607047')})  # record forwarded packet
data = iter(struct.unpack('<1024I',run(driver,language='c',patches=patches,size=4096)))
for i, name in enumerate(cases):
    start = tuple(next(data) for _ in range(6))
    assert start == (0x461f638,0xb189,0,0xb0d2,1536,0 if i==11 else 0x6219478), (name,start)
    hold = int(i<=4 or i==15)
    for k in range(2*(i+1)+1 if i<4 else 1):
        got = tuple(next(data) for _ in range(7))
        assert got == (3,hold,hold,1-hold,0x461f76c+24*hold,0x461f798+12*hold,
                       0x461f5f4+8*hold), (name,k,got)
    end = tuple(next(data) for _ in range(6))
    assert end == (3*hold,0,0,0x461f76c,0x461f798,int(i!=15)), (name,end)
assert next(data)==0xdec0de
print(f'  [ND iris] {len(cases)} lens script and release cases passed. Transport and idle events simulated.')
