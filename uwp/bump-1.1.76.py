"""Bump the package to 1.1.76.0, update the README line and add the release note."""

import pathlib

for rel in ["uwp/AppxManifest.xml", "uwp/layout/AppxManifest.xml"]:
    p = pathlib.Path(rel)
    b = p.read_bytes()
    crlf = b"\r\n" in b
    t = b.decode("utf-8").replace("\r\n", "\n").replace("1.1.75.0", "1.1.76.0")
    if crlf:
        t = t.replace("\n", "\r\n")
    p.write_bytes(t.encode("utf-8"))
    print("bumped", rel)

r = pathlib.Path("README.md")
t = r.read_text(encoding="utf-8")
t = t.replace("1.1.75 is a playable", "1.1.76 is a playable")
t = t.replace("SurrealX-1.1.75.msix", "SurrealX-1.1.76.msix")
r.write_text(t, encoding="utf-8")
print("readme")

note = """
## A readable menu, and no accidental saves (1.1.76)

The menu draws plain text straight over the scene, so a bright level swallowed it. Level geometry
is now scaled to 45 percent while the overlay is up: the scene dims, the menu and HUD keep full
brightness, and the text has something to read against. The dim lives in the world draw paths only
(complex surfaces and gouraud polygons), so it costs nothing and cannot affect the HUD.

Save, load and quit now ask first. Each opens a confirm page with Cancel selected on arrival, so a
pad button still held from the previous page lands on the harmless choice. Saving names the slot
and, when it already holds a map, says it is overwriting it. Loading warns that unsaved progress is
lost. B on that page is the same answer as Cancel and returns to the page that asked.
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
