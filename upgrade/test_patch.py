"""Execute the assembled real-mode loader in Unicorn with DOS file-I/O hooks.

This checks the actual machine code and MZ relocations, not a Python model of
the selection algorithm. It is not a substitute for DOSBox gameplay testing.
"""
from pathlib import Path
import io
import contextlib
import json
import os
import re
import struct
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parent
ARTIFACTS = Path(os.environ.get('WOF_TEST_ARTIFACTS',
                 str(ROOT/'build' if (ROOT/'build'/'MENU.EXE').exists() else ROOT)))
sys.path.insert(0, str(ROOT/'libs'))
from unicorn import Uc, UC_ARCH_X86, UC_MODE_16, UC_HOOK_INTR, UC_HOOK_CODE
from unicorn.x86_const import *
import check_puzzles


def csv_data(rows, header=('PUZZLE','CATEGORY')):
    import csv
    text=io.StringIO(newline='')
    writer=csv.writer(text,lineterminator='\r\n')
    writer.writerow(header)
    writer.writerows(rows)
    return io.BytesIO(text.getvalue().encode('utf-8'))


def database(count):
    return csv_data([(f'PUZZLE {n}',f'CAT {n}') for n in range(count)])


class Machine:
    LOAD = 0x1000
    DS = LOAD+0x1ef3
    CS = LOAD+0x3000
    RETURN = 0x70010

    def __init__(self, data):
        exe = (ARTIFACTS/'MENU.EXE').read_bytes()
        header = struct.unpack_from('<H', exe, 8)[0]*16
        image = bytearray(exe[header:])
        count, reloc_start = struct.unpack_from('<H',exe,6)[0],struct.unpack_from('<H',exe,24)[0]
        for n in range(count):
            off, seg = struct.unpack_from('<HH',exe,reloc_start+4*n)
            loc = seg*16+off
            struct.pack_into('<H',image,loc,(struct.unpack_from('<H',image,loc)[0]+self.LOAD)&65535)
        self.uc = Uc(UC_ARCH_X86, UC_MODE_16)
        self.uc.mem_map(0, 2*1024*1024)
        self.uc.mem_write(self.LOAD*16,bytes(image))
        self.uc.mem_write(self.DS*16+0x286a,struct.pack('<H',42))
        self.uc.reg_write(UC_X86_REG_DS,self.DS)
        self.uc.reg_write(UC_X86_REG_ES,self.DS)
        self.uc.reg_write(UC_X86_REG_SS,0x6000)
        self.uc.reg_write(UC_X86_REG_SP,0xff00)
        self.data = data
        self.failed = False
        self.writable = True
        self.error_text = b''
        self.calls = []
        self.uc.hook_add(UC_HOOK_INTR,self.interrupt)
        self.uc.hook_add(UC_HOOK_CODE,self.code,begin=self.RETURN if type(self) is Machine else 1,end=self.RETURN if type(self) is Machine else 0)

    def code(self, uc, address, size, _):
        if address == self.RETURN:
            uc.emu_stop()

    def interrupt(self, uc, number, _):
        ax=uc.reg_read(UC_X86_REG_AX)
        ah,al=ax>>8,ax&255
        flags=uc.reg_read(UC_X86_REG_EFLAGS)&~1
        if number == 0x1a:
            uc.reg_write(UC_X86_REG_CX,0x1234)
            uc.reg_write(UC_X86_REG_DX,0x5678)
        elif number == 0x21:
            pointer=uc.reg_read(UC_X86_REG_DS)*16+uc.reg_read(UC_X86_REG_DX)
            size=uc.reg_read(UC_X86_REG_CX)
            if ah in (0x3f,0x40,0x42):
                if uc.reg_read(UC_X86_REG_BX)!=42:
                    raise AssertionError('Wrong DOS handle')
            if ah == 0x3d:
                name=bytes(uc.mem_read(pointer,12)).split(b'\0')[0]
                assert name==b'PUZZLES.CSV' and al==0, 'CSV must be opened read-only'
                self.data.seek(0)
                uc.reg_write(UC_X86_REG_AX,42)
            elif ah == 0x3e:
                assert uc.reg_read(UC_X86_REG_BX)==42
            elif ah == 0x3f:
                content=self.data.read(size)
                if content:
                    uc.mem_write(pointer,content)
                uc.reg_write(UC_X86_REG_AX,len(content))
            elif ah == 0x40:
                if not self.writable:
                    flags|=1
                    uc.reg_write(UC_X86_REG_AX,5)
                else:
                    self.data.write(bytes(uc.mem_read(pointer,size)))
                    uc.reg_write(UC_X86_REG_AX,size)
            elif ah == 0x42:
                offset=(uc.reg_read(UC_X86_REG_CX)<<16)|uc.reg_read(UC_X86_REG_DX)
                self.data.seek(offset,al)
                self.calls.append(offset)
                uc.reg_write(UC_X86_REG_AX,self.data.tell()&65535)
                uc.reg_write(UC_X86_REG_DX,self.data.tell()>>16)
            elif ah == 9:
                content=bytes(uc.mem_read(pointer,200))
                self.error_text=content.split(b'$')[0]
            elif ah == 0x4c:
                self.failed=al!=0
                uc.emu_stop()
            else:
                raise AssertionError(f'Unexpected DOS service {ax:04X}')
        else:
            raise AssertionError(f'Unexpected interrupt {number:02X}')
        uc.reg_write(UC_X86_REG_EFLAGS,flags)

    def call(self, offset):
        self.uc.reg_write(UC_X86_REG_CS,self.CS)
        self.uc.reg_write(UC_X86_REG_IP,offset)
        self.uc.reg_write(UC_X86_REG_SP,0xfefc)
        self.uc.mem_write(0x6000*16+0xfefc,struct.pack('<HH',0x10,0x7000))
        self.uc.emu_start(self.CS*16+offset,0,count=600000000)
        if not self.failed:
            assert self.uc.reg_read(UC_X86_REG_CS)==0x7000, 'Did not return'
            assert self.uc.reg_read(UC_X86_REG_DS)==self.DS, 'DS corrupted'
            assert self.uc.reg_read(UC_X86_REG_SP)==0xff00, 'Stack corrupted'

    def load(self):
        self.call(3)
        board=bytes(self.uc.mem_read(self.DS*16+0x7b7a,52)).decode()
        category=bytes(self.uc.mem_read(self.DS*16+0x7c98,32)).decode()
        return board,category

    def symbol(self,name):
        listing=(ARTIFACTS/'MENU.extension.lst').read_text()
        match=re.search(r'^\s*\d+\s+([0-9A-F]{8})\s+\S+\s+(?:<\d+>\s+)?'+name+r':',listing,re.M)
        assert match, f'Missing symbol {name}'
        return self.CS*16+int(match[1],16)

    def count(self):
        return int.from_bytes(self.uc.mem_read(self.symbol('puzzle_count'),4),'little')

    def round(self,n):
        self.uc.mem_write(self.DS*16+0x4808,struct.pack('<H',n))
        return self.load()


