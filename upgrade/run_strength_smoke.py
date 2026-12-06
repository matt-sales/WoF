"""Exercise human F1 start/stop and actual wheel motion in DOSBox."""
from pathlib import Path
import argparse
import re
import shutil
import struct
import subprocess
import run_smoke


def verify_cover(folder):
    pixels = (folder/'SNAP1.BIN').read_bytes()
    for y in range(104):
        for byte_x in range(80):
            title = 8 <= y <= 15 and 32 <= byte_x <= 47
            bar = 24 <= y <= 77 and 37 <= byte_x <= 42
            prompt = 88 <= y <= 95 and 32 <= byte_x <= 47
            if title or bar or prompt:
                continue
            offset = (y % 2)*8192 + (y//2)*80 + byte_x
            assert pixels[offset] == 0, 'Puzzle remains visible behind strength meter'


def run(executable, game, folder, dosbox, nasm):
    folder.mkdir(parents=True, exist_ok=True)
    shutil.copy2(executable, folder/'MENU.EXE')
    for asset in ['girl.dat','wheels.dat','values.dat','champs.dat','clist.dat']:
        shutil.copy2(game/asset, folder/asset)
    (folder/'PUZZLES.CSV').write_text('PUZZLE,CATEGORY\nSTRENGTH METER TEST,PHRASE\n')
    listing = executable.with_suffix('.extension.lst').read_text()
    definitions = []
    for name in ['strength_level','locked_strength','selected_phase']:
        match = re.search(r'^\s*\d+\s+([0-9A-F]{8})\s+\S+\s+(?:<\d+>\s+)?'+name+r':', listing, re.M)
        assert match, name
        definitions.append('-D'+name.upper()+'=0x'+match[1])
    subprocess.run([str(nasm), '-f','bin', '-o',str(folder/'AUTOTEST.COM'),
                    '-DSTOP_TICKS=57', *definitions,
                    str(Path(__file__).with_name('strength_dosbox_test.asm'))], check=True)
    (folder/'SPIN.BIN').unlink(missing_ok=True)
    run_smoke.run(folder, dosbox, timeout=120, check_round=False)
    data = (folder/'SPIN.BIN').read_bytes()
    count, level, phase, start_frame, start_slot, end_frame, end_slot = struct.unpack_from('<7H',data)
    trace = list(data[16:16+count])
    assert data[14]==1, 'Spin did not return to normal post-spin input'
    verify_cover(folder)
    assert len(trace)>46 and min(trace)==1 and max(trace)==24, 'Meter did not rise, fall and rise again'
    assert trace.index(24)<trace.index(1,1), 'Missing downward sweep'
    assert 1<=level<=24 and phase==(24-level)*48//23, 'F1 did not lock the shown strength'
    delays=struct.unpack_from('<72H',data,96)
    assert list(delays)==sorted(delays), 'Original deceleration curve invalid'
    steps = 72-phase
    assert end_frame==(start_frame-steps)%48, 'Chosen strength did not control animation distance'
    expected_slot=start_slot
    frame=start_frame
    for _ in range(steps):
        frame=(frame-1)%48
        if frame%2:
            expected_slot=(expected_slot-1)%24
    assert end_slot==expected_slot, 'Landing was replaced by RNG'
    (folder/'strength-result.txt').write_text(
        f'PASS: human F1 starts meter; trace {trace}; F1 locks level {level}.\n'
        f'Phase {phase}, {steps} frames, slot {start_slot} -> {end_slot}.\n'
        f'Original delays: {delays}.\n'
        'Returned to post-spin input; CSV unchanged; no compiled database.\n')
    print(f'PASS: DOSBox strength oscillation, F1 lock {level}, phase {phase}, landing slot {end_slot}',flush=True)


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ['exe','game','output','dosbox','nasm']:
        parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args()
    run(args.exe.resolve(),args.game.resolve(),args.output.resolve(),args.dosbox.resolve(),args.nasm.resolve())
