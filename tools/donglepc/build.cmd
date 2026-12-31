@echo off
rem needs Visual Studio with C++ and the Windows SDK
setlocal
cd /d "%~dp0"
set "VSW=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`"%VSW%" -latest -property installationPath`) do set "VS=%%i"
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul
if not exist out mkdir out
cl /nologo /W3 /O2 /utf-8 /DUNICODE /D_UNICODE /D_CRT_SECURE_NO_WARNINGS /Foout\ donglepc.c /Fe:out\donglepc.exe winusb.lib cfgmgr32.lib advapi32.lib user32.lib ole32.lib
