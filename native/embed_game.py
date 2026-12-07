"""Embed a locally supplied patched DOS executable into the native host build."""
from pathlib import Path
import argparse
import struct
import re
p=argparse.ArgumentParser(description=__doc__)
p.add_argument('executable',type=Path)
p.add_argument('output',type=Path)
a=p.parse_args()
data=a.executable.read_bytes()
if data[:2]!=b'MZ' or len(data)<28:
    p.error('expected the patched MZ executable')
header=struct.unpack_from('<H',data,8)[0]*16
if header>len(data) or len(data)<0x30000:
    p.error('expected the CSV/bonus/strength build, not the original EXEPACK file')
if data[header+0xf7:header+0xfd]!=bytes.fromhex('a10848a3e67c'):
    p.error('unsupported round-start instruction site at 00F7h')

a.output.parent.mkdir(parents=True,exist_ok=True)
listing=a.executable.with_suffix('.extension.lst').read_text()
symbols={}
for name in ['puzzle_count','records','meter_active','strength_level','locked_strength','selected_phase']:
    match=re.search(r'^\s*\d+\s+([0-9A-F]{8})\s+.+?\s+'+name+r':',listing,re.M)
    if not match:p.error('missing NASM symbol '+name)
    symbols[name]=int(match[1],16)
prefix=''.join(f'#define GAME_{name.upper()} 0x{value:x}u\n' for name,value in symbols.items())
a.output.write_text(prefix+'// Generated from a local game image. Do not commit.\nstatic const unsigned char game_image[]={\n'+''.join(','.join(str(x) for x in data[n:n+32])+',\n' for n in range(0,len(data),32))+'};\n',encoding='ascii')
print(f'Embedded {len(data):,} bytes from {a.executable}')
