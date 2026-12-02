"""Resolve a crash RVA against a linker map, and check it against the exe.

  python uwp/resolve_rva.py <rva-hex> [exe1] [exe2]

Prints the PE sections, the bytes at that RVA in each supplied exe (a mismatch
means the map does not describe that binary), and the nearest map symbol.
"""

import re
import struct
import sys


def sections(path):
    data = open(path, "rb").read()
    e_lfanew = struct.unpack_from("<I", data, 0x3C)[0]
    coff = e_lfanew + 4
    nsec, = struct.unpack_from("<H", data, coff + 2)
    opt_size, = struct.unpack_from("<H", data, coff + 16)
    opt = coff + 20
    base, = struct.unpack_from("<Q", data, opt + 24)
    out = []
    first = opt + opt_size
    for i in range(nsec):
        off = first + i * 40
        name = data[off:off + 8].rstrip(b"\0").decode("ascii", "replace")
        vsize, va, rawsize, rawptr = struct.unpack_from("<IIII", data, off + 8)
        out.append((name, va, max(vsize, rawsize), rawptr, rawsize))
    return data, base, out


def locate(secs, rva):
    for name, va, size, rawptr, rawsize in secs:
        if va <= rva < va + size:
            return name, rva - va, rawptr + (rva - va)
    return None, None, None


def nearest_symbol(map_path, rva, base):
    target = base + rva
    best = None
    pat = re.compile(r"^\s+([0-9a-f]{4}):([0-9a-f]{8})\s+(\S+)\s+([0-9a-f]{16})\s+(\S)\s+(.*)$")
    with open(map_path, "r", errors="replace") as f:
        for line in f:
            m = pat.match(line)
            if not m:
                continue
            addr = int(m.group(4), 16)
            if addr <= target and (best is None or addr > best[0]):
                best = (addr, m.group(3), m.group(6).strip(), m.group(1), m.group(2))
    return best


def main(argv):
    rva = int(argv[1], 16)
    exes = argv[2:]
    for path in exes:
        data, base, secs = sections(path)
        name, secoff, fileoff = locate(secs, rva)
        if name is None:
            print("%s: RVA %X not inside any section" % (path, rva))
            continue
        blob = data[fileoff:fileoff + 32]
        print("%s: base=%X %s+%X file=%X bytes=%s" %
              (path, base, name, secoff, fileoff, blob.hex()))

    map_path = "uwp/out-engine/SurrealUWP.map"
    best = nearest_symbol(map_path, rva, 0x140000000)
    if best:
        addr, sym, obj, sec, off = best
        print("\nnearest map symbol: %s  (+0x%X)" % (sym, 0x140000000 + rva - addr))
        print("  section %s offset %s   from %s" % (sec, off, obj))
    else:
        print("no map symbol found")


if __name__ == "__main__":
    main(sys.argv)
