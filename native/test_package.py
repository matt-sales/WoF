"""Validate and launch the exact player download after extracting its ZIP."""
from pathlib import Path
import argparse
import hashlib
import json
import struct
import subprocess
from run_smoke import SETUP


def run(game, output):
    output.mkdir(parents=True, exist_ok=True)
    manifest=json.loads((game/'MANIFEST.json').read_text(encoding='utf-8-sig'))
    expected={'wof.exe','PUZZLES.CSV','girl.dat','wheels.dat','values.dat','champs.dat','clist.dat',
              'Play.bat','INSTALL.txt','CSV Instructions.txt','CREDITS.txt','VERSION'}
    assert {p.name for p in game.iterdir()}==expected|{'MANIFEST.json'}, 'Unexpected download contents'
    assert {f['name'] for f in manifest['files']}==expected
    for file in manifest['files']:
        data=(game/file['name']).read_bytes()
        assert len(data)==file['bytes'] and hashlib.sha256(data).hexdigest()==file['sha256']
    assert (game/'clist.dat').read_bytes()==bytes(162), 'Download contains personal champion records'
    original_csv=(game/'PUZZLES.CSV').read_bytes()
    script=output/'input.txt'
    script.write_text(''.join(f'{500+n*500} {key}\n' for n,key in enumerate(SETUP+[0x3920])))
    state=output/'state.txt';memory=output/'memory.bin'
    # Omit --game: startup must discover only files beside the extracted executable.
    # Run from another working directory to verify portable path discovery too.
    subprocess.run([str(game/'wof.exe'),'--hidden-window','--no-history','--scenario','starter',
                    '--name-order-seed','1','--timeout','90000','--script',str(script),
                    '--state',str(state),'--memory',str(memory)],cwd=output,check=True,timeout=100)
    result=dict(line.split('=',1) for line in state.read_text().splitlines())
    assert result['fault']=='0' and result['round']=='0' and result['player']=='1', result
    assert result['name_rows']=='2,0,1', result
    assert int(result['paint_frames'])>0 and int(result['present_frames'])>0
    snapshot=memory.read_bytes()
    assert struct.unpack_from('<H',snapshot,0x2ef30+0x6954)[0]==0, 'Fresh champion list did not load'
    assert (game/'PUZZLES.CSV').read_bytes()==original_csv
    print('PASS: exact extracted package, all manifest hashes, fresh champions, full CSV, native Windows startup, top-row first player and shuffled name rows.',flush=True)
    (output/'PACKAGE_REPORT.json').write_text(json.dumps({'passed':True,'version':manifest['version'],
        'files':len(expected)+1,'player':result['player'],'name_rows':result['name_rows']},indent=2)+'\n')

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--game',type=Path,required=True);p.add_argument('--output',type=Path,required=True)
    a=p.parse_args();run(a.game.resolve(),a.output.resolve())
