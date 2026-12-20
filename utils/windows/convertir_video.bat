@echo off
setlocal
py -3 -c "import sys" >nul 2>&1
if not errorlevel 1 goto launcher

python -c "import sys; sys.exit(sys.version_info.major != 3)" >nul 2>&1
if errorlevel 1 (
    echo No se encontro Python 3. Instalalo desde python.org.
    exit /b 1
)
python "%~dp0..\convertir_video.py" %*
exit /b %errorlevel%

:launcher
py -3 "%~dp0..\convertir_video.py" %*
exit /b %errorlevel%
