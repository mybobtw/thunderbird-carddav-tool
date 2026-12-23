@echo off
rem Run from "x64 Native Tools Command Prompt for VS" (MSVC, x64)
cd /d "%~dp0"
for /f %%i in ('powershell -NoProfile -Command "Get-Date -Format yyyyMMdd_HHmmss"') do set APPVER=%%i
> version.h echo #define APP_VERSION "%APPVER%"
rem numeric FILEVERSION: yyyy,MMdd,HHmm,ss (leading 1 avoids octal parsing)
set /a VY=%APPVER:~0,4%, VMD=1%APPVER:~4,4%-10000, VHM=1%APPVER:~9,4%-10000, VS=1%APPVER:~13,2%-100
>> version.h echo #define APP_VERSION_NUM %VY%,%VMD%,%VHM%,%VS%
>> version.h echo #define APP_VERSION_W L"%APPVER%"
rc.exe /nologo /fo resource.res resource.rc || exit /b 1
cl.exe /nologo /std:c++17 /utf-8 /O2 /MT /EHsc /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN main.cpp resource.res ^
  /Fe:CardDavTool_x64.exe /link /SUBSYSTEM:WINDOWS /MANIFEST:EMBED /OPT:REF /OPT:ICF ^
  user32.lib gdi32.lib comctl32.lib comdlg32.lib shell32.lib ole32.lib gdiplus.lib advapi32.lib
