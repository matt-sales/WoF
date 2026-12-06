# Wheel of Fortune CSV engine

Source patches for the 1987 ShareData DOS Wheel of Fortune game. The original game executable and graphics are required locally and are not included.

- Read up to 100,000 playable puzzles directly from an editable CSV.
- Accept custom categories with limits that keep text within the original display.
- Reveal RSTLNE in the bonus round, then choose three consonants and one vowel.
- Choose human spin strength with an oscillating bar and F1; computer players keep their original random spins.
- Hide the puzzle while choosing strength, then restore it before the wheel spins.
- Remove the detached pixel in both front-facing Vanna sprites with a reproducible asset patch.

## Build on Windows

Requirements: Python 3.10+, NASM (tested with 2.16.03), Unicorn 2.1.4, and DOSBox Staging (tested with 0.83.1). Keep an untouched original EXEPACK `MENU.EXE`; the builder checks the expected instructions before applying patches. An already patched executable cannot be used as the original.

```powershell
python -m pip install -r .\upgrade\requirements-test.txt
.\upgrade\Rebuild.ps1 -GameRoot 'C:\games\Wheel_Of_Fortune' -NoInstall
```

The default original is `GameRoot\backup-before-expanded-puzzles\menu.exe`. Use `-OriginalExe 'C:\path\original\MENU.EXE'` for a different location. The game directory must have `PUZZLES.CSV` and the original `girl.dat`, `wheels.dat`, `values.dat`, `champs.dat`, and `clist.dat` assets. Copy `PUZZLES.example.csv` to `PUZZLES.CSV` if starting a new database.

NASM and DOSBox are found in the existing installation's `upgrade\nasm.exe` and `upgrade\dosbox\dosbox.exe`, or on PATH. Alternatively pass `-Nasm 'C:\tools\nasm.exe' -DosBox 'C:\tools\dosbox.exe'`. Python is invoked as `python` from PATH, so activating a virtual environment works.

The build assembles the extension, patches a copy of the original executable, checks the CSV, runs 21 tests against the real machine code, and runs four DOSBox scenarios. Outputs and reports are in `upgrade/build/`. `-NoInstall` leaves the installed game untouched; omit it to replace the installed `menu.exe` after validation. Preserve a backup before installation. `-SkipDosBox` is available for development and does not establish DOSBox compatibility.

The sprite correction is separate and accepts only the original expected bytes:

```powershell
.\upgrade\Fix-CharacterPixel.ps1 -Source 'C:\backup\girl.dat' -Output 'C:\games\Wheel_Of_Fortune\girl.dat'
```

Keep the original asset. Applying this patch again to the corrected file fails intentionally.

## Play and edit puzzles

Place `Play.bat` beside the game's `menu.exe` with DOSBox Staging at `upgrade\dosbox\dosbox.exe`. The launcher uses the dynamic core and 200,000 cycles to reduce the loading pause. Python is needed for building and optional validation, not for playing.

```csv
PUZZLE,CATEGORY
A QUIET CABIN,PLACE
HELLO WORLD,PHRASE
"READY, SET, GO!",MY OWN CATEGORY
```

Save edits to `PUZZLES.CSV` before starting a new game. There is no compiled puzzle database. The engine scans the CSV once and samples four distinct rows into memory; with fewer than four valid rows it reuses entries. Duplicate rows remain separate entries, and there is no persistent used-puzzle history.

The board stays four rows of 13 tiles. Puzzles that cannot fit are skipped rather than split or truncated. Categories allow up to 64 normalized printable ASCII characters; screen labels use at most 12 characters, with aliases or ellipses for longer names. CLUE and parenthesized supplemental rows are ignored. See [CSV Instructions.txt](CSV%20Instructions.txt) for all CSV rules.

To check puzzles and list exclusions:

```powershell
python .\upgrade\check_puzzles.py 'C:\games\Wheel_Of_Fortune\PUZZLES.CSV' --reports .\upgrade\build\csv-reports
```

`Check Puzzles.bat` and `Rebuild Puzzles.bat` are optional shortcuts when copied beside the game with `upgrade\check_puzzles.py`. They do not generate game data.

## Source and validation

`upgrade/build_patch.py` unpacks the original EXEPACK executable, verifies patch sites, adds the NASM extension and MZ relocations, and writes a separate executable. `database.asm` contains CSV loading, normalization, board layout and category rendering. `bonus.inc` and `strength.inc` implement the gameplay changes; their hook files bridge the original game routines.

`test_patch.py` executes the assembled 16-bit code in Unicorn with DOS services mocked. The DOSBox runners exercise the exact built executable using test-only input/RAM harnesses, including 100,000 synthetic puzzles, bonus letters and the strength overlay. The game executable on disk is not modified by the harnesses. `sprite_dosbox_test.asm` provides a separate front-facing sprite inspection harness; it is not part of the default build.

See [validation notes](docs/VALIDATION.md) for tested behavior and limits. These checks do not cover every original scoring, prize or gameplay path.

Original game binaries/assets, personal puzzle collections, third-party tool binaries, backups and generated builds are excluded from Git. Install tools separately and supply your own local game files.
