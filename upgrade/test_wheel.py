"""Execute the actual wheel routine with normal and accelerated local clocks.

Graphics/audio services are recorded or stubbed; wheel stepping, slowdown,
Vanna pose scheduling, final slot and award lookup run as real instructions.
"""
import io
import struct
from unicorn.x86_const import *
from test_patch import Machine
from build_patch import WHEEL_CLOCK, WHEEL_CLOCK_CALLS

DELAYS=(3,3,3,3,3,3,3,3,3,3,3,3,3,4,4,4,4,4,4,4,4,4,4,5,5,5,5,5,5,5,5,6,6,6,6,6,6,6,7,7,7,7,7,7,8,8,8,8,8,9,9,9,9,9,10,10,10,10,11,11,11,11,12,12,12,12,13,13,13,14,14,14)

class WheelMachine(Machine):
    def __init__(self,fast,phase=0,side=2,round_number=0):
        self.clock=0;self.done=False;self.events=[];self.phase=phase
        super().__init__(io.BytesIO())
        self.uc.mem_write(self.DS*16+0x9c44,struct.pack('<72H',*DELAYS))
        for offset,value in [(0x152,side),(0x154,30),(0x68e,47),(0x690,23),(0x4808,round_number)]:
            self.uc.mem_write(self.DS*16+offset,struct.pack('<H',value))
        self.uc.mem_write(self.DS*16+0x4ce,struct.pack('<96H',*range(100,196)))
        for address in WHEEL_CLOCK_CALLS:
            actual=bytes(self.uc.mem_read(self.LOAD*16+address,3))
            assert actual==b'\xe8'+struct.pack('<h',WHEEL_CLOCK-address-3)
            if not fast:self.uc.mem_write(self.LOAD*16+address,b'\xe8'+struct.pack('<h',0x4d1c-address-3))
    def word(self,offset):return int.from_bytes(self.uc.mem_read(self.DS*16+offset,2),'little')
    def code(self,uc,address,size,unused):
        offset=address-self.LOAD*16
        if offset==0x9000:self.done=True;uc.emu_stop();return
        sp=uc.reg_read(UC_X86_REG_SP);ss=uc.reg_read(UC_X86_REG_SS)*16
        if address==self.CS*16+15:
            uc.reg_write(UC_X86_REG_AX,self.phase&65535)
            target,segment=struct.unpack('<HH',uc.mem_read(ss+sp,4))
            uc.reg_write(UC_X86_REG_SP,sp+4);uc.reg_write(UC_X86_REG_CS,segment);uc.reg_write(UC_X86_REG_IP,target);return
        if not 0<=offset<0x10000:return
        target=int.from_bytes(uc.mem_read(ss+sp,2),'little');new_sp=sp+2
        if offset==0x4d15:self.clock=0
        elif offset==0x4d1c:
            caller=target
            if WHEEL_CLOCK<=caller<WHEEL_CLOCK+24:caller=int.from_bytes(uc.mem_read(ss+sp+8,2),'little')
            if caller==0x0d24:self.clock+=1
            uc.reg_write(UC_X86_REG_AX,self.clock)
        elif offset==0x4ace:
            self.events.append((self.word(0x68e),self.word(0x690)))
        elif offset in (0x240e,0x283d,0x4d97,0x4a40):pass
        elif offset==0x976e:new_sp-=uc.reg_read(UC_X86_REG_AX)
        else:return
        uc.reg_write(UC_X86_REG_SP,new_sp&65535);uc.reg_write(UC_X86_REG_IP,target)
    def near(self,routine):
        self.done=False;sp=0xff00-2
        self.uc.mem_write(0x60000+sp,struct.pack('<H',0x9000))
        self.uc.reg_write(UC_X86_REG_CS,self.LOAD);self.uc.reg_write(UC_X86_REG_IP,routine);self.uc.reg_write(UC_X86_REG_SP,sp)
        self.uc.emu_start(self.LOAD*16+routine,0,count=2000000)
        assert self.done,'Wheel did not return'
        assert self.uc.reg_read(UC_X86_REG_SP)==sp+2,'Stack changed'
        assert self.uc.reg_read(UC_X86_REG_DS)==self.DS,'DS changed'

def run():
    # Check the assembled adapter itself, including its preserved registers and
    # flags. The unmodified elapsed helper returns a fixed physical tick here.
    machine=WheelMachine(True)
    for tick in (0,1,2,3,4,5,16,255,1000,10000,26000):
        machine.clock=tick
        for register,value in [(UC_X86_REG_BX,0x1357),(UC_X86_REG_DX,0x2468),(UC_X86_REG_EFLAGS,0x247)]:machine.uc.reg_write(register,value)
        machine.near(WHEEL_CLOCK)
        assert machine.uc.reg_read(UC_X86_REG_AX)==tick*5//4
        assert machine.uc.reg_read(UC_X86_REG_BX)==0x1357 and machine.uc.reg_read(UC_X86_REG_DX)==0x2468
        assert machine.uc.reg_read(UC_X86_REG_EFLAGS)&0xffff==0x247
    ratios=[]
    for phase in range(-14,49):
        for side in (2,72):
            result=[]
            for fast in (False,True):
                m=WheelMachine(fast,phase,side,phase%4);m.near(0x0bd4)
                result.append((m.clock,m.events,m.word(0x68e),m.word(0x690),m.uc.reg_read(UC_X86_REG_AX)))
            slow,fast=result
            assert slow[1:]==fast[1:],f'Steps/slot/award changed: phase {phase}, side {side}'
            assert len(fast[1])>=72-phase
            assert 0.79<=fast[0]/slow[0]<=0.85,(phase,slow[0],fast[0])
            ratios.append(fast[0]/slow[0])
    print(f'PASS: 11 assembled wheel-clock boundaries preserve registers/flags; 126 wheel paths keep identical frames, slots and awards at {min(ratios):.1%}..{max(ratios):.1%} duration.',flush=True)

if __name__=='__main__':run()
