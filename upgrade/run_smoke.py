"""Run the DOSBox-only input harness against a complete game directory."""
from pathlib import Path
import argparse
import os
import struct
import subprocess
import time
import zlib


def decode_screens(folder):
    def chunk(kind, data):
        return struct.pack('>I',len(data))+kind+data+struct.pack('>I',zlib.crc32(kind+data))
    palette=[(0,0,0),(0,255,255),(255,0,255),(255,255,255)]
    for path in folder.glob('SNAP*.BIN'):
        image=path.read_bytes()
        rows=[]
        for y in range(200):
            row=bytearray()
            for x in range(320):
                value=(image[(y%2)*8192+(y//2)*80+x//4]>>(6-2*(x%4)))&3
                row.extend(bytes(palette[value])*2)
            rows.extend([b'\0'+row,b'\0'+row])
        path.with_suffix('.png').write_bytes(b'\x89PNG\r\n\x1a\n'
            +chunk(b'IHDR',struct.pack('>IIBBBBB',640,400,8,2,0,0,0))
            +chunk(b'IDAT',zlib.compress(b''.join(rows)))+chunk(b'IEND',b''))


def run(folder,dosbox,timeout=180,check_round=True):
    before=(folder/'PUZZLES.CSV').read_bytes()
    for pattern in ['MODES.BIN','BONUS.BIN','SNAP*.BIN','SNAP*.png']:
        for stale in folder.glob(pattern):
            stale.unlink()
    environment=os.environ.copy()
    environment['SDL_VIDEODRIVER']='dummy'
    environment['SDL_AUDIODRIVER']='dummy'
    command=[str(dosbox),'--noprimaryconf','--nolocalconf',
             '--set','output=texture','--set','texture_renderer=software',
             '--set','core=dynamic','--set','cpu_cycles=200000','--set','mididevice=none',
             str(folder/'AUTOTEST.COM')]
    started=time.monotonic()
    result=subprocess.run(command,env=environment,cwd=folder,capture_output=True,
                          timeout=timeout,creationflags=0x08000000 if os.name=='nt' else 0)
    (folder/'dosbox-smoke.log').write_bytes(result.stderr)
    decode_screens(folder)
    data=(folder/'PUZZLES.CSV').read_bytes()
    metadata=(folder/'MODES.BIN').read_bytes()
    print(f'DOSBox exit {result.returncode}; {time.monotonic()-started:.1f} seconds; '
          f'keys {int.from_bytes(metadata[4:6],"little")}',flush=True)
    assert result.returncode==0,'DOSBox failed'
    assert data==before,'Game modified the CSV'
    assert not (folder/'ANSWERS.DAT').exists(),'Test must run without a compiled database'
    if check_round:
        assert len(metadata)==160 and metadata[6]==1,'Round 1 was not reached'
        board=metadata[64:116].decode('ascii')
        category=metadata[116:148].decode('ascii')
        assert len(board)==52 and any('A'<=c<='Z' for c in board),'Missing board'
        assert category[12:]==chr(0)*20,'Category exceeded its display buffer'
        assert all(32<=ord(c)<=126 for c in category[:12]),'Unsafe category text'
        print('Round 1:',repr(board),'category',repr(category[:12]),flush=True)
        (folder/'csv-result.txt').write_text('PASS: Round 1 reached using PUZZLES.CSV only.\n'
            +f'Board: {board!r}\nCategory: {category[:12]!r}\nCSV unchanged.\n')


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('folder',type=Path)
    p.add_argument('--dosbox',required=True,type=Path)
    a=p.parse_args()
    run(a.folder.resolve(),a.dosbox.resolve())
