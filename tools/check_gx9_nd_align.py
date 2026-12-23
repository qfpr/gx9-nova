"""Feed the V1.5 tracker and read the actual M5 crop of every input frame."""
import struct
from gx9_nd_qemu import loader, run, symbols

def replay(cases, patches, output=(5184,3888), expected_bg=None, motion=None,
           aggregates=None, diagnostics=None):
    # Keep stock tracker packing, selector and M5 logic. Stand in for the
    # sensor's 12-region buffer and log the crop at the ISP conversion call.
    inputs = bytearray()
    for n, mode, zoom, pairs in cases:
        assert len(pairs) <= 7 and all(len(p) == 216 for p in pairs)
        # A valid, large 1->2 displacement must never affect the retained path.
        prep = struct.pack('<9h',512,288,500,10,0,50,50,50,50)*12
        inputs += struct.pack('<4I', n, mode, zoom, len(pairs)+1)
        inputs += prep + b''.join(pairs).ljust(7*216, b'\0')
    # Optional snapshots at each tracker result, including the settling frame.
    # No peripheral is attached. The timer and gyro ring are ordinary QEMU RAM.
    sample = ""
    if motion is not None:
        assert len(motion) == len(cases)
        assert all(len(data) == 1164*(len(case[3])+2) for data,case in zip(motion,cases))
        sample = """
    const unsigned *s=(const unsigned *)(0x200000 + 1164*sample_index);
    W(0x5eca9f4)=0x7f020020; W(0x7f020024)=s[0]; B(0x5fa2e5d)=s[1];
    W(0x6350228)=s[2]; W(0x635022c)=s[3];
    H(0x63501b4)=s[4]; H(0x63501b8)=s[4]>>16; B(0x6352e24)=s[5];
    for (unsigned j=0;j<285;j++) W(0x5fa2e60+4*j)=s[6+j];
"""
    # Archived R14 shots retain the 17-word sensor summary, not live samples.
    # Keep masks generated from the actual regions and re-run the final decision.
    restore = report = ""
    stride = 88
    if aggregates is not None:
        assert motion is None and len(aggregates)==len(cases)
        assert all(len(b)==68 for b in aggregates)
        restore = f"for(unsigned j=0;j<68;j+=4) W({symbols['gx9_nd_still_trace']}+j)=W(0x180000+68*k+j);"
    if diagnostics is not None:
        stride = 112
        report = f"""
        unsigned s={symbols['gx9_nd_still_trace']};
        W(r+88)=W(a+412); W(r+92)=W(s); W(r+96)=W(s+8);
        W(r+100)=W(s+68); W(r+104)=W(s+72); W(r+108)=W(s+76);
        """
    driver = f"""
#define B(a) (*(volatile unsigned char *)(a))
#define H(a) (*(volatile unsigned short *)(a))
#define W(a) (*(volatile unsigned *)(a))
#define CALL(a) ((void(*)(void))(a))()
static void next_frame(unsigned sample_index) {{
    {sample}
    CALL(0x41bb371);
}}
__attribute__((naked,section(".text.entry"))) void entry(void) {{
    __asm__("mov sp,#0x700000; mrc p15,0,r0,c1,c0,2; orr r0,r0,#0xf00000;"
            "mcr p15,0,r0,c1,c0,2; isb; mov r0,#0x40000000; vmsr fpexc,r0; b run");
}}
__attribute__((used)) static unsigned track(short *raw, unsigned count) {{
    const short *p = (const short *)W(0x88);
    for (unsigned i=0; i<count; ++i,p+=9,raw+=16) {{
        raw[4]=p[0]; raw[5]=p[1];
        for (int j=0; j<7; ++j) raw[8+j]=p[2+j];
    }}
    return 1;
}}
__attribute__((used)) static unsigned convert(unsigned arg, unsigned desc, unsigned out) {{
    if (W(desc+0x40)!=W(0x90)) W(0x94)=1;
    W(0x90)+=32;
    W(W(0x8c))=W(desc+0x74); W(0x8c)+=4;
    W(out+0x24)=W(out+0x28)=0;
    return 0;
}}
void run(void) {{
    unsigned list=0x6322530, p=0x41000, out=0x42000, a={symbols['gx9_nd_align_trace']};
    CALL({symbols['gx9_nd_install']});
    __asm__ volatile("mov r0,#128; ldr r1,=track; str r1,[r0]; ldr r1,=convert; str r1,[r0,#4]" ::: "r0","r1","memory");
    W(0x40000)=0x40004; W(0x40008)=0x40011;
    unsigned sample_index=0;
    for (unsigned k=0; k<{len(cases)}; ++k) {{
        unsigned c=0x60000+k*(16+8*216), n=W(c), r=0x30000+k*{stride};
        B(0x613810c)=0x10; W({symbols['gx9_nd_choice']})=n/2;
        W({symbols['gx9_nd_align_mode']})=W(c+4);
        CALL({symbols['gx9_nd_select']});
        ((void(*)(unsigned)){symbols['gx9_nd_group_start']})(0x700);
        W({symbols['gx9_nd_align_mode']})=!W(c+4); /* group must stay latched */
        H(0x5ecdf88)=0; W(0x5ecdf8c)=1; W(0x63514c0)=0xdec0de;
        W(0x88)=c+16;
        next_frame(sample_index++); /* first frame has no predecessor */
        for (unsigned i=0; i<W(c+12); ++i) {{ next_frame(sample_index++); W(0x88)+=216; }}
        unsigned size[2]={{5200,3888}};
        H(0x6350fbe)=W(c+8);
        ((void(*)(unsigned *,unsigned))0x41bb285)(size,800);
        /* A trailing drain must not invalidate a completed path. */
        if (W(c+12)==n) {{ W(0x88)=c+16; CALL(0x41bb371); }}
        for (unsigned i=0;i<36;i+=2) H(p+i)=H(0x6350f9c+i);
        W(list)=n+1; W(0x40004)=0; W(0x8c)=r;
        W(list+0x60)=5184+(3888<<16);
        W(p+0x6c)={output[0]}+({output[1]}<<16); B(p+0x78)=1;
        W(0x90)=0x50020; W(0x94)=0;
        for (unsigned i=0;i<=n;++i) {{
            unsigned obj=0x50000+i*32;
            W(obj)=0x40004; W(obj+4)=0;
            W(list+0x44+i*0xec)=obj;
        }}
        {restore}
        W(r+32)=((unsigned(*)(unsigned,unsigned,unsigned))0x41dc18f)(list,p,out);
        W(r+36)=W(out+0x2c); W(r+40)=W(0x40004); W(r+44)=H(p+0x22);
        W(r+48)=W(0x63514c0); W(r+52)=W({symbols['gx9_nd_trace']}+12);
        for (unsigned i=0;i<20;i+=4) W(r+56+i)=W(a+i);
        /* Check release of each object once, including the skipped frame. */
        for (unsigned i=0;i<=n;++i)
            if (W(0x50004+i*32)!=1) W(0x94)=1;
        W(r+76)=W(0x94) ? 0xffffffff : W(0x8c)-r;
        W(r+80)=W(a+400); W(r+84)=W(a+404);
        {report}
    }}
    for (;;) {{}}
}}
"""
    # movs r3,#address; ldr r3,[r3]; bx r3
    hooks = {**patches, 0x41bb360:'7047', 0x41f01cc:'80231b681847',
             0x41f01e4:'7047', 0x405c9f8:'84231b681847'}
    memory = {0x60000:inputs, 0x40010:bytes.fromhex('4168013141607047')}
    if motion is not None:
        memory[0x200000] = b''.join(motion)
    if aggregates is not None:
        memory[0x180000] = b''.join(aggregates)
    result = run(driver, language='c', size=stride*len(cases), inputs=memory,
                 ram_size='2048M' if motion is not None else '128M',
                 patches={a:bytes.fromhex(v) for a,v in hooks.items()})
    for i,(n,mode,zoom,pairs) in enumerate(cases):
        block = result[stride*i:stride*(i+1)]
        if diagnostics is not None:
            diagnostics.append(struct.unpack_from('<6I',block,88))
        got = struct.unpack_from('<14I',block,32)
        tripod = mode == 1
        assert got[:6] == (0,n,1,zoom,0xdec0de,(1<<(n-1))-1), (i,got)
        assert got[6:8] == (1-tripod,0 if tripod else len(pairs)+2) and got[11]==4*n, (i,got)
        assert got[12]==(mode==2 and n==8), (i,got)
        if expected_bg is not None or not got[12] or output!=(5184,3888):
            assert got[13]==(expected_bg[i] if expected_bg is not None else 0), (i,got)
        yield list(struct.iter_unpack('<HH',block[:4*n])), got[8:11]

