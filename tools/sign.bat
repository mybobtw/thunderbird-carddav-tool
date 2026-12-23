@echo off
rem Authenticode SHA256 signing. Run from "x64 Native Tools Command Prompt for VS".
rem Usage: tools\sign.bat THUMBPRINT [TIMESTAMP_URL]
rem   THUMBPRINT     code signing certificate in CurrentUser\My
rem   TIMESTAMP_URL  optional RFC3161 server (network access); omit on intranet
setlocal
if "%~1"=="" (echo Usage: tools\sign.bat THUMBPRINT [TIMESTAMP_URL] & exit /b 1)
set "EXE=%~dp0..\build\CardDavTool_x64.exe"
set "TS="
if not "%~2"=="" set "TS=/tr %~2 /td SHA256"
signtool sign /sha1 %~1 /fd SHA256 %TS% "%EXE%" || exit /b 1
certutil -hashfile "%EXE%" SHA256
