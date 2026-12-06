"""Compare the native real-mode core with Unicorn on deterministic instruction cases."""
from pathlib import Path
import argparse
import random
import struct
import subprocess
from unicorn import Uc,UC_ARCH_X86,UC_MODE_16
from unicorn.x86_const import *

STATE=struct.Struct('<8I6HIH2x')
REGS=[UC_X86_REG_EAX,UC_X86_REG_ECX,UC_X86_REG_EDX,UC_X86_REG_EBX,UC_X86_REG_ESP,UC_X86_REG_EBP,UC_X86_REG_ESI,UC_X86_REG_EDI]
SEGS=[UC_X86_REG_ES,UC_X86_REG_CS,UC_X86_REG_SS,UC_X86_REG_DS,UC_X86_REG_FS,UC_X86_REG_GS]
rng=random.Random(1987)

def state():
    regs=[rng.getrandbits(32) for _ in range(8)]
    regs[4]=0x300;regs[5]=0x200;regs[6]=0x100;regs[7]=0x180
    return regs+[0x2000,0x1000,0x2000,0x2000,0x2000,0x2000,0x202|(rng.getrandbits(12)&0xcd5),0]

def cases():
    for width in [1,2,4]:
        prefix=b'\x66' if width==4 else b''
        for op in range(8):
            for _ in range(20):
                a,b=rng.randrange(8),rng.randrange(8)
                code=prefix+bytes([op*8+(width!=1),0xc0|(b<<3)|a])
                yield f'alu{op}/{width}',code,state(),0x8d5
        for op in range(8):
            for count in [1,3,7]:
                code=prefix+bytes([0xc0+(width!=1),0xc0|(op<<3)|rng.randrange(8),count])
                yield f'shift{op}/{width}/{count}',code,state(),0x8c5 if count==1 else 0xc5
        for op in [4,5]:
            for _ in range(16):
                code=prefix+bytes([0xf6+(width!=1),0xc3|(op<<3)])
                yield f'multiply{op}/{width}',code,state(),0x801
        for _ in range(16):
            s=state();s[3]=rng.randrange(1,1<<(width*8));s[2]=rng.randrange(s[3]);s[0]&=(1<<(width*8))-1
            if width==1:s[0]=(s[2]<<8)|s[0]
            yield f'divide/{width}',prefix+bytes([0xf6+(width!=1),0xf3]),s,0
    for op in range(16):
        for _ in range(4):
            yield f'condition{op}',bytes([0x70+op,7]),state(),0xfff
    for width in [2,4]:
        prefix=b'\x66' if width==4 else b''
        for op in range(16):
            yield 'incdec',prefix+bytes([0x40+op]),state(),0x8d5
        for op in range(16):
            yield 'pushpop',prefix+bytes([0x50+op]),state(),0xfff
    for op in [0xb6,0xb7,0xbe,0xbf]:
        for width in [2,4]:
            for _ in range(8):
                yield 'extend',(b'\x66' if width==4 else b'')+bytes([0x0f,op,0xc0|rng.randrange(64)]),state(),0xfff
    for op in [0xa4,0xa5,0xa6,0xa7,0xaa,0xab,0xac,0xad,0xae,0xaf]:
        for repeat in [b'',b'\xf2',b'\xf3']:
            s=state();s[1]=4;s[14]&=~0x400
            yield 'string',repeat+bytes([op]),s,0x8d5
    for opcode in [0x88,0x89,0x8a,0x8b,0x8d]:
        for mod in [0,1,2]:
            for rm in range(8):
                s=state();s[3]=0x40;s[5]=0x80;s[6]=0x100;s[7]=0x120
                code=bytes([opcode,(mod<<6)|(rng.randrange(8)<<3)|rm])
                if mod==0 and rm==6:code+=struct.pack('<H',0x200)
                elif mod==1:code+=b'\x20'
                elif mod==2:code+=b'\x10\x00'
                yield 'addressing',code,s,0xfff

def run(executable,folder):
    folder.mkdir(parents=True,exist_ok=True)
    fixtures=[];data=bytearray(b'WCPU'+b'\0'*4)
    for name,code,s,flags in cases():
        memory=bytes(rng.getrandbits(8) for _ in range(1024))
        fixtures.append((name,code,s,flags,memory))
        data+=struct.pack('<I',1)+STATE.pack(*s)+code.ljust(64,b'\x90')+memory
    struct.pack_into('<I',data,4,len(fixtures));source=folder/'cpu-input.bin';output=folder/'cpu-output.bin';source.write_bytes(data)
    subprocess.run([str(executable),'--cpu-probe',str(source),'--state',str(output)],check=True,timeout=60)
    actual=output.read_bytes();assert actual[:4]==b'WOUT'
    offset=8;failures=[]
    for name,code,s,flags,memory in fixtures:
        error=struct.unpack_from('<I',actual,offset)[0];offset+=4
        got=list(STATE.unpack_from(actual,offset));offset+=STATE.size
        gotmem=actual[offset:offset+1024];offset+=1024
        uc=Uc(UC_ARCH_X86,UC_MODE_16);uc.mem_map(0,0x200000);uc.mem_write(0x10000,code+b'\x90'*32);uc.mem_write(0x20000,memory)
        for r,v in zip(REGS,s[:8]):uc.reg_write(r,v)
        for r,v in zip(SEGS,s[8:14]):uc.reg_write(r,v)
        uc.reg_write(UC_X86_REG_EFLAGS,s[14]);uc.reg_write(UC_X86_REG_IP,s[15])
        if code[0] in [0xf2,0xf3]:uc.emu_start(0x10000,0x10000+len(code),count=30)
        else:uc.emu_start(0x10000,0,count=1)
        expected=[uc.reg_read(r) for r in REGS+SEGS]+[uc.reg_read(UC_X86_REG_EFLAGS),uc.reg_read(UC_X86_REG_IP)]
        got[14]&=flags;expected[14]&=flags
        if error or got!=expected or gotmem!=bytes(uc.mem_read(0x20000,1024)):
            failures.append((name,code.hex(),[(n,hex(a),hex(b)) for n,(a,b) in enumerate(zip(got,expected)) if a!=b],error,gotmem!=bytes(uc.mem_read(0x20000,1024))))
    for failure in failures[:20]:print('FAIL',failure)
    assert not failures,f'{len(failures)} of {len(fixtures)} native CPU comparisons failed'
    print(f'PASS: {len(fixtures)} instruction cases match Unicorn registers, defined flags and memory.')

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--exe',type=Path,required=True);p.add_argument('--output',type=Path,required=True);a=p.parse_args();run(a.exe.resolve(),a.output.resolve())