def check_alignment(patches):
    name = 0x800000 + loader.index('ND 对齐\0'.encode())
    item = loader.index(struct.pack('<I',name))
    kind,value,choices,count = struct.unpack_from('<B3xIII',loader,item+4)
    assert (kind,value,count) == (1,int(symbols['gx9_nd_align_mode'],16),3)
    labels = struct.unpack_from('<3I',loader,choices-0x800000)
    assert [loader[p-0x800000:].split(b'\0',1)[0].decode() for p in labels] == ['手持','三脚架','背景优先']

    def region(dx,dy):
        return struct.pack('<9h',dx,dy,500,10,0,50,50,50,50)
    # R10 measurements 1166, 1169 and 1171. Preserve the raw gates and Y.
    runs = [
        ([(253,-27)], [0,17], -1),
        ([(-421,-17)], [0,-28], -1),
        ([(276,-5),(270,-9),(294,-1),(289,-13),(275,-17),(294,2),(269,4)],
         [0,18,36,55,74,92,111,129], -1),
        ([(767,0),(-767,0),(767,0)], [0,50,0,50], 0),
    ]
    cases = [(len(seq)+1,0,4301,[region(*p)*12 for p in seq]) for seq,_,_ in runs]
    for (_,want,dy),(crops,(valid,_,clipped)) in zip(runs,replay(cases,patches),strict=True):
        assert valid==(1<<(len(want)-1))-1 and not clipped
        assert [x-crops[0][0] for x,y in crops]==want, crops
        assert crops[-1][1]-crops[0][1]==dy, crops
    # Uncalibrated sizes keep R10's conversion, including the simulator's M size.
    for size in [(3712,2784),(5184,2916)]:
        (crops,bits),=replay(cases[:1],patches,output=size)
        assert bits[0]==1 and not bits[2]
        assert crops[1][0]-crops[0][0]==(6 if size[0]==3712 else 8), crops
    print('  [ND horizontal alignment] 4 full-size tracks and 2 fallback sizes verified.')
    path = [(0,0),(5,-1),(1,2),(-3,-1),(-2,4),(2,0),(-2,-4),(3,1)]
    # Eight regions see static scenery. Four see a moving foreground object.
    pairs = [region((x-u)*16,(y-v)*32)*8 + region(480,256)*4
             for (u,v),(x,y) in zip(path,path[1:])]
    cases = [(n,0,4191,pairs[:n-1]) for n in (2,4,6,8)]
    split = region(-320,64)*6 + region(320,64)*6
    cases += [(8,1,4191,pairs), (8,0,4191,pairs[:-1]),
              (8,0,4191,[split]*7), (8,0,4191,[region(4095,0)*12]*7),
              (8,0,4191,[region(0,0)*12]*7), (8,0,4096,pairs),
              (8,0,4191,[region(736,-352)*12]*7),
              (4,0,4191,[pairs[0],split,pairs[2]])]
    for i,(crops,(valid,applied,clipped)) in enumerate(replay(cases,patches)):
        n = cases[i][0]
        if i < 4:
            assert valid == (1<<(n-1))-1 and applied and not clipped
            assert [(x-crops[0][0],y-crops[0][1]) for x,y in crops] == path[:n], (i,crops)
        elif i == 10:
            assert clipped and applied and all(x<=120 and y<=90 for x,y in crops)
        elif i == 11:
            assert valid==5 and crops[1]==crops[2] and crops[2]!=crops[3]
        else:
            assert not applied and crops == ([(0,0)] if i==9 else [(60,45)])*n, (i,crops)
            if i in (4,6,7): assert not valid
    print(f'  [ND alignment] {len(cases)} groups, input order, releases and all retained crops checked. Sensor and ISP mocked.')

    # R9 shots 1148 and 1153, physical frames 2 -> 3 after quality filtering.
    invalid = region(4095,4095)
    coherent = invalid + b''.join(region(x,y) for x,y in [
        (41,491),(56,474),(10,477),(37,532),(21,495),(22,426),
        (-6,433),(45,504),(51,542),(39,464),(45,502)])
    divergent = b''.join(region(x,y) for x,y in [
        (122,-574),(130,-630),(119,-417),(124,-412),(88,-756),(152,-699),
        (120,-234),(142,-138),(100,-586),(173,-474),(124,-338),(187,-352)])
    big = region(0,512)
    other = region(350,512)
    tests = [
        (coherent,(3,16)), (divergent,None),
        (region(0,383)*4+invalid*8,(0,13)), (region(0,384)*4+invalid*8,None),
        (region(0,384)*12,(0,13)), (region(0,-384)*12,(0,-13)),
        (region(0,767)*12,(0,25)), (region(0,768)*12,None),
        (region(0,-768)*12,None), (region(-768,0)*12,None),
        (big*8+invalid*4,None), (big*9+invalid*3,(0,17)),
        (big*9+other*3,None), (big*10+other*2,(0,17)),
        (region(-48,512)*6+region(48,512)*6,(0,17)),
        (region(-49,512)*6+region(49,512)*6,None),
        (big*10+region(-32768,512)*2,(0,17))]
    cases = [(2,0,4301,[pair]) for pair,_ in tests]
    cases += [(8,0,4301,[big*12,divergent]+[region(0,0)*4+invalid*8]*4+[coherent]),
              (2,1,4301,[coherent]), (8,0,4191,[big*12]*7)]
    results = list(replay(cases,patches))
    for i,(_,want) in enumerate(tests):
        ((x,y),(u,v)),(valid,applied,clipped) = results[i]
        assert valid == int(want is not None) and not clipped, (i,results[i])
        assert (u-x,v-y)==(want or (0,0)) and bool(applied)==bool(want), (i,results[i])
    crops,(valid,_,clipped) = results[-3]
    assert valid==0x7d and not clipped and crops[1:7]==[crops[1]]*6
    assert (crops[-1][0]-crops[0][0],crops[-1][1]-crops[0][1])==(3,33)
    assert results[-2]==([(129,97)]*2,(0,0,0))
    crops,(valid,_,clipped) = results[-1]
    assert valid==127 and clipped and all(x==60 and 0<=y<=90 for x,y in crops)
    print(f'  [ND vertical alignment] {len(cases)} groups verified, including consensus, spread, clipping and tripod.')

    # R11 shot 1173: 5 joint votes but 11 in X. Keep Y stationary.
    fast = b''.join(region(x,y) for x,y in [
        (-372,537),(8,66),(-321,66),(-321,63),(-386,87),(-395,236),
        (-410,12),(-329,-54),(-435,174),(-385,391),(-455,64),(-343,-153)])
    def noisy(x,spread=0,y=0):
        return b''.join(region(x+s,y+t) for s in (-spread,spread)
                        for t in (0,0,-400,400,-400,400))
    static = region(0,0)
    tests = [
        (fast,-25), (noisy(192),0), (noisy(193),13), (noisy(-767),-50), (noisy(768),0),
        (noisy(320,48),21), (noisy(320,49),0), (noisy(320,y=96),21), (noisy(320,y=97),0),
        (noisy(320)[:10*18]+static*2,0), (noisy(320)[:10*18]+invalid*2,21),
        (noisy(320)[:8*18]+invalid*4,0), (region(320,200)*6+region(320,-200)*6,0)]
    cases = [(2,0,4301,[p]) for p,_ in tests]
    cases += [(8,0,4301,[static*12]*6+[fast]), (2,1,4301,[fast]), (2,0,4301,[static*12])]
    results = list(replay(cases,patches))
    for i,(_,want) in enumerate(tests):
        ((x,y),(u,v)),(valid,applied,clipped) = results[i]
        assert (u-x,v-y,valid)==(want,0,int(bool(want))), (i,results[i])
        assert bool(applied)==bool(want) and not clipped
    crops,bits = results[-3]
    assert bits[0]==127 and crops[:7]==[crops[0]]*7 and crops[7]==(crops[0][0]-25,97)
    assert results[-2:]==[([(129,97)]*2,(v,0,0)) for v in (0,1)]
    for size in [(3712,2784),(5184,2916)]:
        (crops,bits),=replay(cases[:1],patches,output=size)
        assert crops[0]==crops[1] and bits==(0,0,0)
    print(f'  [ND X-only] {len(cases)} groups plus 2 uncalibrated sizes verified.')

    # One slow layer and one fast layer. Compare every crop to a handheld
    # reference with only the intended horizontal motion, including gaps.
    def layers(fast=320, slow=0, k=2):
        return region(fast,32)*(12-k)+region(slow,32)*k
    moving = layers()
    reverse = layers(-320)
    # No joint majority, even though the two X layers agree across time.
    split_y = region(224,240)*5+region(224,-240)*5+region(-64,0)*2
    rows = [moving]*7
    tests = [
        (rows,127), ([reverse]*7,127), ([layers(224,-64)]*7,127),
        ([moving]*5+[reverse]*2,31), ([moving]*4+[reverse]*3,0),
        ([layers(k=1)]*7,0), ([layers(k=6)]*7,0),
        ([layers(192)]*7,127), ([layers(191)]*7,0),
        ([layers(400,200)]*7,0), ([layers(400,199)]*7,127),
        ([layers(768)]*7,0), ([layers(320,-32768)]*7,0),
        ([region(320,32)*10+region(0,161)*2]*7,0),
        ([moving]*2+[static*12]*2+[moving]*3,0x73),
        ([moving]*2+[static*12]*3+[moving]*2,0),
        ([split_y]*7,127), ([moving]*5+[split_y]*2,127),
        (rows[:-1],0),
    ]
    cases = [(8,2,4301,r) for r,_ in tests]
    results = list(replay(cases,patches,expected_bg=[m for _,m in tests]))
    normal = list(replay([(8,0,4301,r) for r,_ in tests],patches))
    for i,((r,mask),(xy,bits)) in enumerate(zip(tests,results)):
        if not mask:
            assert (xy,bits)==normal[i], (i,xy,bits)
            continue
        assert [y for x,y in xy]==[y for x,y in normal[i][0]]
        assert bits[0]==normal[i][1][0]
        total=0
        for j,pair in enumerate(r):
            if mask & (1<<j): total+=struct.unpack_from('<h',pair,-18)[0]
            assert xy[j+1][0]-xy[0][0]==(total*2*1074+16384)>>15, (i,xy)
    short = [(n,m,4301,rows[:n-1]) for n in (2,4,6) for m in (0,2)]
    values=list(replay(short,patches))
    assert values[::2]==values[1::2]
    for size in [(3712,2784),(5184,2916)]:
        both=list(replay([(8,m,4301,rows) for m in (0,2)],patches,output=size))
        assert both[0]==both[1]
    print(f'  [ND background] {len(tests)} paths, mode latch, short groups and fallback sizes verified.')
