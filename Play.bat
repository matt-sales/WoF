@echo off
if not exist "%~dp0wof.exe" (
    echo wof.exe is missing. Build the Windows version; see README.md.
    exit /b 1
)
"%~dp0wof.exe" %*
