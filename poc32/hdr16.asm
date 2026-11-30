; SPDX-License-Identifier: GPL-2.0-only
; hdr16.asm - proof of concept: 16-bit device header + strategy stub that far-calls into a 32-bit object.
        bits 16

; NOCOM: no COM1 characters; QUIET: no DevHelp SaveMessage (bisecting a boot hang)
%macro COM 0
%ifndef NOCOM
        call    com_putc
%endif
%endmacro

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
; message tables for DevHelp SaveMessage (id 1178 = "replacement string": the text is shown at the end of driver loading)
msg_ok:         dw 1178, 1
                dw str_ok, seg str_ok
msg_bad:        dw 1178, 1
                dw str_bad, seg str_bad
str_ok:         db 'POC32: the 32-bit code ran and returned 3232h.', 0
str_bad:        db 'POC32: the far call came back, but not with 3232h in AX.', 0
farptr32:       dd core_far                     ; 32-bit offset ...
                dw seg core_far                 ; ... and the selector of the 32-bit object

segment _TEXT
global strat_entry
strat_entry:
        cmp     byte [es:bx+2], 0               ; command 0 = INIT
        jne     .done
        mov     al, 'A'                         ; COM1 progress: A = strategy stub, INIT reached
        COM
        mov     ax, [es:bx+14]                  ; INIT packet: DevHelp entry (offset, segment) at +14
        mov     [_rt_devhelp], ax
        mov     ax, [es:bx+16]
        mov     [_rt_devhelp+2], ax
        push    es
        push    bx
        o32 call far [farptr32]                 ; 16:32 far call (m16:32) into the 32-bit core
        pop     bx
        pop     es
        mov     cx, ax                          ; the 32-bit shim returns 3232h in EAX
        mov     al, 'B'                         ; B = the far call came back
        COM
        mov     si, msg_ok
        mov     al, 'K'                         ; K = ... with 3232h
        cmp     cx, 0x3232
        je      .say
        mov     si, msg_bad
        mov     al, 'X'                         ; X = ... with another value
.say:
        COM
%ifndef QUIET
        push    es                              ; DevHelp may change any register: keep what we still need
        push    ds
        push    bx
        push    si
        push    di
        xor     bx, bx
        mov     dl, 0x3D                        ; DevHelp SaveMessage (DS:SI = message table)
        call    far [_rt_devhelp]
        pop     di
        pop     si
        pop     bx
        pop     ds
        pop     es
%endif
        mov     word [es:bx+14], text_end       ; code end
        mov     word [es:bx+16], rt_data_end    ; data end
.done:
        mov     word [es:bx+3], 0x0100          ; status: done
        retf

segment _TEXT
text_end:

; AL = character to COM1 (3F8h); waits a bounded time for the transmitter; preserves all registers
com_putc:
        push    ax
        push    cx
        push    dx
        mov     ah, al
        mov     cx, 0x4000
        mov     dx, 0x3FD
.w:     in      al, dx
        test    al, 0x20
        jnz     .go
        loop    .w
.go:    mov     dx, 0x3F8
        mov     al, ah
        out     dx, al
        pop     dx
        pop     cx
        pop     ax
        ret

segment RTEND
rt_data_end:
