@echo off
setlocal
pushd "%~dp0" || exit /b 1
py -3 -c "import sys" >nul 2>&1
if not errorlevel 1 (
    py -3 "%~dp0badapple_gui.py"
    goto finished
)
python -c "import sys; sys.exit(sys.version_info.major != 3)" >nul 2>&1
if not errorlevel 1 (
    python "%~dp0badapple_gui.py"
    goto finished
)
echo No se encontro Python 3. Instala Python 3 con Tcl/Tk desde python.org.
pause
popd
exit /b 1

:finished
set "result=%errorlevel%"
if not "%result%"=="0" (
    echo La GUI no pudo ejecutarse. Verifica que Python 3 tenga Tcl/Tk.
    pause
)
popd
exit /b %result%
