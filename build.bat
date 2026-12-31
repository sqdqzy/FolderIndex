@echo off
rem Build FolderIndex (64-bit) with w64devkit
setlocal
cd /d "%~dp0"
if "%W64DEVKIT%"=="" set W64DEVKIT=D:\DevTools\w64devkit
set CC=%W64DEVKIT%\bin\gcc.exe
set RC=%W64DEVKIT%\bin\windres.exe
if not exist build mkdir build
"%RC%" -I res res\app.rc -O coff -o build\app.res || exit /b 1
"%CC%" -O2 -Wall -Wextra -Wno-unused-parameter -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0601 -finput-charset=UTF-8 -Isrc src\main.c src\ui.c src\tree.c src\scan.c src\search.c src\fileops.c src\util.c build\app.res -o FolderIndex.exe -mwindows -static -lcomctl32 -lole32 -luuid -lshell32 -lgdi32 -luser32 -ladvapi32 || exit /b 1
echo built FolderIndex.exe
