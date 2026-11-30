#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
# lxpatch.py in.SYS out.SYS [--strip-stub]
# Makes wlink's LX output look like a known-good LX driver (uniaud32.sys): module flags 0x20200 instead of 0x20010 (clears
# "no internal fixups", sets PM-compatible), SHARED on the data objects, and optionally removes the DOS stub so that the
# "LX" header is at offset 0.
import struct, sys
src, dst = sys.argv[1], sys.argv[2]
strip = '--strip-stub' in sys.argv
d = bytearray(open(src, 'rb').read())
h = struct.unpack_from('<I', d, 0x3c)[0] if d[:2] == b'MZ' else 0
assert d[h:h+2] == b'LX', 'no LX header'
struct.pack_into('<I', d, h + 0x10, 0x20200)                 # module flags
ot = struct.unpack_from('<I', d, h + 0x40)[0]
nobj = struct.unpack_from('<I', d, h + 0x44)[0]
for i in range(nobj):
    p = h + ot + i * 24 + 8                                  # object flags
    fl = struct.unpack_from('<I', d, p)[0]
    if fl & 2:                                               # writable (data) object
        struct.pack_into('<I', d, p, fl | 0x20)              # SHARED
if strip and h:
    for off in (0x80, 0x88, 0x98):                           # file offsets that are relative to the file start
        v = struct.unpack_from('<I', d, h + off)[0]
        if v:
            struct.pack_into('<I', d, h + off, v - h)
    d = d[h:]
open(dst, 'wb').write(d)
print(dst, len(d), 'bytes')
