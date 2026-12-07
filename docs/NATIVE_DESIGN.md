# Native Windows design and reproduction notes

The maintained target is `wof.exe`, a Windows application with the DOS game's appearance and rules. DOSBox support was retired after the standalone host passed its native scenarios. Historical DOS tooling remains useful for understanding and rebuilding the embedded engine.

## Reconstruction and build chain

1. `upgrade/build_patch.py` reads the locally supplied, untouched EXEPACK executable, unpacks it, checks expected original instructions, and patches a separate image. It assembles `database.asm`, `bonus.inc`, `strength.inc` and the hook bridges with NASM. Original game logic and artwork are locally supplied; no loose original executable or personal CSV is committed; the player ZIP intentionally bundles its executable, runtime assets and CSV.
2. The assembled image retains its MZ relocation table and extends the original code with CSV loading, bonus rules and spin-strength controls. Its 21 Unicorn checks execute the actual assembled routines. The Windows build uses `-SkipDosBox -NoInstall` for this intermediate stage.
3. `native/embed_game.py` reads that exact patched executable and its matching NASM listing. It generates the local `game_image.h`, deriving private extension offsets from symbols rather than duplicating fixed offsets in C++.
4. `native/Build.ps1` invokes the Visual Studio x86 environment and builds the Win32 host. `verify_pe.py` checks x86 PE32, GUI subsystem 5.01, OS version, DLL dependencies and an explicit legacy-API import allowlist.
5. `native/Test.ps1` runs execution-core comparisons, DOS heap fixtures, CSV fixtures, transactional history tests and original-game integration scenarios. The root `Build.ps1` orchestrates all stages; `-Install` deploys only after they pass and preserves previous installed files.

Dependencies and exact commands are in [README](../README.md). The tested development tools were Python 3.13.2, NASM 2.16.03, Unicorn 2.1.4, Visual Studio 2022 Build Tools 17.13.5 / MSVC 14.43, and Windows SDK 10.0.22621.0. The compiler's x86 inline assembly is used for small arithmetic and floating-point conversion helpers. Loose generated executables, embedded headers, screenshots, memory dumps, reports and private archives stay out of Git. Only the validated player download and its manifest/checksum under releases/ are versioned.

## Execution and presentation

`cpu.h` implements the real-mode integer instructions needed by this game, including the 386 operand/address prefixes used by the extension. The MZ loader applies the embedded image's actual relocation entries. Unsupported instructions or services stop with an address/opcode diagnostic in `wof-native.log`; this is a game-specific compatibility engine, not a general-purpose PC emulator.

`wof.cpp` implements the game's DOS file and memory-allocation services, BIOS keyboard/video/timer calls, BIOS font data and its software floating-point interrupt convention. Reusable DOS heap ownership allows freed graphics allocations to be reused. The private loaded image remains reserved.

Windows GDI presents CGA memory with the palette requested by the game, integer pixel expansion to the original 640:400 aspect ratio and scaling inside a resizable window. BIOS INT 10h/AH 0Bh and direct color-select port 3D9h writes update the emulated color-select state and BIOS data area. The game's value 10h selects bright green, red and yellow on black. Palette/background/intensity behavior was cross-checked against the [DOSBox Staging BIOS implementation](https://github.com/dosbox-staging/dosbox-staging/blob/main/src/ints/int10_pal.cpp).

The complete client frame, including scaled graphics, text and letterbox margins, is drawn into a reusable off-screen GDI bitmap. One BitBlt presents it after drawing is complete. The visible window is never cleared before drawing its image; that earlier clear caused flashing. The backing bitmap is recreated on size changes and its GDI objects are released on shutdown. Native rendering checks compare every converted pixel with CGA memory and read back the actual GDI backing bitmap to verify colors. Populating the BIOS font tables is necessary because the game reads them directly while drawing text. WinMM produces the original PC-speaker waveform from the emulated PIT channel and speaker gate. Timer channel zero honors the original programmed divisor and invokes both BIOS tick accounting and the game's INT 1C callback. The wheel's 72-entry delay table is checked against the reference values.

No separate modern C/C++ runtime is linked. Imported libraries are the Windows system DLLs KERNEL32, USER32, GDI32, WINMM, SHELL32 and ADVAPI32. The host dynamically resolves `pow`, `sin`, `cos`, `sqrt` and `log` from Windows' legacy system `msvcrt.dll`. Font bitmap data is public domain with attribution in `font8x8_basic.h`.

The output is a Windows application that can be launched by a command prompt or Explorer. It does not invoke or bundle DOSBox. Its compatibility target is x86 Windows XP SP3 and newer, including WOW64. Only Windows 11 Pro has been used for runtime verification; import auditing cannot prove operation on XP, 7, 8 or 10.

## Direct CSV input and history

