"""Exercise real solve entry with called letters, repeats, editing and timeout."""
import struct
from unicorn.x86_const import *
from test_patch import BonusMachine
import check_puzzles

class SolveMachine(BonusMachine):
    def __init__(self,puzzle,called,keys,bonus=False):
        super().__init__(keys)
        self.won=None;self.entered=[];self.positions=[];self.timer_polls=0
        self.uc.reg_write(UC_X86_REG_SS,self.DS)  # C near pointers to stack locals.
        board=check_puzzles.board_for(puzzle).encode()
        flags=bytes(ord('S') if not 65<=ch<=90 or chr(ch) in called else 32 for ch in board)
        self.write(0x7b7a,board);self.write(0x7bba,flags)
        self.write(0x7bf0,bytes(0 if chr(ch) in called else ch for ch in range(65,91)))
        self.original_availability=self.ram(0x7bf0,26)
        self.write(0x6952,struct.pack('<H',1))
        self.write(0x4804,bytes(2));self.write(0x7ce6,bytes(2))
        self.write(0x480c,struct.pack('<H',int(bonus)))
        self.write(0x9cd4,struct.pack('<H',flags.count(32)))
    def code(self,uc,address,size,unused):
        off=address-self.LOAD*16
        if off in (0x31e0,0x335e):
            self.won=off==0x31e0;self.near_return=True;uc.emu_stop();return
        if off==0x2c4c:
            sp=uc.reg_read(UC_X86_REG_SP);ss=uc.reg_read(UC_X86_REG_SS)*16
            row,col,letter=struct.unpack('<3H',uc.mem_read(ss+sp+2,6))
            self.entered.append(chr(letter));self.positions.append((row,col))
        if off in (0x2da5,0x2d34,0x2ac4,0x4e82):
            if off==0x2da5:
                self.timer_polls+=1
                uc.reg_write(UC_X86_REG_AX,30 if self.keys else 0)
            sp=uc.reg_read(UC_X86_REG_SP);ss=uc.reg_read(UC_X86_REG_SS)*16
            target=int.from_bytes(uc.mem_read(ss+sp,2),'little')
            uc.reg_write(UC_X86_REG_SP,sp+2);uc.reg_write(UC_X86_REG_IP,target);return
        super().code(uc,address,size,unused)
    def solve(self):
        self.near_return=False;self.stop_at=None
        self.uc.reg_write(UC_X86_REG_CS,self.LOAD);self.uc.reg_write(UC_X86_REG_IP,0x589)
        self.uc.reg_write(UC_X86_REG_SP,0xfefe)
        self.uc.mem_write(self.DS*16+0xfefe,struct.pack('<H',0x9000))
        self.uc.emu_start(self.LOAD*16+0x589,0,count=2000000)
        assert self.near_return,'Solve input did not finish'
        assert self.ram(0x7bf0,26)==self.original_availability,'Solving changed the called-letter table'

def run():
    cases=[
      ('normal called/revealed','BEEKEEPER','ER','rReEbErKeEP\r','BKP',False),
      ('called miss','BABBLE','CEL','cBceAcBceB\r','BABB',False),
      ('uncalled repeats','BABBLE','LE','BlAeBlBe\r','BABB',False),
      ('bonus given and chosen','RSTLNE CDM A B B','RSTLNECDMA','rstlnecdmaBrstlnecdmaB\r','BB',True),
      ('punctuation','R & B','R','r &B\r','B',False),
    ]
    for key in (8,0x14b,0x153):
        cases.append((f'editing-{key:x}','BANANA','N',[ord(c) for c in 'BnX']+[key]+[ord(c) for c in 'nAaA\r'],'BXAAA',False))
    for name,puzzle,called,keys,expected,bonus in cases:
        if isinstance(keys,str):keys=[ord(c) for c in keys]
        game=SolveMachine(puzzle,called,keys,bonus);game.solve()
        assert game.won is True,(name,game.entered,game.keys,game.won)
        assert ''.join(game.entered)==expected,(name,game.entered,expected)
        assert not game.keys,(name,'unused input',game.keys)
        assert all(ch not in called for ch in game.entered),name
        print('PASS:',name,flush=True)
    # A full-width first line starts at tile (0,0), unlike centered fixtures.
    puzzle="I'M BEGINNING TO GET THE PICTURE"
    for called,bonus in [('BGNT',False),('',False),('BGNT',True),('IBGNT',False)]:
        keys=[ord(ch) for ch in puzzle if 'A'<=ch<='Z' and ch not in called]+[13]
        game=SolveMachine(puzzle,called,keys,bonus);game.solve()
        assert game.won is True,(called,bonus,game.entered,game.positions)
        assert game.positions[0]==((0,2) if 'I' in called else (0,0)),game.positions
        print('PASS: top-left solve tile, exact apostrophe phrase, called='+called+', bonus='+str(bonus),flush=True)
    game=SolveMachine('BABBLE','LE',[ord('l'),ord('B'),13]);game.solve()
    assert game.won is False and game.entered==['B'],'Early Enter handling changed'
    game=SolveMachine('BABBLE','LE',[ord('l'),ord('e')]);game.solve()
    assert game.won is None and not game.entered and game.timer_polls>=3,'Called-letter input bypassed the countdown'
    print('PASS: early Enter and timeout after rejected keys.')
    print('PASS: 14 solve-entry scenarios; called letters ignored, repeats/editing preserved.')

if __name__=='__main__':run()
