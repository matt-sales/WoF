"""Exercise actual DOS heap services needed when playing multiple games per process."""
from pathlib import Path
import argparse
import struct
import subprocess

STATE=struct.Struct('<8I6HIH2x')

def run(exe,folder):
    folder.mkdir(parents=True,exist_ok=True)
    # Route INT 21 through the real production DOS dispatcher in a CPU fixture.
    prefix=[bytes.fromhex(x) for x in ['31c0','8ec0','26c706860000f0']]
    def bx(n):return b'\xbb'+struct.pack('<H',n)
    alloc=[bx(0x100),b'\xb4\x48',b'\xcd\x21']
    fixtures=[
      ('allocate',alloc,0x4700,None,False),
      ('two-allocations',alloc+alloc,0x4800,None,False),
      ('free-and-reuse',alloc+[b'\x8e\xc0',b'\xb4\x49',b'\xcd\x21',bx(0x5800),b'\xb4\x48',b'\xcd\x21'],0x4700,None,False),
      ('out-of-memory',[bx(0x5801),b'\xb4\x48',b'\xcd\x21'],8,0x5800,True),
      ('invalid-free',[b'\xb8\x01\x47',b'\x8e\xc0',b'\xb4\x49',b'\xcd\x21'],9,None,True),
      ('grow',alloc+[b'\x8e\xc0',bx(0x200),b'\xb4\x4a',b'\xcd\x21']+alloc,0x4900,None,False),
      ('shrink',alloc+[b'\x8e\xc0',bx(0x10),b'\xb4\x4a',b'\xcd\x21',bx(0x10),b'\xb4\x48',b'\xcd\x21'],0x4710,None,False),
      ('blocked-growth',alloc+[b'\x8e\xc0']+alloc+[bx(0x300),b'\xb4\x4a',b'\xcd\x21'],8,0x100,True),
      ('double-free',alloc+[b'\x8e\xc0',b'\xb4\x49',b'\xcd\x21',b'\xb4\x49',b'\xcd\x21'],9,None,True),
    ]
    source=bytearray(b'WCPU'+struct.pack('<I',len(fixtures)))
    for name,instructions,*_ in fixtures:
        code=b''.join(prefix+instructions);assert len(code)<=64
        initial=[0,0,0,0,0x300,0,0,0]+[0x2000,0x1000,0x2000,0x2000,0x2000,0x2000,0x202,0]
        source+=struct.pack('<I',len(prefix)+len(instructions))+STATE.pack(*initial)+code.ljust(64,b'\x90')+bytes(1024)
    input_path=folder/'heap-input.bin';output=folder/'heap-output.bin';input_path.write_bytes(source)
    subprocess.run([str(exe),'--cpu-probe',str(input_path),'--state',str(output)],check=True,timeout=10)
    data=output.read_bytes();assert data[:8]==b'WOUT'+struct.pack('<I',len(fixtures));offset=8
    for name,_,ax,bx_value,carry in fixtures:
        error=struct.unpack_from('<I',data,offset)[0];state=STATE.unpack_from(data,offset+4);offset+=4+STATE.size+1024
        assert not error and state[0]&0xffff==ax and bool(state[14]&1)==carry,(name,error,state)
        if bx_value is not None:assert state[3]&0xffff==bx_value,(name,state)
    print(f'PASS: {len(fixtures)} DOS heap allocation/free/resize/error fixtures.')

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--exe',type=Path,required=True);p.add_argument('--output',type=Path,required=True);a=p.parse_args();run(a.exe.resolve(),a.output.resolve())
