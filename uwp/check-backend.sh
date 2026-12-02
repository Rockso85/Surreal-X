#!/usr/bin/env bash
# Compile-checks the UWP DisplayWindow backend against the real SurrealWidgets
# interface, using the same AppContainer toolchain as the UWP host.
# No vcvars64.bat (it hangs): MSVC/SDK paths are set directly.
set -uo pipefail
cd "$(dirname "$0")" || exit 1

export MSYS2_ARG_CONV_EXCL='*'

VC_VER="14.44.35207"
SDK_VER="10.0.26100.0"
VC="/c/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/VC/Tools/MSVC/$VC_VER"
SDK="/c/Program Files (x86)/Windows Kits/10"
WIDGETS="$(cd ../src/SurrealEngine/SurrealWidgets && pwd)"

w() { cygpath -w "$1"; }

export INCLUDE="$(w "$VC/include");$(w "$SDK/Include/$SDK_VER/ucrt");$(w "$SDK/Include/$SDK_VER/um");$(w "$SDK/Include/$SDK_VER/shared");$(w "$SDK/Include/$SDK_VER/winrt");$(w "$PWD/generated");$(w "$WIDGETS/include")"
export LIB="$(w "$VC/lib/x64/store");$(w "$SDK/Lib/$SDK_VER/ucrt/x64");$(w "$SDK/Lib/$SDK_VER/um/x64")"
export PATH="$VC/bin/Hostx64/x64:$SDK/bin/$SDK_VER/x64:$PATH"

mkdir -p out
echo "[check] compiling uwp_display_window.cpp for WINAPI_FAMILY_APP"
"$VC/bin/Hostx64/x64/cl.exe" \
    /nologo /c /EHsc /MD /O2 /W3 /std:c++17 \
    /DUNICODE /D_UNICODE /DWINAPI_FAMILY=WINAPI_FAMILY_APP /D_WIN32_WINNT=0x0A00 \
    /I "$(w "$WIDGETS/include")" /I generated \
    /Foout/uwp_display_window.obj \
    "$(w "$WIDGETS/src/window/uwp/uwp_display_window.cpp")"
echo "[check] exit=$?"
