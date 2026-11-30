; SPDX-License-Identifier: GPL-2.0-only
; hdr16w.asm - proof of concept v5, following the pattern of uniaud32's startup.asm (GPL-2.0-or-later, netlabsorg/uniaud32):
;  * the 16-bit stub loads DS itself (an LX driver is not guaranteed to get its data segment in DS),
;  * the far call into the 32-bit core goes through a 16:32 pointer,
;  * messages are printed with DosWrite (stdout, imported from DOSCALLS) from the 16-bit side.
        bits 16

segment HEADER  class=HEADER   align=2 public use16
segment _DATA   class=DATA     align=2 public use16
segment RTEND   class=ENDDATA  align=2 public use16
segment _TEXT   class=CODE     align=2 public use16
group DGROUP HEADER _DATA RTEND

extern core_far                                 ; 32-bit object: far-callable entry (retf)
extern DOSWRITE                                 ; DOSCALLS.138: USHORT DosWrite(HFILE, PVOID, USHORT, PUSHORT) pascal far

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
nwritten:       dw 0
m_init:         db 'POC32: INIT reached (16-bit stub, DS set).', 13, 10
m_init_end:
m_call:         db 'POC32: calling the 32-bit core ...', 13, 10
m_call_end:
m_ok:           db 'POC32: the 32-bit core ran and returned 3232h.', 13, 10
m_ok_end:
m_bad:          db 'POC32: the 32-bit core returned, but not 3232h.', 13, 10
m_bad_end:
farptr32:       dd core_far                     ; 32-bit offset ...
                dw seg core_far                 ; ... and the selector of the 32-bit object

segment _TEXT
; say(SI = message offset, CX = length): DosWrite to stdout; preserves everything the caller needs
say:
        pusha
        push    word 1                          ; HFILE = stdout
        push    ds
        push    si                              ; far pointer to the text
        push    cx                              ; length
        push    ds
        push    word nwritten                   ; far pointer to the byte count
        call    far DOSWRITE
        popa
        ret

global strat_entry
strat_entry:
        cmp     byte [es:bx+2], 0               ; command 0 = INIT
        jne     .other
        pusha                                   ; keep every register: the kernel does not promise anything
        push    ds
        push    es
        mov     ax, DGROUP                      ; load DS ourselves, as uniaud32 does
        mov     ds, ax
        mov     ax, [es:bx+14]                  ; INIT packet: DevHelp entry (offset, segment) at +14
        mov     [_rt_devhelp], ax
        mov     ax, [es:bx+16]
        mov     [_rt_devhelp+2], ax
        mov     si, m_init
        mov     cx, m_init_end - m_init
        call    say
        mov     si, m_call
        mov     cx, m_call_end - m_call
        call    say
        push    es
        push    bx
        o32 call far [farptr32]                 ; 16:32 far call (m16:32) into the 32-bit core
        pop     bx
        pop     es
        mov     si, m_ok
        mov     cx, m_ok_end - m_ok
        cmp     ax, 0x3232
        je      .say
        mov     si, m_bad
        mov     cx, m_bad_end - m_bad
.say:
        call    say
        mov     word [es:bx+14], text_end       ; code end
        mov     word [es:bx+16], rt_data_end    ; data end
        mov     word [es:bx+3], 0x0100          ; status: done
        pop     es
        pop     ds
        popa
        retf
.other:
        mov     word [es:bx+3], 0x0100          ; status: done
        retf

text_end:

segment RTEND
rt_data_end:
