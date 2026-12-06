"""Run the built executable in DOSBox against 100,000 direct CSV records."""
from pathlib import Path
import argparse
import csv
import shutil
import subprocess
import run_smoke


def run(executable, game, folder, dosbox, nasm):
    folder.mkdir(parents=True, exist_ok=True)
    shutil.copy2(executable, folder/'MENU.EXE')
    for asset in ['girl.dat','wheels.dat','values.dat','champs.dat','clist.dat']:
        shutil.copy2(game/asset, folder/asset)
    subprocess.run([str(nasm), '-f', 'bin', '-o', str(folder/'AUTOTEST.COM'),
                    str(Path(__file__).with_name('dosbox_test.asm'))], check=True)
    with (folder/'PUZZLES.CSV').open('w', newline='', encoding='ascii') as f:
        writer = csv.writer(f)
        writer.writerow(['PUZZLE','CATEGORY'])
        for n in range(100000):
            writer.writerow([f'TEST PUZZLE {n}', 'AN ENTIRELY NEW CATEGORY'])
    run_smoke.run(folder, dosbox)
    state = (folder/'MODES.BIN').read_bytes()
    assert ' '.join(state[64:116].decode().split()).startswith('TEST PUZZLE ')
    assert state[116:128] == b'AN ENTIRE...', 'Custom category not bounded to 12 characters'
    print('PASS: 100,000 direct CSV records and custom long category in DOSBox', flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ['exe','game','output','dosbox','nasm']:
        parser.add_argument('--'+name, type=Path, required=True)
    args = parser.parse_args()
    run(args.exe.resolve(), args.game.resolve(), args.output.resolve(),
        args.dosbox.resolve(), args.nasm.resolve())
