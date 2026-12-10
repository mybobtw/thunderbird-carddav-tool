@echo off
rem ? "x64 Native Tools Command Prompt for VS" ??
cd /d "%~dp0"
rc.exe /nologo /fo resource.res resource.rc || exit /b 1
cl.exe /nologo /std:c++17 /utf-8 /O2 /MT /EHsc /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN main.cpp resource.res ^
  /Fe:CardDavTool.exe /link /SUBSYSTEM:WINDOWS /MANIFEST:EMBED /OPT:REF /OPT:ICF ^
  user32.lib gdi32.lib comctl32.lib comdlg32.lib shell32.lib ole32.lib gdiplus.lib


