"""Check native CSV parsing and deterministic sampling against the reference checker."""
from pathlib import Path
import argparse
import csv
import datetime
import re
import io
import struct
import subprocess
import sys
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'upgrade'))
import check_puzzles


def text(rows,header=('PUZZLE','CATEGORY')):
    stream=io.StringIO(newline='');writer=csv.writer(stream,lineterminator='\r\n');writer.writerow(header);writer.writerows(rows);return stream.getvalue().encode()


def reference_year(value):
    value=value.strip().removesuffix('*').strip()
    if re.fullmatch(r'[0-9]{4}',value):parts=[int(value),1,1]
    else:
        match=re.fullmatch(r'([0-9]{1,4}) *([/-]) *([0-9]{1,2}) *\2 *([0-9]{1,4})',value)
        if not match:return 0
        first,_,second,last=match.groups()
        if len(first)==4:parts=[int(first),int(second),int(last)]
        elif len(last) in (2,4):
            year=int(last)
            if len(last)==2:year+=1900 if year>=70 else 2000
            parts=[year,int(first),int(second)]
        else:return 0
    try:return datetime.date(*parts).year if parts[0]>=1000 else 0
    except ValueError:return 0


def date_years(data):
    reader=csv.reader(io.StringIO(data.decode('utf-8-sig')))
    header=next(row for row in reader if any(row));header=[cell.strip().upper() for cell in header]
    if header.count('DATE')!=1:return {}
    column=header.index('DATE')
    return {n:reference_year(row[column]) if len(row)>column else 0 for n,row in enumerate(reader,2)}


def round_kinds(data):
    reader=csv.reader(io.StringIO(data.decode('utf-8-sig')))
    header=next(row for row in reader if any(row));header=[cell.strip().upper() for cell in header]
    name='TYPE' if 'TYPE' in header else 'ROUND'
    if header.count(name)!=1:return {}
    column=header.index(name)
    return {n:int(len(row)>column and row[column].strip().upper()=='BR') for n,row in enumerate(reader,2)}


def expected_records(rows,years,kinds):
    samples=[];random=1987^0x43535631
    for n,row in enumerate(rows,1):
        record=row['board'].encode()+row['display_category'].ljust(12).encode()+b'\0'*16+struct.pack('<H',years.get(row['record'],0))+bytes([kinds.get(row['record'],0),0])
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
    dates=['9/26/1984','10/1/84*','12/31/99','1/1/00','6/15/2019','2020-01-02',
           '2024/2/29','1989','1-2-1995',' 9 / 26 / 1984 * ', '2/29/2000',
           '1/1/69','1/1/70','1/1/2099','9999-12-31','', 'unknown','13/1/1984',
           '2/30/1984','2/29/1900','2/29/2023','0/1/1984','1/0/1984','1/1/0000',
           '1984-9/26','9/26/1984 notes','1984extra','19845','99','1/1/8','\u00e9'*300]
    for index,date in enumerate(dates):
        fixtures[f'date-{index:02}']=text([('DATED PUZZLE','THING',date)],('PUZZLE','CATEGORY','DATE'))
    fixtures['date-sampling']=text([(f'DATED PUZZLE {n}','THING',f'1/1/{1980+n}') for n in range(35)],('PUZZLE','CATEGORY','DATE'))
    fixtures['date-column-order']=text([('9/26/1984','THING','DATED PUZZLE')],('date','category','puzzle'))
    fixtures['date-duplicate-ignored']=text([('DATED PUZZLE','THING','1984','2015')],('PUZZLE','CATEGORY','DATE','DATE'))
    fixtures['date-short-row']=b'PUZZLE,CATEGORY,DATE\nUNDATED PUZZLE,THING\n'
    fixtures['round-column']=text([('BONUS PUZZLE','THING',' br '),('REGULAR PUZZLE','THING','R1'),('UNKNOWN TYPE','THING','?')],('PUZZLE','CATEGORY','round'))
    fixtures['type-precedence']=text([('BONUS PUZZLE','THING','R1','BR'),('REGULAR PUZZLE','THING','BR','R2')],('PUZZLE','CATEGORY','ROUND','TYPE'))
    fixtures['type-duplicate-ignored']=text([('AMBIGUOUS TYPE','THING','BR','BR')],('PUZZLE','CATEGORY','TYPE','TYPE'))
    fixtures['type-bad-ignored']=text([('REGULAR PUZZLE','THING','BR'+'X'*300)],('PUZZLE','CATEGORY','TYPE'))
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
            assert content[4:]==expected_records(rows,date_years(data),round_kinds(data)),(name,'sample or board/category mismatch')
        print('PASS:',name,flush=True)
    print(f'PASS: {len(fixtures)} native CSV fixtures match reference acceptance and sampled records.')

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--exe',type=Path,required=True);p.add_argument('--output',type=Path,required=True);p.add_argument('--csv',type=Path);a=p.parse_args();run(a.exe.resolve(),a.output.resolve(),a.csv)
