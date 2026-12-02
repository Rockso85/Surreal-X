#!/usr/bin/env bash
# Compiles the SurrealEngine sources for UWP (WINAPI_FAMILY_APP) with raw cl.
#
# This machine has no WindowsStore platform in the VS install (only Win32/x64/ARM/ARM64),
# so CMake cannot generate a UWP target and vcvars64.bat hangs. Everything is set directly,
# the same way uwp/build.sh builds the host spike.
#
# Usage:
#   bash uwp/build-engine-uwp.sh            # compile everything
#   bash uwp/build-engine-uwp.sh 40         # compile only the first 40 files (triage)
set -uo pipefail
cd "$(dirname "$0")" || exit 1

export MSYS2_ARG_CONV_EXCL='*'

VC_VER="14.44.35207"
SDK_VER="10.0.26100.0"
VC="/c/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/VC/Tools/MSVC/$VC_VER"
SDK="/c/Program Files (x86)/Windows Kits/10"
SRC="$(cd ../src/SurrealEngine && pwd)"
OUT="$PWD/out-engine"
LIMIT="${1:-0}"

[ -x "$VC/bin/Hostx64/x64/cl.exe" ] || { echo "[build] cl.exe missing at $VC" >&2; exit 1; }

w() { cygpath -w "$1"; }

export INCLUDE="$(w "$VC/include");$(w "$SDK/Include/$SDK_VER/ucrt");$(w "$SDK/Include/$SDK_VER/um");$(w "$SDK/Include/$SDK_VER/shared");$(w "$SDK/Include/$SDK_VER/winrt");$(w "$PWD/generated")"
export LIB="$(w "$VC/lib/x64/store");$(w "$SDK/Lib/$SDK_VER/ucrt/x64");$(w "$SDK/Lib/$SDK_VER/um/x64")"
export PATH="$VC/bin/Hostx64/x64:$SDK/bin/$SDK_VER/x64:${PATH:-}"

mkdir -p "$OUT" "$OUT/obj" logs
rm -rf "$OUT/obj"
mkdir -p "$OUT/obj"

# --- source list, straight out of the project's CMake lists ---
python - <<PY
import re, io, os
src = r"""$(cygpath -m "$SRC")"""
out = r"""$(cygpath -m "$OUT/sources.txt")"""
def parse(path):
    text = io.open(path, encoding="utf-8", errors="replace").read()
    blocks = {}
    for m in re.finditer(r"^set\((\w+)\n(.*?)^\)", text, re.S | re.M):
        blocks[m.group(1)] = [l.strip() for l in m.group(2).splitlines() if l.strip()]
    return blocks

sources = []
plan = [
    ("CMakeLists.txt", "", ("SURREALCOMMON_SOURCES", "SURREALCOMMON_WIN32_SOURCES", "THIRDPARTY_SOURCES", "SURREALVIDEO_SOURCES")),
    ("SurrealWidgets/CMakeLists.txt", "SurrealWidgets/", ("SURREALWIDGETS_SOURCES", "SURREALWIDGETS_UWP_SOURCES")),
    ("SurrealGPU/CMakeLists.txt", "SurrealGPU/", ("SURREALGPU_SOURCES", "SURREALGPU_WIN32_SOURCES")),
    ("Thirdparty/openmpt/CMakeLists.txt", "Thirdparty/openmpt/", ("LIBOPENMPT_SOURCES", "LIBOPENMPT_WIN32_SOURCES")),
]
for rel_cml, prefix, names in plan:
    blocks = parse(os.path.join(src, rel_cml))
    for name in names:
        for entry in blocks.get(name, []):
            if "\${" in entry or ".." in entry:
                continue
            if entry.lower().endswith((".cpp", ".c")):
                # OpenAL is desktop-only, and so are the mixer's two platform sinks: the
                # console drives the same mixer through Audio/XAudio2 instead.
                skip = (
                    "Audio/OpenAL/", "Audio/AudioPlayer/AlsaAudioPlayer.cpp",
                    "Audio/AudioPlayer/WindowsAudioPlayer.cpp", "core/utf8reader.cpp",
                    "window/win32/", "core/resourcedata_win.cpp", "Utils/CrashReporter.cpp",
                                        "MainEditor.cpp", "MainDebugger.cpp",
                    "/vulkan", "/vk_mem_alloc/", "/glslang/", "/volk/", "SurrealGPU/", "RenderDevice/Vulkan/", "RenderDevice/OpenGL/", "SurrealVideo/",   # desktop Vulkan GPU backend
                )
                if any(t in (prefix + entry) for t in skip):
                    continue
                sources.append(prefix + entry)
