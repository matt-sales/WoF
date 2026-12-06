"""Check native CSV parsing and deterministic sampling against the reference checker."""
from pathlib import Path
import argparse
import csv
import io
import struct
import subprocess
import sys
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'upgrade'))
import check_puzzles


def text(rows,header=('PUZZLE','CATEGORY')):
    stream=io.StringIO(newline='');writer=csv.writer(stream,lineterminator='\r\n');writer.writerow(header);writer.writerows(rows);return stream.getvalue().encode()


def expected_records(rows):
    samples=[];random=1987^0x43535631
    for n,row in enumerate(rows,1):
        record=row['board'].encode()+row['display_category'].ljust(12).encode()+b'\0'*20
        if n<=4:samples.append(record)
        else:
            random=(random*1664525+1013904223)&0xffffffff;slot=random%n
            if slot<4:samples[slot]=record
    return b''.join(samples).ljust(336,b'\0')


def run(executable,folder,real_csv=None):
    folder.mkdir(parents=True,exist_ok=True)
    fixtures={
        'simple':text([('A QUIET CABIN','PLACE'),('HELLO WORLD','PHRASE'),('TALL TREES','THINGS'),('THE BLUE OCEAN','PLACE')]),
        'quotes-bom-order':b'\xef\xbb\xbfCATEGORY,EXTRA,PUZZLE\nMY LONG CUSTOM CATEGORY,ignored,"READY, SET, GO!"\n',
        'multiline':b'PUZZLE,CATEGORY\n"HELLO\nWORLD",PHRASE\n"A ""QUOTED"" WORD",THING',
        'ignored-and-fit':text([('(EXTRA)','THING'),('NOT A PUZZLE','CLUE'),('','THING'),('INCOMPREHENSIBILITY','THING'),('WORD '*40,'THING'),('VALID PUZZLE','BEFORE & AFTER'),('CAFE\u00e9','THING'),('ALSO VALID','FILL IN THE BLANK'),('BAD CATEGORY','X'*65)]),
        'metadata':text([('HELLO WORLD','PHRASE','\u00e9'*300)],('PUZZLE','CATEGORY','METADATA')),
        'missing-header':b'PUZZLE,OTHER\nHELLO,WORLD\n',
        'duplicate-header':b'PUZZLE,CATEGORY,PUZZLE\nA,B,C\n',
        'quote-in-unquoted':b'PUZZLE,CATEGORY\nBAD"FIELD,THING\n',
        'unclosed-quote':b'PUZZLE,CATEGORY\n"HELLO WORLD,THING',
        'text-after-quote':b'PUZZLE,CATEGORY\n"HELLO"X,THING\n',
        'bare-cr':b'PUZZLE,CATEGORY\rHELLO WORLD,PHRASE\r',
        'no-playable':text([('',''),('(CLUE)','THING')]),
        'column-limit':text([['A']*257],['PUZZLE','CATEGORY']+['META']*255),
        'capacity':text([(f'TEST PUZZLE {n}','AN ENTIRELY NEW CATEGORY') for n in range(100000)]),
        'over-capacity':text([(f'TEST PUZZLE {n}','THING') for n in range(100001)]),
        'buffer-crossing':text([('HELLO WORLD','PHRASE','X'*8200),('A SECOND PUZZLE','THING','Y'*10000)],('PUZZLE','CATEGORY','METADATA')),
    }
    if real_csv:fixtures['installed-csv']=real_csv.read_bytes()
    for name,data in fixtures.items():
        path=folder/(name+'.csv');output=folder/(name+'.bin');path.write_bytes(data)
        try:
            report,rows,_=check_puzzles.analyze(path);valid=1<=len(rows)<=100000
        except (ValueError,csv.Error,UnicodeError):valid=False;rows=[]
        result=subprocess.run([str(executable),'--csv-probe',str(path),'--state',str(output)],timeout=15)
        assert (result.returncode==0)==valid,(name,result.returncode,valid)
        if valid:
            content=output.read_bytes();assert struct.unpack_from('<I',content)[0]==len(rows),(name,'count')
            assert content[4:]==expected_records(rows),(name,'sample or board/category mismatch')
        print('PASS:',name,flush=True)
    print(f'PASS: {len(fixtures)} native CSV fixtures match reference acceptance and sampled records.')

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--exe',type=Path,required=True);p.add_argument('--output',type=Path,required=True);p.add_argument('--csv',type=Path);a=p.parse_args();run(a.exe.resolve(),a.output.resolve(),a.csv)
