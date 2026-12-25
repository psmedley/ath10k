/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * mem.c - DMA memory (the stack's svc->dma_alloc), physical mapping for the device's write buffer, and the firmware blobs.
 *
 * The DMA rings and buffers come from the MAC32 service dma_alloc: resident, physically contiguous memory under 4 GB
 * with its physical address. They are carved out of sixteen 64 KB chunks taken in mac32_init (as before). The firmware
 * files, written to \DEV\WRND32$ at run time, are kept in plain fixed 64 KB blocks (KernVMAlloc, no contiguity needed).
 */
#include "ath10k.h"
#include "mac32.h"

extern struct mac32 mac32_card;

#define NCHUNK      16                          /* 16 x 64 KB = 1 MB of contiguous DMA chunks   */
#define CHUNK_SZ    0x10000UL
#define CHUNK_TOP   0xFFF0U

static UCHAR *g_cva[NCHUNK];
static ULONG  g_cphys[NCHUNK];
static USHORT g_cused[NCHUNK];
static USHORT g_nchunk;

#define NBIG        8
static struct { UCHAR *va; ULONG size; } g_big[NBIG];

BLOB g_fwblob, g_bdblob;

/* Fixed flat memory for the firmware blobs (no physical address needed) */
static int vmalloc_flat(ULONG size, void **out_va)
{
   void *va = NULL;
   short sel = 0;
   ULONG flags = KEE_VMA_FIXED | KEE_VMA_USEHIGHMEM;
   APIRET rc;

   rc = KernVMAlloc(size, flags, &va, (void **)-1, &sel);
   if (rc == 87 && (flags & KEE_VMA_USEHIGHMEM)) {
      flags &= ~KEE_VMA_USEHIGHMEM;
      rc = KernVMAlloc(size, flags, &va, (void **)-1, &sel);
   }
   if (rc != 0 || !va)
      return -1;
   *out_va = va;
   return 0;
}

/* mac32_init: take the contiguous DMA chunks. */
int mem_init(void)
{
   USHORT i;

   for (i = 0; i < NCHUNK; i++) {
      uint32_t ph = 0;
      void *va = mac32_card.svc->dma_alloc(&mac32_card, CHUNK_SZ, 0, &ph);

      if (!va)
         break;
      g_cva[i]   = (UCHAR *)va;
      g_cphys[i] = ph;
      g_cused[i] = 0;
   }
   g_nchunk = i;
   return g_nchunk ? 0 : -2;
}

/* mac32_init failed: give the chunks back (the services' rule: dma_free is the MAC's own). */
void mem_release(void)
{
   USHORT i;

   for (i = 0; i < g_nchunk; i++)
      mac32_card.svc->dma_free(&mac32_card, g_cva[i], CHUNK_SZ);
   g_nchunk = 0;
}

/* Carve a buffer whose PHYSICAL address is aligned to align (power of 2, <= 4096). */
int dma_get_al(USHORT size, USHORT align, DMA *d)
{
   USHORT c, pad, m;

   if (align < 8)
      align = 8;
   m = (USHORT)(align - 1);
   size = (USHORT)((size + 7) & ~7);
   for (c = 0; c < g_nchunk; c++) {
      ULONG ph = g_cphys[c] + g_cused[c];

      pad = (USHORT)((align - ((USHORT)ph & m)) & m);
      if ((ULONG)g_cused[c] + pad + size > CHUNK_TOP)
         continue;
      g_cused[c] = (USHORT)(g_cused[c] + pad);
      d->va   = g_cva[c] + g_cused[c];
      d->phys = g_cphys[c] + g_cused[c];
      g_cused[c] = (USHORT)(g_cused[c] + size);
      rt_setmem(d->va, 0, size);
      return 0;
   }
   return -1;
}

int dma_get(USHORT size, DMA *d)
{
   return dma_get_al(size, 8, d);
}

USHORT dma_free_bytes(void)
{
   USHORT c, best = 0;

   for (c = 0; c < g_nchunk; c++)
      if ((USHORT)(CHUNK_TOP - g_cused[c]) > best)
         best = (USHORT)(CHUNK_TOP - g_cused[c]);
   return best;
}

USHORT dma_nchunks(void) { return g_nchunk; }
USHORT dma_chunk_free(USHORT c) { return (USHORT)(CHUNK_TOP - g_cused[c]); }

/* A larger physically contiguous block (page aligned: the service gives whole pages). */
int dma_big_alloc(ULONG size, USHORT align, DMA *d)
{
   ULONG alloc_sz;
   uint32_t ph = 0;
   void *va;
   USHORT i;

   (void)align;
   alloc_sz = (size + 4095UL) & ~4095UL;
   if (!alloc_sz)
      alloc_sz = 4096UL;
   d->va = NULL;
   d->phys = 0;
   for (i = 0; i < NBIG && g_big[i].va; i++)
      ;
   if (i == NBIG)
      return -2;
   va = mac32_card.svc->dma_alloc(&mac32_card, alloc_sz, 0, &ph);
   if (!va)
      return -1;
   {                                            /* the service's memory is not promised zeroed */
      UCHAR *z = (UCHAR *)va;
      ULONG  k;

      for (k = 0; k < alloc_sz; k += 4096UL)
         rt_setmem(z + k, 0, 4096);
   }
   g_big[i].va   = (UCHAR *)va;
   g_big[i].size = alloc_sz;
   d->va   = (UCHAR *)va;
   d->phys = ph;
   return 0;
}

void dma_big_free(DMA *d)
{
   USHORT i;

   if (!d || !d->va)
      return;
   for (i = 0; i < NBIG; i++)
      if (g_big[i].va == d->va) {
         mac32_card.svc->dma_free(&mac32_card, d->va, g_big[i].size);
         g_big[i].va = NULL;
         break;
      }
   d->va = NULL;
   d->phys = 0;
}

/* Task-time physical-to-linear mapping of the device write buffer (same algorithm as uniaud32 __ioremap / iounmap). */
void *phys_ioremap(ULONG phys, ULONG size)
{
   ULONG off  = phys & 0xFFFUL;
   ULONG base = phys & ~0xFFFUL;
   ULONG len  = (size + off + 0xFFFUL) & ~0xFFFUL;
   void *va   = NULL;
   short sel  = 0;

   if (!len)
      len = 4096UL;
   if (KernVMAlloc(len, KEE_VMA_PHYS, &va, (void **)&base, &sel) != 0 || !va)
      return NULL;
   return (void *)((UCHAR *)va + off);
}

void phys_iounmap(void *va)
{
   if (va)
      KernVMFree((void *)(((ULONG)va) & ~0xFFFUL));
}

/* ---- firmware blobs (flat 64 KB blocks) ---------------------------------------------- */
void blob_reset(BLOB *b)
{
   b->len  = 0;
   b->done = 0;
}

int blob_write_flat(BLOB *b, const UCHAR *src, USHORT n)
{
   ULONG pos_off = 0;

   while (n) {
      ULONG  bi   = b->len >> 16;
      USHORT boff = (USHORT)(b->len & 0xFFFFUL);
      ULONG  room;
      USHORT k;

      if (bi >= BLOB_MAXBLK)
         return -1;
      if (bi >= b->nblk) {
         void *va = NULL;

         if (vmalloc_flat(CHUNK_SZ, &va))
            return -2;
         b->blk[b->nblk++] = (UCHAR *)va;
      }
      room = CHUNK_SZ - boff;
      k = (room < (ULONG)n) ? (USHORT)room : n;
      rt_movmem(b->blk[bi] + boff, src + pos_off, k);
      b->len  += k;
      pos_off += k;
      n = (USHORT)(n - k);
   }
   return 0;
}

int blob_write(BLOB *b, ULONG src_phys, USHORT n)
{
   UCHAR *src_va;
   int    rc;

   if (!n)
      return 0;
   src_va = (UCHAR *)phys_ioremap(src_phys, (ULONG)n);
   if (!src_va)
      return -3;
   rc = blob_write_flat(b, src_va, n);
   phys_iounmap(src_va);
   return rc;
}

int blob_read(BLOB *b, ULONG off, UCHAR *dst, USHORT n)
{
   if (off + n > b->len || off + n < off)
      return -1;
   while (n) {
      ULONG  bi   = off >> 16;
      USHORT boff = (USHORT)(off & 0xFFFFUL);
      ULONG  room = CHUNK_SZ - boff;
      USHORT k    = (room < (ULONG)n) ? (USHORT)room : n;

      rt_movmem(dst, b->blk[bi] + boff, k);
      dst += k;
      off += k;
      n = (USHORT)(n - k);
   }
   return 0;
}

ULONG blob_rd32(BLOB *b, ULONG off)
{
   U32 v;

   v.l = 0;
   blob_read(b, off, v.b, 4);
   return v.l;
}
