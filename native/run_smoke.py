"""Exercise the native Windows host with copied assets, deterministic fixtures and input."""
from pathlib import Path
import argparse
import concurrent.futures
import shutil
import struct
import subprocess
import sys
import zlib
import re
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'upgrade'))
import check_puzzles
import run_strength_smoke

SETUP=[0x3920,0x3b00,0x3d00,0x1454,0x1245,0x1f53,0x1454,0x1c0d]
DS=0x2ef30
DELAYS=(3,3,3,3,3,3,3,3,3,3,3,3,3,4,4,4,4,4,4,4,4,4,4,5,5,5,5,5,5,5,5,6,6,6,6,6,6,6,7,7,7,7,7,7,8,8,8,8,8,9,9,9,9,9,10,10,10,10,11,11,11,11,12,12,12,12,13,13,13,14,14,14)

def write_rgb_png(path,data,width,height):
    def chunk(tag,payload):
        return struct.pack('>I',len(payload))+tag+payload+struct.pack('>I',zlib.crc32(tag+payload)&0xffffffff)
    pixels=[value[0]&0xffffff for value in struct.iter_unpack('<I',data)]
    assert len(pixels)==width*height
    rows=bytearray()
    for y in range(height):
        rows.append(0)
        for color in pixels[y*width:(y+1)*width]:rows.extend(color.to_bytes(3,'big'))
    path.write_bytes(b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('>2I5B',width,height,8,2,0,0,0))+chunk(b'IDAT',zlib.compress(rows))+chunk(b'IEND',b''))
    return set(pixels)

