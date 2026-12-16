@echo off
cd /d "%~dp0"
windres -DUSE_RC_MANIFEST -O coff -i resource.rc -o resource.o || exit /b 1
g++ -specs=nomanifest.specs -std=c++17 -O2 -s -static -mwindows -DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN main.cpp resource.o -o CardDavTool_x64.exe ^
  -lgdiplus -lcomctl32 -lcomdlg32 -lshell32 -lole32 -lgdi32 -luser32 %EXTRA_LIBS%

