# Building (MAC32, pure 32-bit)

This branch builds `ATH10K32.OS2` as a **MAC32** driver (OS2TCPIP project, draft 0.4, `src/os2/mac32.h`): every line of the
driver is flat 32-bit ring-0 C. The only 16-bit code is the template `src/os2/mac32hdr.asm` (0BSD) that supplies the device
header, INIT and the thunks; the driver has no 16-bit segments of its own and no NDIS 2 tables.

Tools: Open Watcom 2.0 **snapshot of 29 Nov 2026 or later** (`wcc386`, `wlink` with `mixed1632` / `nofarcalls`) and JWasm 2.x
(only for `mac32hdr.asm`).

```
export WATCOM=/path/to/ow PATH=$WATCOM/binl64:/path/to/jwasm:$PATH INCLUDE=
make -C src            # Linux cross build
src\build.cmd          # OS/2 / ArcaOS
```

Result: `src/ATH10K32.OS2` (about 66 KB), link map `src/ATH10K32.map`. Layout (checked with `wdump -a`): four LX objects, the
two 16-bit ones from the template (data 0x12E, code 0x1D9 bytes) and flat CODE32 / DATA32.

* `src/ath10k.lnk` imports the KEE services the template needs (KEE.40/41, DOSCALLS 70/59/138/53/370) and the ones the driver
  uses (KernBlock 30, KernWakeup 31, KernCopyIn 50, KernCopyOut 51, KernVMAlloc 60, KernVMFree 61, KernSelToFlat 66,
  _KernSISData 90). `mac32hdr.obj` must be linked first. The device name `WRND32$` is in `src/os2/mac32cfg.inc`.
* Structure packing (`-zp1`) of the firmware wire structures is checked at compile time (`ath_chk_*`).
* The old mixed 16/32-bit sources (NDIS, 16-bit startup, resident trampolines) are in the history of `main`.
