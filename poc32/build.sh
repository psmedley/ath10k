#!/bin/sh
# Needs nasm and Open Watcom's wlink on the PATH. Builds the variants used to bisect a boot hang.
# Features: COMS (COM1 characters), MSG (boot message), CMP (compare the 32-bit return value), TABLES (message tables),
#           PAD (padding in the data object), RETVAL (the 32-bit shim returns 3232h).
set -e
build() {   # output name, nasm flags
  nasm -f obj core32.asm $2 -o core32.obj
  nasm -f obj hdr16.asm $2 -o hdr16.obj
  wlink @poc32.lnk
  [ "$1" = POC32.SYS ] || mv POC32.SYS $1
}
build POC32R.SYS ""                                               # the first build's features, rebuilt from this source (POC32V1.SYS is the original binary)
build POC32D1.SYS "-dRETVAL"                                      # R + the 32-bit side returns 3232h
build POC32D2.SYS "-dCMP"                                         # R + the 16-bit side compares AX
build POC32D3.SYS "-dTABLES"                                      # R + message tables in the data object (selector fixups)
build POC32D4.SYS "-dPAD"                                         # R + 120 bytes of padding in the data object
build POC32A.SYS  "-dRETVAL -dCMP -dTABLES"                       # the build that hung first
build POC32B.SYS  "-dRETVAL -dCMP -dTABLES -dCOMS"
build POC32C.SYS  "-dRETVAL -dCMP -dTABLES -dMSG"
build POC32.SYS   "-dRETVAL -dCMP -dTABLES -dCOMS -dMSG"
# the 16-bit-only control: an LX physical device driver with no 32-bit object and no far call at all
nasm -f obj -dNOFAR -dTABLES -dMSG -dCOMS hdr16.asm -o hdr16.obj
wlink @poc32n.lnk
# the far call at INIT COMPLETE (a trap there is shown on screen): I = plain wlink output, IP = patched flags
nasm -f obj -dICOMPL -dRETVAL -dCMP -dTABLES -dCOMS core32.asm -o core32.obj 2>/dev/null || nasm -f obj -dRETVAL -dCOMS core32.asm -o core32.obj
nasm -f obj -dICOMPL -dRETVAL -dCMP -dTABLES -dCOMS hdr16.asm -o hdr16.obj
wlink @poc32.lnk
mv POC32.SYS POC32I.SYS
python3 lxpatch.py POC32I.SYS POC32IP.SYS
# (POC32.SYS above was moved: rebuild the full INIT-time one)
nasm -f obj -dRETVAL -dCMP -dTABLES -dCOMS -dMSG core32.asm -o core32.obj
nasm -f obj -dRETVAL -dCMP -dTABLES -dCOMS -dMSG hdr16.asm -o hdr16.obj
wlink @poc32.lnk
# patched copies that match a known-good LX driver (see lxpatch.py): P = module/object flags, S = P without the DOS stub
for n in N ""; do
  python3 lxpatch.py POC32$n.SYS POC32${n}P.SYS
  python3 lxpatch.py POC32$n.SYS POC32${n}S.SYS --strip-stub
done
rm -f *.obj *.map
ls -l POC32*.SYS
