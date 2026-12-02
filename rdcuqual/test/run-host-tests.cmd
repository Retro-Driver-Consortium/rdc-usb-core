@echo off
rem run-host-tests.cmd - build and run the host-side unit tests.
rem
rem These run on the Windows build host, not in DOS or QEMU: nine suites
rem over the tool's host-buildable logic - test_mmiodiag (the PCIINFO -> text
rem logic in mmiodiag.c), test_verdict (verdict.c), test_route (route.c and
rem ..\..\src\xhci\xhci_pirq.c), test_sysinfo (sysinfo.c), test_stamp (stamp.c),
rem test_edd (edd.c), test_quirks (quirks.c), test_report (report.c) and
rem test_xhcicap (xhcicap.c), the last two with their DOS entry points stubbed
rem in the runner - most of which the QEMU matrix cannot reach
rem (SeaBIOS always leaves MSE set and the BAR assigned, and no emulated USB
rem controller has a PM capability). Seconds, no VM.
rem
rem Uses the same Open Watcom the RDCUQUAL build already requires, targeting
rem NT instead of DOS. Any C89 compiler works - the code under test has no
rem DOS dependency, which is the point of the mmiodiag.c split.

setlocal DisableDelayedExpansion
if "%WATCOM%"=="" set WATCOM=C:\WATCOM
set PATH=%WATCOM%\BINNT64;%WATCOM%\BINNT;%PATH%
set INCLUDE=%WATCOM%\H;%WATCOM%\H\NT;%~dp0..\..\src\include;%~dp0..\..\src\xhci

cd /d "%~dp0" || exit /b 1
wrc -q -r -bt=nt -i="%~dp0..\..\scripts" -fo=host-test.res "%~dp0..\..\scripts\host-test.rc" > host-test.rc.log 2>&1
set "RESOURCE_EXIT=%ERRORLEVEL%"
type host-test.rc.log
findstr /i /r /c:"\<warning:" /c:"\<warning[!]*[ 	][ 	]*RC[0-9][0-9]*[ 	]*:" /c:"\<warning[!]*[ 	][ 	]*[CDW][0-9][0-9]*[ 	]*:" /c:"\<warning[!]*[ 	][ 	]*LNK[0-9][0-9]*[ 	]*:" host-test.rc.log >nul
if not "%ERRORLEVEL%"=="1" goto builderr
if not "%RESOURCE_EXIT%"=="0" goto builderr

if exist test_mmiodiag.exe del test_mmiodiag.exe
wcl386 -bt=nt -q -zq -wx -za -otexan -fe=test_mmiodiag.exe host-test.res ^
    test_mmiodiag.c ..\mmiodiag.c
if errorlevel 1 goto builderr
if not exist test_mmiodiag.exe goto builderr

rem Absolute path: this host sets NoDefaultCurrentDirectoryInExePath, so a
rem bare exe name in the working directory is not found.
rem The exact test below is on purpose: a test that crashes exits with a
rem negative code (an access violation is C0000005h), which IF ERRORLEVEL 1
rem does not see.
call "%~dp0..\..\scripts\run-host-image.cmd" "%~dp0test_mmiodiag.exe"
if not "%errorlevel%"=="0" goto testfail

rem The xHCI verdict, C4's outcome, the C6/C8 gate and the exit
rem code (verdict.c), with the classifier it consults (mmiodiag.c).
if exist test_verdict.exe del test_verdict.exe
wcl386 -bt=nt -q -zq -wx -za -otexan -fe=test_verdict.exe host-test.res ^
    test_verdict.c ..\verdict.c ..\mmiodiag.c
if errorlevel 1 goto builderr
if not exist test_verdict.exe goto builderr
call "%~dp0..\..\scripts\run-host-image.cmd" "%~dp0test_verdict.exe"
if not "%errorlevel%"=="0" goto testfail

rem The routing report, with the driver's reviewed-pair table
rem (..\..\src\xhci\xhci_pirq.c) built as the driver's own host suites build it.
if exist test_route.exe del test_route.exe
wcl386 -bt=nt -q -zq -wx -za -otexan -DXHCI_HOST_TEST -fe=test_route.exe host-test.res ^
    test_route.c ..\route.c ..\..\src\xhci\xhci_pirq.c
if errorlevel 1 goto builderr
if not exist test_route.exe goto builderr
call "%~dp0..\..\scripts\run-host-image.cmd" "%~dp0test_route.exe"
if not "%errorlevel%"=="0" goto testfail

rem The system description - SMBIOS entry points and tables
rem (valid, 3.0, truncated, garbled, strings missing), CPUID text, and no
rem serial, UUID, asset tag, SKU or part number in any printed line.
rem The code under test is built -za (strict C89) as the others are; the
rem test itself is not, because it includes windows.h for the guard page
rem (VirtualAlloc/VirtualProtect) that makes any read past a window fault.
if exist test_sysinfo.exe del test_sysinfo.exe
wcc386 -bt=nt -q -zq -wx -za -otexan -fo=sysinfo.obj ..\sysinfo.c
if errorlevel 1 goto builderr
wcl386 -bt=nt -q -zq -wx -otexan -fe=test_sysinfo.exe host-test.res ^
    test_sysinfo.c sysinfo.obj
if errorlevel 1 goto builderr
if not exist test_sysinfo.exe goto builderr
call "%~dp0..\..\scripts\run-host-image.cmd" "%~dp0test_sysinfo.exe"
if not "%errorlevel%"=="0" goto testfail

