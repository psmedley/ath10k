# poc32 - proof of concept: a mixed 16-bit / 32-bit device driver

A throwaway experiment, **not part of the driver build**. It answers one question: can a physical device driver be built
here (Open Watcom `wlink` + NASM, no IBM DDK) as an LX module whose 16-bit device header and strategy stub far-call into a
32-bit flat code object?

* `hdr16.asm` - 16-bit device header (`POC32$`), a strategy stub that handles INIT and does `o32 call far [farptr32]` (a
  16:32 far call) into the 32-bit object.
* `core32.asm` - the 32-bit object: a far-callable shim (clears the upper half of ESP, which the kernel's 16-bit stack does not
  guarantee), then flat code that beeps once through the PC speaker, then `retf`.
* `poc32.lnk` - `format os2 lx phys`.
* `build.sh` - assembles and links (`nasm`, `wlink` on the PATH).

What the link produces (checked here with a small LX parser, not on OS/2): three objects, a 16-bit data object (device header
first), a 16-bit code object, and a 32-bit (`BIG`) code object; the data object holds a 16:32 pointer with a fixup to the
32-bit object.

## Version 2: a result that does not depend on sound

The first build only beeped, which a virtual machine does not play. The 32-bit shim now returns `3232h` in EAX, and the 16-bit
stub shows one of two boot messages with DevHelp SaveMessage:

* `POC32: the 32-bit code ran and returned 3232h.` - the loader accepted the module, the strategy stub ran, the 16:32 far call
  reached the 32-bit object and came back.
* `POC32: the far call came back, but not with 3232h in AX.` - it came back, but something is off.
* no message and a normal boot - the driver was not loaded or INIT did not run (check for a loader message on screen).

## Version 3: what to compare, and a way to see the result without the screen

`POC32.SYS` (945 bytes) shows the boot message and also writes progress characters to COM1; `POC32Q.SYS` (919 bytes) is the same
without the boot message (no DevHelp call after the far call), to tell a problem in the message from a problem in the far call.
COM1 characters, in order: `A` (strategy stub reached INIT), `3` (the 32-bit code is running), `B` (the far call came back),
then `K` (with 3232h) or `X` (with another value). In VirtualBox, the serial port can be sent to a file
(Settings > Serial Ports > Port 1 > "Raw File"), which gives the result even if the screen goes blank.

v2 hung the boot with a flashing cursor. A likely cause: after DevHelp SaveMessage the stub used ES (the request packet
pointer) although DevHelp may change it. v3 saves and restores ES, DS, BX, SI and DI around the call.

## Bisecting the boot hang

`POC32V1.SYS` (659 bytes) is the first build, which booted in VirtualBox; `POC32A.SYS` (the first build with the return value, the
comparison and message tables in the data object, but no COM1 characters and no message call) hung with a flashing cursor, and so
did the later ones. Each file below adds exactly one thing to `POC32R.SYS`, the first build rebuilt from the current source
(it differs from V1 only by one unused 32-bit routine). Test in this order, one per boot (change the last `DEVICE=` line of
`CONFIG.SYS`), and stop at the first one that hangs:

| File | Adds | What it tells |
|---|---|---|
| `POC32V1.SYS` | (original, booted) | control |
| `POC32R.SYS` | nothing | the rebuilt source is still fine |
| `POC32D1.SYS` | the 32-bit shim returns 3232h in EAX | EAX after the far return |
| `POC32D2.SYS` | the 16-bit stub compares AX and loads SI/AL/CX | the code after the far call |
| `POC32D3.SYS` | message tables and strings in the data object (16-bit selector fixups to its own object) | the extra link fixups |
| `POC32D4.SYS` | 120 bytes of padding in the data object | a larger data object, no fixups |
| `POC32A.SYS` ... `POC32.SYS` | the combinations that hung | |

## Round 3: what a known-good driver (uniaud32.sys) looks like

Every build so far hung the boot, even the very first one, so the module itself is suspect. `uniaud32.sys` (LX, 16-bit header and
code plus 32-bit code and data, imports `DOSCALLS` and `KEE`) differs from wlink's output in:

| | uniaud32.sys | wlink output |
|---|---|---|
| module flags | `0x20200` | `0x20010` (bit `0x10` = "no internal fixups": the loader may then skip the fixups inside the module, leaving the selector of my 16:32 pointer zero) |
| data objects | `SHARED` set | not set |
| DOS stub | none ("LX" at offset 0) | `MZ` stub, LX header at 0x90 |

`lxpatch.py` rewrites wlink's output to match (flags `0x20200`, `SHARED` on the data objects, optionally the stub removed).
Test one per boot (the last `DEVICE=` line), stop at the first that does something unexpected:

| File | Size | What |
|---|---|---|
| `POC32NP.SYS` | 762 | 16-bit only, patched flags, DOS stub kept. Expect the boot message `POC32N: loaded, INIT ran ...` |
| `POC32NS.SYS` | 618 | the same without the DOS stub |
| `POC32P.SYS` | 945 | with the 32-bit object (far call, beep, returned 3232h), patched flags, stub kept; message `POC32: the 32-bit code ran ...` |
| `POC32S.SYS` | 801 | the same without the stub |

