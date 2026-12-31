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
set "FAIL="

echo === app\cplink (dongle transport + protocol + sinks; linked into cpview and cpushtest) ===
pushd "%ROOT%app\cplink" & if not exist out mkdir out
for %%M in (cpusb cplink cpaudio cpmic cppush cplog cpscreen cpite cplayer cprear cpgps cpcap cpvideo) do clmips.exe %CFLAGS% /Foout\%%M.obj %%M.c || set FAIL=1
popd
pushd "%ROOT%app\cpdec" & if not exist out mkdir out
clmips.exe %CFLAGS% /Foout\cpdec_load.obj cpdec_load.c || set FAIL=1
popd
rem cpdec.dll itself is made by app\cpdec\build.sh (clang, in WSL/Linux/macOS); see docs\BUILD(.en).md
set "CPLINK=%ROOT%app\cplink\out\cpusb.obj %ROOT%app\cplink\out\cplink.obj %ROOT%app\cplink\out\cpaudio.obj %ROOT%app\cplink\out\cpmic.obj %ROOT%app\cplink\out\cppush.obj %ROOT%app\cplink\out\cplog.obj %ROOT%app\cplink\out\cpscreen.obj %ROOT%app\cplink\out\cpite.obj %ROOT%app\cplink\out\cplayer.obj %ROOT%app\cplink\out\cprear.obj %ROOT%app\cplink\out\cpgps.obj %ROOT%app\cplink\out\cpcap.obj %ROOT%app\cplink\out\cpvideo.obj %ROOT%app\cpdec\out\cpdec_load.obj"

echo === app\cpusbd (kernel driver for the dongle, CPD1:) ===
pushd "%ROOT%app\cpusbd" & if not exist out mkdir out
set "CPDEXP=/EXPORT:CPD_Init /EXPORT:CPD_Deinit /EXPORT:CPD_Open /EXPORT:CPD_Close /EXPORT:CPD_Read /EXPORT:CPD_Write /EXPORT:CPD_Seek /EXPORT:CPD_IOControl"
clmips.exe %CFLAGS% /Foout\cpusbd.obj cpusbd.c && link.exe /nologo /SUBSYSTEM:WINDOWSCE,4.20 /MACHINE:MIPS /NODEFAULTLIB /DLL /ENTRY:DllMain %CPDEXP% /MAP:out\cpusbd.map /OUT:out\cpusbd.dll out\cpusbd.obj coredll.lib || set FAIL=1
popd

echo === tools\cphook (MatMessage.dll - kronos ISV hook for hard keys) ===
pushd "%ROOT%tools\cphook" & if not exist out mkdir out
clmips.exe %CFLAGS% /Foout\cphook.obj cphook.c && link.exe /nologo /SUBSYSTEM:WINDOWSCE,4.20 /MACHINE:MIPS /NODEFAULTLIB:oldnames.lib /DLL /ENTRY:DllMain /EXPORT:MatM_CopyData /OUT:out\MatMessage.dll out\cphook.obj coredll.lib corelibc.lib || set FAIL=1
popd

echo === app\cpview (production slot app: standby + slot citizen + audio + DShow video + dongle link) ===
pushd "%ROOT%app\cpview" & if not exist out mkdir out
rem citizen variant (-D CPVIEW_DEFAULT_TYPHON): installed as the factory source-slot app. It carries the DLLs it needs.
powershell -NoProfile -ExecutionPolicy Bypass -File "%ROOT%tools\embed\embed.ps1" out\dlls.c "g_cpdecDll=%ROOT%app\cpdec\out\cpdec.dll" "g_cpusbdDll=%ROOT%app\cpusbd\out\cpusbd.dll" "g_hookDll=%ROOT%tools\cphook\out\MatMessage.dll" || set FAIL=1
clmips.exe %CFLAGS% /Foout\dlls.obj out\dlls.c || set FAIL=1
clmips.exe %CFLAGS% /Foout\ui.obj ui.c || set FAIL=1
clmips.exe %CFLAGS% /D CPVIEW_DEFAULT_TYPHON /I..\cplink /Foout\cpview_typhon.obj cpview.c && link.exe %LFLAGS% /OUT:out\cpview_typhon.exe out\cpview_typhon.obj out\ui.obj out\dlls.obj %CPLINK% %DSHOW% coredll.lib corelibc.lib || set FAIL=1
rem passive/diagnostic variant
clmips.exe %CFLAGS% /I..\cplink /Foout\cpview.obj cpview.c && link.exe %LFLAGS% /OUT:out\cpview.exe out\cpview.obj out\ui.obj %CPLINK% %DSHOW% coredll.lib corelibc.lib || set FAIL=1
popd

echo === tools\cpvid (DirectShow decode/render probe) ===
pushd "%ROOT%tools\cpvid" & if not exist out mkdir out
clmips.exe %CFLAGS% /Foout\cpvid.obj cpvid.c && link.exe %LFLAGS% /OUT:out\cpvid.exe out\cpvid.obj %DSHOW% coredll.lib corelibc.lib || set FAIL=1
popd

echo === tools\audiotest (audio-source finder) ===
pushd "%ROOT%tools\audiotest" & if not exist out mkdir out
clmips.exe %CFLAGS% /Foout\audiotest.obj audiotest.c && link.exe %LFLAGS% /OUT:out\audiotest.exe out\audiotest.obj coredll.lib corelibc.lib || set FAIL=1
popd

