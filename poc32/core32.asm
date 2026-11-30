; SPDX-License-Identifier: GPL-2.0-only
; core32.asm - proof of concept: the 32-bit side. Far-callable shim, then flat code that beeps via the PC speaker.
        bits 32

segment CODE32 class=CODE align=4 public use32
segment DATA32 class=DATA align=4 public use32

segment CODE32
global core_far
core_far:
        pushad
        movzx   esp, sp                         ; the kernel's stack is 16-bit: clear the upper half before using ESP
        call    beep32
        popad
        mov     eax, 0x3232                     ; tell the 16-bit side that we ran
        retf                                    ; pops EIP and CS (32-bit far return)

beep32:
        mov     al, 0xB6                        ; PIT channel 2, square wave, 440 Hz-ish divisor
        out     0x43, al
        mov     ax, 2712
        out     0x42, al
        mov     al, ah
        out     0x42, al
        in      al, 0x61
        or      al, 3
        out     0x61, al
        mov     ecx, 0x4000000
.w:     dec     ecx
        jnz     .w
        in      al, 0x61
        and     al, 0xFC
        out     0x61, al
        ret
