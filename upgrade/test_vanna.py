"""Execute Vanna's real movement/turn control flow with a deterministic tick clock.

Compare the current build with the same image's ten local waits restored to
baseline values. Sprite/glyph helpers are recorded; all positions, walk loops,
pose selection, letter selection and waits run as actual game instructions.
"""
from pathlib import Path
import io
import struct
from unicorn.x86_const import *
from test_patch import Machine
from build_patch import VANNA_WAITS

class VannaMachine(Machine):
    def __init__(self,fast):
        self.clock=0;self.ticks=0;self.events=[];self.done=False
        super().__init__(io.BytesIO())
        for address,ticks,_ in VANNA_WAITS:
            actual=bytes(self.uc.mem_read(self.LOAD*16+address,5))
            assert actual==b'\x3d'+struct.pack('<H',ticks//2)+b'\x7c\xf8',hex(address)
            if not fast:self.uc.mem_write(self.LOAD*16+address+1,struct.pack('<H',ticks))
        self.uc.mem_write(self.DS*16+0x7b7a,(b'ABCDEFGHIJKLMNOPQRSTUVWXYZ'*2))
        self.uc.mem_write(self.DS*16+0x154,struct.pack('<H',30))
    def code(self,uc,address,size,unused):
        offset=address-self.LOAD*16
        if offset==0x9000:
            self.done=True;uc.emu_stop();return
        if not 0<=offset<0x10000:return
        sp=uc.reg_read(UC_X86_REG_SP);ss=uc.reg_read(UC_X86_REG_SS)*16
        if offset==0x4d15:self.clock=0
        elif offset==0x4d1c:
            self.clock+=1;self.ticks+=1;uc.reg_write(UC_X86_REG_AX,self.clock)
        elif offset in {0x283d,0x4f15,0x49f4}:
            count={0x283d:4,0x4f15:6,0x49f4:5}[offset]
            args=struct.unpack('<'+'H'*count,uc.mem_read(ss+sp+2,count*2))
            self.events.append((offset,args))
            if offset==0x49f4:uc.mem_write(self.DS*16+args[0],bytes(range(36)))
        elif offset!=0x976e:return
        target=int.from_bytes(uc.mem_read(ss+sp,2),'little')
        new_sp=sp+2
        if offset==0x976e:new_sp-=uc.reg_read(UC_X86_REG_AX)
        uc.reg_write(UC_X86_REG_SP,new_sp&65535);uc.reg_write(UC_X86_REG_IP,target)
    def near(self,routine,args=()):
        self.done=False;sp=0xff00-2-len(args)*2
        self.uc.mem_write(0x60000+sp,struct.pack('<'+'H'*(len(args)+1),0x9000,*args))
        self.uc.reg_write(UC_X86_REG_CS,self.LOAD);self.uc.reg_write(UC_X86_REG_IP,routine)
        self.uc.reg_write(UC_X86_REG_SP,sp)
        self.uc.emu_start(self.LOAD*16+routine,0,count=2000000)
        assert self.done,'Vanna routine did not return'
        assert self.uc.reg_read(UC_X86_REG_SP)==sp+2,'Stack changed'
        assert self.uc.reg_read(UC_X86_REG_DS)==self.DS,'DS changed'
    def position(self):return int.from_bytes(self.uc.mem_read(self.DS*16+0x152,2),'little')

def run():
    cases=[]
    for routine,start,column in [(0x248d,2,0),(0x248d,2,12),(0x262b,72,12),(0x262b,72,0)]:
        for row in (0,3):cases.append((f'{routine:04x}/row{row}/col{column}',routine,start,(row,column),True))
    for start in (2,30,50,72):cases.append((f'return/{start}',0x274d,start,(),False))
    for name,routine,start,args,return_home in cases:
        result=[]
        for fast in (False,True):
            machine=VannaMachine(fast)
            machine.uc.mem_write(machine.DS*16+0x152,struct.pack('<H',start))
            machine.near(routine,args)
            if return_home:machine.near(0x274d)
            result.append((machine.ticks,machine.events,machine.position(),bytes(machine.uc.mem_read(machine.DS*16+0x7cee,8320))))
        slow,fast=result
        assert fast[0]*2==slow[0],(name,slow[0],fast[0])
        assert fast[1:]==slow[1:],f'Animation sequence/position/glyph buffer changed: {name}'
        assert fast[2] in (2,72),(name,fast[2])
        print(f'PASS: {name}: {slow[0]} -> {fast[0]} ticks, same sprites, letters and final position.',flush=True)
    print(f'PASS: {len(cases)} Vanna walk/turn/return paths use exactly half the elapsed ticks.')

if __name__=='__main__':run()