class BonusMachine(Machine):
    """Run original bonus selectors/reveal, replacing graphics and keyboard I/O.

    Selection, duplicate handling, Enter/backspace, toupper, RAM writes and the
    injected FAR helpers execute as real instructions from the built image.
    """
    def __init__(self, keys=()):
        self.keys=list(keys)
        self.near_return=False
        self.stop_at=None
        super().__init__(database(10))

    def code(self, uc, address, size, unused):
        if address==self.RETURN:
            uc.emu_stop()
            return
        offset=address-self.LOAD*16
        if offset==self.stop_at or offset==0x9000:
            self.near_return=True
            uc.emu_stop()
            return
        if not 0<=offset<0x10000:
            return
        noops={0x240e,0x4ec2,0x4e42,0x4f15,0x4b44,0x262b,0x274d,
               0x4d15,0x4c94,0x4daa}
        if offset==0x4d3c:
            if not self.keys:
                raise AssertionError('Selector requested another key after test input exhausted')
            uc.reg_write(UC_X86_REG_AX,1)
        elif offset==0x49d7:
            uc.reg_write(UC_X86_REG_AX,self.keys.pop(0))
        elif offset==0x4d1c:
            uc.reg_write(UC_X86_REG_AX,0x400)
        elif offset not in noops and offset!=0x976e:
            return
        sp=uc.reg_read(UC_X86_REG_SP)
        stack=uc.reg_read(UC_X86_REG_SS)*16
        target=int.from_bytes(uc.mem_read(stack+sp,2),'little')
        new_sp=sp+2
        if offset==0x976e:
            new_sp-=uc.reg_read(UC_X86_REG_AX)
        uc.reg_write(UC_X86_REG_SP,new_sp&65535)
        uc.reg_write(UC_X86_REG_IP,target)

    def near(self, offset, argument=None, stop_at=None):
        self.near_return=False
        self.stop_at=stop_at
        sp=0xfefe if argument is None else 0xfefc
        self.uc.reg_write(UC_X86_REG_CS,self.LOAD)
        self.uc.reg_write(UC_X86_REG_IP,offset)
        self.uc.reg_write(UC_X86_REG_SP,sp)
        self.uc.mem_write(0x60000+sp,struct.pack('<H',0x9000))
        if argument is not None:
            self.uc.mem_write(0x60000+sp+2,struct.pack('<H',argument))
        self.uc.emu_start(self.LOAD*16+offset,0,count=600000000)
        assert self.near_return,'Bonus routine did not return'

    def ram(self,offset,length):
        return bytes(self.uc.mem_read(self.DS*16+offset,length))

    def write(self,offset,data):
        self.uc.mem_write(self.DS*16+offset,data)


