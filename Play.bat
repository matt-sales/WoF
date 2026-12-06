@echo off
"%~dp0upgrade\dosbox\dosbox.exe" --noprimaryconf --nolocalconf --set core=dynamic --set cpu_cycles=200000 --set mididevice=none "%~dp0menu.exe"
