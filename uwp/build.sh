#!/usr/bin/env bash
# Builds the UWP spike exe.
# - No vcvars64.bat: it hangs on this machine, so MSVC/SDK paths are set directly.
# - No /ZW (C++/CX): this install has no x64 store platform.winmd, so C++/CX x64
#   cannot compile. The app uses C++/WinRT with a generated projection instead.
set -uo pipefail
cd "$(dirname "$0")" || exit 1

# Without this, Git Bash rewrites /nologo, /MD, /std:c++17 ... into Windows paths
# before cl.exe sees them. This silently disabled /ZW earlier.
export MSYS2_ARG_CONV_EXCL='*'

VC_VER="14.44.35207"
SDK_VER="10.0.26100.0"
VC="/c/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/VC/Tools/MSVC/$VC_VER"
SDK="/c/Program Files (x86)/Windows Kits/10"

if [ ! -x "$VC/bin/Hostx64/x64/cl.exe" ]; then
    echo "[build] cl.exe not found at $VC" >&2
    exit 1
fi
if [ ! -d generated/winrt ]; then
    echo "[build] generated/winrt missing - run the cppwinrt generation step" >&2
    exit 1
fi

w() { cygpath -w "$1"; }

export INCLUDE="$(w "$VC/include");$(w "$SDK/Include/$SDK_VER/ucrt");$(w "$SDK/Include/$SDK_VER/um");$(w "$SDK/Include/$SDK_VER/shared");$(w "$SDK/Include/$SDK_VER/winrt");$(w "$PWD/generated");$(w "$PWD/src")"
export LIB="$(w "$VC/lib/x64/store");$(w "$SDK/Lib/$SDK_VER/ucrt/x64");$(w "$SDK/Lib/$SDK_VER/um/x64")"
export PATH="$VC/bin/Hostx64/x64:$SDK/bin/$SDK_VER/x64:$PATH"

mkdir -p out

echo "[build] MSVC $VC_VER / SDK $SDK_VER / C++/WinRT"
"$VC/bin/Hostx64/x64/cl.exe" \
    /nologo /EHsc /MD /O2 /W3 /std:c++17 \
    /DUNICODE /D_UNICODE /DWINAPI_FAMILY=WINAPI_FAMILY_APP /D_WIN32_WINNT=0x0A00 \
    /I src /I generated \
    src/main.cpp src/App.cpp src/factory.cpp \
    /Fe:out/SurrealUWP.exe /Fo:out/ \
    /link /SUBSYSTEM:WINDOWS /ENTRY:wWinMainCRTStartup /MACHINE:x64 \
    /EXPORT:DllGetActivationFactory \
    d3d11.lib dxgi.lib windowsapp.lib

status=$?
echo "[build] cl exit=$status"
if [ $status -eq 0 ] && [ -f out/SurrealUWP.exe ]; then
    echo "[build] OK"
    ls -la out/SurrealUWP.exe
fi
exit $status
