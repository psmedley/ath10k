/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * os2dd.h - OS/2 pure 32-bit flat definitions for the MAC32 build (wcc386 flat model).
 *
 * There is no 16-bit code of our own any more: the device header, INIT and the strategy entry are the MAC32 template
 * (mac32hdr.asm, 0BSD), and interrupts, the context hook, PCI configuration space, DMA memory and PROTOCOL.INI come from
 * the stack's MAC32 services (struct mac32_svc). What is left here is types, the request packets the template hands to
 * mac32_strategy (flat packet, 16:16 IOCtl pointers), and the few instructions a ring-0 flat driver needs inline.
 */
#ifndef RT_OS2DD_H
#define RT_OS2DD_H

#include "kee.h"

typedef unsigned char   UCHAR;
typedef unsigned short  USHORT;
typedef unsigned long   ULONG;
typedef char            CHAR;
typedef short           SHORT;
typedef long            LONG;

/* 32-bit flat model: FAR is empty for internal pointers; FARPTR16 marks 16:16 pointers inside request packets */
#define FAR
#define NULL            0

typedef ULONG           FARPTR16;
typedef void           *PVOID;
typedef PVOID          *PPVOID;
typedef char           *PSZ;
typedef UCHAR          *PUCHAR;
typedef USHORT         *PUSHORT;
typedef ULONG          *PULONG;

/* 16:16 pointer helpers (operate on FARPTR16 values, never flat pointers) */
#define FP16_SEL(p)     ((USHORT)(((ULONG)(p)) >> 16))
#define FP16_OFF(p)     ((USHORT)(((ULONG)(p)) & 0xFFFFUL))
#define MAKE_FP16(s, o) ((((ULONG)(USHORT)(s)) << 16) | (USHORT)(o))
#define FP16_VALID(p)   ((((ULONG)(p)) & 0xFFFCFFFFUL) != 0UL)

#pragma pack(push, 1)

/* Request packet header, 13 bytes (PDD "Request Packets"). */
typedef struct {
   UCHAR  Len;
   UCHAR  Unit;
   UCHAR  Cmd;
   USHORT Status;
   ULONG  Reserved;
   ULONG  Link;
} RPH;

/* Generic IOCtl (command 10h), attribute level 3. */
typedef struct {
   RPH      rph;
   UCHAR    Category;
   UCHAR    Function;
   FARPTR16 ParmPacket;         /* 16:16 Ring-3 user pointer: not converted by the template (MAC32 1.0) */
   FARPTR16 DataPacket;         /* 16:16 Ring-3 user pointer                            */
   USHORT   sfn;
   USHORT   ParmLen;
   USHORT   DataLen;
} RP_GENIOCTL;

/* READ (04h) / WRITE (08h), character device: Xfer is a locked 32-bit physical address. */
typedef struct {
   RPH    rph;
   UCHAR  Media;
   ULONG  Xfer;
   USHORT Count;
   ULONG  StartSector;
   USHORT sfn;
} RP_RW;

/* OPEN (0Dh) / CLOSE (0Eh). */
typedef struct {
   RPH    rph;
   USHORT sfn;
} RP_OPENCLOSE;

#pragma pack(pop)

/* Strategy command codes */
#define CMD_INIT          0x00
#define CMD_READ          0x04
#define CMD_WRITE         0x08
#define CMD_OPEN          0x0D
#define CMD_CLOSE         0x0E
#define CMD_GENIOCTL      0x10
#define CMD_SHUTDOWN      0x1C
#define CMD_INITCOMPLETE  0x1F

/* Status word bits */
#define STDON             0x0100
#define STERR             0x8000
#define ERROR_I24_BAD_COMMAND  0x0003
#define ERROR_I24_GEN_FAILURE  0x000C

/* ---- plain 32-bit helpers (os2/mac32.c) --------------------------------------------- */
extern void   __cdecl rt_setmem(void *p, UCHAR c, USHORT n);
extern void   __cdecl rt_movmem(void *dst, const void *src, USHORT n);   /* overlap-safe */
extern void   __cdecl tcom_always(char c);                                /* one byte to COM1 */
extern void   __cdecl dd_iodelay(USHORT us);                              /* us * ~1 us (port 80h writes) */
extern void   __cdecl dd_speaker(USHORT on);

/* ---- inline instructions ------------------------------------------------------------ */
extern ULONG  dd_inpd(USHORT port);
#pragma aux dd_inpd = "in eax, dx" parm [dx] value [eax] modify exact [eax];
extern void   dd_outpd(USHORT port, ULONG v);
#pragma aux dd_outpd = "out dx, eax" parm [dx] [eax] modify exact [];
extern UCHAR  dd_inpb(USHORT port);
#pragma aux dd_inpb = "in al, dx" parm [dx] value [al] modify exact [al];
extern void   dd_outpb(USHORT port, UCHAR v);
#pragma aux dd_outpb = "out dx, al" parm [dx] [al] modify exact [];

extern void   rt_cli(void);
#pragma aux rt_cli = "cli" modify exact [];
extern void   rt_sti(void);
#pragma aux rt_sti = "sti" modify exact [];

/* EFLAGS as a ULONG (cli_save / flags_restore are the MAC32 example driver's helpers) */
extern ULONG  rt_flags_save(void);
#pragma aux rt_flags_save = "pushfd" "pop eax" "cli" value [eax] modify exact [eax];
extern void   rt_flags_restore(ULONG f);
#pragma aux rt_flags_restore = "push eax" "popfd" parm [eax] modify exact [];

/* test-and-set: returns the old value of *p, leaves 1 in it */
extern UCHAR  rt_tas(UCHAR *p);
#pragma aux rt_tas = "mov al, 1" "xchg al, [edx]" parm [edx] value [al] modify exact [al];

/* initial local APIC id: tells the CPUs apart in the core's try-locks */
extern USHORT rt_cpu_id(void);
#pragma aux rt_cpu_id = "push ebx" "mov eax, 1" "cpuid" "shr ebx, 24" "movzx eax, bl" "pop ebx" value [ax] modify exact [eax ecx edx];

/* try-lock on a word: 0 = taken (the word now holds id, which is not 0), 1 = it was held */
extern USHORT rt_lock_try(USHORT *p, USHORT id);
#pragma aux rt_lock_try = "xor ax, ax" "lock cmpxchg [edx], bx" "setnz al" "xor ah, ah" parm [edx] [bx] value [ax] modify exact [ax];
#define rt_lock_release(p)   (*(volatile USHORT *)(p) = 0)

/* the core's old names for the interrupt flag (a USHORT of EFLAGS) */
#define rt_irq_save()        ((USHORT)rt_flags_save())
#define rt_irq_restore(f)    do { if ((USHORT)(f) & 0x0200) rt_sti(); else rt_cli(); } while (0)

#endif
