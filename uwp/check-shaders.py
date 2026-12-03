import pathlib
import re
import subprocess
import tempfile

src = pathlib.Path("D:/Freebuff/UnrealGoldUWP/src/SurrealEngine/SurrealEngine/RenderDevice/D3D11/D3D11FileResource.cpp")
text = src.read_text(encoding="utf-8", errors="replace")

pattern = re.compile(r'if \(filename == "shaders/([A-Za-z0-9_.]+)"\)\s*\{\s*return R"\((.*?)\)";', re.S)
shaders = {name: body for name, body in pattern.findall(text)}

print("shaders found:", ", ".join(sorted(shaders)))

fxc = r"C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64\fxc.exe"
out = pathlib.Path(tempfile.mkdtemp(prefix="surrealhlsl"))

targets = [
    ("Scene.vert", "vs_5_0", []),
    ("Scene.frag", "ps_5_0", []),
    ("Scene.frag", "ps_5_0", ["ALPHATEST"]),
    ("Scene.frag", "ps_5_0", ["DEPTHCLEAR"]),
    ("Shadow.vert", "vs_5_0", []),
    ("GI.frag", "ps_5_0", []),
    ("GI.frag", "ps_5_0", ["GI_MSAA"]),
    ("GIComposite.frag", "ps_5_0", []),
    ("GIDenoise.frag", "ps_5_0", ["DENOISE_HORIZONTAL"]),
    ("GIDenoise.frag", "ps_5_0", ["DENOISE_VERTICAL"]),
]

# Present is compiled into 16 variants at runtime, so every one of them has to build here too.
for _hdr in ([], ["HDR_MODE"]):
    for _g in (["GAMMA_MODE_D3D9"], ["GAMMA_MODE_XOPENGL"]):
        for _c in ([], ["COLOR_CORRECT_MODE0"], ["COLOR_CORRECT_MODE1"], ["COLOR_CORRECT_MODE2"]):
            targets.append(("Present.frag", "ps_5_0", _hdr + _g + _c))

failed = False
for name, profile, defines in targets:
    if name not in shaders:
        print("MISSING", name)
        failed = True
        continue
    path = out / (name.replace(".", "_") + "_" + ("_".join(defines) or "plain") + ".hlsl")
    path.write_text(shaders[name], encoding="utf-8")
    args = [fxc, "/nologo", "/T", profile, "/E", "main", "/Gec", "/I", str(out), str(path)]
    for d in defines:
        args.insert(-1, "/D" + d)
    result = subprocess.run(args, capture_output=True, text=True)
    ok = result.returncode == 0
    print(("OK   " if ok else "FAIL ") + name + (" " + ",".join(defines) if defines else ""))
    if not ok:
        failed = True
        print(result.stdout.strip()[:2000])
        print(result.stderr.strip()[:2000])

raise SystemExit(1 if failed else 0)
