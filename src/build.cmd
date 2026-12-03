@echo off
rem SPDX-License-Identifier: GPL-2.0-only
rem Build mixed 16/32-bit ATH10K.OS2 on OS/2 / ArcaOS with Open Watcom 2.0 (wcc386, wasm, wlink).
rem usage: build    (run in the src directory; objects go to obj\, the driver to ATH10K.OS2)
if "%WATCOM%"=="" set WATCOM=u:\WATCOM
set PATH=%WATCOM%\binp;%PATH%
set beginlibpath=%WATCOM%\binp\dll
set INCLUDE=
if not exist obj mkdir obj
for %%f in (startup16 ndis16 rt32 end16) do wasm -5p -bt=os2 -zq -i=os2 -fo=obj\%%f.obj os2\%%f.asm
for %%f in (strat pci mem ndis genmac dbg) do wcc386 -bt=os2v2 -5r -omlinear -s -wx -ze -zl -zq -zdp -zff -zgf -mf -zp1 -j -nt=CODE32 -i=os2 -i=ath -fo=obj\%%f.obj os2\%%f.c
for %%f in (ath_fw ath_ce ath_boot ath_htc ath_wmi ath_htt ath_sta) do wcc386 -bt=os2v2 -5r -omlinear -s -wx -ze -zl -zq -zdp -zff -zgf -mf -zp1 -j -nt=CODE32 -i=os2 -i=ath -fo=obj\%%f.obj ath\%%f.c
wlink @ath10k.lnk
