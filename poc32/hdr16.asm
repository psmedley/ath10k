; SPDX-License-Identifier: GPL-2.0-only
; hdr16.asm - proof of concept: 16-bit device header + strategy stub that far-calls into a 32-bit object.
        bits 16

segment HEADER  class=HEADER   align=2 public use16
segment _DATA   class=DATA     align=2 public use16
segment RTEND   class=ENDDATA  align=2 public use16
segment _TEXT   class=CODE     align=2 public use16
group DGROUP HEADER _DATA RTEND

extern core_far                                 ; 32-bit object: far-callable entry (retf)

segment HEADER
global rt_head
rt_head:
        dd      -1
        dw      0x8000 | 0x0800 | 0x0180        ; character device, open/close, level 3
        dw      strat_entry
        dw      0
        db      'POC32$  '
        times 8 db 0
        dd      0                               ; capabilities

segment _DATA
global _rt_devhelp
_rt_devhelp:    dd 0
farptr32:       dd core_far                     ; 32-bit offset ...
                dw seg core_far                 ; ... and the selector of the 32-bit object

segment _TEXT
global strat_entry
strat_entry:
        cmp     byte [es:bx+2], 0               ; command 0 = INIT
        jne     .done
        mov     ax, [es:bx+14]                  ; INIT packet: DevHelp entry (offset, segment) at +14
        mov     [_rt_devhelp], ax
        mov     ax, [es:bx+16]
        mov     [_rt_devhelp+2], ax
        push    es
        push    bx
        o32 call far [farptr32]                 ; 16:32 far call (m16:32) into the 32-bit core
        pop     bx
        pop     es
        mov     word [es:bx+14], text_end       ; code end
        mov     word [es:bx+16], rt_data_end    ; data end
.done:
        mov     word [es:bx+3], 0x0100          ; status: done
        retf

segment _TEXT
text_end:

segment RTEND
rt_data_end:
