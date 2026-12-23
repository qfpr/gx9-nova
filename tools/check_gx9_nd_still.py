"""Check the linked ND crop with synthetic gyro, timer and lens readouts."""
import struct
from check_gx9_nd_align import replay


def snapshots(n, fault=''):
    ring = bytearray(30*38)
    result = bytearray()
    cursor, clock = 28, 90000  # both wrap during the group
    for frame in range(n+1):
        if frame:
            for j in range(3):
                x = (1 if j else -1) + (4 if fault == 'drift' else 0)
                gyro = [80+x, 80, 80, 80, *([-62]*4), *([-2]*4)]
                if fault in ('limit', 'over'):
                    gyro = [b+t for b in (80,-62,-2) for t in (1,-1,1,-1)]
                    gyro[0:2] = [82 if fault == 'limit' else 83,78]
                if fault == 'shake' and frame == n and j == 1:
                    gyro[7] += 40
                if fault == 'cancel' and frame == n and j == 0:
                    gyro[4:6] = [-30,-94]
                if fault == 'roll' and frame == 1:
                    gyro[8] = -32768
                values = [*gyro, 80,-62,-2, 0,0,-218,frame if fault == 'tilt' else 0]
                if fault != 'empty':
                    struct.pack_into('<19h', ring, cursor*38, *values)
                cursor = (cursor+1)%30
            clock = (clock - (1782000 if fault == 'stale' else 162000)) & 0xffffffff
        pos = 37 + frame + (300 if fault == 'lens' and frame == n else 0)
        focal = 60 + (2 if fault == 'zoom' and frame == n else 0)
        lens = 0x1018 if fault == 'other' else 0x1033
        result += struct.pack('<6I', clock, 30 if fault == 'cursor' else cursor,
                              pos, 17, (lens<<16)|focal, int(fault != 'off'))
        result += ring
    return result


def check_still(patches):
    def zone(x, y):
        return struct.pack('<9h',x,y,500,10,0,50,50,50,50)

    # Weak stationary evidence spread over multiple pairs, as in shot 1198.
    def weak(i):
        return zone(320,0)*11 + (zone(0,0) if i in (1,4) else zone(320,0))
    rows = [weak(i) for i in range(5)]
    cases = [(6,2,4301,rows)]
    for n in (2,4,6,8):
        cases.append((n,2,4301,[zone(0,-320)*10 + zone(0,0)*2]*(n-1)))
    motion = [snapshots(n) for n,_,_,_ in cases]
    for (n,_,_,_), (xy,flags) in zip(cases,replay(cases, patches, motion=motion),strict=True):
        assert xy == [(129,97)]*n and flags == ((1<<(n-1))-1,0,0), (n,xy,flags)

    # Reject motion, stale data and an entirely moving image even on a quiet gyro.
    faults = ['shake','cancel','roll','tilt','drift','lens','zoom','other','empty','off','cursor','stale']
    bad = [cases[0]]*len(faults) + [
        (6,0,4301,rows), (6,1,4301,rows), (6,2,4301,[zone(320,0)*12]*5),
        (6,2,4301,rows[:-1]+[zone(320,0)*12]),
        (6,2,4301,rows[:-1]+[zone(-320,0)*11+zone(0,0)]),
        (6,2,4301,[zone(320,128)*10+zone(0,0)*2]*5),
        (6,2,4301,[zone(320,0)*10+zone(0,340)*2]*5),
        cases[0]] # a good group immediately after rejected groups
    motion = [snapshots(6,f) for f in faults]+[snapshots(6)]*(len(bad)-len(faults))
    baseline = list(replay(bad,patches))
    actual = list(replay(bad,patches,motion=motion))
    assert actual[:-1] == baseline[:-1], [(i,r) for i,r in enumerate(actual[:-1]) if r!=baseline[i]]
    assert actual[-1][0] == [(129,97)]*6 and baseline[-1][0][0]!=baseline[-1][0][-1]
    small = (3712,2784)
    assert list(replay(cases,patches,small,motion=[snapshots(c[0]) for c in cases])) == list(replay(cases,patches,small))
    print('  [ND stationary] Four counts, two axes, sensor fallbacks, modes, size and group isolation verified.')

    # Three pairs. Preserve original slot numbers across rejected regions.
    def layer(d, anchors=(4,5), missing=-1, axis=0):
        return b''.join(zone(4095,4095) if j==missing else zone(0,0) if j in anchors
                        else zone(0,d) if axis else zone(d,0) for j in range(12))
    turn = [layer(256,missing=1),layer(-186,missing=10),layer(-259)]
    same = [layer(256)]*3
    # Compacting the accepted vectors makes the middle pair's anchors
    # appear to match the others, although they came from different slots.
    false_match = [layer(256),layer(-186,(5,6),0),layer(-259)]
    runs = [(turn,'',True), (same,'limit',True), (same,'over',False),
            (turn,'limit',False), (turn,'shake',False), (false_match,'',False),
            ([layer(d,axis=1) for d in (-256,186,259)],'',True),
            ([layer(d) for d in (256,0,-110)],'',False),
            ([layer(256,(4,))]*3,'limit',False)]
    series = [(4,2,4294,r) for r,_,_ in runs]
    motion = [snapshots(4,f) for _,f,_ in runs]
    original = list(replay(series,patches))
    diagnostics = []
    for i,(xy,flags) in enumerate(replay(series,patches,motion=motion,diagnostics=diagnostics)):
        assert flags[0]==7 and len(set(original[i][0]))>1
        assert diagnostics[i][0]==0 and diagnostics[i][3]==3
        assert diagnostics[i][2]==((2 if i==6 else 1) if runs[i][2] else 0)
        assert diagnostics[i][4:]=={'limit':(2,42),'over':(3,45)}.get(runs[i][1],(1,3))
        if runs[i][2]:
            assert xy==[(125,93)]*4, (i,xy)
        else:
            assert (xy,flags)==original[i], (i,xy)
    print('  [ND reversal] Both axes, original slot identity, gyro thresholds and motion guards verified.')


