"""Inspect a linker map.

  python uwp/map_lookup.py near <rva-hex> [window]
  python uwp/map_lookup.py obj <name-fragment>
"""

import re
import sys

MAP = "uwp/out-engine/SurrealUWP.map"
BASE = 0x140000000
PAT = re.compile(r"^\s+([0-9a-f]{4}):([0-9a-f]{8})\s+(\S+)\s+([0-9a-f]{16})\s+(\S)\s+(.*)$")


def entries():
    out = []
    with open(MAP, "r", errors="replace") as f:
        for line in f:
            m = PAT.match(line)
            if m:
                out.append((int(m.group(4), 16), m.group(3), m.group(6).strip()))
    out.sort()
    return out


def main(argv):
    mode = argv[1]
    if mode == "near":
        rva = int(argv[2], 16)
        window = int(argv[3], 16) if len(argv) > 3 else 0x200
        target = BASE + rva
        for addr, sym, obj in entries():
            if target - window <= addr <= target + window:
                mark = "<== FAULT" if addr <= target and addr + 0x1000 > target else ""
                print("%08X  %-60s %s %s" % (addr - BASE, sym[:60], obj, mark))
    elif mode == "obj":
        frag = argv[2].lower()
        for addr, sym, obj in entries():
            if frag in obj.lower():
                print("%08X  %s   (%s)" % (addr - BASE, sym, obj))


if __name__ == "__main__":
    main(sys.argv)
