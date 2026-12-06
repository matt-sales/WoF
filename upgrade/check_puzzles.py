"""Check direct PUZZLES.CSV input and write reports; never compile game data."""
from pathlib import Path
from collections import Counter
import argparse
import csv
import json

CAPACITY = 100000
ALIASES = {
    'BEFORE & AFTER': 'BEFORE/AFTER', 'FILL IN THE BLANK': 'FILL BLANK',
    'FICTIONAL CHARACTER': 'FICT. CHAR.', 'FICTIONAL CHARACTERS': 'FICT. PEOPLE',
    'FICTIONAL PLACE': 'FICT. PLACE', 'HUSBAND & WIFE': 'HUSBAND/WIFE',
    'PERSON/FICTIONAL CHARACTER': 'PERSON/FICT.', 'FOREIGN PHRASE': 'FOREIGN PHR.',
    'NEXT LINE PLEASE': 'NEXT LINE',
}


def normalize(value):
    if any(ord(c) > 126 or (ord(c) < 32 and c not in '\t\r\n') for c in value):
        raise ValueError('use printable ASCII text (tabs/newlines become spaces)')
    result = ' '.join(value.upper().split())
    if len(result) > 255:
        raise ValueError('field exceeds 255 normalized characters')
    return result


def board_for(puzzle):
    if not any('A' <= c <= 'Z' for c in puzzle):
        raise ValueError('puzzle needs at least one A-Z letter')
    lines = ['']
    for word in puzzle.split():
        if len(word) > 13:
            raise ValueError('a word exceeds the 13-tile row width')
        if len(lines[-1]) + bool(lines[-1]) + len(word) > 13:
            lines.append(word)
        else:
            lines[-1] += (' ' if lines[-1] else '') + word
    if len(lines) > 4:
        raise ValueError('puzzle exceeds four 13-tile rows')
    board = [' ' * 13 for _ in range(4)]
    top = (4 - len(lines)) // 2
    for n, line in enumerate(lines):
        left = (13 - len(line)) // 2
        board[top+n] = ' ' * left + line + ' ' * (13-left-len(line))
    return ''.join(board)


def display_category(category):
    label = ALIASES.get(category, category)
    return label if len(label) <= 12 else label[:9] + '...'


def validate_syntax(text):
    # csv.reader accepts a quote inside an unquoted field. The DOS parser
    # deliberately rejects it, so check that case and line endings explicitly.
    state = 0  # 0 field start, 1 unquoted, 2 quoted, 3 after closing quote
    for n, char in enumerate(text):
        if state == 2:
            if char == '"':
                state = 3
            continue
        if state == 3 and char == '"':
            state = 2
            continue
        if char == '\r':
            if n+1 == len(text) or text[n+1] != '\n':
                raise ValueError('use CRLF or LF line endings, not bare CR')
            continue
        if char in ',\n':
            state = 0
        elif state == 3:
            if char not in ' \t':
                raise ValueError('unexpected text after a quoted CSV field')
        elif char == '"':
            if state != 0:
                raise ValueError('quote inside an unquoted field; quote the whole field')
            state = 2
        else:
            state = 1
    if state == 2:
        raise ValueError('unterminated quoted CSV field')


def analyze(path):
    excluded, ignored, playable = [], Counter(), []
    with path.open(encoding='utf-8-sig', newline='') as syntax_file:
        validate_syntax(syntax_file.read())
    # strict quoting, including a missing closing quote, must not pass silently.
    with path.open(encoding='utf-8-sig', newline='') as f:
        reader = csv.reader(f, strict=True)
        for header in reader:
            if any(header):
                break
        else:
            raise ValueError('CSV is empty')
        if len(header) > 256:
            raise ValueError('CSV supports at most 256 columns')
        header = [normalize(h) for h in header]
        for name in ['PUZZLE', 'CATEGORY']:
            if header.count(name) != 1:
                raise ValueError(f'CSV requires exactly one {name} header')
        puzzle_col, cat_col = header.index('PUZZLE'), header.index('CATEGORY')
        for n, row in enumerate(reader, start=2):
            if len(row) > 256:
                raise ValueError(f'record {n}: CSV supports at most 256 columns')
            raw_puzzle = row[puzzle_col] if len(row) > puzzle_col else ''
            raw_cat = row[cat_col] if len(row) > cat_col else ''
            if not raw_puzzle.strip() or not raw_cat.strip():
                ignored['blank puzzle/category or supplemental row'] += 1
                continue
            if raw_cat.strip().upper() == 'CLUE' or raw_puzzle.lstrip().startswith('('):
                ignored['Clue or parenthesized supplemental row'] += 1
                continue
            try:
                puzzle, category = normalize(raw_puzzle), normalize(raw_cat)
                if not puzzle or not category:
                    ignored['blank puzzle/category or supplemental row'] += 1
                    continue
                if category == 'CLUE' or puzzle.startswith('('):
                    ignored['Clue or parenthesized supplemental row'] += 1
                    continue
                if len(category) > 64:
                    raise ValueError('category exceeds 64 characters')
                board = board_for(puzzle)
            except ValueError as error:
                excluded.append(dict(record=n, category=raw_cat, puzzle=raw_puzzle,
                                     reason=str(error)))
                continue
            playable.append(dict(record=n, category=category, puzzle=puzzle,
                                 board=board, display_category=display_category(category)))
    counts = Counter(row['category'] for row in playable)
    report = dict(csv=str(path), playable_puzzles=len(playable), capacity=CAPACITY,
                  categories=len(counts), excluded_puzzles=len(excluded),
                  ignored_rows=sum(ignored.values()), ignored_reasons=dict(ignored),
                  category_counts=dict(sorted(counts.items())))
    return report, playable, excluded


def check(path, output):
    report, playable, excluded = analyze(path)
    output.mkdir(parents=True, exist_ok=True)
    (output/'PUZZLES.report.json').write_text(json.dumps(report, indent=2), encoding='utf-8')
    with (output/'PUZZLES.excluded.csv').open('w', encoding='utf-8-sig', newline='') as f:
        writer = csv.DictWriter(f, fieldnames=['record','category','puzzle','reason'])
        writer.writeheader()
        writer.writerows(excluded)
    with (output/'CATEGORIES.csv').open('w', encoding='utf-8-sig', newline='') as f:
        writer = csv.writer(f)
        writer.writerow(['category','display_category','puzzles'])
        for category, count in report['category_counts'].items():
            writer.writerow([category, display_category(category), count])
    count = report['playable_puzzles']
    print(f'{count:,} playable puzzles; {report["categories"]} categories; '
          f'{len(excluded)} excluded; {report["ignored_rows"]} ignored.')
    print(f'Reports: {output}. CSV is unchanged; no compiled database was produced.')
    if not 1 <= count <= CAPACITY:
        raise ValueError('CSV must contain 1..100,000 playable puzzles')
    return report


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('csv', type=Path)
    parser.add_argument('--reports', required=True, type=Path)
    args = parser.parse_args()
    try:
        check(args.csv.resolve(), args.reports.resolve())
    except (ValueError, csv.Error, UnicodeError, OSError) as error:
        parser.exit(1, f'CSV check failed: {error}\n')
