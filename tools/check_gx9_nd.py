"""Exercise the selected NOVA build and stock GX9 M5 parameter code in RAM-only QEMU."""
import struct
from gx9_nd_qemu import IS_TEST, ND_TEST, loader, run, symbols

version = b'GX9 IS T01' if IS_TEST else b'GX9 ND R15' if ND_TEST else b'GX9 V1.0.2'
assert version + b'\0' in loader, version
assert all(label.encode() not in loader for label in ('模拟 ND（实验）', 'C 曲线', 'D 参数'))

# Check the linked menu.h item and exercise its actual selection callback.
def menu_item(name):
    address = 0x800000 + loader.index(name.encode() + b'\0')
    entry = loader.index(struct.pack('<I', address))
    assert loader[entry+5] == (1 if IS_TEST or ND_TEST else 16), name  # FL_EXP / FL_NEW
    return entry

alignment = menu_item('ND 对齐')
assert struct.unpack_from('<I', loader, alignment+8)[0] == int(symbols['gx9_nd_align_mode'], 16)
item = menu_item('数字 ND')
kind, value, choices, count = struct.unpack_from('<B3xIII', loader, item+4)
assert (kind, value, count) == (1, int(symbols['gx9_nd_choice'], 16), 5)
labels = struct.unpack_from('<5I', loader, choices-0x800000)
assert [loader[p-0x800000:].split(b'\0',1)[0].decode() for p in labels] == ['关闭','ND2','ND4','ND6','ND8']
changed, = struct.unpack_from('<I', loader, item+36)
assert changed & 1 and 0x800000 < changed < 0x800000 + len(loader)

# Choice, mode, view, drive, quality, multiple exposure, video, expected count.
# Feed seven steps even for a shorter group to check the limit on modifications.
weights = (128,171,192,205,214,220,224)
cases = [(0,0x64,0x1001,0,0,0,0,0)]
for mode in (0x10,0x64):
    cases.extend((choice,mode,0x1001,0,0,0,0,2*choice) for choice in (1,2,3,4,0))
cases += [
    (3,0x10,0x1001,0,1,0,0,6), (3,0x10,0x1001,0,3,0,0,0),
    (2,0x10,0x1001,1,0,0,0,0), (1,0x10,0x1001,0,0,1,0,0),
    (1,0x10,0x1001,0,0,0,1,0), (3,0x11,0x1001,0,0,0,0,0),
    (5,0x64,0x1001,0,0,0,0,0), (2,0x64,0,0,0,0,0,4),
    (0,0x64,0x1001,0,0,0,0,0)]
asm = f"""
.syntax unified
.arm
ldr sp, =0x700000
mrc p15,0,r0,c1,c0,2
orr r0,r0,#0xf00000
mcr p15,0,r0,c1,c0,2
isb
mov r0,#0x40000000
vmsr fpexc,r0
ldr r3, ={symbols['gx9_nd_install']}
blx r3
ldr r8, =0x20000
ldr r9, =0x50000
mov r10, #{len(cases)}
1:
ldmia r8!, {{r0,r1,r2}}
ldr r3, ={symbols['gx9_nd_choice']}
str r0, [r3]
ldr r3, =0x0613810c
strb r1, [r3]
ldr r3, =0x05ec0b4c
strh r2, [r3]
ldmia r8!, {{r0,r1,r2,r4}}
ldr r3, =0x06138100
strb r0, [r3,#0x1e]
strb r1, [r3,#0x14]
strb r2, [r3,#0x120]
strb r4, [r3,#0xb6]
ldr r0, ={0x800000 + item}
ldr r3, ={changed}
blx r3
ldr r3, ={symbols['g9_night_poll']}
blx r3
mov r0,#0x700
ldr r3, ={symbols['gx9_nd_group_start']}
blx r3
mov r4, #2
2:
ldr r5, =0x40000
add r0, r9, #0x100
str r0, [r5,#8]
mov r0, #256
sdiv r0,r0,r4
rsb r0,r0,#256
strh r0,[r5,#0x44]
mov r0,r5
mov r1,#1
mov r2,#2
ldr r3, =0x040eb177
blx r3
str r0,[r9,#0x188]
mov r0,#0x60
ldmia r0,{{r1,r2,r3}}
add r0,r9,#0x18c
stmia r0,{{r1,r2,r3}}
ldr r0, ={symbols['gx9_nd_trace']}
ldmia r0,{{r1,r2,r3,r6}}
add r0,r9,#0x198
stmia r0,{{r1,r2,r3,r6}}
ldr r0, =0x05ec3e40
ldr r1,[r0]
ldr r2,[r0,#0x18]
ldr r3,[r0,#0x100]
add r0,r9,#0x1a8
stmia r0,{{r1,r2,r3}}
mov r0,r9
ldr r1,[r5,#8]
ldr r3, =0x04058585
blx r3
add r9,r9,#0x200
add r4,r4,#1
cmp r4,#9
blo 2b
subs r10,r10,#1
bne 1b
@ With ND selected, opening NOVA must restore the original display table.
ldr r0, ={symbols['gx9_nd_choice']}
mov r1,#1
str r1,[r0]
ldr r0, ={0x800000 + item}
ldr r3, ={changed}
blx r3
ldr r3, ={symbols['g9_night_poll']}
blx r3
ldr r6, =0x05ec3e40
ldr r0, [r6]
str r0, [r9,#4]
mov r0,#0x700
ldr r3, ={symbols['gx9_nd_group_start']}
blx r3
ldr r3, ={symbols['menu_open']}
blx r3
ldr r3, ={symbols['g9_night_poll']}
blx r3
ldr r0, [r6]
str r0, [r9,#8]
@ An unexpected parameter layout must leave the first curve point untouched.
mov r0,#128
ldr r4, =0x42000
mov r1,r4
ldr r3, =0x40eb251
blx r3
ldr r0, =0x61e5274
ldr r1, =0x61e52bc
ldr r2, =0x61e537c
str r4,[r0,#8]
mov r3, #5
str r3,[r4,#0x2c]
ldr r3, ={symbols['gx9_nd_submit']}
blx r3
str r0,[r9,#12]
ldr r0,[r4,#0x30]
str r0,[r9,#16]
mov r0,#1
str r0,[r9]
3: b 3b
.ltorg
"""

