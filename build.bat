@echo off
rem Builds CTools and starts it. Just double-click this file.
cd /d "%~dp0"
set "PATH=%PATH%;C:\msys64\mingw64\bin"
taskkill /IM ctools.exe /F >nul 2>&1
timeout /t 1 /nobreak >nul
echo Building CTools, this takes a moment...
g++ ctools.cpp -o ctools.exe -std=c++17 -O2 -Wall -static -mwindows -lgdiplus -lole32 -lwinhttp -lws2_32 -lbcrypt -lcrypt32
if errorlevel 1 (
    echo.
    echo The build failed. Copy the text above and send it to Claude.
    pause
    exit /b 1
)
start "" ctools.exe
