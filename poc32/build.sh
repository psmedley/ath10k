#!/bin/sh
# Needs nasm and Open Watcom's wlink on the PATH. Builds four variants to bisect a boot hang:
#   POC32A.SYS  no COM1 characters, no boot message (only the far call, the returned value and the beep)
#   POC32B.SYS  COM1 characters only
#   POC32C.SYS  boot message only
#   POC32.SYS   both
set -e
build() {   # name, nasm flags
  nasm -f obj core32.asm $2 -o core32.obj
  nasm -f obj hdr16.asm $2 -o hdr16.obj
  wlink @poc32.lnk
  [ "$1" = POC32.SYS ] || mv POC32.SYS $1
}
build POC32A.SYS "-dNOCOM -dQUIET"
build POC32B.SYS "-dQUIET"
build POC32C.SYS "-dNOCOM"
build POC32.SYS ""
rm -f *.obj *.map POC32Q.SYS
ls -l POC32*.SYS