_skip_extra = ("window/uwp/", "window/dbus/", "window/sdl2/", "window/sdl3/",
                "window/wayland/", "window/x11/", "window/mac/", "window/gtk/",
                "example/", "resourcedata_mac", "resourcedata_unix", "core/utf8reader.cpp",
                "window/win32/", "resourcedata_win", "CrashReporter.cpp")
for _root, _dirs, _files in os.walk(os.path.join(src, "SurrealWidgets", "src")):
    for _f in _files:
        if not _f.endswith(".cpp"):
            continue
        _rel = os.path.relpath(os.path.join(_root, _f), src).replace(os.sep, "/")
        if any(t in _rel for t in _skip_extra):
            continue
        if _rel not in sources:
            sources.append(_rel)
with open(out, "w", newline="") as f:
    f.write("\n".join(sources))
print("[build] %d translation units" % len(sources))
PY

if [ "$LIMIT" != "0" ]; then
    head -n "$LIMIT" "$OUT/sources.txt" > "$OUT/sources-limited.txt"
    mv "$OUT/sources-limited.txt" "$OUT/sources.txt"
fi

# XAudio2 output for the console. It is not in the project's CMake lists because the desktop
# builds use WASAPI/ALSA for the same job, so the UWP build adds it here.
# The list is written without a trailing newline, so terminate the last line first -
# otherwise the first entry appended here becomes part of it.
echo >> "$OUT/sources.txt"
for extra in SurrealEngine/Audio/XAudio2/XAudio2AudioPlayer.cpp; do
    grep -qxF "$extra" "$OUT/sources.txt" || echo "$extra" >> "$OUT/sources.txt"
done

INC=""
for d in SurrealEngine SurrealWidgets/include SurrealWidgets/include/surrealwidgets SurrealWidgets/src SurrealVideo Thirdparty SurrealGPU/include Thirdparty/openmpt Thirdparty/openmpt/common Thirdparty/openmpt/src Thirdparty/openmpt/openmpt Thirdparty/miniz; do
    INC="$INC /I $(w "$SRC/$d")"
done
INC="$INC /I $(w "$PWD/generated")"

