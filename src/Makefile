# SPDX-License-Identifier: GPL-2.0-only
# MAC32 build of ATH10K32.OS2: Open Watcom 2.0 (wcc386, wlink; a snapshot of 29 Nov 2026 or later) and JWasm for the
# template header.
# Cross build on Linux (binl64 on PATH, WATCOM set, jwasm on PATH):  make
# Native build on OS/2 / ArcaOS:  build.cmd
JWASM  ?= jwasm
CFLAGS = -bt=os2v2 -5r -omlinear -s -wx -ze -zl -zq -zdp -zff -zgf -mf -zp1 -j -nt=CODE32 -nd=D32 -i=os2 -i=ath -i=$(WATCOM)/h
ASMFLAGS = -q -Cp -Ios2

OS2C   = mac32 pci mem genmac dbg
ATHC   = ath_fw ath_ce ath_boot ath_htc ath_wmi ath_htt ath_sta
HDRS   = os2/kee.h os2/os2dd.h os2/mac32.h ath/ath10k.h

OBJS   = obj/mac32hdr.obj $(addprefix obj/,$(addsuffix .obj,$(OS2C) $(ATHC)))

ATH10K32.OS2: obj $(OBJS) ath10k.lnk
	wlink @ath10k.lnk

obj:
	mkdir -p obj

obj/mac32hdr.obj: os2/mac32hdr.asm os2/mac32cfg.inc
	$(JWASM) $(ASMFLAGS) -Fo$@ $<

obj/%.obj: os2/%.c $(HDRS)
	wcc386 $(CFLAGS) -fo=$@ $<

obj/%.obj: ath/%.c $(HDRS)
	wcc386 $(CFLAGS) -fo=$@ $<

clean:
	rm -rf obj ATH10K32.OS2 ATH10K32.map

.PHONY: clean
