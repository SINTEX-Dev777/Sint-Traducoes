@echo off
cd /d "%~dp0"
windres resource.rc -O coff -o resource.o
g++ -std=c++17 -O3 -flto -s -municode -mwindows -static -static-libgcc -static-libstdc++ main.cpp resource.o -o SintTraducoes.exe -lruntimeobject -lole32 -lgdi32 -luser32 -lgdiplus -lwinhttp -ldwmapi
if %errorlevel% equ 0 (
    del resource.o >nul 2>&1
    echo Build concluido: SintTraducoes.exe
)
