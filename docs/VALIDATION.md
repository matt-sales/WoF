# Validation

## Maintained Windows version

Runtime host: Windows 11 Pro, 64-bit (10.0.26300). The native build passed:

- PE32 x86 / Windows 5.01 header and explicit legacy system API import audit.
- 1,038 deterministic instruction comparisons against Unicorn, checking registers, defined flags and memory.
- Fourteen real solve-entry scenarios verify called-letter rejection without cursor advancement, normal/bonus behavior, repeated missing letters, case conversion, editing, early Enter and timeout. Four exact-phrase regressions verify the first tile of I'M BEGINNING TO GET THE PICTURE is reachable when hidden.
- Twelve Vanna machine-code scenarios verify exactly half the walk/turn/return ticks with identical frames, glyph calls and final positions in both directions. A local comparison with the previous patched engine found exactly ten changed wait bytes; every other engine byte was identical.
- Eleven assembled wheel-clock boundary cases verify the 5/4 local rate and preserved registers/flags. 126 complete wheel paths compare accelerated versus original clock calls across phases -14 through 48, both side layouts and all round-value tables, checking identical wheel frames, final slots and awards at 82.5% to 84.7% of the previous elapsed ticks. The Windows strength scenario runs the same rebuilt engine through spin completion.
- Nine DOS heap fixtures cover allocation, free/reuse, grow/shrink, invalid blocks, double-free and out-of-memory behavior.
- 56 CSV fixtures against the reference parser, including the installed collection, quoting/BOM/multiline fields, invalid input, categories and the 100,000-row boundary.
- Optional DATE parsing covers the collection's two/four-digit slash dates and asterisk annotations, ISO dates, year-only input, reordered/missing/duplicate headers, leap years, invalid dates and metadata association during sampling. Unparseable dates retain their playable puzzles with no year.
- Gameplay screenshots check the exact top-right decade glyphs and bounds for 80's, 90's, 2000's and 2010's. Missing/invalid dates have no overlay. Shared-history probes verify the claimed year belongs to the selected answer and date edits do not revive seen puzzles.
- Round selection checks BR preference and reservation, seen-BR/no-BR fallback, regular-only repeats while BR remains unseen, automatic global rollover with retained records, ROUND/TYPE normalization and precedence, and random selection from small pools. Thirty-two concurrent pool claims remain separated; concurrent exhaustion produces two complete nonrepeating cycles. A history-enabled original-game path claims one regular puzzle followed by one BR puzzle with its correct decade and no future-round claims.
- Shared history persistence, normalized-answer identity across edits/reordering/category changes, duplicate suppression, exhaustion and retained cycles.
- 24 concurrent process claims with no repeated answers.
- Malformed history and invalid CSV failures that preserve existing records; a 100,000-answer seen set and newly appended answers. The local complete-history filtering check took about 0.4 seconds.
- Two normal round-loading launches sharing a history file: exactly one claim per launched round, distinct answers, no future-round claims, unchanged CSV.
- Original-clock and accelerated-clock gameplay traces check the actual 48D3h PIT divisor, every bar level, both endpoints and a measured speed ratio close to 2. The game uses about 64 Hz, so the correct doubled rate is about 128 Hz. Comparative gameplay measured 717 ms with the original clock and 359 ms with the corrected clock (2.00x faster).
- All 24 human strengths execute through the original wheel loop: minimum travel remains 24 animation steps, maximum increases from 72 to 86, and the computer retains its original RNG phase and frame count. Negative startup phases clamp their delay lookup to the first entry of the original table.
- Original-game integration scenarios for the installed CSV, a 100,000-row CSV, free RSTLNE plus three consonants/one vowel, and deterministic F1 strength selection with the opaque puzzle cover.
- Eighteen live bonus UI states verify large RSTLNE on the left, accepted consonants/vowel on the right, alphabet gaps, free/duplicate rejection, Backspace for both selectors, and removal of the panels before timed solving. The bonus scenario exercises actual Win32 painting and captures the new layout before the first RSTLNE tile turns, during the free reveal and during selection. The free-reveal captures verify its explanatory prompt, missing RSTLNE alphabet entries and inactive selection clock.
- 1,296 bonus selection clock fixtures cover 30/10-second boundaries, partial and complete choices, distinct random consonants, vowels excluding E, preservation of accepted letters, stale input clearing and 32-bit clock wrap.
- Two real-time bonus scenarios reach solving after both deadlines: no input fills three consonants and one vowel; a partial CD selection keeps CD and fills one consonant and one vowel. Measured phase durations were about 30.01 and 10.02 seconds. The manual bonus scenario checks the visible initial 30/10 counters and completes without automatic choices.
- The updated local 22,221-row collection validates 20,412 playable rows: 17,131 regular and 3,281 BR. The remaining 1,528 ignored rows and 281 excluded rows stay in the CSV. The installed executable's reservoir records match the reference boards/categories/dates/types, and actual regular/bonus launches load the appropriate pool and decade from the updated file. The validated new-puzzles.csv was copied to the active PUZZLES.CSV with the previous file backed up.
- 3,090 scoreboard fixtures execute the original new/returning branches and positional round-start stores. They cover all six name orders, all human counts, 22 drawing sites, top/middle/bottom round openings and subsequent turn progression/wrap, preserved registers/flags and identity data. Three actual openings start the top displayed contestant while placing the human name in each vertical position; its glyphs match pixel-for-pixel across those rows.
- Default-path startup created the Common AppData application directory and exited normally without claiming a puzzle.
- A real Win32 hidden window drawing hundreds of completed, double-buffered GDI frames and opening the WinMM audio stream during the strength scenario. Native RGB screenshots were inspected.
- The game requested CGA color-select 10h. Every converted pixel matched its source CGA pixels with black/bright green/red/yellow; a readback of the actual GDI backing bitmap also contained exactly those four colors. The visible window is updated in one final copy after drawing, avoiding the previous black-clear flash.
- The strength scenario captures at the original wheel routine's return, so its completion does not depend on whether the randomized starting slot leads to cash, lose-turn or bankrupt.
- The original wheel's complete 72-entry floating-point-derived delay table matched the reference values.