Interpreting a 100,000-row CSV in a small CPU core would make loading slow. The host intercepts the extension's initialization entry and uses the buffered C++ CSV parser instead. `test_csv.py` compares its acceptance rules, row counts and four-row reference reservoir against the existing Python checker. `--interpret-csv --no-history` retains an interpreted reference path for development.

The native round hook at extension entry 3 overrides only the current round's board/category record. It rereads the CSV, filters seen answers and performs reservoir selection among eligible rows. Duplicate unseen rows retain row weighting, but their common normalized answer is excluded after it is claimed. The original board-copy routine and gameplay then continue normally. No future rounds are marked seen by initialization.

`history.h` uses `SHGetFolderPathA(CSIDL_COMMON_APPDATA)` for one machine-wide `WoF/PUZZLES.HST`. A newly created application directory grants authenticated accounts inherited read/write access; it does not change permissions on existing directories. An explicit `--history` path is used by tests so they never consume the player's real shared collection.

The history format is an eight-byte ASCII `WOFHST1\n` header followed by fixed 64-byte records. Each answer is uppercase printable ASCII, normalized exactly like the CSV, NUL-terminated and padded with zeroes. A valid board can require at most 55 source characters including wrap spaces. A record beginning `FF` with all other bytes zero starts a new cycle. Earlier cycles are retained on disk; only the last cycle is loaded into the current seen set. At 100,000 rounds a cycle uses approximately 6.4 MB on disk. Memory uses a bucketed hash index with full answer comparisons, so hash collisions do not merge answers.

An exclusive read/write Windows handle covers history validation, filtering, selection, append and `FlushFileBuffers`. Contending game instances retry for up to ten seconds. This prevents two concurrent games from claiming the same unseen answer within a cycle; the explicit regular-pool exhaustion rule below permits regular repeats while BR remain reserved. Claims occur immediately before board loading; a crash in the narrow interval before presentation may leave an unseen screen's answer consumed. A normal exit does not undo claims.

Full exhaustion automatically starts another cycle without editing the CSV or deleting old history. The same exclusive transaction validates all rows, confirms no unseen playable answer remains, appends and flushes the cycle marker, clears the active seen set, selects from the fresh pool and saves the claim. Cycle changes are shared across processes. `--stop-on-exhaustion` is an explicit diagnostic override; `--new-cycle` restores automatic rollover.

History read/write errors and malformed records fail closed with a diagnostic. Ordinary partial write failures attempt to truncate to the previous record boundary. Filesystem corruption or abrupt power loss can still require restoring a history backup. No seen flags are stored in the CSV.

## Regression controls

`--headless`, `--hidden-window`, `--timeout`, `--script`, `--state`, `--memory` and `--capture` are diagnostics. `--scenario` enables test-only in-memory control flow to reach bounded round, bonus and strength checkpoints. These changes never alter the embedded image or game files on disk. Normal launches do not enable test timeouts or scenario changes.

`--cpu-probe`, `--csv-probe`, `--history-probe`, `--bonus-clock-probe` and `--name-order-probe` exercise the same production core/parser/selection transaction through bounded fixture formats. Gameplay scenarios verify board data, hidden-letter flags, bonus choice rejection, strength oscillation, puzzle coverage, wheel phase/slot progression and Windows paint/audio initialization. The tests do not establish every original rule, complete long-session behavior, subjective audio quality or every supported operating system. See [validation](VALIDATION.md).

## Vanna animation timing

The original right-facing tile routine at 248Dh and left-facing routine at 262Bh walk to a column, pose, reveal its letter and finish the turn. Routine 274Dh returns to the nearest end. Each uses the elapsed-tick helpers at 4D15h/4D1Ch. The Windows engine build halves ten local compare thresholds: walking and home poses 8?4 ticks, right turn pose 16?8, left turn pose 32?16, and each completed tile turn 64?32. The final turn threshold includes its preceding pose wait. No positions or animation frames are skipped, and the global timer, wheel delay curve, music and other waits are unchanged. The wheel now has its own speed adjustment described below.

`upgrade/build_patch.py` verifies every original compare/branch sequence before applying these changes. `upgrade/test_vanna.py` executes the built movement control flow with a deterministic clock, restoring only those ten thresholds in a second copy for comparison. Twelve cases cover both directions, top/bottom rows, near/far tiles and both return paths; the faster version uses exactly half the ticks with identical sprite/glyph calls, staging pixels, final positions and balanced stacks.

## Round-specific puzzle pools

TYPE or ROUND is optional and case-insensitive; TYPE takes priority if both exist. Exactly BR marks a bonus row after normal whitespace/case normalization. Missing/unknown values are regular rows; ambiguous duplicate type headers are ignored. Byte 82 of the reserved record tail carries the row flag alongside its date. Puzzle acceptance and the 100,000-row limit are checked before pool/history filtering.

