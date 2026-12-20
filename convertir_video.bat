@echo off
setlocal
if "%~1"=="" (
    echo Arrastra un archivo de video sobre convertir_video.bat.
    pause
    exit /b 1
)

py -3 -c "import sys" >nul 2>&1
if not errorlevel 1 (
    py -3 "%~dp0convertir_video.py" "%~f1"
    goto finished
)
python -c "import sys; sys.exit(sys.version_info.major != 3)" >nul 2>&1
if not errorlevel 1 (
    python "%~dp0convertir_video.py" "%~f1"
    goto finished
)
echo No se encontro Python 3. Instalalo desde python.org.
pause
exit /b 1

:finished
set "result=%errorlevel%"
if "%result%"=="0" echo Abre abrir_badapple.bat y selecciona el archivo RGB8 generado.
pause
exit /b %result%
