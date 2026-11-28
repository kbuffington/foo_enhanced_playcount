@echo off
rem Builds and runs the ExportCore unit tests with the MSVC x64 toolchain.
setlocal
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSINSTALL=%%i"
call "%VSINSTALL%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1

cd /d "%~dp0"
if not exist build mkdir build
cl /nologo /std:c++17 /EHsc /W4 /utf-8 /I..\src\include /Fobuild\ /Fe:build\ExportCoreTests.exe ExportCoreTests.cpp ..\src\ExportCore.cpp || exit /b 1
build\ExportCoreTests.exe
