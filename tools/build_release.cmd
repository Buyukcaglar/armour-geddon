@echo off
rem build_release.cmd - the public Windows release: the program without the game built in
rem (-DAG_GAME_FILES=), packed as build\cmake-release\armour-geddon-<version>-win64.zip.
rem The player's copy is read from its own folder (--game-dir, or the folder chosen at the
rem first start). Needs Visual Studio 2022 or later with the C++ tools, CMake and Ninja,
rem and the generated build\recomp\*_blocks.c (see README).
rem
rem   tools\build_release.cmd
setlocal
if not defined VSCMD_VER (
    for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -property installationPath`) do set "VSDIR=%%i"
)
if not defined VSCMD_VER call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
cd /d %~dp0..
cmake -S . -B build\cmake-release -G Ninja -DCMAKE_BUILD_TYPE=Release -DAG_GAME_FILES= || exit /b 1
cmake --build build\cmake-release || exit /b 1
cmake --build build\cmake-release --target package || exit /b 1
