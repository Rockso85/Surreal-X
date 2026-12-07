"""Set the release version written in the package manifest and the README.

  python uwp/bump-version.py 1.0      -> 1.0.0.0 in the manifest, SurrealX-1.0.msix in the README

The console refuses an install whose version is lower than the installed one, so a version can
only go up; a downgrade needs the old package removed first.
"""

import pathlib
import re
import sys


def four_part(version):
    parts = version.split(".")
    if not 1 <= len(parts) <= 4 or not all(p.isdigit() for p in parts):
        raise SystemExit("version must be up to four dot-separated numbers, e.g. 1.0")
    parts += ["0"] * (4 - len(parts))
    return ".".join(parts), ".".join(parts[:3])


def rewrite(path, replace):
    p = pathlib.Path(path)
    if not p.exists():
        return
    data = p.read_bytes()
    crlf = b"\r\n" in data
    text = data.decode("utf-8").replace("\r\n", "\n")
    updated = replace(text)
    if updated == text:
        print("unchanged", path)
        return
    if crlf:
        updated = updated.replace("\n", "\r\n")
    p.write_bytes(updated.encode("utf-8"))
    print("updated", path)


def main():
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    new_four, new_three = four_part(sys.argv[1])

    manifest = pathlib.Path("uwp/AppxManifest.xml").read_text(encoding="utf-8")
    old_four = re.search(r'Version="([0-9.]+)"', manifest)
    old_four, old_three = four_part(old_four.group(1)) if old_four else (None, None)

    for rel in ["uwp/AppxManifest.xml", "uwp/layout/AppxManifest.xml"]:
        rewrite(rel, lambda t: re.sub(r'Version="[0-9.]+"', 'Version="%s"' % new_four, t, count=1))

    def readme(text):
        if old_three:
            text = text.replace("SurrealX-%s.msix" % old_three, "SurrealX-%s.msix" % new_three)
            text = text.replace("%s is a playable" % old_three, "%s is a playable" % new_three)
        return text

    rewrite("README.md", readme)


if __name__ == "__main__":
    main()
