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

## Bisecting the boot hang (v2 and v3 hang with a flashing cursor, the first build booted)

`POC32V1.SYS` (659 bytes) is the first build, which booted in VirtualBox: use it as the control. The others add one feature each
to it (the 32-bit shim also returns 3232h and the stub compares it):

| File | Size | COM1 characters | Boot message |
|---|---|---|---|
| `POC32V1.SYS` | 659 | no | no (control, booted) |
| `POC32A.SYS` | 903 | no | no |
| `POC32B.SYS` | 919 | yes | no |
| `POC32C.SYS` | 929 | no | yes |
| `POC32.SYS` | 945 | yes | yes |

Try them in that order, one per boot (change the `DEVICE=` line); the first one that hangs shows which feature does it.
If even `POC32V1.SYS` hangs now, the hang is not in the driver: boot once without the `DEVICE=` line to check.

## Boot test (on ArcaOS)

Copy `POC32.SYS` to `C:\` and add `DEVICE=C:\POC32.SYS` at the **end** of `CONFIG.SYS`. Expected: one beep of about a
second while booting, and the boot continues normally. Please report one of: the beep (success), a loader error message
(its text), a trap screen (photo), or a silent hang. Remove the line again afterwards.