The actual round hook uses regular selection for original rounds 0-2 and bonus selection for round 3. It also applies in native `--no-history` diagnostics. Regular selection excludes every BR row. Bonus selection provisionally samples unseen regular rows, then discards that fallback sample upon finding its first unseen BR and samples BR only from then on. With no unseen BR, the unseen regular sample is retained. Each actual round uses a one-row reservoir, including pools smaller than four rows; the initialization/reference probe keeps its existing four-row contract. Duplicate unseen rows retain row weighting. Date/type metadata travels with the selected record.

The parser reports unseen counts across both pools as well as total regular rows. If regular eligibility is zero but unseen BR remains, the history transaction samples regular rows again without the seen filter, saving that repeated claim while retaining the current shared seen set and every reserved BR answer. A CSV containing only BR cannot supply regular rounds and reports an error without resetting history. A global cycle resets only when no playable answer in either pool is unseen. Normalized answers share identity across types and date/category edits.

`native/test_rounds.py` checks BR preference, seen-BR fallback, no-BR/missing-type fallback, header normalization, regular repeats with BR reservations intact, automatic retained cycles, concurrent pool claims/rollover, randomized small pools, and a real normal-to-bonus launch with history enabled. The regular and bonus graphics scenarios also use mixed-type CSVs.

## Randomized scoreboard rows

Every new game shuffles who occupies the three displayed rows at the common new-player/returning-champion entry (00ABh). The Fisher-Yates mapping is indexed by logical identity and stays stable for that game's rounds. The original positional opening order is preserved: top row starts round 1, middle starts round 2, bottom starts round 3. Turn progression follows top/middle/bottom, wrapping to top. The host translates the opening row to its occupant at 00FAh and translates the original increment at 013Bh. Human/computer roles, accounts, scores and the bonus winner remain attached to their logical identities.

The host remaps only the completed Y coordinate at 22 verified scoreboard drawing sites, immediately before PUSH AX. These cover borders, names, computer markers, highlighting, round and total scores, and free-spin counters. CX still identifies the original player for subsequent data addressing. Registers other than the drawing/opening AX and the original instruction flags are preserved; the next-turn mapping changes only the active identity. Build checks protect the original coordinate and turn instruction sequences.

`--name-order-seed` provides reproducible diagnostics. `--name-order-probe` checks 3,090 new/champion and human-count fixtures, all six name permutations, all three positional round openings, top/middle/bottom turn progression and wrap, every mapped coordinate, register/flag preservation and unchanged identity data. Three actual game openings always start the top displayed contestant while placing the human name at each possible vertical position; the human name glyphs match across those rows.

## Puzzle decade label

The native parser recognizes an optional case-insensitive DATE header. It accepts numeric month/day/year (two- or four-digit year), ISO year-month-day, year/month/day, and four-digit years; month/day/year also permits hyphens. Spaces around separators and a trailing compendium asterisk are tolerated. Calendar validation includes leap years. Two-digit years use the fixed 1970-2069 window. Missing, malformed, oversized or non-ASCII date values, and ambiguous duplicate DATE headers, produce no label without changing puzzle acceptance.

The parsed year occupies bytes 80-81 of the existing 84-byte reservoir record, in its reserved tail. The category still terminates at byte 64. The unchanged assembled board-copy routine carries that tail into the private 32-byte category area, putting the year at DS:7CB4h. Thus both initial sampling and the shared-history claim carry each date with the selected row; an undated round copies zero over the preceding year. New-game setup clears the current year. Dates do not participate in normalized-answer identity, history storage or eligibility.

The renderer formats 1900s decades with two digits (`80's`, `90's`) and other centuries with four (`2000's`, `2010's`). It draws right-aligned yellow bitmap text at y=4, with an eight-pixel right margin and a bounded black backing area, in the existing double-buffered frame. No placeholder appears for missing dates. Native CSV fixtures cover date parsing and sampling; history fixtures check date-to-answer association and unchanged seen-answer identity. Gameplay captures verify the exact decade glyphs and bounds for 80's, 90's, 2000's and 2010's, plus no label for invalid/missing dates.

## Wheel animation speed

`upgrade/wheel_clock.asm` gives only the spinning wheel a 5/4 elapsed-time rate: a 25% animation-clock speed increase. Integer tick rounding makes the measured deterministic wheel paths take 82.5% to 84.3% of their previous duration. The four elapsed-clock reads at 0C51h, 0CCDh, 0D18h and 0D21h call the same small adapter at 0ED8h, in the retired category decoder immediately before live code at 0EF0h. It preserves BX, DX and flags, reads the original elapsed clock, and returns floor(ticks * 5 / 4). Build-time byte assertions protect all replacement sites; no relocation is needed.