The 1.0.0 player download was generated by `Release.ps1` after the complete source/native suite passed. Its actual ZIP was extracted into an isolated folder; every manifest hash matched, the champion list was empty, and its own executable loaded the bundled full CSV and graphics from a different working directory. A real Win32 startup confirmed the top displayed row starts round 1 with shuffled occupants. The ZIP contains no DOS launcher, tools, backups, logs or seen history.

Run `native/Test.ps1 -GameRoot <local-game-directory>` to reproduce the native checks. Tests use copied assets and isolated history, leaving the playing collection/history untouched. Reports, captures and memory snapshots go under `native/build/validation/`. A report pass covers its scripted paths; it is not proof of every scoring/prize path, every complete game, subjective sound quality or prolonged gameplay. XP, 7, 8 and 10 have not been runtime-tested.

## Historical DOS foundation

DOSBox compatibility is no longer maintained. The following records the original development checks and assembly foundation embedded into the Windows engine.

Version 1.0.1 builds a 217,111-byte intermediate MENU.EXE, with 26 MZ relocations, embedded into the Windows executable. It requires a 386 or newer DOS CPU and retains the original graphics and wheel values.

## Automated checks

The 21 Unicorn tests execute the assembled loader, bonus routines and strength meter rather than a Python imitation. They cover CSV quoting, headers, normalization, board fit, category bounds, invalid input, reservoir selection and capacity; free RSTLNE and additional choices; deterministic human strength, CPU random selection, overlay coverage and video restoration.

The default build also runs four DOSBox Staging scenarios:

1. Reach round one using the supplied CSV with no compiled ANSWERS.DAT; verify board/category bounds and unchanged CSV.
2. Load 100,000 synthetic playable puzzles and reach round one.
3. Reveal RSTLNE, reject free/duplicate choices, accept CDM plus A, and verify hidden-letter counts and cleanup.
4. Use F1 to enter strength selection, observe oscillation, verify the opaque panel hides the puzzle, lock strength, restore the board, and complete the original wheel animation and award path.

The earlier puzzle snapshot validated 6,259 playable regular puzzles and 1,338 playable BR puzzles from 9,190 input rows: 7,597 playable puzzles in 57 categories, 73 board/word-fit exclusions and 1,520 ignored rows. The personal puzzle collection is not included in this repository.

## Sprite correction

`Fix-CharacterPixel.ps1` changes four bytes in the original 14,112-byte GIRL.DAT: image/mask pairs at 0x0012/0x018C for frame 0 and 0x16BB/0x1835 for mirrored frame 9. Only the detached pixel and its background-preserving mask change. Original-byte assertions prevent silently patching a different asset.

A separate DOSBox capture exercised the native draw routine on front-facing frame 9: the stray pixel at screen (29,37) became background while neighboring hair at (28,38) was preserved. Both sprite image/mask pairs were checked. This inspection is separate from the four standard build scenarios.

## Limits

The automated checks cover the scripted scenarios, not a complete human-played game, every scoring/prize path or all DOS environments. Loading time depends on CSV size, emulation core and host. With the tested dynamic core at 200,000 cycles, the installed CSV's standby scan was about 0.22 seconds and a 100,000-row synthetic CSV about 2 seconds; scripted test runtimes also include intentional key delays.

## Version 1.0.1 release

The complete source and Windows suites passed, including 14 solve-entry cases with the reported phrase, all 24 human strengths and 126 wheel paths. The final live selector cycle measured 1,264 ms and retained every bar level; this was later identified as slower than the actual original 64 Hz clock and corrected in version 1.0.2. Release.ps1 extracted and tested the exact 1.0.1 download with its full CSV, artwork, empty champion list and matching manifest hashes. No personal champion records or puzzle history are packaged.

## Version 1.0.2 release

The full source/native suites and extracted-package checks passed. Comparative gameplay recorded a 717 ms original-clock cycle and a 361 ms corrected cycle (1.99x faster), after an initial 717/359 ms comparison (2.00x). Both traces verified the actual 48D3h timer divisor, all 24 levels and both endpoints. The Windows strength test also completed a negative-phase spin (-6, 78 animation steps) through the safe extended range. This corrects the 1.0.1 selector regression without changing the first-tile solve fix or human power limits.
