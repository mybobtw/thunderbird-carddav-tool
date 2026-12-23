@echo off
rem Run from "x64 Native Tools Command Prompt for VS" (MSVC, x64)
cd /d "%~dp0"
if not exist build mkdir build
rem version.h comes from a small C++ helper (timestamp YYYYMMDD_HHMMSS)
cl.exe /nologo /utf-8 /MT /EHsc /Fobuild\ /Fe:build\genver.exe src\genver.cpp >nul || exit /b 1
build\genver.exe || exit /b 1
del build\genver.exe build\genver.obj
rc.exe /nologo /i build /fo build\resource.res src\resource.rc || exit /b 1
cl.exe /nologo /std:c++17 /utf-8 /O2 /MT /EHsc /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /Ibuild /Fobuild\ src\main.cpp build\resource.res ^
  /Fe:build\CardDavTool_x64.exe /link /SUBSYSTEM:WINDOWS /MANIFEST:EMBED /OPT:REF /OPT:ICF ^
  user32.lib gdi32.lib comctl32.lib comdlg32.lib shell32.lib ole32.lib gdiplus.lib advapi32.lib
