"""Bump the package to 1.1.79.0, update the README line and add the release note."""

import pathlib

for rel in ["uwp/AppxManifest.xml", "uwp/layout/AppxManifest.xml"]:
    p = pathlib.Path(rel)
    b = p.read_bytes()
    crlf = b"\r\n" in b
    t = b.decode("utf-8").replace("\r\n", "\n").replace("1.1.78.0", "1.1.79.0")
    if crlf:
        t = t.replace("\n", "\r\n")
    p.write_bytes(t.encode("utf-8"))
    print("bumped", rel)

r = pathlib.Path("README.md")
t = r.read_text(encoding="utf-8")
t = t.replace("1.1.78 is a playable", "1.1.79 is a playable")
t = t.replace("SurrealX-1.1.78.msix", "SurrealX-1.1.79.msix")
r.write_text(t, encoding="utf-8")
print("readme")

note = """
## Correcting the pale floor: it was the maps, not the placeholder (1.1.79)

Confirmed on the console: the pale floor was the normal and height map code, not surfaces drawn
with the placeholder texture. The pack guards are back (`PackMapsEnabled`, `PackOverridesEnabled`,
both false), so no bump or height map is bound and no pack file is read.

1.1.74 also skipped surfaces the level gives no material to, and that was wrong: it removed geometry,
leaving holes where those polygons should be. Both draw paths take the level's default texture for
such a surface again, as the original engine does. Skipping is not needed for the floor and it costs
the level its shape.

Lesson for the log: two changes went in together in 1.1.74, and the one credited with the fix was the
wrong one. One change at a time is what tells them apart.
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
