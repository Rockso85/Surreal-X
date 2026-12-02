#!/usr/bin/env bash
# Compiles the SurrealWidgets core (everything except the Win32 backend) with the
# AppContainer toolchain, to find out which translation units still need porting.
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

mkdir -p out/widgets
ok=0; fail=0; failed=""

while IFS= read -r rel; do
    src="$WIDGETS/$rel"
    [ -f "$src" ] || continue
    name="$(echo "$rel" | tr '/' '_')"
    if "$VC/bin/Hostx64/x64/cl.exe" /nologo /c /EHsc /MD /O2 /W1 /std:c++20 \
        /DUNICODE /D_UNICODE /DWINAPI_FAMILY=WINAPI_FAMILY_APP /D_WIN32_WINNT=0x0A00 \
        /I "$(w "$WIDGETS/include")" /I "$(w "$WIDGETS/include/surrealwidgets")" /I "$(w "$WIDGETS/src")" /I generated \
        /Fo"out/widgets/$name.obj" "$(w "$src")" > "out/widgets/$name.log" 2>&1; then
        ok=$((ok+1))
    else
        fail=$((fail+1))
        failed="$failed $rel"
    fi
done < <(sed -n '/^set(SURREALWIDGETS_SOURCES/,/^)/p' "$WIDGETS/CMakeLists.txt" \
         | sed '1d;$d' | tr -d '\r' | sed 's/^[[:space:]]*//' | grep -E '\.(cpp)$')

echo "[widgets] ok=$ok fail=$fail"
for f in $failed; do echo "  FAILED $f"; done
