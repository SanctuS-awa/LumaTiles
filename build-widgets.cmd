@echo off
setlocal
cd /d "%~dp0"
if not defined VSCMD_VER (
  for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do call "%%i\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64 -no_logo
)
if not defined VSCMD_VER exit /b 1
cmake -S . -B integrated -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TRY_COMPILE_CONFIGURATION=Release || exit /b 1
cmake --build integrated -j 8 || exit /b 1
ctest --test-dir integrated --output-on-failure || exit /b 1
cmake --install integrated --prefix artifacts\LumaTiles-v0.1.0-win-x64 || exit /b 1
