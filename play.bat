@echo off
setlocal
cd /d "%~dp0"

set "PY_EXE=toolchain\python\python.exe"
set "PY_VER=3.12.10"
set "PY_URL=https://www.python.org/ftp/python/3.12.10/python-3.12.10-embed-amd64.zip"

if not exist "%PY_EXE%" (
    echo [TOOLCHAIN] Downloading portable Python %PY_VER% Embeddable (x64, ~11 MB^) into toolchain\python\...
    echo [TOOLCHAIN] Isolated to this project - no system-wide changes or admin rights required.
    powershell -NoProfile -ExecutionPolicy Bypass -Command ^
        "$ErrorActionPreference = 'Stop'; " ^
        "[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12; " ^
        "New-Item -ItemType Directory -Force -Path 'toolchain\python' | Out-Null; " ^
        "$zip = 'toolchain\python-embed.zip'; " ^
        "Invoke-WebRequest -Uri '%PY_URL%' -OutFile $zip -UseBasicParsing; " ^
        "Expand-Archive -Path $zip -DestinationPath 'toolchain\python' -Force; " ^
        "Remove-Item -Force $zip"
    if errorlevel 1 (
        echo.
        echo [ERROR] Could not download portable Python %PY_VER% automatically.
        echo [ERROR] Please check your internet connection and try again.
        pause
        exit /b 1
    )
)

"%PY_EXE%" build.py --menu --run --auto-relaunch %*
if not errorlevel 1 exit /b 0
set "RC=%errorlevel%"
echo.
echo [ERROR] Build or execution exited with error (%RC%).
pause
exit /b %RC%
