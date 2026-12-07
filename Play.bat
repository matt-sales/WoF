@echo off
if not exist "%~dp0wof.exe" (
    echo wof.exe is missing. Extract the complete player ZIP again; see INSTALL.txt.
    exit /b 1
)
"%~dp0wof.exe" %*
