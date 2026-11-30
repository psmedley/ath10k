#!/bin/sh
# Needs nasm and Open Watcom's wlink on the PATH.
set -e
nasm -f obj core32.asm -o core32.obj
nasm -f obj hdr16.asm -o hdr16.obj
wlink @poc32.lnk
mv POC32.SYS POC32.SYS.tmp
nasm -f obj -dQUIET hdr16.asm -o hdr16.obj          # no boot message: COM1 progress only
wlink @poc32.lnk
mv POC32.SYS POC32Q.SYS
mv POC32.SYS.tmp POC32.SYS
ls -l POC32.SYS POC32Q.SYS
