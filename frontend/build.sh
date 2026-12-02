#!/usr/bin/env bash
# Builds the console frontend (desktop x64).
# No vcvars64.bat: it hangs on this machine, so MSVC/SDK paths are set directly.
set -uo pipefail
cd "$(dirname "$0")" || exit 1

# Without this, Git Bash rewrites /nologo, /O2, /std:c++17 ... into Windows paths.
export MSYS2_ARG_CONV_EXCL='*'

VC_VER="14.44.35207"
SDK_VER="10.0.26100.0"
VC="/c/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/VC/Tools/MSVC/$VC_VER"
SDK="/c/Program Files (x86)/Windows Kits/10"

if [ ! -x "$VC/bin/Hostx64/x64/cl.exe" ]; then
    echo "[build] cl.exe not found at $VC" >&2
    exit 1
fi

w() { cygpath -w "$1"; }

export INCLUDE="$(w "$VC/include");$(w "$SDK/Include/$SDK_VER/ucrt");$(w "$SDK/Include/$SDK_VER/um");$(w "$SDK/Include/$SDK_VER/shared")"
export LIB="$(w "$VC/lib/x64");$(w "$SDK/Lib/$SDK_VER/ucrt/x64");$(w "$SDK/Lib/$SDK_VER/um/x64")"
export PATH="$VC/bin/Hostx64/x64:$SDK/bin/$SDK_VER/x64:$PATH"

mkdir -p out

echo "[build] MSVC $VC_VER / SDK $SDK_VER"
"$VC/bin/Hostx64/x64/cl.exe" \
    /nologo /EHsc /MD /O2 /W3 /std:c++17 \
    /DUNICODE /D_UNICODE /D_WIN32_WINNT=0x0A00 \
    /Fo"$(w out)/" /Fe"$(w out/SurrealFrontend.exe)" \
    "$(w src/main.cpp)" \
    /link /SUBSYSTEM:WINDOWS \
    d3d11.lib dxgi.lib d2d1.lib dwrite.lib xinput.lib user32.lib gdi32.lib ole32.lib shell32.lib
status=$?
echo "[build] cl exit=$status"

# The app is run from build/Release next to SurrealEngine.exe. Without this copy the
# stale binary there keeps getting launched while this script reports success.
if [ $status -eq 0 ]; then
    mkdir -p ../build/Release
    cp out/SurrealFrontend.exe ../build/Release/SurrealFrontend.exe
    echo "[build] copied to build/Release/SurrealFrontend.exe"
fi
exit $status
