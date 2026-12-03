"""Bump the package to 1.1.77.0, update the README line and add the release note."""

import pathlib

for rel in ["uwp/AppxManifest.xml", "uwp/layout/AppxManifest.xml"]:
    p = pathlib.Path(rel)
    b = p.read_bytes()
    crlf = b"\r\n" in b
    t = b.decode("utf-8").replace("\r\n", "\n").replace("1.1.76.0", "1.1.77.0")
    if crlf:
        t = t.replace("\n", "\r\n")
    p.write_bytes(t.encode("utf-8"))
    print("bumped", rel)

r = pathlib.Path("README.md")
t = r.read_text(encoding="utf-8")
t = t.replace("1.1.76 is a playable", "1.1.77 is a playable")
t = t.replace("SurrealX-1.1.76.msix", "SurrealX-1.1.77.msix")
r.write_text(t, encoding="utf-8")
print("readme")

note = """
## Everything but the menu dims (1.1.77)

1.1.76 dimmed level geometry only, which left the weapon, pawns and HUD at full brightness over a
darker world. The 2D layer now takes the same 45 percent scale: the canvas tile path that draws the
HUD, the crosshair and messages multiplies its colour like the geometry does. The menu turns that
scale back to 1.0 for its own text and restores it after, so it is the one thing drawn undimmed.

Two knobs, both in RenderDevice: WorldDim for geometry, CanvasDim for the canvas. The engine sets
both when the overlay opens and clears both when it closes.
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
