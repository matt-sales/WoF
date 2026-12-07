"""Test persistent Windows history using the actual native selection transaction."""
from pathlib import Path
import argparse
import concurrent.futures
import csv
import io
import struct
import shutil
import subprocess
import time

MAGIC=b'WOFHST1\n'

def rows_text(rows,header=('PUZZLE','CATEGORY')):
    stream=io.StringIO(newline='');writer=csv.writer(stream);writer.writerow(header);writer.writerows(rows)
    return stream.getvalue().encode()

def entries(path):
    data=path.read_bytes();assert data[:8]==MAGIC and (len(data)-8)%64==0
    return [data[n:n+64].split(b'\0')[0].decode('ascii') if data[n]!=255 else '<NEW CYCLE>' for n in range(8,len(data),64)]

def run(exe,folder,game=None):
    folder.mkdir(parents=True,exist_ok=True)
    history=folder/'shared.hst';source=folder/'puzzles.csv'
    if history.exists():history.unlink()
    def claim(index,expected=0,new_cycle=False,source_path=None,history_path=None):
        output=folder/f'result-{index}.bin'
        command=[str(exe),'--history-probe',str(source_path or source),'--history',str(history_path or history),'--state',str(output)]
        if expected==2:command.append('--stop-on-exhaustion')
        if new_cycle:command.append('--new-cycle')
        result=subprocess.run(command,timeout=20)
        assert result.returncode==expected,(index,result.returncode,expected)
        return output.read_bytes()
    original=rows_text([(' A   QUIET cabin ','Place'),('A SECOND PUZZLE','Thing'),('A   QUIET CABIN','Another category')])
    source.write_bytes(original)
    first=claim('one');assert len(entries(history))==1
    assert source.read_bytes()==original
    # Reordering, recasing, redundant whitespace, duplicate rows and category
    # renaming cannot revive the answer already claimed by another process.
    source.write_bytes(rows_text([('a second puzzle','New category'),('a quiet cabin','Renamed')]))
    second=claim('two');assert first[4:56]!=second[4:56]
    before=history.read_bytes();claim('exhausted',2);assert history.read_bytes()==before
    assert set(entries(history))=={'A QUIET CABIN','A SECOND PUZZLE'}
    claim('cycle',new_cycle=True);assert entries(history)[2]=='<NEW CYCLE>' and len(entries(history))==4
    claim('cycle-two');claim('cycle-end',2)
    print('PASS: persistence, answer identity, duplicates, exhaustion and preserved cycles.',flush=True)
    # Date metadata must follow the actual claimed row, without becoming part
    # of answer identity or reviving an answer when its date changes.
    dated=folder/'dated.csv';dated_history=folder/'dated.hst'
    if dated_history.exists():dated_history.unlink()
    dated.write_bytes(rows_text([('FIRST DATED ANSWER','THING','9/26/1984'),('SECOND DATED ANSWER','THING','2015-01-01')],('PUZZLE','CATEGORY','DATE')))
    first_dated=claim('dated-one',source_path=dated,history_path=dated_history)
    first_answer=b' '.join(first_dated[4:56].split()).decode()
    assert struct.unpack_from('<H',first_dated,84)[0]=={'FIRST DATED ANSWER':1984,'SECOND DATED ANSWER':2015}[first_answer]
    dated.write_bytes(rows_text([('FIRST DATED ANSWER','RENAMED','2024'),('SECOND DATED ANSWER','THING','2015-01-01')],('PUZZLE','CATEGORY','DATE')))
    second_dated=claim('dated-two',source_path=dated,history_path=dated_history)
    second_answer=b' '.join(second_dated[4:56].split()).decode()
    assert struct.unpack_from('<H',second_dated,84)[0]=={'FIRST DATED ANSWER':2024,'SECOND DATED ANSWER':2015}[second_answer]
    claim('dated-exhausted',2,source_path=dated,history_path=dated_history)
    assert set(entries(dated_history))=={'FIRST DATED ANSWER','SECOND DATED ANSWER'}
    print('PASS: claimed dates stay with their answers; changing dates does not revive seen answers.',flush=True)
    # Independent processes (representing any player/installation) serialize the
    # entire selection-and-claim operation and cannot choose the same answer.
    history.unlink();source.write_bytes(rows_text([(f'CONCURRENT {n}','THING') for n in range(24)]))
    with concurrent.futures.ThreadPoolExecutor(max_workers=12) as pool:results=list(pool.map(claim,range(24)))
    seen=entries(history);assert len(seen)==len(set(seen))==24
    assert len({result[4:56] for result in results})==24
    claim('concurrent-end',2)
    print('PASS: 24 simultaneous process claims are unique.',flush=True)
    # Reject malformed history without overwriting it or falling back to repeats.
    bad=folder/'bad.hst'
    for n,data in enumerate([b'not history',MAGIC+b'A',MAGIC+b'A'*64,MAGIC+b'\xffX'+bytes(62)]):
        bad.write_bytes(data);claim(f'bad-{n}',1,history_path=bad);assert bad.read_bytes()==data
    # Validate the entire CSV before any selection is committed.
    preserved=history.read_bytes()
    source.write_bytes(b'WRONG,HEADER\nA PUZZLE,THING\n');claim('bad-csv',1);assert history.read_bytes()==preserved
    missing=folder/'missing'/'history.hst';claim('missing-folder',1,history_path=missing)
    print('PASS: malformed history/CSV and inaccessible paths fail without discarding history.',flush=True)
    # Full-capacity history load, exact filtering, newly appended answers and
    # per-row capacity validation even when every earlier row has been seen.
    answers=[f'CAPACITY {n}' for n in range(100000)]
    source.write_bytes(rows_text([(answer,'THING') for answer in answers]))
    history.write_bytes(MAGIC+b''.join(answer.encode().ljust(64,b'\0') for answer in answers))
    begun=time.monotonic();claim('capacity-exhausted',2);elapsed=time.monotonic()-begun
    source.write_bytes(rows_text([(answer,'THING') for answer in answers[:-1]]+[('BRAND NEW ANSWER','NEW CATEGORY')]))
    claim('capacity-new');assert entries(history)[-1]=='BRAND NEW ANSWER'
    preserved=history.read_bytes();source.write_bytes(rows_text([(answer,'THING') for answer in answers]+[('ONE EXTRA ANSWER','THING')]))
    claim('over-capacity',1);assert history.read_bytes()==preserved
    print(f'PASS: 100,000-answer history, newly added answers and over-capacity validation ({elapsed:.2f}s full filtering).',flush=True)
    if game:
        # Exercise the original round-loading path, not only the transaction probe.
        actual=folder/'actual-game';actual.mkdir(exist_ok=True)
        for name in ['girl.dat','wheels.dat','values.dat','champs.dat','clist.dat']:
            shutil.copy2(game/name,actual/name)
        puzzle_data=rows_text([(f'ACTUAL ROUND {n}','THING') for n in range(12)])
        (actual/'PUZZLES.CSV').write_bytes(puzzle_data)
        setup=[0x3920,0x3b00,0x3d00,0x1454,0x1245,0x1f53,0x1454,0x1c0d]
        script=actual/'input.txt';script.write_text(''.join(f'{500+n*500} {key}\n' for n,key in enumerate(setup)))
        shared=actual/'history.hst'
        if shared.exists():shared.unlink()
        for index in range(2):
            state=actual/f'state-{index}.txt'
            subprocess.run([str(exe),'--headless','--game',str(actual),'--history',str(shared),
                '--scenario','round','--timeout','90000','--name-order-seed','0','--script',str(script),'--state',str(state)],check=True,timeout=100)
            data=dict(line.split('=',1) for line in state.read_text().splitlines())
            assert data['fault']=='0'
            claimed=entries(shared);assert len(claimed)==index+1,'Future rounds were marked seen'
            assert ' '.join(data['board'].split())==claimed[-1],(data,claimed)
            assert (actual/'PUZZLES.CSV').read_bytes()==puzzle_data
        assert len(set(entries(shared)))==2
        print('PASS: two actual game launches claim only their current round, without repeats or CSV writes.',flush=True)
    print('PASS: native shared history transactions.')

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--exe',type=Path,required=True);p.add_argument('--output',type=Path,required=True);p.add_argument('--game',type=Path);a=p.parse_args();run(a.exe.resolve(),a.output.resolve(),a.game.resolve() if a.game else None)
