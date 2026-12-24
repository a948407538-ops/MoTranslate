@echo off
setlocal
cd /d "%~dp0"
if exist "llvm-mingw-20261215-ucrt-x86_64\bin\clang++.exe" set "PATH=%CD%\llvm-mingw-20261215-ucrt-x86_64\bin;%PATH%"
if not exist obj mkdir obj
if not exist bin mkdir bin
set "FLAGS=-std=c++20 -Os -ffunction-sections -fdata-sections -DUNICODE -D_UNICODE -DNOMINMAX -D_WIN32_WINNT=0x0A00"
for %%i in (capture pin api layout storage main tests) do (
  clang++ %FLAGS% -c src/%%i.cpp -o obj/%%i.o || exit /b 1
)
windres --codepage=65001 -I src -i src/app.rc -o obj/app.res.o || exit /b 1
clang++ -municode -mwindows -static -s -Wl,--gc-sections obj/main.o obj/capture.o obj/api.o obj/storage.o obj/pin.o obj/layout.o obj/tests.o obj/app.res.o -lcomctl32 -ldwmapi -lcomdlg32 -lgdi32 -luser32 -lshell32 -ld2d1 -ldwrite -lwindowscodecs -lole32 -loleaut32 -luuid -lwinhttp -lcrypt32 -o bin/MoTranslate.exe || exit /b 1
echo Native build complete: bin\MoTranslate.exe
