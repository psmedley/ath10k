@echo off
rem SPDX-License-Identifier: GPL-2.0-only
rem Build the MAC32 ATH10K32.OS2 on OS/2 / ArcaOS with Open Watcom 2.0 (29 Nov 2026 snapshot or later) and JWasm.
rem usage: build    (run in the src directory; objects go to obj\, the driver to ATH10K32.OS2)
if "%WATCOM%"=="" set WATCOM=u:\WATCOM
set PATH=%WATCOM%\binp;%PATH%
set beginlibpath=%WATCOM%\binp\dll
set INCLUDE=
if not exist obj mkdir obj
jwasm -q -Cp -Ios2 -Foobj\mac32hdr.obj os2\mac32hdr.asm
for %%f in (mac32 pci mem genmac dbg) do wcc386 -bt=os2v2 -5r -omlinear -s -wx -ze -zl -zq -zdp -zff -zgf -mf -zp1 -j -nt=CODE32 -nd=D32 -i=os2 -i=ath -i=%WATCOM%\h -fo=obj\%%f.obj os2\%%f.c
for %%f in (ath_fw ath_ce ath_boot ath_htc ath_wmi ath_htt ath_sta) do wcc386 -bt=os2v2 -5r -omlinear -s -wx -ze -zl -zq -zdp -zff -zgf -mf -zp1 -j -nt=CODE32 -nd=D32 -i=os2 -i=ath -i=%WATCOM%\h -fo=obj\%%f.obj ath\%%f.c
wlink @ath10k.lnk
