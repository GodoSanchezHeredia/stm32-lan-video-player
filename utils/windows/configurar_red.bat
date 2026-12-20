@echo off
setlocal
if exist "%~dp0..\..\.venv\Scripts\python.exe" goto venv
py -3 -c "import sys" >nul 2>&1
if not errorlevel 1 goto launcher
python "%~dp0..\configurar_red.py"
goto finished

:venv
"%~dp0..\..\.venv\Scripts\python.exe" "%~dp0..\configurar_red.py"
goto finished

:launcher
py -3 "%~dp0..\configurar_red.py"

:finished
set "result=%errorlevel%"
if not "%result%"=="0" pause
exit /b %result%
