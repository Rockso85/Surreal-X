"""Bump the package to 1.1.78.0, update the README line and add the release note."""

import pathlib

for rel in ["uwp/AppxManifest.xml", "uwp/layout/AppxManifest.xml"]:
    p = pathlib.Path(rel)
    b = p.read_bytes()
    crlf = b"\r\n" in b
    t = b.decode("utf-8").replace("\r\n", "\n").replace("1.1.77.0", "1.1.78.0")
    if crlf:
        t = t.replace("\n", "\r\n")
    p.write_bytes(t.encode("utf-8"))
    print("bumped", rel)

r = pathlib.Path("README.md")
t = r.read_text(encoding="utf-8")
t = t.replace("1.1.77 is a playable", "1.1.78 is a playable")
t = t.replace("SurrealX-1.1.77.msix", "SurrealX-1.1.78.msix")
r.write_text(t, encoding="utf-8")
print("readme")

note = """
## The menu gets its own typeface (1.1.78)

FutureSpace is now the overlay's font. The .ttf is embedded in the executable (21 KB) and read by
the widget library's portable TrueType reader, so the console needs no font file on the device and
no OS font support. Glyphs are rasterised once per pixel height into a P8 atlas: the palette index
is the coverage value, and the palette carries that same value as alpha, so PF_Highlighted blends
the edges softly and one atlas serves white, yellow and grey text.

Sizes are in canvas units, so the HUD scale setting still works: header 23, rows 18, hint 11. The
header is deliberately a step above the rows. Row height went from 26 to 30 to fit the larger type.
Unreal's small font remains the fallback if the face ever fails to load, so the menu cannot become
unreadable.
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