def check_recovery(patches):
    def pack(v):
        return b''.join(struct.pack('<9h',x,y,500,10,0,50,50,50,50)
                        for x,y in v+[(4095,4095)]*(12-len(v)))
    # 1258, physical frames 3->4 and 8->9.
    a = [(-62,-277),(-130,-742),(-120,-499),(-69,-165),(-65,-172),(-136,-521),(-66,-220),(-96,-288)]
    b = [(44,-1024),(72,555),(59,-46),(49,-127),(44,-542),(67,-10),(12,-140)]
    # Re-centering 1200 loses a vote. 1196 has two competing layers.
    reject = [[(-5,-86),(-8,51),(67,-807),(261,-1024),(10,32),(0,2),(183,-62)],
              [(275,51),(258,-231),(238,-43),(-53,-5),(-56,-2),(202,67),
               (183,-142),(202,103),(238,103),(196,4),(175,-5)],
              [(0,y) for y in (-260,240,200,240,120,-320,280,320)],
              [(x+300,y) for x,y in a], [(x,y-250) for x,y in a],
              [(54,-600)]*3+[b[j] for j in (2,3,5,6)]]
    # Compare compiled ISP crop arguments with unambiguous reference vectors.
    valid = [(a,(-66,-220)),(b,(54,-86))]
    valid += [(list(reversed(v)),d) for v,d in valid]
    valid += [([(-x,-y) for x,y in v],(-u,-w)) for v,(u,w) in valid]
    rows = [pack(v) for v,_ in valid]
    cases = [(2,0,4294,[r]) for r in rows+list(map(pack,reject))]
    expected = [(2,0,4294,[pack([d]*12)]) for _,d in valid]
    actual = list(replay(cases,patches))
    assert actual[:len(rows)]==list(replay(expected,patches)),actual[:len(rows)]
    assert all(item==([(125,93)]*2,(0,0,0)) for item in actual[len(rows):]),actual[len(rows):]
    assert all(not bits[0] for _,bits in replay(cases,patches,(3712,2784)))
    seq = [pack([(0,0)]*12),rows[0]]+[pack([])]*4+[rows[1]]
    tests = [(8,mode,4294,seq) for mode in (0,1,2)]
    motion = [snapshots(8,f) for f in ('','','shake')]
    diagnostics = []
    data = list(replay(tests,patches,motion=motion,diagnostics=diagnostics))
    assert [t[0] for t in diagnostics]==[0x42,0,0x42]
    assert data[0]==data[2] and data[0][1][0]==0x43 and data[1][1]==(0,0,0)
    assert list(replay(tests[2:],patches,motion=[snapshots(8)]))[0][1][0]==1
    print('  [ND recovery] 1258, order, sign, rival layers, recheck, mode, size and last pair verified.')
