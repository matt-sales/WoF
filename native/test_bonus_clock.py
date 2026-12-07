"""Check bonus selection deadlines and real-time random completion in the Windows host."""
from pathlib import Path
import argparse
import concurrent.futures
import shutil
import struct
import subprocess

DS=0x2ef30
SETUP=[0x3920,0x3b00,0x3d00,0x1454,0x1245,0x1f53,0x1454,0x1c0d,0x3920,0x1c0d]
ALLOWED=set(b'BCDFGHJKMPQVWXYZ')

def probe(exe,folder):
    folder.mkdir(parents=True,exist_ok=True)
    fixtures=[]
    def add(phase,prefix=b'',vowel=0,valid=False,start=1000,elapsed=0,seed=1987):
        fixtures.append((phase,len(prefix),int(valid),int.from_bytes(prefix.ljust(3,b'\0')+bytes([vowel]),'little'),start,(start+elapsed)&0xffffffff,seed))
    for phase,limit in [(1,30000),(2,10000)]:
        for elapsed in (0,1,999,1000,limit-1001,limit-1000,limit-1,limit,limit+1,limit+5000):
            add(phase,b'C' if phase==1 else b'CDM',elapsed=elapsed)
        add(phase,b'CD' if phase==1 else b'CDM',start=0xfffffff0,elapsed=limit)
    for prefix in (b'',b'C',b'CD',b'CDM'):
        add(1,prefix,elapsed=30000)
        add(1,prefix,elapsed=29999)
    for vowel in b'AIOU':
        add(2,b'CDM',vowel,True,elapsed=10000)
        add(2,b'CDM',vowel,True,elapsed=9999)
    for seed in range(1,1001):add(1,b'',elapsed=30000,seed=seed)
    for seed in range(1,257):add(2,b'CDM',elapsed=10000,seed=seed)
    add(0,b'CDM',elapsed=100000)
    add(5,b'',elapsed=100000)
    source=folder/'clock-input.bin';output=folder/'clock-output.bin'
    source.write_bytes(b'BCCK'+struct.pack('<I',len(fixtures))+b''.join(struct.pack('<7I',*row) for row in fixtures))
    subprocess.run([str(exe),'--bonus-clock-probe',str(source),'--state',str(output)],check=True,timeout=15)
    result=output.read_bytes();assert result[:8]==b'BCOU'+struct.pack('<I',len(fixtures))
    random_sets=set();vowels=set()
    for fixture,out in zip(fixtures,struct.iter_unpack('<10I',result[8:])):
        phase,count,valid,letters,start,now,seed=fixture
        ip,local,actual,ncons,nvowel,mask,seconds,queued,auto_cons,auto_vowel=out
        before=letters.to_bytes(4,'little');chosen=actual.to_bytes(4,'little')
        limit=30000 if phase==1 else 10000;elapsed=(now-start)&0xffffffff
        if phase not in (1,2):
            assert ip==0x1234 and actual==letters and mask==0 and queued==2 and seconds==0
            continue
        if elapsed<limit:
            assert ip==(0x422c if phase==1 else 0x4136)
            assert actual==letters and local==(count if phase==1 else valid)
            assert not mask and queued==2 and seconds==(limit-elapsed+999)//1000
            continue
        assert queued==0 and seconds==0
        if phase==1:
            assert ip==0x4366 and local==4 and ncons==3 and mask==1
            assert chosen[:count]==before[:count],'Accepted consonants were replaced'
            assert len(set(chosen[:3]))==3 and set(chosen[:3])<=ALLOWED
            assert auto_cons==3-count and auto_vowel==0
            random_sets.add(chosen[:3])
        else:
            assert ip==0x41dc and local==2 and nvowel==1 and mask==2
            assert chosen[:3]==before[:3] and chosen[3] in b'AIOU'
            if valid:assert chosen[3]==before[3],'Accepted vowel was replaced'
            assert auto_vowel==1-valid and auto_cons==0
            vowels.add(chosen[3])
    assert len(random_sets)>100 and vowels==set(b'AIOU')
    print(f'PASS: {len(fixtures)} bonus-clock cases: 30/10s boundaries, partial/complete choices, distinct valid random letters, stale input and clock wrap.',flush=True)

def live(exe,game,folder):
    def job(name,prefix):
        out=folder/name;out.mkdir(parents=True,exist_ok=True)
        for asset in ['girl.dat','wheels.dat','values.dat','champs.dat','clist.dat']:shutil.copy2(game/asset,out/asset)
        data=b'PUZZLE,CATEGORY\nRSTLNE CDM A B,DEADLINE TEST\n';(out/'PUZZLES.CSV').write_bytes(data)
        keys=SETUP+[{'C':0x2e43,'D':0x2044}[letter] for letter in prefix]
        script=out/'input.txt';script.write_text(''.join(f'{500+n*500} {key}\n' for n,key in enumerate(keys)))
        state=out/'state.txt'
        command=[str(exe),'--headless','--no-history','--scenario','bonus-timeout','--game',str(out),'--timeout','110000','--name-order-seed','0','--script',str(script),'--state',str(state),'--memory',str(out/'memory.bin')]
        subprocess.run(command,check=True,timeout=120)
        result=dict(line.split('=',1) for line in state.read_text().splitlines())
        assert result['fault']=='0' and result['bonus_phase']=='4',result
        assert result['choice_timeouts']=='3' and result['auto_consonants']==str(3-len(prefix)) and result['auto_vowels']=='1',result
        assert 30000<=int(result['consonant_ms'])<35000,result
        assert 10000<=int(result['vowel_ms'])<15000,result
        memory=(out/'memory.bin').read_bytes();con=memory[DS+0x7b72:DS+0x7b75];vowel=memory[DS+0x9c42]
        assert con.startswith(prefix.encode()) and len(set(con))==3 and set(con)<=ALLOWED
        assert vowel in b'AIOU'
        for ch in b'RSTLNE'+con+bytes([vowel]):assert memory[DS+0x7baf+ch]==0
        assert (out/'PUZZLES.CSV').read_bytes()==data
        print(f'PASS: actual {name} deadline flow: {result["consonant_ms"]}ms consonants, {result["vowel_ms"]}ms vowel; {con.decode()} + {chr(vowel)}.',flush=True)
    with concurrent.futures.ThreadPoolExecutor(max_workers=2) as pool:list(pool.map(lambda item:job(*item),[('no-input',''),('partial-input','CD')]))

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--exe',type=Path,required=True);p.add_argument('--output',type=Path,required=True);p.add_argument('--game',type=Path);a=p.parse_args();probe(a.exe.resolve(),a.output.resolve())
    if a.game:live(a.exe.resolve(),a.game.resolve(),a.output.resolve())
