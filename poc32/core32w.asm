; SPDX-License-Identifier: GPL-2.0-only
; core32w.asm - the 32-bit side of poc32 v5: like uniaud32's STRATEGY_ it saves the segment registers and loads the kernel's
; ring-0 flat data selector before running anything; then it beeps and returns 3232h in EAX.
        bits 32

segment CODE32 class=CODE align=4 public use32
segment DATA32 class=DATA align=4 public use32

DOS32FLATDS equ 0x0160                          ; ring-0 flat data selector (FS held 0160 with a 4 GB limit in a trap screen)

segment CODE32
global core_far
core_far:
        push    ds
        push    es
        pushad
        mov     ax, DOS32FLATDS
        mov     ds, ax
        mov     es, ax
        call    beep32
        popad
        pop     es
        pop     ds
        mov     eax, 0x3232                     ; tell the 16-bit side that we ran
        retf                                    ; pops EIP and CS (32-bit far return)

beep32:
        mov     al, 0xB6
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