The original 72-entry deceleration table, strength-to-phase calculation, computer RNG, frame/slot progression and final award lookup remain unchanged. The wheel's accompanying Vanna pose scheduling uses the same adjusted time coordinate. Puzzle/bonus deadlines, the strength bar, shared interrupt clock, music and Vanna's separate walking/reveal routines keep their existing timing.

`upgrade/test_wheel.py` executes the assembled adapter and compares the complete wheel routine with its four original clock calls restored in a second copy. It checks clock arithmetic and register/flag preservation, then compares both wheel-side layouts across starting phases 0 through 48 and all four round-value tables. Graphics/audio helpers are stubbed; stepping, slowdown and award selection execute as game instructions. The existing Windows strength scenario also runs the rebuilt image through actual painting and spin completion.

## Bonus letter presentation

The Windows presentation tracks the existing bonus selectors without changing their acceptance rules. From the start of the free-letter reveal, RSTLNE is hidden in the alphabet row and shown in a large left-hand GIVEN LETTERS panel. The right-hand YOUR LETTERS panel contains three consonant slots and a separately labeled vowel slot. Accepted choices appear immediately and disappear from the alphabet; Backspace restores the available alphabet letter and clears its slot.

Consonant/vowel counts come from the original selectors' confirmed local counts at their keyboard polling boundaries, rather than the character buffers alone: those buffers can retain stale characters after Backspace or rejected duplicate input. The native renderer draws the panels with the existing bitmap font and CGA palette into the same off-screen frame used for flicker-free presentation. Panel drawing does not alter puzzle tiles or availability RAM.

The panels stay visible through the chosen-letter reveal, then clear at timed solve so the original countdown and answer-entry fields remain visible. The alphabet continues to omit given/chosen letters during solving. Bonus return and new-game/round initialization reset the presentation state. The regression scenario exercises free/duplicate rejection, consonant and vowel Backspace, both selector phases and the solve transition. Eighteen live state captures are checked pixel by pixel against the bitmap font and accepted counts; native screenshots include BONUS-FREE-START.png, BONUS-FREE-TURN.png, BONUS-GIVEN.png and BONUS-CHOSEN.png. Free-reveal phase 5 begins at extension entry 6, before its temporary availability-table setup, and ends at entry 9. Its footer says REVEALING GIVEN LETTERS, and it has no selection countdown. Captures before the first tile turns and during the walk verify the panels, alphabet gaps and stopped clock.

## Bonus selection deadlines

The consonant selector has 30 seconds, followed by a fresh 10 seconds for the vowel. Each visible countdown starts at the selector's first keyboard poll after its prompt is ready; the free-letter animation does not consume selection time. Backspace and rejected letters do not restart it. The counter turns red during the final five seconds. The original solve countdown still starts after the chosen-letter reveal.

The Windows host uses a wrap-safe `timeGetTime()` difference because the original elapsed-tick helpers are shared and reset by other routines. It checks expiry at the original selector polling boundaries (422Ch and 4136h), where the selector's stack frame and accepted count are available. At expiry it preserves the accepted prefix and fills only missing slots: distinct consonants from BCDFGHJKMPQVWXYZ, or a vowel from AIOU. RSTLNE cannot be selected again. A completed but unconfirmed selection is simply confirmed. The host then follows each selector's normal cleanup and the original chosen-letter reveal; stale queued/cached input is discarded at the transition.

`native/test_bonus_clock.py` exercises the production deadline helper in 1,296 bounded cases, including exact boundaries, partial/complete choices, random-letter constraints, stale input and 32-bit clock wrap. Two real-time game scenarios wait out both deadlines with no choices and with CD already chosen. The ordinary manual bonus scenario verifies prompt 30/10 counters, editing, no automatic choices and normal transition to solving.

## Solve-entry letter filtering

Human solve entry at 0589h already skips revealed tiles. The uppercase A?Z path now calls a small validator from 06D2h before accepting a typed letter. It preserves the existing no-empty-slots check and rejects a letter whose entry in the available-letter table at DS:7BF0h is zero. That includes earlier misses and bought vowels, plus RSTLNE and the extra bonus choices. Rejected input returns to the existing timer/key loop without writing a tile, advancing the cursor or resetting the countdown.

Letters typed during a solve do not change the called-letter table, so repeated missing letters remain valid. Nonletters continue through the original Enter, Backspace, left-arrow and Delete handling. `upgrade/solve_hook.asm` occupies 48 verified bytes immediately after the bonus bridge in the retired XOR decoder; the near call introduces no additional relocation. `upgrade/test_solve.py` executes the original solver, cursor movement, tile checks and new validator, with graphics/keyboard/clock services controlled. Ten scenarios cover normal and bonus called letters, called misses, case conversion, repeated missing letters, punctuation, all three editing keys, early Enter and countdown expiration after rejected input.