class StrengthMachine(Machine):
    def __init__(self, stop_after=0, computer=False, junk=(), start_tick=0):
        self.stop_after=stop_after
        self.ticks=start_tick
        self.start_tick=start_tick
        self.prefix=False
        self.junk=list(junk)
        self.random_calls=[]
        self.text=[]
        self.levels=[]
        self.game_clock=0
        self.frames=0
        self.cover_checked=False
        super().__init__(database(1))
        self.uc.mem_write(self.DS*16+0x4804,struct.pack('<H',0))
        self.uc.mem_write(self.DS*16+0x7ce6,struct.pack('<H',1 if computer else 0))
        self.uc.mem_write(0xb8000,bytes(range(256))*64)
        self.screen=bytes(self.uc.mem_read(0xb8000,16384))
        self.uc.mem_write(self.DS*16+0x6a18,b'ORIGINALTEXT!')
        self.uc.reg_write(UC_X86_REG_BP,0x8000)
        self.near_return=False

    def code(self,uc,address,size,unused):
        if address==self.RETURN or address==self.LOAD*16+0x9000:
            self.near_return=True
            uc.emu_stop();return
        off=address-self.LOAD*16
        if off==0xc45:
            self.frames+=1
        if not 0<=off<0x10000:return
        sp=uc.reg_read(UC_X86_REG_SP);ss=uc.reg_read(UC_X86_REG_SS)*16
        if off==0x4ec2:
            font,pointer,color,x,y=struct.unpack('<5H',uc.mem_read(ss+sp+2,10))
            text=bytes(uc.mem_read(self.DS*16+pointer,13)).split(b'\0')[0]
            assert font==1 and color==3 and x+len(text)*8<=320 and y-6>=0 and y+1<104
            self.text.append((text,x,y))
        elif off==0xfe5:
            lo,hi=struct.unpack('<HH',uc.mem_read(ss+sp+2,4))
            self.random_calls.append((lo,hi));uc.reg_write(UC_X86_REG_AX,7)
        elif off==0x4d1c:
            self.game_clock+=1;uc.reg_write(UC_X86_REG_AX,self.game_clock)
        elif off==0x4d15:
            self.game_clock=0
        elif off not in {0x976e,0x240e,0x283d,0x4ace,0x4d97,0x4a40}:
            return
        target=int.from_bytes(uc.mem_read(ss+sp,2),'little')
        new_sp=sp+2
        if off==0x976e:new_sp-=uc.reg_read(UC_X86_REG_AX)
        uc.reg_write(UC_X86_REG_SP,new_sp&65535)
        uc.reg_write(UC_X86_REG_IP,target)

    def interrupt(self,uc,number,unused):
        ax=uc.reg_read(UC_X86_REG_AX)
        if number==0x1a:
            uc.reg_write(UC_X86_REG_CX,0)
            uc.reg_write(UC_X86_REG_DX,self.ticks&65535)
        elif number==0x21 and ax>>8==6:
            if not self.cover_checked:
                pixels=bytes(uc.mem_read(0xb8000,16384))
                for y in range(104):
                    for byte_x in range(80):
                        if 24<=y<=77 and 37<=byte_x<=42:
                            continue # only the newly drawn meter may be visible
                        offset=(y%2)*8192+(y//2)*80+byte_x
                        assert pixels[offset]==0, 'Puzzle image leaked through strength cover'
                self.cover_checked=True
            flags=uc.reg_read(UC_X86_REG_EFLAGS)&~0x40
            if self.junk:
                value=self.junk.pop(0)
            elif self.ticks-self.start_tick>=self.stop_after:
                value=0x3b if self.prefix else 0
                self.prefix=True
            else:
                value=0
                flags|=0x40
                self.ticks+=1
            uc.reg_write(UC_X86_REG_AL,value)
            uc.reg_write(UC_X86_REG_EFLAGS,flags)
        else:super().interrupt(uc,number,unused)

    def word(self,name):
        return int.from_bytes(self.uc.mem_read(self.symbol(name),2),'little')

    def spin(self):
        self.uc.mem_write(self.DS*16+0x4ce,struct.pack('<24H',*range(100,124)))
        self.uc.reg_write(UC_X86_REG_CS,self.LOAD)
        self.uc.reg_write(UC_X86_REG_IP,0xbd4)
        self.uc.reg_write(UC_X86_REG_SP,0xfefe)
        self.uc.mem_write(0x6fefe,struct.pack('<H',0x9000))
        self.uc.emu_start(self.LOAD*16+0xbd4,0,count=30000000)
        assert self.near_return,'Spin did not finish'
        assert self.uc.reg_read(UC_X86_REG_SP)==0xff00
        return self.uc.reg_read(UC_X86_REG_AX)


class StrengthTests(unittest.TestCase):
    def test_endpoints_and_bounce_independent_of_rng(self):
        for ticks,level in [(0,1),(11,12),(23,24),(24,23),(35,12),(46,1),(47,2),(92,1)]:
            game=StrengthMachine(ticks)
            game.call(15)
            self.assertEqual(game.word('locked_strength'),level)
            self.assertEqual(game.uc.reg_read(UC_X86_REG_AX),((24-level)*62//23-14)&65535)
            self.assertFalse(game.random_calls)
            self.assertTrue(game.cover_checked)
            self.assertEqual(game.uc.reg_read(UC_X86_REG_BP),0x8000)
            self.assertEqual(game.uc.mem_read(game.DS*16+0x6a18,13),b'ORIGINALTEXT!')
            self.assertEqual(bytes(game.uc.mem_read(0xb8000,16384)),game.screen)
            self.assertEqual([v[0] for v in game.text],[b'STRENGTH',b'F1: STOP'])

    def test_other_keys_do_not_stop_meter_and_tick_wrap_is_safe(self):
        game=StrengthMachine(23,junk=[ord('X'),13,0,0x3c],start_tick=65530)
        game.call(15)
        self.assertEqual(game.word('locked_strength'),24)
        self.assertEqual(game.uc.reg_read(UC_X86_REG_AX),(-14)&65535)

    def test_computer_uses_original_random_range_and_no_meter(self):
        game=StrengthMachine(computer=True)
        game.call(15)
        self.assertEqual(game.random_calls,[(0,24)])
        self.assertEqual(game.uc.reg_read(UC_X86_REG_AX),7)
        self.assertFalse(game.text)
        self.assertEqual(bytes(game.uc.mem_read(0xb8000,16384)),game.screen)

    def test_original_spin_motion_and_landing_follow_strength(self):
        for ticks,level in [(level-1,level) for level in range(1,25)]:
            game=StrengthMachine(ticks)
            award=game.spin()
            phase=(24-level)*62//23-14
            frames=72-phase
            expected_slot=(-((frames+1)//2))%24
            self.assertEqual(game.frames,frames)
            self.assertEqual(award,100+expected_slot)
            self.assertFalse(game.random_calls)
        game=StrengthMachine(computer=True)
        game.spin()
        self.assertEqual(game.frames,65) # unchanged RNG phase 7
        self.assertEqual(game.random_calls,[(0,24)])


class BonusTests(unittest.TestCase):
    def test_original_bonus_cleanup_uses_three_choices(self):
        game=BonusMachine()
        game.call(9)
        game.write(0x7b72,b'CDMZQ')
        game.write(0x9c42,b'A')
        game.near(0x21d2,stop_at=0x21fa)
        expected=bytes(0 if chr(c) in 'RSTLNECDMA' else c for c in range(65,91))
        self.assertEqual(game.ram(0x7bf0,26),expected)

    def test_free_letters_reveal_and_availability(self):
        for direction in [0,2]:
            game=BonusMachine()
            board=b'RSTLNE ABCDXYZ'.ljust(52)
            game.write(0x7b7a,board)
            game.write(0x7bba,b' '*52)
            game.write(0x152,struct.pack('<H',direction))
            game.call(6)
            expected=bytes(c if chr(c) in 'RSTLNE' else 0 for c in range(65,91))
            self.assertEqual(game.ram(0x7bf0,26),expected)
            game.near(0x1cda,0)
            state=game.ram(0x7bba,52)
            for n,c in enumerate(board):
                if 65<=c<=90:
                    self.assertEqual(state[n],ord('S') if chr(c) in 'RSTLNE' else ord(' '))
            game.call(9)
            self.assertEqual(int.from_bytes(game.ram(0x9cd4,2),'little'),
                             sum(65<=c<=90 and chr(c) not in 'RSTLNE' for c in board))
            self.assertEqual(game.ram(0x7bf0,26),bytes(0 if chr(c) in 'RSTLNE' else c for c in range(65,91)))

    def test_three_distinct_additional_consonants(self):
        # Given letters/vowels, early Enter, duplicate C and a fourth consonant
        # must all be ignored. Lowercase uses the original C toupper routine.
        keys=[ord(c) for c in 'rstlneaiouC']+[13,ord('C'),ord('d'),ord('m'),ord('B'),13]
        game=BonusMachine(keys)
        game.near(0x41f6)
        self.assertEqual(game.ram(0x7b72,3),b'CDM')
        self.assertFalse(game.keys)

    def test_consonant_backspace_and_reselection(self):
        game=BonusMachine([8,ord('B'),ord('C'),8,ord('D'),ord('M'),13])
        game.near(0x41f6)
        self.assertEqual(game.ram(0x7b72,3),b'BDM')

    def test_additional_vowel_excludes_e(self):
        game=BonusMachine([ord('E'),ord('e'),ord('B'),13,ord('a'),ord('I'),13])
        game.near(0x4101)
        self.assertEqual(game.ram(0x9c42,1),b'I')
        self.assertFalse(game.keys)

    def test_bonus_caller_free_then_three_plus_one(self):
        game=BonusMachine([ord(c) for c in 'CDM']+[13,ord('A'),13])
        board=b'RSTLNE ABCDMXY'.ljust(52)
        game.write(0x7b7a,board)
        game.write(0x7bba,b' '*52)
        game.near(0x21bd,stop_at=0x21c3)
        self.assertEqual(game.ram(0x7b72,3),b'CDM')
        self.assertEqual(game.ram(0x9c42,1),b'A')
        state=game.ram(0x7bba,52)
        for n,c in enumerate(board):
            if 65<=c<=90:
                self.assertEqual(state[n],ord('S') if chr(c) in 'RSTLNE' else ord(' '))
        # Execute the original bonus reveal; now only the three choices and
        # additional vowel should be added to the already visible free set.
        game.write(0x480c,b'\x01\x00')
        game.keys=[0] * 100
        game.near(0x1cda,0)
        self.assertEqual(int.from_bytes(game.ram(0x9cd4,2),'little'),3) # B, X, Y remain hidden
        state=game.ram(0x7bba,52)
        for n,c in enumerate(board):
            if 65<=c<=90:
                self.assertEqual(state[n],ord('S') if chr(c) in 'RSTLNECDMA' else ord(' '))


class CsvTests(unittest.TestCase):
    def test_header_order_bom_quoted_commas_and_multiline(self):
        data=io.BytesIO(b'\xef\xbb\xbfSOURCE,CATEGORY,PUZZLE\r\n'
            b'ignored,Invented Category,"HELLO, WORLD"\r\n'
            b'ignored,My new category,"SAY ""HELLO"""\r\n'
            b'ignored,Thing,"TWO\nLINES"')
        game=Machine(data);game.call(0)
        self.assertEqual(game.count(),3)
        expected=['HELLO, WORLD','SAY "HELLO"','TWO LINES']
        for n,text in enumerate(expected):
            board,cat=game.round(n)
            self.assertEqual(' '.join(board.split()),text)
            self.assertEqual(len(cat),32)
            self.assertEqual(cat[12:],'\0'*20)
        self.assertEqual(game.round(0)[1][:12],'INVENTED ...')

    def test_skip_clue_parentheses_bad_text_and_board_overflow(self):
        data=csv_data([('VALID PUZZLE','INVENTED'),('A QUESTION','clue'),
           ('(An answer)','THING'),('NOTE',''),('','THING'),
           ('A'*14,'THING'),('A '*30,'THING'),('123 ?','NUMBER'),
           ('HELLO','X'*65),('ACCENT \u00e9','THING'),('CONTROL\x01','THING'),
           ('A'*13+' '+'B'*13+' '+'C'*13+' '+'D'*13,'X'*64)])
        before=data.getvalue();game=Machine(data);game.writable=False;game.call(0)
        self.assertFalse(game.failed);self.assertEqual(game.count(),2)
        self.assertEqual(' '.join(game.round(0)[0].split()),'VALID PUZZLE')
        board,cat=game.round(1)
        self.assertEqual(board,'A'*13+'B'*13+'C'*13+'D'*13)
        self.assertEqual(cat[:12],'XXXXXXXXX...')
        self.assertEqual(data.getvalue(),before)

    def test_alias_and_whitespace_normalization(self):
        game=Machine(csv_data([('  the   big\tprize  ','before & after')]))
        game.call(0)
        board,category=game.load()
        self.assertEqual(' '.join(board.split()),'THE BIG PRIZE')
        self.assertEqual(category[:12],'BEFORE/AFTER')

    def test_field_crosses_read_buffer_and_metadata_is_ignored(self):
        data=csv_data([('X'*8200,'hello world','thing')],header=('METADATA','PUZZLE','CATEGORY'))
        game=Machine(data);game.call(0)
        self.assertEqual(game.count(),1)
        self.assertEqual(' '.join(game.load()[0].split()),'HELLO WORLD')

    def test_invalid_csv_headers_and_no_playable_rows(self):
        for content in [b'',b'PUZZLE,WRONG\nHELLO,THING',b'PUZZLE,CATEGORY\n',
            b'PUZZLE,CATEGORY\n"UNFINISHED,THING',
            b'PUZZLE,CATEGORY\n"HELLO"BAD,THING',
            b'PUZZLE,PUZZLE,CATEGORY\nHELLO,HI,THING',
            b'PUZZLE,CATEGORY\nQUESTION,Clue']:
            game=Machine(io.BytesIO(content));game.call(0)
            self.assertTrue(game.failed,content)
            self.assertIn(b'PUZZLES.CSV',game.error_text)

    def test_four_different_rounds_and_file_edits_without_rebuild(self):
        data=database(35);game=Machine(data);game.call(0)
        selected=[game.round(n)[0] for n in range(4)]
        self.assertEqual(len(set(selected)),4)
        data.seek(0);data.truncate();data.write(csv_data([('NEW CONTENT','NEW CATEGORY')]).getvalue())
        game.call(0)
        self.assertEqual(game.count(),1)
        self.assertEqual(' '.join(game.load()[0].split()),'NEW CONTENT')

    def test_real_csv_count_and_all_records_fit(self):
        path=Path(os.environ.get('WOF_CSV',str(ROOT.parent/'PUZZLES.example.csv')))
        game=Machine(io.BytesIO(path.read_bytes()));game.call(0)
        self.assertFalse(game.failed)
        expected=check_puzzles.analyze(path)[0]['playable_puzzles']
        self.assertEqual(game.count(),expected)
        self.assertEqual(len(set(game.round(n)[0] for n in range(4))),min(4,expected))

    def test_last_row_is_reachable_past_16bit_index(self):
        from unicorn import UC_HOOK_MEM_WRITE
        game=Machine(database(100000))
        count_address=game.symbol('puzzle_count')
        def force_last(uc,access,address,size,value,unused):
            if value==100000:
                # Set RNG predecessor so its next value is zero: reservoir
                # must replace slot 0 with record index 99,999.
                seed=(-1013904223*pow(1664525,-1,2**32))%(2**32)
                uc.mem_write(game.symbol('rng'),struct.pack('<I',seed))
        game.uc.hook_add(UC_HOOK_MEM_WRITE,force_last,begin=count_address,end=count_address+3)
        game.call(0)
        self.assertFalse(game.failed)
        board,category=game.round(0)
        self.assertEqual(' '.join(board.split()),'PUZZLE 99999')
        self.assertEqual(category[:12].strip(),'CAT 99999')

    def test_column_limit(self):
        game=Machine(csv_data([['HELLO','THING']+['x']*255],header=['PUZZLE','CATEGORY']+['META']*255))
        game.call(0)
        self.assertTrue(game.failed)

    def test_100000_rows_and_over_capacity(self):
        game=Machine(database(100000));game.call(0)
        self.assertFalse(game.failed);self.assertEqual(game.count(),100000)
        self.assertEqual(len(set(game.round(n)[0] for n in range(4))),4)
        game.data=database(100001);game.call(0)
        self.assertTrue(game.failed)

    def test_punctuation_machine_code(self):
        # Execute actual patched classification block; A-Z must become hidden
        # tiles, all other printable nonspaces must become visible symbols.
        exe=(ARTIFACTS/'MENU.EXE').read_bytes()
        header=int.from_bytes(exe[8:10],'little')*16
        code=exe[header:]
        uc=Uc(UC_ARCH_X86,UC_MODE_16)
        uc.mem_map(0,0x10000)
        uc.mem_write(0,code[:0x10000])
        arrived=[]
        def stop(uc,address,size,unused):
            if address in (0x11a4,0x1219):
                arrived.append(address)
                uc.emu_stop()
        uc.hook_add(UC_HOOK_CODE,stop)
        for value in range(33,127):
            uc.reg_write(UC_X86_REG_AX,value)
            uc.emu_start(0x119a,0,count=20)
            self.assertEqual(arrived[-1],0x1219 if 65<=value<=90 else 0x11a4)
        solve_arrived=[]
        def stop_solve(uc,address,size,unused):
            if address in (0x7ce,0x84a):
                solve_arrived.append(address)
                uc.emu_stop()
        uc.hook_add(UC_HOOK_CODE,stop_solve)
        for value in range(32,127):
            uc.reg_write(UC_X86_REG_SI,value)
            uc.emu_start(0x7b9,0,count=20)
            self.assertEqual(solve_arrived[-1],0x7ce if 65<=value<=90 else 0x84a)


if __name__=='__main__':
    unittest.main(verbosity=2,testRunner=unittest.TextTestRunner(stream=sys.stdout,verbosity=2))
