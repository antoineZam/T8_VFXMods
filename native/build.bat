@echo off
rem Builds build\MishimaSparks.asi with the Visual Studio C++ build tools (2019 or later, x64).
rem   build.bat        the mod
rem   build.bat test   also the tests: build\static_scan.exe (the load-time pattern scans on the game exe on disk),
rem                    build\hook_test.exe (the vtable hook), build\perfect_test.exe (run by tests\check_perfect.py),
rem                    build\decide_test.exe (the spark decision), build\settings_test.exe (MishimaSparks.ini),
rem                    build\schedule_test.exe (when the effects appear), build\rollback_test.exe (rollbacks),
rem                    build\datacheck_test.exe (the player data check of the safe mode)
rem   build.bat package  the mod and the tests, then package.ps1: runs the tests and makes the release zip
rem                      dist\MishimaSparks-<version>.zip (with build\default_ini.exe writing its MishimaSparks.ini)
setlocal
cd /d "%~dp0"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (echo error: Visual Studio Build Tools not found ^(no vswhere.exe^) & exit /b 1)
set "VSDIR="
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR (echo error: no Visual Studio with the C++ x64 build tools & exit /b 1)
set "PATH=%PATH%;%ProgramFiles(x86)%\Microsoft Visual Studio\Installer"
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
if not exist build\obj mkdir build\obj
set "CFLAGS=/nologo /std:c++17 /O2 /MT /EHsc /W4 /WX /Zi /DNDEBUG /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX"
rc /nologo /fo build\obj\MishimaSparks.res src\MishimaSparks.rc || exit /b 1
cl %CFLAGS% /Fo:build\obj\ /Fd:build\obj\ src\*.cpp build\obj\MishimaSparks.res /LD /Fe:build\MishimaSparks.asi ^
   /link /INCREMENTAL:NO /DEBUG /OPT:REF /OPT:ICF /PDB:build\MishimaSparks.pdb kernel32.lib version.lib || exit /b 1
echo built %CD%\build\MishimaSparks.asi
if /i "%~1"=="test" goto tests
if /i "%~1"=="package" goto tests
exit /b 0
:tests
if not exist build\test mkdir build\test
cl %CFLAGS% /Fo:build\test\ /Fd:build\test\ tests\static_scan.cpp src\mem.cpp src\ue.cpp src\game.cpp ^
   /Fe:build\static_scan.exe /link /INCREMENTAL:NO kernel32.lib || exit /b 1
cl %CFLAGS% /Fo:build\test\ /Fd:build\test\ tests\hook_test.cpp src\hook.cpp src\mem.cpp ^
   /Fe:build\hook_test.exe /link /INCREMENTAL:NO kernel32.lib || exit /b 1
cl %CFLAGS% /Fo:build\test\ /Fd:build\test\ tests\perfect_test.cpp src\track.cpp src\mem.cpp src\log.cpp ^
   /Fe:build\perfect_test.exe /link /INCREMENTAL:NO kernel32.lib || exit /b 1
cl %CFLAGS% /Fo:build\test\ /Fd:build\test\ tests\decide_test.cpp src\rules.cpp src\track.cpp src\mem.cpp src\log.cpp ^
   /Fe:build\decide_test.exe /link /INCREMENTAL:NO kernel32.lib || exit /b 1
cl %CFLAGS% /Fo:build\test\ /Fd:build\test\ tests\settings_test.cpp src\settings.cpp src\rules.cpp src\track.cpp ^
   src\mem.cpp src\log.cpp /Fe:build\settings_test.exe /link /INCREMENTAL:NO kernel32.lib || exit /b 1
cl %CFLAGS% /Fo:build\test\ /Fd:build\test\ tests\schedule_test.cpp src\effects.cpp src\fighters.cpp src\ue.cpp ^
   src\settings.cpp src\rules.cpp src\track.cpp src\mem.cpp src\log.cpp ^
   /Fe:build\schedule_test.exe /link /INCREMENTAL:NO kernel32.lib || exit /b 1
cl %CFLAGS% /Fo:build\test\ /Fd:build\test\ tests\rollback_test.cpp src\track.cpp src\mem.cpp src\log.cpp ^
   /Fe:build\rollback_test.exe /link /INCREMENTAL:NO kernel32.lib || exit /b 1
cl %CFLAGS% /Fo:build\test\ /Fd:build\test\ tests\datacheck_test.cpp src\track.cpp src\mem.cpp src\log.cpp ^
   /Fe:build\datacheck_test.exe /link /INCREMENTAL:NO kernel32.lib || exit /b 1
echo built the tests in %CD%\build
if /i not "%~1"=="package" exit /b 0
cl %CFLAGS% /Fo:build\test\ /Fd:build\test\ tools\default_ini.cpp src\settings.cpp src\rules.cpp src\track.cpp ^
   src\mem.cpp src\log.cpp /Fe:build\default_ini.exe /link /INCREMENTAL:NO kernel32.lib || exit /b 1
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0package.ps1" || exit /b 1
