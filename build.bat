@echo off
rem =====================================================================
rem  build.bat - build the veloster-link Windows CE / MIPSII programs with
rem  the Microsoft eMbedded Visual C++ 4.0 (SP2) MIPS command-line toolchain.
rem  Set EVC4 to your eVC4 install root first. See docs\BUILD(.en).md.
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
set "DSHOW=ole32.lib oleaut32.lib uuid.lib"
set "ROOT=%~dp0"

echo === app\cplink (dongle transport + protocol + sinks; linked into cpview and cpushtest) ===
pushd "%ROOT%app\cplink" & if not exist out mkdir out
for %%M in (cpusb cplink cpaudio cppush cplog) do clmips.exe %CFLAGS% /Foout\%%M.obj %%M.c
popd
set "CPLINK=%ROOT%app\cplink\out\cpusb.obj %ROOT%app\cplink\out\cplink.obj %ROOT%app\cplink\out\cpaudio.obj %ROOT%app\cplink\out\cppush.obj %ROOT%app\cplink\out\cplog.obj"

echo === app\cpview (production slot app: standby + slot citizen + audio + DShow video + dongle link) ===
pushd "%ROOT%app\cpview" & if not exist out mkdir out
rem citizen variant (-D CPVIEW_DEFAULT_TYPHON): installed as the factory source-slot app
clmips.exe %CFLAGS% /D CPVIEW_DEFAULT_TYPHON /I..\cplink /Foout\cpview_typhon.obj cpview.c && link.exe %LFLAGS% /OUT:out\cpview_typhon.exe out\cpview_typhon.obj %CPLINK% %DSHOW% coredll.lib corelibc.lib
rem passive/diagnostic variant
clmips.exe %CFLAGS% /I..\cplink /Foout\cpview.obj cpview.c && link.exe %LFLAGS% /OUT:out\cpview.exe out\cpview.obj %CPLINK% %DSHOW% coredll.lib corelibc.lib
popd

echo === tools\cpvid (DirectShow decode/render probe) ===
pushd "%ROOT%tools\cpvid" & if not exist out mkdir out
clmips.exe %CFLAGS% /Foout\cpvid.obj cpvid.c && link.exe %LFLAGS% /OUT:out\cpvid.exe out\cpvid.obj %DSHOW% coredll.lib corelibc.lib
popd

echo === tools\audiotest (audio-source finder) ===
pushd "%ROOT%tools\audiotest" & if not exist out mkdir out
clmips.exe %CFLAGS% /Foout\audiotest.obj audiotest.c && link.exe %LFLAGS% /OUT:out\audiotest.exe out\audiotest.obj coredll.lib corelibc.lib
popd

echo === tools\usbprobe (USB / DShow / process probe) ===
pushd "%ROOT%tools\usbprobe" & if not exist out mkdir out
clmips.exe %CFLAGS% /Foout\usbprobe.obj usbprobe.c && link.exe %LFLAGS% /OUT:out\usbprobe.exe out\usbprobe.obj coredll.lib corelibc.lib
popd

echo === tools\cpushtest (dongle-free DShow push-source / decoder media-type check) ===
pushd "%ROOT%tools\cpushtest" & if not exist out mkdir out
clmips.exe %CFLAGS% /I..\..\app\cplink /Foout\cpushtest.obj cpushtest.c && link.exe %LFLAGS% /OUT:out\cpushtest.exe out\cpushtest.obj "%ROOT%app\cplink\out\cppush.obj" "%ROOT%app\cplink\out\cplog.obj" %DSHOW% coredll.lib corelibc.lib
popd

echo === tools\cphook (MatMessage.dll - kronos ISV hook for hard keys) ===
pushd "%ROOT%tools\cphook" & if not exist out mkdir out
clmips.exe %CFLAGS% /Foout\cphook.obj cphook.c && link.exe /nologo /SUBSYSTEM:WINDOWSCE,4.20 /MACHINE:MIPS /NODEFAULTLIB:oldnames.lib /DLL /ENTRY:DllMain /EXPORT:MatM_CopyData /OUT:out\MatMessage.dll out\cphook.obj coredll.lib corelibc.lib
popd

echo === tools\isvdeploy (one-tap ISV install/remove) ===
pushd "%ROOT%tools\isvdeploy" & if not exist out mkdir out
clmips.exe %CFLAGS% /Foout\isv_install.obj isv_install.c && link.exe %LFLAGS% /OUT:out\isv_install.exe out\isv_install.obj coredll.lib corelibc.lib
clmips.exe %CFLAGS% /Foout\isv_remove.obj isv_remove.c && link.exe %LFLAGS% /OUT:out\isv_remove.exe out\isv_remove.obj coredll.lib corelibc.lib
popd

echo.
echo build complete (production app -> app\cpview\out\cpview_typhon.exe; tools -> tools\*\out)