All four also write `A`, `3`, `B`, `K` to COM1 (VirtualBox: Serial Ports > Raw File). The message appears near the end of driver
loading; a quiet boot is not proof that the driver ran.

## Round 6: what the uniaud32 project says about building a PDD (result so far: v5 also hangs, no text)

`POC32W.SYS` and `POC32WP.SYS` (v5, below) both hung with a flashing cursor and no text. From uniaud32's own build files
(netlabsorg/uniaud32, `howtobuild.txt`, `drv32/Makefile`, `tools/header.mif`):

* The driver is linked with **IBM's `ilink /PDD`** (`/packcode /packdata`), and `howtobuild.txt` says of Open Watcom's `wlink`:
  "Possible, you can try wlink, but I never did that." So the wlink route used here is unproven for a mixed PDD.
* The optional wlink branch in their Makefile is `system os2v2 physdevice option int, dosseg, map, eliminate, mang` with
  `option alignment=16` and segment classes/groups from `segments.inc` (`DATA16`, `CODE16`, `FIRSTCODE32`, `CODE32`, `DGROUP`,
  `CGROUP`). `poc32w2.lnk` links v5 that way: the module flags are still `0x20010` (a good driver has `0x20200`) and the DOS stub is
  still there, so `lxpatch.py` stays necessary, and nothing proves the kernel accepts the result.
* Kernel imports come from the module named `KEE` (`impkee.def`: `KernAllocSpinLock @10` ... `KernThunkStackTo16 @40`) and from
  `DOSCALLS` (`impdos.def`: `DOSOPEN @70`, `DOSREAD @137`, `_DOSWRITE @138`, `DOSBEEP @50`).
* uniaud32 keeps one text buffer in the 16-bit data segment and prints it with DosWrite when INIT is done or has failed.

Next step, if this is continued: build on OS/2 with the real toolchain (ilink) using uniaud32's `startup.asm` / `Makefile` as the
skeleton, instead of more blind wlink variants from Linux.

## Round 5: following uniaud32's startup.asm (v5)

`hdr16w.asm` / `core32w.asm` (build: `nasm -f obj` both, then `wlink @poc32w.lnk`; `build.sh` does not build these) follow the pattern of
uniaud32's `drv32/startup.asm` (GPL-2.0-or-later, netlabsorg/uniaud32):

* the 16-bit stub **loads DS itself** (`mov ax, DGROUP / mov ds, ax`) and saves all registers: in the earlier builds `[farptr32]` was
  read through whatever DS the kernel had, which would give a garbage far call (and fits "16-bit only boots, everything with
  the far call hangs"),
* the 32-bit entry saves DS/ES, loads the ring-0 flat data selector `0160h`, runs, restores, `retf`,
* messages go out with **DosWrite to stdout** (import `DOSWRITE` = `DOSCALLS.138`) from the 16-bit side, three lines in order:
  `INIT reached`, `calling the 32-bit core ...`, then `ran and returned 3232h` (or `returned, but not 3232h`). If only the first two appear
  the far call is the problem; if only the first appears, something between.

`POC32W.SYS` (985 bytes, plain wlink output) and `POC32WP.SYS` (patched module flags, see round 3).

## Round 4: `POC32N.SYS` (16-bit only) boots, so the container is fine

The failure must be the 32-bit object or the far call into it. At INIT a fault shows as a silent hang, but a trap at INIT COMPLETE
shows on screen (as it did with the real driver). `POC32I.SYS` (963 bytes, plain wlink output) and `POC32IP.SYS` (patched flags)
answer INIT without calling the 32-bit code and make the far call when INIT COMPLETE arrives; COM1 shows `I` (INIT COMPLETE
reached), `3` (32-bit code running), `B`, `K`. A trap screen there gives CS:EIP and the registers of the failing instruction.

## Controls after `POC32R.SYS` hung

`POC32R.SYS` hung although it differs from `POC32V1.SYS` (which booted) by one unused routine, so it is not certain that the
first build actually ran (no beep in a VM, no message, no log). Two controls, in this order:

1. `POC32V1.SYS` again, and see whether it still boots (same file as before: 659 bytes).
2. `POC32N.SYS` (542 bytes): an LX physical device driver with **only 16-bit objects**: no 32-bit object and no far call. If this
   hangs too, the LX container itself is the problem (the loader may expect something I have not set in the module header),
   not the 16:32 call.

## Boot test (on ArcaOS)

Copy `POC32.SYS` to `C:\` and add `DEVICE=C:\POC32.SYS` at the **end** of `CONFIG.SYS`. Expected: one beep of about a
second while booting, and the boot continues normally. Please report one of: the beep (success), a loader error message
(its text), a trap screen (photo), or a silent hang. Remove the line again afterwards.
