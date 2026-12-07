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

# Scoreboard borders, names, CPU markers, round/total cash and free-spin counters.
# All sites must still be ADD AX,base; PUSH AX so host remapping is bounded.
row_sites = {0x0a84:0x93,0x0a9f:0x9a,0x0aee:0x93,0x0b5b:0x9a,
 0x179b:0x92,0x17c2:0x93,0x17dd:0x9a,0x181f:0x9a,0x184c:0x92,
 0x1873:0x93,0x1899:0x92,0x18c0:0x93,0x192c:0x9a,0x19a5:0x9a,
 0x19e2:0x93,0x1a14:0x9a,0x1bce:0x93,0x1be9:0x9a,0x1c29:0x9a,
 0x3476:0x93,0x3491:0x9a,0x34c1:0x93}
for site,base in row_sites.items():
    if data[header+site-3:header+site+1] != bytes([5,base,0,0x50]):
        p.error(f'unsupported scoreboard coordinate at {site:04X}h')

if data[header+0x137:header+0x142] != bytes.fromhex('ff06e67c833ee67c027e06'):
    p.error('unsupported next-player instruction site at 0137h')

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