# Test doubles for slot allocation, ISP calibration and asynchronous submission.
patches = {0x40eb2be:bytes.fromhex('0021016000207047'),
           0x403f4da:bytes.fromhex('412313607047'),
           0x40eeb50:bytes.fromhex('602307c30d207047')}
inputs = {0x20000:b''.join(struct.pack('<7I',*c[:-1]) for c in cases),
          0x40000:struct.pack('<II',0,0x41000)}
total = len(cases)*len(weights)*512
result = run(asm, patches=patches, inputs=inputs, output=0x50000, size=total+20, ram_size='2048M')
assert struct.unpack_from('<5I',result,total) == (1,1,0,13,0)

def entries(pos):
    n, = struct.unpack_from('<I',result,pos)
    assert n == 24
    return dict(struct.iter_unpack('<II',result[pos+4:pos+4+8*n]))

for group, (choice,mode,view,*_,frames) in enumerate(cases):
    for i,weight in enumerate(weights):
        pos = (group*len(weights)+i)*512
        words = struct.unpack_from('<11I',result,pos+0x188)
        assert words[:4] == (13,0x61e5274,0x61e52bc,0x61e537c), words
        mask = (2 << i)-1
        changed_mask = mask & ((1 << (frames-1)) - 1) if frames else 0
        assert words[4:8] == (group+1,frames,mask,changed_mask), (group,words)
        dim = frames and view == 0x1001
        ends = {2:(0xb000c,0xc000b),4:(0x80009,0x80009),6:(0x70007,0x70007),8:(0x60006,0x60006)}
        assert words[8:] == ((1,*ends[frames]) if dim else (0,0,0)), (group,words)
        ref = entries(i*512)
        assert ref[0x100] == 0x41 and ref[0x10a] == 256 | weight << 16
        expected = bytearray(result[i*512+0x100:i*512+0x184])
        if i+2 <= frames:
            struct.pack_into('<8I',expected,0x30,*([256]*8))
            for idx in range(0x10c,0x110):
                ref[idx] = 0x01000100
        assert result[pos+0x100:pos+0x184] == expected
        assert entries(pos) == ref
# An incompatible last call site must leave even the earlier hooks inactive.
fallback = run(asm, patches={**patches, 0x4239056:bytes(4)}, inputs=inputs,
               output=0x50000, size=total+20, ram_size='2048M')
assert struct.unpack_from('<5I',fallback,total) == (1,0,0,13,0)
for pos in range(0,total,512):
    ref = pos % (len(weights)*512)
    assert fallback[pos+0x19c:pos+0x1b4] == result[ref+0x19c:ref+0x1b4]
    assert fallback[pos:pos+0x184] == result[ref:ref+0x184]
print(f'  [ND test] {len(cases)*len(weights)} M5 submissions, display transitions and failed-install bypass verified. No ISP pixels simulated.')
