# Player download

[**Download WoF 1.0.2 for Windows**](https://github.com/mysteriouskangaroo/WoF/raw/main/releases/WoF-1.0.2-Windows.zip)

Version 1.0.2 corrects the selector clock regression in 1.0.1: its movement is now twice the actual original rate.

Extract the entire ZIP into a writable folder and run `WheelOfFortune/wof.exe` or `Play.bat`. The ZIP includes the Windows game, artwork, puzzle CSV and player instructions. No developer tools or DOSBox are needed. Do not use GitHub's source-code ZIP as the player download.

The download starts with an empty champion list and includes no seen-puzzle history. For upgrades, preserve your `clist.dat` and any customized `PUZZLES.CSV`; shared history remains in Common AppData. See `INSTALL.txt` inside the ZIP.

Windows XP SP3, 7, 8, 10 and 11 are compatibility targets. Runtime testing has been performed on Windows 11 only.

The adjacent `.sha256` file verifies the ZIP. The `.manifest.json` lists the packaged files, sizes and SHA-256 hashes, source revision and whether the source had local edits. The same manifest is inside the download.

Developers: update `VERSION`, then run `./Release.ps1 -GameRoot <game-folder>` from the repository. It rebuilds and validates the engine, packages a fixed file list with fresh champions, extracts the ZIP, and launches that exact extracted game with its complete CSV before publishing it here. Private inputs, backups and staging stay in ignored `local/`. Build tools are listed in the [project README](../README.md#build-on-windows).
