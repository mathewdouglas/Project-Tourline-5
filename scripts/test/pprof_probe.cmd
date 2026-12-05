@echo off
REM Build and run scripts\test\pprof_probe.cpp (span accounting of src\gt5p_pprof.cpp).
REM Usage: scripts\test\pprof_probe.cmd   (PS3RECOMP_DIR = the runtime, for ps3emu/pprof.h)
set "PATH=C:\Program Files (x86)\Microsoft Visual Studio\Installer;%PATH%"
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
if "%PS3RECOMP_DIR%"=="" set PS3RECOMP_DIR=%~dp0..\..\..\ps3recomp-tourline5
set "OUT=%~dp0..\..\scratch\pprof_test"
if not exist "%OUT%" mkdir "%OUT%"
pushd "%OUT%"
"C:\Program Files\LLVM\bin\clang-cl.exe" /nologo /O2 /EHsc /std:c++17 /D_CRT_SECURE_NO_WARNINGS /I"%PS3RECOMP_DIR%\include" "%~dp0pprof_probe.cpp" /Fe:pprof_probe.exe
if errorlevel 1 (popd & exit /b 1)
.\pprof_probe.exe
set R=%ERRORLEVEL%
popd
exit /b %R%
