@echo off
python "%~dp0upgrade\check_puzzles.py" "%~dp0PUZZLES.CSV" --reports "%~dp0upgrade"
if errorlevel 1 goto failed
echo.
echo CSV checked. No rebuild is required to play.
pause
exit /b 0
:failed
echo.
echo CSV check failed. See the error above.
pause
exit /b 1