rem The --log-stamp name (stamp.c) - months 1 to 12 as one hex
rem digit, midnight, the next free letter, all 26 taken, a bad clock.
if exist test_stamp.exe del test_stamp.exe
wcl386 -bt=nt -q -zq -wx -za -otexan -fe=test_stamp.exe host-test.res ^
    test_stamp.c ..\stamp.c
if errorlevel 1 goto builderr
if not exist test_stamp.exe goto builderr
call "%~dp0..\..\scripts\run-host-image.cmd" "%~dp0test_stamp.exe"
if not "%errorlevel%"=="0" goto testfail

rem --edd (edd.c) - the order of its calls through fake
rem operations, the EDD 3.0 decode (SeaBIOS's 1Ah answer, both layouts, the
rem checksum, a guard overrun, failed calls), no serial number printed, and
rem no read past the buffer (a guard page, so built without -za like
rem test_sysinfo).
if exist test_edd.exe del test_edd.exe
wcc386 -bt=nt -q -zq -wx -za -otexan -fo=edd.obj ..\edd.c
if errorlevel 1 goto builderr
wcl386 -bt=nt -q -zq -wx -otexan -fe=test_edd.exe host-test.res test_edd.c edd.obj
if errorlevel 1 goto builderr
if not exist test_edd.exe goto builderr
call "%~dp0..\..\scripts\run-host-image.cmd" "%~dp0test_edd.exe"
if not "%errorlevel%"=="0" goto testfail

rem The quirk table (quirks.c) - the
rem ids per quirk, the vendor-wide rows, and the HCIVERSION floor note.
if exist test_quirks.exe del test_quirks.exe
wcl386 -bt=nt -q -zq -wx -za -otexan -fe=test_quirks.exe host-test.res ^
    test_quirks.c ..\quirks.c
if errorlevel 1 goto builderr
if not exist test_quirks.exe goto builderr
rem The two suites written new here - test_report (report.c's Tier D fact
rem sheet) and test_xhcicap (xhcicap.c's DPMI packing, BAR0 map, Tier B reads
rem and port pairing) - run after test_quirks, the last of the arrived seven,
rem on its line: the arrival check swaps a script's line whole for one line,
rem so both builds and runs are chained on test_quirks's run with &&, which
rem stops at the first step that exits non-zero and leaves its exit for the
rem check line below (an if in a & chain skips the rest of the line, so no if
rem or goto is chained; the stale exes are removed by the cleanup below). The
rem check line is then reached only when all three suites exited 0.
call "%~dp0..\..\scripts\run-host-image.cmd" "%~dp0test_quirks.exe" && wcl386 -bt=nt -q -zq -wx -za -otexan -DXHCI_HOST_TEST -fe=test_report.exe host-test.res test_report.c ..\report.c ..\quirks.c ..\route.c ..\mmiodiag.c ..\verdict.c ..\..\src\xhci\xhci_pirq.c && call "%~dp0..\..\scripts\run-host-image.cmd" "%~dp0test_report.exe" && wcl386 -bt=nt -q -zq -wx -za -otexan -fe=test_xhcicap.exe host-test.res test_xhcicap.c ..\xhcicap.c ..\mmiodiag.c && call "%~dp0..\..\scripts\run-host-image.cmd" "%~dp0test_xhcicap.exe"
if not "%errorlevel%"=="0" goto testfail

echo.
echo Host tests PASSED.
call :cleanup
endlocal
exit /b 0

:builderr
echo.
echo ERROR: could not build the host tests (Watcom at %WATCOM%?).
call :cleanup
endlocal
exit /b 1

:testfail
echo.
echo Host tests FAILED - see the FAIL lines above.
call :cleanup
endlocal
exit /b 1

:cleanup
if exist test_mmiodiag.exe del test_mmiodiag.exe
if exist test_mmiodiag.obj del test_mmiodiag.obj
if exist mmiodiag.obj del mmiodiag.obj
if exist test_route.exe del test_route.exe
if exist test_route.obj del test_route.obj
if exist route.obj del route.obj
if exist test_verdict.exe del test_verdict.exe
if exist test_verdict.obj del test_verdict.obj
if exist verdict.obj del verdict.obj
if exist xhci_pirq.obj del xhci_pirq.obj
if exist test_sysinfo.exe del test_sysinfo.exe
if exist test_sysinfo.obj del test_sysinfo.obj
if exist sysinfo.obj del sysinfo.obj
if exist test_stamp.exe del test_stamp.exe
if exist test_stamp.obj del test_stamp.obj
if exist stamp.obj del stamp.obj
if exist test_quirks.exe del test_quirks.exe
if exist test_quirks.obj del test_quirks.obj
if exist quirks.obj del quirks.obj
if exist test_edd.exe del test_edd.exe
if exist test_edd.obj del test_edd.obj
if exist host-test.rc.log del host-test.rc.log
if exist host-test.res del host-test.res & if exist edd.obj del edd.obj & if exist test_report.exe del test_report.exe & if exist test_report.obj del test_report.obj & if exist report.obj del report.obj & if exist test_xhcicap.exe del test_xhcicap.exe & if exist test_xhcicap.obj del test_xhcicap.obj & if exist xhcicap.obj del xhcicap.obj
goto :eof
