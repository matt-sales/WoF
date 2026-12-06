"""Test the modern bonus letter flow using actual MENU.EXE in DOSBox.

The test launcher enters the original bonus routine after normal player setup,
using a test-only RAM trampoline to skip the three played rounds. The executable
file is unchanged. Two fresh synthetic puzzles keep this separate from user data.
"""
from pathlib import Path
import argparse
import shutil
import struct
import subprocess
import run_smoke


def run(executable, game_root, folder, dosbox, assembler):
    folder.mkdir(parents=True,exist_ok=True)
    shutil.copy2(executable,folder/'MENU.EXE')
    for asset in ['girl.dat','wheels.dat','values.dat','champs.dat','clist.dat']:
        shutil.copy2(game_root/asset,folder/asset)
    subprocess.run([str(assembler),'-f','bin','-o',str(folder/'AUTOTEST.COM'),
                    str(Path(__file__).with_name('bonus_dosbox_test.asm'))],check=True)
    (folder/'PUZZLES.CSV').write_text('PUZZLE,CATEGORY\nRSTLNE CDM A B,BONUS TEST\n')
    board=(' '*13+'RSTLNE CDM A '+'      B      '+' '*13).encode('ascii')
    run_smoke.run(folder,dosbox,timeout=90,check_round=False)
    state=(folder/'BONUS.BIN').read_bytes()
    assert len(state)==256,'Bonus RAM capture missing or incomplete'
    assert state[:52]==board,'Wrong bonus test puzzle'
    assert int.from_bytes(state[215:217],'little')==5,'Free reveal remaining count wrong'
    assert int.from_bytes(state[217:219],'little')==1,'Additional reveal remaining count wrong'
    assert state[208:212]==b'CDMA','Did not accept exactly CDM plus A'
    assert state[212:214]==b'\x01\x00' and state[214]==1,'Bonus phases not completed'
    for index,value in enumerate(board):
        if 65<=value<=90:
            expected_free=ord('S') if chr(value) in 'RSTLNE' else ord(' ')
            expected_final=ord('S') if chr(value) in 'RSTLNECDMA' else ord(' ')
            assert state[52+index]==expected_free,'Incorrect free reveal'
            assert state[130+index]==expected_final,'Incorrect additional reveal'
    assert state[104:130]==bytes(0 if chr(c) in 'RSTLNE' else c for c in range(65,91)), 'Free-letter availability is wrong'
    assert state[182:208]==bytes(0 if chr(c) in 'RSTLNECDMA' else c for c in range(65,91)), 'Selected letters not marked used'
    (folder/'bonus-result.txt').write_text(
        'PASS: RSTLNE free, CDM plus A accepted, B remains hidden.\n'
        'Free letters and duplicate C rejected; original bonus cleanup completed.\n')
    print('PASS: DOSBox bonus free letters, choices, reveal and availability',flush=True)


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--exe',type=Path,required=True)
    p.add_argument('--game',type=Path,required=True)
    p.add_argument('--output',type=Path,required=True)
    p.add_argument('--dosbox',type=Path,required=True)
    p.add_argument('--nasm',type=Path,required=True)
    a=p.parse_args()
    run(a.exe.resolve(),a.game.resolve(),a.output.resolve(),a.dosbox.resolve(),a.nasm.resolve())
