"""Check round-specific puzzle pools, reserved bonus answers and automatic cycles."""
from pathlib import Path
import argparse
import concurrent.futures
import csv
import io
import shutil
import struct
import subprocess
from test_history import entries,MAGIC
from run_smoke import SETUP


def data(rows,kind='ROUND'):
    stream=io.StringIO(newline='');writer=csv.writer(stream)
    writer.writerow(['PUZZLE','CATEGORY',kind,'DATE']);writer.writerows(rows)
    return stream.getvalue().encode()


def run(exe,folder,game=None):
    folder.mkdir(parents=True,exist_ok=True)
    source=folder/'puzzles.csv';history=folder/'shared.hst';serial=0
    def reset(rows,kind='ROUND',seen=()):
        source.write_bytes(data(rows,kind));history.write_bytes(MAGIC+b''.join(answer.encode().ljust(64,b'\0') for answer in seen))
    def claim(kind,expected=0):
        nonlocal serial
        serial+=1;output=folder/f'claim-{serial}.bin'
        code=subprocess.run([str(exe),'--history-probe',str(source),'--history',str(history),'--round-kind',kind,'--state',str(output)],timeout=20).returncode
        assert code==expected,(kind,code,expected)
        content=output.read_bytes()
        return ' '.join(content[4:56].decode().split()),content
    # Regular exhaustion does not consume reserved BR answers or reset them.
    reset([('REGULAR ANSWER','THING','R1','1995'),('BONUS ANSWER','THING','BR','2005')])
    assert claim('regular')[0]=='REGULAR ANSWER'
    assert claim('regular')[0]=='REGULAR ANSWER'
    assert entries(history)==['REGULAR ANSWER','REGULAR ANSWER']
    answer,record=claim('bonus');assert answer=='BONUS ANSWER' and record[86]==1 and struct.unpack_from('<H',record,84)[0]==2005
    prior=history.read_bytes();assert claim('regular')[0]=='REGULAR ANSWER'
    assert history.read_bytes().startswith(prior) and entries(history)[3]=='<NEW CYCLE>'
    assert claim('bonus')[0]=='BONUS ANSWER'
    print('PASS: regular repeats preserve reserved BR answers; full exhaustion automatically starts a retained new cycle.',flush=True)
    # Seen BR is skipped; after all BR is seen, only unseen regular is used.
    rows=[('REGULAR ONE','THING','R1','1984'),('BONUS ONE','THING','BR','2001'),('REGULAR TWO','THING','','2015'),('BONUS TWO','THING','BR','2002')]
    reset(rows,seen=('BONUS ONE','REGULAR ONE'))
    assert claim('bonus')[0]=='BONUS TWO'
    assert claim('bonus')[0]=='REGULAR TWO'
    assert claim('bonus')[0] in {'BONUS ONE','BONUS TWO'}
    assert entries(history).count('<NEW CYCLE>')==1
    print('PASS: bonus prefers unseen BR, falls back to unseen regular, and prefers BR again after rollover.',flush=True)
    for header in ('ROUND','type'):
        reset([('REGULAR ONLY','THING','R3',''),('BONUS ONLY','THING',' br ','')],header)
        assert claim('bonus')[0]=='BONUS ONLY'
        assert claim('regular')[0]=='REGULAR ONLY'
    reset([('REGULAR ONE','THING','R1',''),('REGULAR TWO','THING','TB','')])
    assert {claim('bonus')[0],claim('bonus')[0]}=={'REGULAR ONE','REGULAR TWO'}
    assert claim('bonus')[0] in {'REGULAR ONE','REGULAR TWO'}
    assert entries(history).count('<NEW CYCLE>')==1
    # No type header is the historical all-regular contract, also for bonus fallback.
    source.write_bytes(b'PUZZLE,CATEGORY\nUNTYPED PUZZLE,THING\n');history.write_bytes(MAGIC)
    assert claim('bonus')[0]=='UNTYPED PUZZLE'
    assert claim('bonus')[0]=='UNTYPED PUZZLE'
    assert entries(history)==['UNTYPED PUZZLE','<NEW CYCLE>','UNTYPED PUZZLE']
    reset([('BONUS ONLY','THING','BR','')]);preserved=history.read_bytes()
    claim('regular',1);assert history.read_bytes()==preserved
    assert claim('bonus')[0]=='BONUS ONLY'
    print('PASS: ROUND/TYPE normalization, no-BR fallback, untyped compatibility and a safe error for all-BR regular pools.',flush=True)
    # Exclusive transactions must honor pool separation across independent processes.
    regular={f'REGULAR {n}' for n in range(16)};bonus={f'BONUS {n}' for n in range(16)}
    reset([(answer,'THING','R1','') for answer in sorted(regular)]+[(answer,'THING','BR','') for answer in sorted(bonus)])
    # Allocate each output path outside worker threads so files cannot collide.
    def parallel(kind,count):
        def job(index):
            output=folder/f'parallel-{kind}-{index}.bin'
            subprocess.run([str(exe),'--history-probe',str(source),'--history',str(history),'--round-kind',kind,'--state',str(output)],check=True,timeout=20)
            return ' '.join(output.read_bytes()[4:56].decode().split())
        with concurrent.futures.ThreadPoolExecutor(max_workers=8) as pool:return list(pool.map(job,range(count)))
    chosen=parallel('regular',16);assert len(set(chosen))==16 and set(chosen)==regular
    chosen=parallel('bonus',16);assert len(set(chosen))==16 and set(chosen)==bonus
    assert len(entries(history))==32 and '<NEW CYCLE>' not in entries(history)
    reset([(f'CYCLE {n}','THING','R1','') for n in range(8)])
    parallel('regular',16);seen=entries(history);assert seen[8]=='<NEW CYCLE>' and len(seen)==17
    assert len(set(seen[:8]))==len(set(seen[9:]))==8
    print('PASS: 32 concurrent claims preserve pool separation; concurrent rollover produces complete nonrepeating cycles.',flush=True)
    # Repeated regular selection samples the whole pool instead of always taking
    # the first of four reservoir entries when the pool has fewer than four rows.
    reset([('SMALL POOL ONE','THING','R1',''),('SMALL POOL TWO','THING','R1',''),('RESERVED BONUS','THING','BR','')],seen=('SMALL POOL ONE','SMALL POOL TWO'))
    selected={claim('regular')[0] for _ in range(32)};assert selected=={'SMALL POOL ONE','SMALL POOL TWO'}
    assert '<NEW CYCLE>' not in entries(history) and 'RESERVED BONUS' not in entries(history)
    print('PASS: repeated small regular pools are randomized without consuming BR or clearing history.',flush=True)
    if game:
        actual=folder/'actual-game';actual.mkdir(exist_ok=True)
        for name in ['girl.dat','wheels.dat','values.dat','champs.dat','clist.dat']:shutil.copy2(game/name,actual/name)
        original=data([('REGULAR ROUND','THING','R1','1995'),('RSTLNE CDM A B','BONUS TEST','BR','2005')])
        (actual/'PUZZLES.CSV').write_bytes(original)
        shared=actual/'history.hst'
        if shared.exists():shared.unlink()
        script=actual/'input.txt';keys=SETUP+[0x3920,0x1c0d,0x2e43,0x2044,0x324d,0x1c0d,0x1e41,0x1c0d]
        script.write_text(''.join(f'{500+n*500} {key}\n' for n,key in enumerate(keys)))
        state=actual/'state.txt'
        subprocess.run([str(exe),'--headless','--game',str(actual),'--history',str(shared),'--scenario','bonus','--timeout','90000','--name-order-seed','0','--script',str(script),'--state',str(state)],check=True,timeout=100)
        result=dict(line.split('=',1) for line in state.read_text().splitlines())
        assert result['fault']=='0' and result['bonus_phase']=='4' and result['decade']=="2000's",result
        assert ' '.join(result['board'].split())=='RSTLNE CDM A B'
        assert entries(shared)==['REGULAR ROUND','RSTLNE CDM A B']
        assert (actual/'PUZZLES.CSV').read_bytes()==original
        print('PASS: actual normal-to-bonus game path claims one regular then one BR, with the correct bonus date and unchanged CSV.',flush=True)

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--exe',type=Path,required=True);p.add_argument('--output',type=Path,required=True);p.add_argument('--game',type=Path);a=p.parse_args();run(a.exe.resolve(),a.output.resolve(),a.game.resolve() if a.game else None)
