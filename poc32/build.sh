#!/bin/sh
# Needs nasm and Open Watcom's wlink on the PATH.
set -e
nasm -f obj hdr16.asm -o hdr16.obj
nasm -f obj core32.asm -o core32.obj
wlink @poc32.lnk
ls -l POC32.SYS
