"""Exercise shuffled round starters through original new/champion game branches."""
from pathlib import Path
import argparse
import collections
import concurrent.futures
import shutil
import struct
import subprocess
from run_smoke import SETUP


def probe(exe,folder):
    folder.mkdir(parents=True,exist_ok=True)
    fixtures=[(seed,champ,human) for seed in list(range(512))+[0x574f4653,0xffffffff,0x80000000] for champ in (0,1) for human in range(3)]
    source=folder/'starters-input.bin';output=folder/'starters-output.bin'
    source.write_bytes(b'STRI'+struct.pack('<I',len(fixtures))+b''.join(struct.pack('<3I',*f) for f in fixtures))
    subprocess.run([str(exe),'--starter-probe',str(source),'--state',str(output)],check=True,timeout=20)
    result=output.read_bytes();assert result[:8]==b'STRO'+struct.pack('<I',len(fixtures))
    orders={};counts=collections.Counter()
    for fixture,row in zip(fixtures,struct.iter_unpack('<6I',result[8:])):
        seed,champ,human=fixture;packed,setup,last_human,flag,preserved,fault=row
        order=tuple(packed.to_bytes(4,'little')[:3]);assert sorted(order)==[0,1,2]
        assert setup==1-champ and last_human==human and flag==0 and preserved==1 and fault==0,(fixture,row)
        if seed in orders:assert order==orders[seed],'Champion/human count biased the starter order'
        else:orders[seed]=order;counts[order[0]]+=1
    assert len(set(orders.values()))==6 and all(100<counts[player]<240 for player in range(3)),counts
    assert orders[0][0]==0 and orders[1][0]==2 and orders[5][0]==1
    print(f'PASS: {len(fixtures)} actual new/champion branch cases: all six starter orders, equal eligibility, each player starts once, identities and human/computer roles preserved.',flush=True)


def live(exe,game,folder):
    def job(seed,expected):
        out=folder/f'opening-{expected}';out.mkdir(parents=True,exist_ok=True)
        for name in ['girl.dat','wheels.dat','values.dat','champs.dat','clist.dat']:shutil.copy2(game/name,out/name)
        data=b'PUZZLE,CATEGORY\nOPENING PLAYER TEST,PHRASE\n';(out/'PUZZLES.CSV').write_bytes(data)
        script=out/'input.txt';script.write_text(''.join(f'{500+n*500} {key}\n' for n,key in enumerate(SETUP+[0x3920])))
        state=out/'state.txt';memory=out/'memory.bin'
        subprocess.run([str(exe),'--headless','--no-history','--scenario','starter','--starter-seed',str(seed),'--game',str(out),'--timeout','90000','--script',str(script),'--state',str(state),'--memory',str(memory)],check=True,timeout=100)
        result=dict(line.split('=',1) for line in state.read_text().splitlines());snapshot=memory.read_bytes()
        assert result['fault']=='0' and result['player']==str(expected) and result['round']=='0',result
        assert sorted(map(int,result['starters'].split(',')))==[0,1,2]
        assert struct.unpack_from('<H',snapshot,0x2ef30+0x4804)[0]==0,'Human/computer roles changed'
        assert (out/'PUZZLES.CSV').read_bytes()==data
        print(f'PASS: actual game opening selects contestant {expected+1}, starter order {result["starters"]}.',flush=True)
    with concurrent.futures.ThreadPoolExecutor(max_workers=3) as pool:list(pool.map(lambda pair:job(*pair),[(0,0),(1,2),(5,1)]))

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--exe',type=Path,required=True);p.add_argument('--output',type=Path,required=True);p.add_argument('--game',type=Path);a=p.parse_args();probe(a.exe.resolve(),a.output.resolve())
    if a.game:live(a.exe.resolve(),a.game.resolve(),a.output.resolve())