def verify_video(folder,state,memory,window):
    assert state['palette']=='16','Game did not request bright green/red/yellow palette'
    data=(folder/'state.txt.rgb.bin').read_bytes()
    assert len(data)==640*400*4
    palette=(0,0x55ff55,0xff5555,0xffff55)
    for y in range(200):
        for x in range(320):
            byte=memory[0xb8000+(y&1)*8192+(y//2)*80+x//4]
            expected=struct.pack('<I',palette[(byte>>(6-(x&3)*2))&3])*2
            offset=y*2*640*4+x*2*4
            if int(state.get('bonus_phase','0')) and 104<=y<112 and x>=1 and x<209:
                continue
            if state.get('decade') and y<12 and 628-len(state['decade'])*16<=x*2<636:
                continue
            assert data[offset:offset+8]==data[offset+640*4:offset+640*4+8]==expected
    assert write_rgb_png(folder/'WINDOWS-FRAME.png',data,640,400)==set(palette)
    if window:
        assert int(state['present_frames'])>100
        assert state['present_frames']==state['paint_frames'],'A paint did not present a completed back buffer'
        image=(folder/'state.txt.window-rgb.bin').read_bytes();width,height=struct.unpack_from('<2I',image)
        assert width>0 and height>0
        colors=write_rgb_png(folder/'WINDOWS-SURFACE.png',image[8:],width,height)
        assert colors==set(palette),'Actual GDI output has missing or incorrect colors'

def verify_decade(folder,state,memory):
    year=struct.unpack_from('<H',memory,DS+0x7cb4)[0]
    expected=(f"{year//10*10%100:02}'s" if 1900<=year<2000 else f"{year//10*10}'s") if year else ''
    assert state['decade']==expected,(year,state['decade'],expected)
    if not expected:return # Full source-pixel comparison already verifies no overlay.
    font_source=(Path(__file__).parent/'font8x8_basic.h').read_text()
    fonts=[[int(value,16) for value in re.findall(r'0x[0-9a-fA-F]{2}',row)] for row in re.findall(r'\{([^{}]+)\}',font_source)]
    fonts=[row for row in fonts if len(row)==8];assert len(fonts)==128
    data=(folder/'state.txt.rgb.bin').read_bytes();left=632-len(expected)*16
    for y in range(24):
        for x in range(left-4,636):
            actual=struct.unpack_from('<I',data,(y*640+x)*4)[0];color=0
            if left<=x<632 and 4<=y<20:
                ch=ord(expected[(x-left)//16]);col=((x-left)%16)//2;row=(y-4)//2
                if fonts[ch][row]&(1<<col):color=0xffff55
            assert actual==color,('decade pixels',expected,x,y,hex(actual),hex(color))


def verify_bonus_ui(folder):
    font_source=(Path(__file__).parent/'font8x8_basic.h').read_text()
    fonts=[]
    for row in re.findall(r'\{([^{}]+)\}',font_source):
        values=re.findall(r'0x[0-9a-fA-F]{2}',row)
        if len(values)==8:fonts.append([int(value,16) for value in values])
    assert len(fonts)==128
    trace=list(struct.iter_unpack('8B',(folder/'state.txt.bonus-ui-trace.bin').read_bytes()))
    assert trace and any(row[0]==1 and row[1]==0 for row in trace)
    free=[row for row in trace if row[0]==5]
    assert trace[0][0]==5 and len(free)>=2,'Missing free-reveal UI frames'
    assert all(row[1:3]==(0,0) for row in free)
    flags=[(folder/f'state.txt.bonus-ui-{row[7]:02}.flags.bin').read_bytes() for row in free]
    board=check_puzzles.board_for('RSTLNE CDM A B').encode()
    turned=[sum(flag==ord('S') for ch,flag in zip(board,image) if ch in b'RSTLNE') for image in flags]
    assert turned[0]==0 and 0<turned[1]<6,'Free UI not captured before/during tile turning'
    assert struct.unpack('<2I',(folder/'state.txt.bonus-free-clock.bin').read_bytes())==(0,0),'Selection timer started during free reveal'
    consonant_counts=[row[1] for row in trace if row[0]==1]
    assert any(a>b for a,b in zip(consonant_counts,consonant_counts[1:])),'Backspace did not remove a consonant'
    vowel_counts=[row[2] for row in trace if row[0]==2]
    assert any(a>b for a,b in zip(vowel_counts,vowel_counts[1:])),'Backspace did not remove the vowel'
    def glyph(data,ch,x,y,color,scale=3):
        for row in range(8):
            for col in range(8):
                expected=color if fonts[ch][row]&(1<<col) else 0
                for dy in range(scale):
                    for dx in range(scale):
                        actual=struct.unpack_from('<I',data,((y+row*scale+dy)*640+x+col*scale+dx)*4)[0]
                        assert actual==expected,(chr(ch),x,y,row,col,hex(actual),hex(expected))
    for phase,seconds in [(1,'30'),(2,'10')]:
        first=next(row for row in trace if row[0]==phase)
        data=(folder/f'state.txt.bonus-ui-{first[7]:02}.bin').read_bytes()
        for n,ch in enumerate(seconds):glyph(data,ord(ch),580+n*16,248,0xffff55,2)
    for phase,count,valid,c,d,m,vowel,index in trace:
        data=(folder/f'state.txt.bonus-ui-{index:02}.bin').read_bytes()
        for n,ch in enumerate(b'RSTLNE'):glyph(data,ch,36+n*44,282,0xffff55)
        if phase==5:
            prompt='REVEALING GIVEN LETTERS'
            for n,ch in enumerate(prompt):glyph(data,ord(ch),(640-len(prompt)*16)//2+n*16,360,0xffff55,2)
            for y in range(248,264):
                for x in range(580,612):assert struct.unpack_from('<I',data,(y*640+x)*4)[0]==0,'Premature selection countdown'
        chosen=[c,d,m]
        for n in range(4):
            accepted=n<count if n<3 else valid
            ch=chosen[n] if n<3 else vowel
            glyph(data,ch if accepted else ord('_'),356+n*48 if n<3 else 560,282,0x55ff55 if accepted else 0xff5555)
        used=set(b'RSTLNE')|set(chosen[:count])|({vowel} if valid else set())
        for letter in range(65,91):
            cell=[]
            for y in range(208,224):
                for x in range(2+(letter-65)*16,18+(letter-65)*16):
                    cell.append(struct.unpack_from('<I',data,(y*640+x)*4)[0])
            assert (not any(cell))==(letter in used),(index,chr(letter),'alphabet availability')
    first=next(row for row in trace if row[0]==1 and row[1]==0)
    chosen=next(row for row in reversed(trace) if row[0]==2 and row[1]==3 and row[2]==1)
    for name,row in [('BONUS-FREE-START',free[0]),('BONUS-FREE-TURN',free[1]),('BONUS-GIVEN',first),('BONUS-CHOSEN',chosen)]:
        data=(folder/f'state.txt.bonus-ui-{row[7]:02}.bin').read_bytes()
        write_rgb_png(folder/(name+'.png'),data,640,400)
    print(f'PASS: {len(trace)} live bonus UI states: free reveal panels before/during letter turns, given/chosen large letters, alphabet gaps, 30/10s countdowns, rejection and Backspace.',flush=True)

def execute(exe,game,folder,scenario,csv_data,extra=(),window=False,original_meter=False):
    folder.mkdir(parents=True,exist_ok=True)
    for name in ['girl.dat','wheels.dat','values.dat','champs.dat','clist.dat']:shutil.copy2(game/name,folder/name)
    csv_path=folder/'PUZZLES.CSV';csv_path.write_bytes(csv_data)
    script=folder/'input.txt';script.write_text(''.join(f'{500+n*500} {key}\n' for n,key in enumerate(SETUP+list(extra))))
    result_path=folder/'state.txt'
    for path in folder.glob('state.txt.*'):path.unlink()
    command=[str(exe),'--hidden-window' if window else '--headless','--no-history','--scenario',scenario,'--game',str(folder),'--timeout','90000','--name-order-seed','0','--script',str(script),'--state',str(result_path),'--memory',str(folder/'memory.bin'),'--capture',str(folder/'SNAP2.BIN')]
    if original_meter:command.append('--original-meter-clock')
    subprocess.run(command,check=True,timeout=100)
    state=dict(line.split('=',1) for line in result_path.read_text().splitlines())
    assert state['fault']=='0' and state['mode']=='4',state
    assert csv_path.read_bytes()==csv_data,'Game modified CSV'
    assert not (folder/'ANSWERS.DAT').exists(),'Compiled database must not be used'
    memory=(folder/'memory.bin').read_bytes()
    assert struct.unpack_from('<72H',memory,DS+0x9c44)==DELAYS,'Native legacy math changed the wheel timing curve'
    verify_video(folder,state,memory,window)
    verify_decade(folder,state,memory)
    return state,memory

def run(exe,game,folder):
    game_csv=(game/'PUZZLES.CSV').read_bytes()
    capacity=b'PUZZLE,CATEGORY\n'+b''.join(f'TEST PUZZLE {n},AN ENTIRELY NEW CATEGORY\n'.encode() for n in range(100000))
    jobs={
      'installed':('round',game_csv,[],False),
      'capacity':('round',capacity,[],False),
      'strength':('strength',b'PUZZLE,CATEGORY,DATE,ROUND\nSTRENGTH METER TEST,PHRASE,9/26/1995,R1\nBONUS ONLY PUZZLE,THING,2005,BR\n',[0x3920,0x3b00,0x3b00],True),
      'bonus':('bonus',b'PUZZLE,CATEGORY,DATE,TYPE\nREGULAR ONLY PUZZLE,THING,1995,R1\nRSTLNE CDM A B,BONUS TEST,2005-01-01,BR\n',[0x3920,0x1c0d,0x1352,0x1f53,0x1245,0x2e43,0x2e43,0x2044,0x0e08,0x2044,0x324d,0x1c0d,0x1245,0x1e41,0x0e08,0x1245,0x1e41,0x1c0d],True),
    }
    jobs['strength-original']=jobs['strength'][:3]+(False,)
    strength_cycles={}
    for label,date in [('eighties','10/1/84*'),('tens','6/15/2019'),('invalid-date','not a date')]:
        jobs[label]=('round',f'PUZZLE,CATEGORY,DATE\nDATE LABEL TEST,PHRASE,{date}\n'.encode(),[],False)
    def job(name):
        scenario,data,keys,window=jobs[name];out=folder/name;state,memory=execute(exe,game,out,scenario,data,keys,window,original_meter=name=='strength-original')
        if name in ['installed','capacity','eighties','tens','invalid-date']:
            report,rows,_=check_puzzles.analyze(out/'PUZZLES.CSV')
            assert state['board'] in {r['board'] for r in rows},'Loaded board is not from the CSV'
            assert len(state['category'])<=12
            if name in ['eighties','tens','invalid-date']:assert state['decade']=={'eighties':"80's",'tens':"2010's",'invalid-date':''}[name]
            if name=='capacity':assert state['category']=='AN ENTIRE...'
        elif name=='bonus':
            board=check_puzzles.board_for('RSTLNE CDM A B').encode();assert memory[DS+0x7b7a:DS+0x7b7a+52]==board
            free=(out/'state.txt.bonus-free.bin').read_bytes();assert len(free)==80
            for n,ch in enumerate(board):
                if 65<=ch<=90:
                    assert free[n]==(ord('S') if chr(ch) in 'RSTLNE' else 32)
                    assert memory[DS+0x7bba+n]==(ord('S') if chr(ch) in 'RSTLNECDMA' else 32)
            assert struct.unpack_from('<H',free,78)[0]==5
            assert struct.unpack_from('<H',memory,DS+0x9cd4)[0]==1
            assert memory[DS+0x7b72:DS+0x7b75]==b'CDM' and memory[DS+0x9c42]==ord('A')
            for ch in 'RSTLNECDMA':assert memory[DS+0x7baf+ord(ch)]==0
            assert int(state['keys'])==26
            assert state['decade']=="2000's"
            assert state['bonus_phase']=='4','Bonus panels did not clear for timed solving'
            assert state['choice_timeouts']=='0' and state['auto_consonants']==state['auto_vowels']=='0',state
            assert 0<int(state['consonant_ms'])<30000 and 0<int(state['vowel_ms'])<10000,state
            verify_bonus_ui(out)
        else:
            assert state['decade']=="90's"
            assert ' '.join(state['board'].split())=='STRENGTH METER TEST'
            (out/'SNAP1.BIN').write_bytes((out/'state.txt.meter.bin').read_bytes());run_strength_smoke.verify_cover(out)
            trace=list((out/'state.txt.trace.bin').read_bytes());assert len(trace)>46 and min(trace)==1 and max(trace)==24,trace
            assert trace.index(24)<trace.index(1,1),trace
            times=list(struct.unpack('<'+'I'*len(trace),(out/'state.txt.meter-times.bin').read_bytes()))
            bottom=trace.index(1,1);first=trace.index(2);second=trace.index(2,bottom)
            cycle_ms=times[second]-times[first]
            original=name=='strength-original'
            assert (650<=cycle_ms<=800) if original else (300<=cycle_ms<=430),('Unexpected actual-clock cycle',name,cycle_ms)
            assert struct.unpack('<I',(out/'state.txt.meter-pit.bin').read_bytes())[0]==0x48d3
            strength_cycles[name]=cycle_ms
            assert all(abs(a-b)==1 for a,b in zip(trace,trace[1:])),trace
            print(f'PASS: {name}: all 24 levels, both endpoints, cycle {cycle_ms}ms with game PIT divisor 48D3h.',flush=True)
            start_frame,start_slot,end_frame,end_slot,level,phase=struct.unpack('<6H',(out/'state.txt.spin.bin').read_bytes())
            phase=phase if phase<32768 else phase-65536
            assert 1<=level<=24 and phase==(24-level)*62//23-14
            expected_frame,expected_slot=start_frame,start_slot
            for _ in range(72-phase):
                expected_frame=(expected_frame-1)%48
                if expected_frame%2:expected_slot=(expected_slot-1)%24
            assert (end_frame,end_slot)==(expected_frame,expected_slot)
            if window:assert int(state['paint_frames'])>0,'Windows GDI was not exercised'
        print(f'PASS: native {name} scenario; {state["steps"]} instructions; paint frames {state["paint_frames"]}; audio opened {state["audio"]}',flush=True)
    with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:list(pool.map(job,jobs))
    ratio=strength_cycles['strength-original']/strength_cycles['strength']
    assert 1.85<=ratio<=2.15,('Selector must be twice the actual original rate',strength_cycles)
    print(f'PASS: selector is {ratio:.2f}x the measured original speed ({strength_cycles}).',flush=True)
    print('PASS: native CSV round, 100,000-puzzle round, bonus, strength and Windows GDI scenarios.')

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--exe',type=Path,required=True);p.add_argument('--game',type=Path,required=True);p.add_argument('--output',type=Path,required=True);a=p.parse_args();run(a.exe.resolve(),a.game.resolve(),a.output.resolve())
