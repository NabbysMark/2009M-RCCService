@echo off
setlocal EnableExtensions
pushd "%~dp0" || exit /b 1
if not "%~1"=="" (
    echo Usage: build.bat
    goto failed
)
if not exist "out\obj" mkdir "out\obj" || goto failed
if not defined VCVARS set "VCVARS=%ProgramFiles%\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars32.bat"
if not exist "%VCVARS%" if exist "%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" (
    for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VCVARS=%%i\VC\Auxiliary\Build\vcvars32.bat"
)
if not exist "%VCVARS%" (
    echo Set VCVARS to the path of vcvars32.bat from Visual Studio C++ Build Tools.
    goto failed
)
if not defined VCPKG_ROOT if exist "%USERPROFILE%\vcpkg\installed\x86-windows\include\detours\detours.h" set "VCPKG_ROOT=%USERPROFILE%\vcpkg"
if not defined VCPKG_ROOT set "VCPKG_ROOT=%USERPROFILE%\Desktop\vcpkg"
if not defined DETOURS_INCLUDE set "DETOURS_INCLUDE=%VCPKG_ROOT%\installed\x86-windows\include\detours"
if not defined DETOURS_LIB set "DETOURS_LIB=%VCPKG_ROOT%\installed\x86-windows\lib"
if not exist "%DETOURS_INCLUDE%\detours.h" (
    echo Set DETOURS_INCLUDE to the directory containing detours.h.
    goto failed
)
if not exist "%DETOURS_LIB%\detours.lib" (
    echo Set DETOURS_LIB to the directory containing x86 detours.lib.
    goto failed
)
call "%VCVARS%" || goto failed
set "INCLUDE=%DETOURS_INCLUDE%;%INCLUDE%"
set "LIB=%DETOURS_LIB%;%LIB%"
set "CL=/nologo /std:c++17 /EHsc /O2 /MD /W3 /Isrc"
set "LINK=/MACHINE:X86 user32.lib advapi32.lib ole32.lib crypt32.lib gdiplus.lib ws2_32.lib"
rc /nologo /i resources /fo out\obj\service.res resources\service.rc || goto failed
cl /LD src\server.cpp out\obj\service.res d3d9.lib detours.lib /Foout\obj\server.obj /Feout\RCC.dll /link /DEF:src\RCC.def /IMPLIB:out\obj\RCC.lib || goto failed
echo Built "%CD%\out\RCC.dll"
popd
exit /b 0
:failed
popd
exit /b 1
