@echo off
REM Configure + build with clang-cl + Ninja inside a VS x64 environment.
REM Usage: scripts\build.cmd [extra cmake args]
REM Refuses a runtime that is not the pinned commit plus this branch's patch
REM (setup_runtime.py --check). GT5P_RUNTIME_CHECK=0 skips that, for example
REM while editing the runtime before its patch is refreshed.
REM GT5P_CONFIGURE_ONLY=1 stops after CMake has configured build\.
setlocal
REM PS3RECOMP_DIR defaults to a checkout used only by this port. Building
REM against a copy keeps a half-finished edit in a shared ps3recomp tree from
REM breaking this build, and vice versa.
if "%PS3RECOMP_DIR%"=="" set PS3RECOMP_DIR=%~dp0..\..\ps3recomp-tourline5
if "%GT5P_RUNTIME_CHECK%"=="0" goto runtime_unchecked
set "PT5_PYTHON=%~dp0..\.venv\Scripts\python.exe"
if not exist "%PT5_PYTHON%" set "PT5_PYTHON=python"
"%PT5_PYTHON%" "%~dp0setup_runtime.py" --check --path "%PS3RECOMP_DIR%"
if errorlevel 1 (
  echo build.cmd: stopped, the runtime check failed. GT5P_RUNTIME_CHECK=0 builds anyway. 1>&2
  exit /b 1
)
goto runtime_ready
:runtime_unchecked
echo build.cmd: WARNING: runtime check skipped, GT5P_RUNTIME_CHECK=0: "%PS3RECOMP_DIR%"
:runtime_ready
set "PATH=C:\Program Files (x86)\Microsoft Visual Studio\Installer;%PATH%"
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
cmake -S "%~dp0.." -B "%~dp0..\build" -G Ninja ^
  -DPS3RECOMP_DIR="%PS3RECOMP_DIR:\=/%" ^
  -DCMAKE_BUILD_TYPE=Release ^
  -DGT5P_PGO_AUTO=ON ^
  -DCMAKE_C_COMPILER="C:/Program Files/LLVM/bin/clang-cl.exe" ^
  -DCMAKE_CXX_COMPILER="C:/Program Files/LLVM/bin/clang-cl.exe" %* || exit /b 1
if "%GT5P_CONFIGURE_ONLY%"=="1" exit /b 0
cmake --build "%~dp0..\build" || exit /b 1