echo === tools\pcmtest (the app's own sound output, without the dongle) ===
pushd "%ROOT%tools\pcmtest" & if not exist out mkdir out
clmips.exe %CFLAGS% /Foout\pcmtest.obj pcmtest.c && link.exe %LFLAGS% /OUT:out\pcmtest.exe out\pcmtest.obj "%ROOT%app\cplink\out\cpaudio.obj" "%ROOT%app\cplink\out\cplog.obj" coredll.lib corelibc.lib || set FAIL=1
popd

echo === tools\usbprobe (USB / DShow / process probe) ===
pushd "%ROOT%tools\usbprobe" & if not exist out mkdir out
clmips.exe %CFLAGS% /Foout\usbprobe.obj usbprobe.c && link.exe %LFLAGS% /OUT:out\usbprobe.exe out\usbprobe.obj coredll.lib corelibc.lib || set FAIL=1
popd

echo === tools\cpushtest (dongle-free DShow push-source / decoder media-type check) ===
pushd "%ROOT%tools\cpushtest" & if not exist out mkdir out
clmips.exe %CFLAGS% /I..\..\app\cplink /Foout\cpushtest.obj cpushtest.c && link.exe %LFLAGS% /OUT:out\cpushtest.exe out\cpushtest.obj "%ROOT%app\cplink\out\cppush.obj" "%ROOT%app\cplink\out\cplog.obj" %DSHOW% coredll.lib corelibc.lib || set FAIL=1
popd

echo === tools\cpdectest (software decoder: right and fast enough on the unit?) ===
pushd "%ROOT%tools\cpdectest" & if not exist out mkdir out
clmips.exe %CFLAGS% /Foout\cpdectest.obj cpdectest.c && link.exe %LFLAGS% /OUT:out\cpdectest.exe out\cpdectest.obj "%ROOT%app\cplink\out\cpscreen.obj" "%ROOT%app\cpdec\out\cpdec_load.obj" "%ROOT%app\cplink\out\cplog.obj" coredll.lib corelibc.lib || set FAIL=1
if exist "%ROOT%app\cpdec\out\cpdec.dll" copy /y "%ROOT%app\cpdec\out\cpdec.dll" out\cpdec_t.dll >nul
popd

echo === tools\itetest (colour conversion and scaling by the chip: enough for 60 pictures a second?) ===
pushd "%ROOT%tools\itetest" & if not exist out mkdir out
clmips.exe %CFLAGS% /Foout\itetest.obj itetest.c && link.exe %LFLAGS% /OUT:out\itetest.exe out\itetest.obj "%ROOT%app\cplink\out\cplayer.obj" "%ROOT%app\cplink\out\cprear.obj" "%ROOT%app\cplink\out\cpite.obj" "%ROOT%app\cplink\out\cpscreen.obj" "%ROOT%app\cpdec\out\cpdec_load.obj" "%ROOT%app\cplink\out\cplog.obj" coredll.lib corelibc.lib || set FAIL=1
popd

echo === tools\reartest (does the colour conversion by the chip get out of the way of the rear camera?) ===
pushd "%ROOT%tools\reartest" & if not exist out mkdir out
clmips.exe %CFLAGS% /Foout\reartest.obj reartest.c && link.exe %LFLAGS% /OUT:out\reartest.exe out\reartest.obj "%ROOT%app\cplink\out\cprear.obj" "%ROOT%app\cplink\out\cplayer.obj" "%ROOT%app\cplink\out\cpite.obj" "%ROOT%app\cplink\out\cpscreen.obj" "%ROOT%app\cpdec\out\cpdec_load.obj" "%ROOT%app\cplink\out\cplog.obj" coredll.lib corelibc.lib || set FAIL=1
popd

echo === tools\cpusbtest (step-by-step check of the dongle driver) ===
pushd "%ROOT%tools\cpusbtest" & if not exist out mkdir out
clmips.exe %CFLAGS% /Foout\cpusbtest.obj cpusbtest.c && link.exe %LFLAGS% /OUT:out\cpusbtest.exe out\cpusbtest.obj "%ROOT%app\cplink\out\cpusb.obj" "%ROOT%app\cplink\out\cplog.obj" coredll.lib corelibc.lib || set FAIL=1
popd

echo === tools\mictest (microphone, without the dongle) ===
pushd "%ROOT%tools\mictest" & if not exist out mkdir out
clmips.exe %CFLAGS% /Foout\mictest.obj mictest.c && link.exe %LFLAGS% /OUT:out\mictest.exe out\mictest.obj "%ROOT%app\cplink\out\cpmic.obj" "%ROOT%app\cplink\out\cplog.obj" coredll.lib corelibc.lib || set FAIL=1
popd

echo === tools\gpsprobe (car position, read-only) ===
pushd "%ROOT%tools\gpsprobe" & if not exist out mkdir out
clmips.exe %CFLAGS% /Foout\gpsprobe.obj gpsprobe.c && link.exe %LFLAGS% /OUT:out\gpsprobe.exe out\gpsprobe.obj coredll.lib corelibc.lib || set FAIL=1
popd

echo === tools\isvdeploy (one-tap ISV install/remove) ===
pushd "%ROOT%tools\isvdeploy" & if not exist out mkdir out
clmips.exe %CFLAGS% /Foout\isv_install.obj isv_install.c && link.exe %LFLAGS% /OUT:out\isv_install.exe out\isv_install.obj coredll.lib corelibc.lib || set FAIL=1
clmips.exe %CFLAGS% /Foout\isv_remove.obj isv_remove.c && link.exe %LFLAGS% /OUT:out\isv_remove.exe out\isv_remove.obj coredll.lib corelibc.lib || set FAIL=1
popd

echo.
if defined FAIL ( echo BUILD FAILED - see the errors above & exit /b 1 )
if not exist "%ROOT%app\cpdec\out\cpdec.dll" echo NOTE: app\cpdec\out\cpdec.dll is missing - run app\cpdec\build.sh and build again, or cpview has NO PICTURE
echo build complete. production app: app\cpview\out\cpview_typhon.exe, tools: tools\*\out
