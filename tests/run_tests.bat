@echo off
rem Builds and runs the standalone unit tests with the MSVC x64 toolchain.
setlocal
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSINSTALL=%%i"
call "%VSINSTALL%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1

cd /d "%~dp0"
if not exist build mkdir build
cl /nologo /W3 /utf-8 /I..\src /I..\src\include /c /Fobuild\miniz_impl.obj ..\src\miniz_impl.c || exit /b 1
cl /nologo /std:c++17 /EHsc /W4 /utf-8 /I..\src\include /Fobuild\ /Fe:build\ExportCoreTests.exe ExportCoreTests.cpp ..\src\ExportCore.cpp build\miniz_impl.obj || exit /b 1
cl /nologo /std:c++17 /EHsc /W4 /utf-8 /I..\src\include /Fobuild\ /Fe:build\ImportCoreTests.exe ImportCoreTests.cpp ..\src\ImportCore.cpp ..\src\ExportCore.cpp build\miniz_impl.obj || exit /b 1
cl /nologo /std:c++17 /EHsc /W4 /utf-8 /I..\src\include /Fobuild\ /Fe:build\ListenBrainzSyncTests.exe ListenBrainzSyncTests.cpp ..\src\ListenBrainzSync.cpp ..\src\ImportCore.cpp ..\src\ExportCore.cpp build\miniz_impl.obj || exit /b 1
build\ExportCoreTests.exe || exit /b 1
build\ImportCoreTests.exe || exit /b 1
build\ListenBrainzSyncTests.exe
