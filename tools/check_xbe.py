#!/usr/bin/env python3
"""Is this default.xbe the NTSC-U build of SSX On Tour this project was made for?

    python3 -I tools/check_xbe.py <default.xbe>

Exit 0 and one line on success; exit 1 and the reason on stderr otherwise."""
import struct, sys
d = open(sys.argv[1], "rb").read()
if d[:4] != b"XBEH":
    sys.exit(f"{sys.argv[1]} is not an Xbox executable")
base, cert = struct.unpack_from("<I", d, 0x104)[0], struct.unpack_from("<I", d, 0x118)[0]
tid = struct.unpack_from("<I", d, cert - base + 8)[0]
name = d[cert - base + 0xC:cert - base + 0xC + 80].decode("utf-16-le", "replace").split("\0")[0]
if tid != 0x45410082:
    sys.exit(f"this is {name or 'another game'} (title {tid:08X}), not SSX On Tour (45410082)")
n, at = struct.unpack_from("<II", d, 0x11C)
for i in range(n):
    _, va, _, raw, size, _ = struct.unpack_from("<IIIIII", d, at - base + i * 56)
    if va == 0x11000:
        h = 0xCBF29CE484222325
        for b in d[raw:raw + size]:
            h = ((h ^ b) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
        if size != 0x2A0310 or h != 0xB8FA3A4C454898A5:
            sys.exit("this is another build of SSX On Tour than the NTSC-U disc this project was made for "
                     "(docs/BRINGUP.md says how to find the addresses for another build)")
print(f"default.xbe: {name}, title {tid:08X}, NTSC-U build")
