"""Run focused GX9 V1.5 ND checks in a Cortex-A7 with RAM only, no camera or devices."""
from pathlib import Path
import hashlib
import os
import re
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
if not __debug__:
    sys.exit("ND checks require Python assertions")
IS_TEST = os.environ.get('GX9_IS_TEST') == '1'
ND_TEST = os.environ.get('GX9_ND_TEST') == '1'
OUT = ROOT / '_build' / ('gx9_is_test' if IS_TEST else 'gx9_nd_test' if ND_TEST else 'gx9_nova')
fw = (ROOT / '_build/gx9_full/program.bin').read_bytes()
assert hashlib.sha256(fw).hexdigest() == '72f1c9063ed462c6105f1f7ddfadef582d7c832a6aa394ce1e87a1790b03c65c'
loader = (OUT / 'GX9LDR.BIN').read_bytes()
symbols = dict(re.findall(r'^\s+(\w+)\s+= (0x\w+)$', (OUT / 'obj/nova.map').read_text(), re.M))

def run(asm, *, patches=None, inputs=None, output=0x30000, size, ram_size='128M',
        language='assembler'):
    """Load a test entry at 0x10000, execute it and read its result block."""
    ram = bytearray(fw)
    for address, code in (patches or {}).items():
        start = address - 0x3e80000
        assert 0 <= start <= len(ram) - len(code)
        ram[start:start+len(code)] = code
    with tempfile.TemporaryDirectory() as tmp:
        d = Path(tmp)
        flags = ['-marm','-O2','-ffreestanding'] if language == 'c' else []
        subprocess.run(['clang','-target','armv7-none-eabi','-mcpu=cortex-a7',*flags,'-x',language,'-c','-','-o',d/'test.o'],
                       input=asm.encode(), check=True)
        subprocess.run([sys.executable, ROOT/'nova/link_flat.py','0x10000',d/'test.bin',d/'test.o'], check=True)
        # Map the display registers at 0x7C05xxxx as ordinary RAM, with no peripherals.
        args = ['qemu-system-arm','-machine','none','-cpu','cortex-a7','-m',ram_size,
                '-nodefaults','-display','none','-monitor','stdio','-nic','none']
        def load(address, data):
            path = d / str(address)
            path.write_bytes(data)
            args.extend(['-device',f'loader,file={path},addr={address},force-raw=on'])
        load(0,bytes.fromhex('feffffea')*8)  # trap faults instead of falling back into the test
        load(0x10000,(d/'test.bin').read_bytes())
        load(0x3e80000, ram)
        load(0x800000, loader)
        for address, data in (inputs or {}).items():
            load(address, data)
        args.extend(['-device','loader,addr=0x10000,cpu-num=0'])
        with subprocess.Popen(args,cwd=d,stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.STDOUT) as p:
            time.sleep(.5)
            monitor = p.communicate(f'stop\ninfo registers\npmemsave {output:#x} {size} out\nquit\n'.encode(),timeout=5)[0]
        result = (d/'out').read_bytes()
        assert len(result) == size, re.sub(rb'\x1b\[[0-9A-Za-z]*',b'',monitor)[:1200]
        return result