compile_one() {
    rel="$1"
    stem="$(echo "$rel" | tr '/\\' '__')"
    obj="$OUT/obj/$stem.obj"
    log="$OUT/obj/$stem.log"
    # CMake sets C++20 for the widgets/video/GPU/openmpt targets; the engine and its
    # thirdparty code build as C++17 here.
    STD="/std:c++20"
    EXTRA=""
    # C++/WinRT's CoreWindow handlers are only implemented in the AppContainer
    # projection, so that one window backend builds against the app family.
    FAM="/DWINAPI_FAMILY=WINAPI_FAMILY_APP"
    case "$rel" in
        */window/uwp/*) FAM="/DWINAPI_FAMILY=WINAPI_FAMILY_APP" ;;
    esac
    case "$rel" in
        SurrealVideo/*.c) EXTRA="/std:c11 /experimental:c11atomics" ;;
    esac
    # /Fo takes the object path explicitly: with a directory path here cl exits 0 and
    # silently writes nothing, which is how a whole run can "succeed" with no objects.
    # openmpt is compiled for the console too now: it is the only decoder for the .umx tracker
    # music Unreal Gold ships, and these are the defines its CMakeLists sets on its target.
    "$VC/bin/Hostx64/x64/cl.exe" \
        /nologo /c /EHsc /MD /O2 /W0 $STD \
        /DNOMINMAX /DWIN32 /D_WINDOWS /DUNICODE /D_UNICODE /D_CRT_SECURE_NO_WARNINGS /DSURREAL_CONSOLE=1 /DMINIMP3_NO_STDIO $FAM /D_WIN32_WINNT=0x0A00 \
        /DLIBOPENMPT_BUILD /DMPT_WITH_MINIZ /DMPT_WITH_MINIMP3 /DMPT_WITH_STBVORBIS /DMPT_BUILD_MSVC \
        $EXTRA $INC /Fo"$(cygpath -w "$obj")" "$(cygpath -w "$SRC/$rel")" > "$log" 2>&1
    if [ $? -eq 0 ] && [ -f "$obj" ]; then
        echo "OK   $rel"
        rm -f "$log"
    else
        echo "FAIL $rel"
    fi
}
export -f compile_one
export VC OUT SRC INC

echo "[build] MSVC $VC_VER / SDK $SDK_VER / WINAPI_FAMILY_APP"
cat "$OUT/sources.txt" | tr '\\' '/' | xargs -P 8 -I{} bash -c 'compile_one "$@"' _ {} > "$OUT/results.txt"
ok=$(grep -c '^OK' "$OUT/results.txt"); fail=$(grep -c '^FAIL' "$OUT/results.txt")
echo "[build] compiled OK: $ok   FAILED: $fail"
echo "[build] failures:"
grep '^FAIL' "$OUT/results.txt" | head -40
echo "[build] distinct first errors:"
grep -h "error " "$OUT"/obj/*.log 2>/dev/null | sed 's/.*error //' | sort | uniq -c | sort -rn | head -20
[ "$fail" -eq 0 ]

# --- host (UWP App/CoreWindow) objects + link ------------------------------------------------
if [ -f "$OUT/../src/App.cpp" ] || [ -f "src/App.cpp" ]; then
    for h in src/main.cpp src/App.cpp src/factory.cpp; do
        stem=$(basename "$h" .cpp)
        "$VC/bin/Hostx64/x64/cl.exe" /nologo /c /EHsc /MD /O2 /W0 /std:c++20             /DNOMINMAX /DWIN32 /D_WINDOWS /DUNICODE /D_UNICODE /DSURREAL_CONSOLE=1 /D_WIN32_WINNT=0x0A00             /I "$(w "$PWD/src")" /I "$(w "$PWD/generated")"             /Fo"$(w "$OUT/obj/host_$stem.obj")" "$(w "$PWD/$h")" > "$OUT/host_$stem.log" 2>&1             && echo "OK   host/$h" || { echo "FAIL host/$h"; tail -5 "$OUT/host_$stem.log"; }
    done
fi

# --- engine entry point called by the UWP host -----------------------------------------------
"$VC/bin/Hostx64/x64/cl.exe" /nologo /c /EHsc /MD /O2 /W0 /std:c++20 /DNOMINMAX /DWIN32 /D_WINDOWS /DUNICODE /D_UNICODE /D_CRT_SECURE_NO_WARNINGS /DSURREAL_CONSOLE=1 /DMINIMP3_NO_STDIO /DWINAPI_FAMILY=WINAPI_FAMILY_APP /D_WIN32_WINNT=0x0A00 $INC /Fo"$(w "$OUT/obj/host_engine_entry.obj")" "$(w "$PWD/src/engine_entry.cpp")" > "$OUT/host_engine_entry.log" 2>&1 && echo "OK   host/engine_entry.cpp" || { echo "FAIL host/engine_entry.cpp"; tail -5 "$OUT/host_engine_entry.log"; }
"$VC/bin/Hostx64/x64/cl.exe" /nologo /c /EHsc /MD /O2 /W0 /std:c++20 /DNOMINMAX /DWIN32 /D_WINDOWS /DUNICODE /D_UNICODE /D_CRT_SECURE_NO_WARNINGS /DSURREAL_CONSOLE=1 /DMINIMP3_NO_STDIO /DWINAPI_FAMILY=WINAPI_FAMILY_APP /D_WIN32_WINNT=0x0A00 $INC /Fo"$(w "$OUT/obj/host_console_stubs.obj")" "$(w "$PWD/src/console_stubs.cpp")" > "$OUT/host_console_stubs.log" 2>&1 && echo "OK   host/console_stubs.cpp" || { echo "FAIL host/console_stubs.cpp"; tail -5 "$OUT/host_console_stubs.log"; }

echo "[link] linking SurrealUWP.exe"
: > "$OUT/link.rsp"
for o in "$OUT"/obj/*.obj; do
    echo "\"$(cygpath -w "$o")\"" >> "$OUT/link.rsp"
done
cat >> "$OUT/link.rsp" <<EOF
/Fe:"$(cygpath -w "$OUT/SurrealUWP.exe")"
/link
/SUBSYSTEM:WINDOWS
/MACHINE:x64
/ENTRY:wWinMainCRTStartup
/EXPORT:DllGetActivationFactory
d3d11.lib dxgi.lib d3dcompiler.lib dxguid.lib windowsapp.lib ole32.lib oleaut32.lib
ws2_32.lib advapi32.lib xaudio2.lib
EOF
"$VC/bin/Hostx64/x64/cl.exe" /nologo @$(cygpath -w "$OUT/link.rsp") > "$OUT/link.log" 2>&1
echo "[link] exit=$?"
grep -c "unresolved external" "$OUT/link.log" 2>/dev/null | sed 's/^/[link] unresolved symbols: /'
grep "unresolved external" "$OUT/link.log" 2>/dev/null | sed 's/.*symbol //' | sort | uniq -c | sort -rn | head -15
grep -E "error LNK[0-9]+" "$OUT/link.log" 2>/dev/null | grep -v "unresolved external" | head -5

# The packager reads out/SurrealUWP.exe
mkdir -p "$PWD/out"
cp "$OUT/SurrealUWP.exe" "$PWD/out/SurrealUWP.exe"
echo "[build] published out/SurrealUWP.exe"
