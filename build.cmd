@echo off
setlocal
cd /d "%~dp0"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto missing
for /f "usebackq tokens=*" %%I in (`"%VSWHERE%" -latest -products * -property installationPath`) do set "VSROOT=%%I"
if not defined VSROOT if exist "%ProgramFiles%\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars32.bat" set "VSROOT=%ProgramFiles%\Microsoft Visual Studio\18\Community"
if not defined VSROOT goto missing
call "%VSROOT%\VC\Auxiliary\Build\vcvars32.bat" || exit /b 1
if not exist build mkdir build
pushd build
set "FLAGS=/nologo /std:c++17 /EHsc /O2 /MT /W3"
set "LIBS=dsound.lib dxguid.lib user32.lib ole32.lib uuid.lib"
cl %FLAGS% /LD ..\AudioSwitch.cpp %LIBS% /link /out:BAFix.asi || exit /b 1
if /i "%~1"=="test" (
  cl %FLAGS% ..\test.cpp %LIBS% || exit /b 1
  test.exe || exit /b 1
)
popd
echo OK - Source\build\BAFix.asi
exit /b 0
:missing
echo Install Visual Studio C++ x86 build tools and Windows SDK.
exit /b 1

