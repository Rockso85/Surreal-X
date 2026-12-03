"""Bump the package to 1.1.75.0, update the README line and add the release note."""

import pathlib

for rel in ["uwp/AppxManifest.xml", "uwp/layout/AppxManifest.xml"]:
    p = pathlib.Path(rel)
    b = p.read_bytes()
    crlf = b"\r\n" in b
    t = b.decode("utf-8").replace("\r\n", "\n").replace("1.1.74.0", "1.1.75.0")
    if crlf:
        t = t.replace("\n", "\r\n")
    p.write_bytes(t.encode("utf-8"))
    print("bumped", rel)

r = pathlib.Path("README.md")
t = r.read_text(encoding="utf-8")
t = t.replace("1.1.74 is a playable", "1.1.75 is a playable")
t = t.replace("SurrealX-1.1.74.msix", "SurrealX-1.1.75.msix")
r.write_text(t, encoding="utf-8")
print("readme")

note = """
## The pale floor: solved (1.1.75)

The floor was BSP surfaces the level gives no material to. Two things had to be true for it to
show: the surface had no texture, and the renderer painted the engine's placeholder over it anyway.
The original engine's levels expect such a surface to be left out, and skipping it removes the pale
mass completely - confirmed on the console in 1.1.74.

The pack is back on in this build. It was never bound to those surfaces (the probe showed `bump no`)
and the floor stayed clean with it re-enabled, so relief, parallax and pack shading return.

Worth knowing for anything similar: the game is read from the USB drive (E:\\Unreal), so every build
sees byte-identical game files. That rules out texture data as a cause of anything here.
"""

p = pathlib.Path("docs/NOTES.md")
b = p.read_bytes()
crlf = b"\r\n" in b
s = b.decode("utf-8").replace("\r\n", "\n")
s += note
if crlf:
    s = s.replace("\n", "\r\n")
p.write_bytes(s.encode("utf-8"))
print("notes")
