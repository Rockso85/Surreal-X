@echo off
setlocal EnableDelayedExpansion

set VCVARS=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat
if not exist "%VCVARS%" (
    echo [build] vcvars64.bat not found at %VCVARS%
    exit /b 1
)
call "%VCVARS%" >nul
if errorlevel 1 (
    echo [build] vcvars64 failed
    exit /b 1
)

cd /d "%~dp0"
if not exist out mkdir out

echo [build] compiling UWP host...
cl /nologo /ZW /EHsc /MD /O2 /W3 ^
   /DUNICODE /D_UNICODE /DWINAPI_FAMILY=WINAPI_FAMILY_APP /D_WIN32_WINNT=0x0A00 ^
   /I src ^
   src\main.cpp src\App.cpp ^
   /Fe:out\SurrealUWP.exe /Fo:out\ ^
   /link /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup ^
   /MACHINE:x64 ^
   d3d11.lib dxgi.lib windowsapp.lib runtimeobject.lib

if errorlevel 1 (
    echo [build] FAILED
    exit /b 1
)

echo [build] OK - out\SurrealUWP.exe
dir /b out\SurrealUWP.exe
exit /b 0
