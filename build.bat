@echo off
rem =====================================================================
rem  build.bat - build the veloster-CarPlay-aa Windows CE / MIPSII apps
rem  with the Microsoft eMbedded Visual C++ 4.0 (SP2) MIPS command-line
rem  toolchain (clmips.exe + CE 4.2 MIPSII Standard SDK).
rem
rem  Set EVC4 to your eVC4 install root before calling (expects
rem  %EVC4%\bin\clmips.exe and %EVC4%\sdk\{Include,Lib}\MIPSII).
rem  CE 4.2 MIPSII user binaries run on the CE 6.0 head unit by backward compat.
rem  See docs\BUILD.md for toolchain setup and on-unit deployment.
rem =====================================================================
setlocal EnableDelayedExpansion
if not defined EVC4 set "EVC4=C:\eVC4"
if not exist "%EVC4%\bin\clmips.exe" ( echo ERROR: clmips.exe not at "%EVC4%\bin" - set EVC4 & exit /b 1 )

set "PATH=%EVC4%\bin;%PATH%"
set "INCLUDE=%EVC4%\sdk\Include\MIPSII"
set "LIB=%EVC4%\sdk\Lib\MIPSII"
set "CEDEFS=/D UNDER_CE=0x420 /D _WIN32_WCE=0x420 /D WINCE /D _MIPS_ /D MIPS /D MIPSII /D NDEBUG /D UNICODE /D _UNICODE"
set "CFLAGS=/nologo /c /W3 /O1 %CEDEFS%"
set "LFLAGS=/nologo /SUBSYSTEM:WINDOWSCE,4.20 /MACHINE:MIPS /NODEFAULTLIB:oldnames.lib /ENTRY:WinMainCRTStartup"
set "ROOT=%~dp0"

echo === app\cpview (production: the CarPlay/AA slot app) ===
pushd "%ROOT%app\cpview" & if not exist out mkdir out
rem citizen variant (-D CPVIEW_DEFAULT_TYPHON): installed as the factory source-slot app
clmips.exe %CFLAGS% /D CPVIEW_DEFAULT_TYPHON /Foout\cpview_typhon.obj cpview.c && link.exe %LFLAGS% /OUT:out\cpview_typhon.exe out\cpview_typhon.obj coredll.lib corelibc.lib
rem passive/diagnostic variant: run from the file explorer, never touches the launcher
clmips.exe %CFLAGS% /Foout\cpview.obj cpview.c && link.exe %LFLAGS% /OUT:out\cpview.exe out\cpview.obj coredll.lib corelibc.lib
popd

echo === tools\cpvid (DirectShow decode/render probe) ===
pushd "%ROOT%tools\cpvid" & if not exist out mkdir out
clmips.exe %CFLAGS% /Foout\cpvid.obj cpvid.c && link.exe %LFLAGS% /OUT:out\cpvid.exe out\cpvid.obj ole32.lib oleaut32.lib uuid.lib coredll.lib corelibc.lib
popd

echo === tools\audiotest (audio-source finder) ===
pushd "%ROOT%tools\audiotest" & if not exist out mkdir out
clmips.exe %CFLAGS% /Foout\audiotest.obj audiotest.c && link.exe %LFLAGS% /OUT:out\audiotest.exe out\audiotest.obj coredll.lib corelibc.lib
popd

echo === tools\usbprobe (USB / DirectShow / process probe) ===
pushd "%ROOT%tools\usbprobe" & if not exist out mkdir out
clmips.exe %CFLAGS% /Foout\usbprobe.obj usbprobe.c && link.exe %LFLAGS% /OUT:out\usbprobe.exe out\usbprobe.obj coredll.lib corelibc.lib
popd

echo.
echo build complete (production app -> app\cpview\out, probes -> tools\*\out)
