/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * mac32.c - the MAC32 side of ATH10K32.OS2: the card, its calls, receive/transmit glue, the defer, init, strategy, and
 * the small runtime (memory moves, COM1 trace, clock) a 32-bit ring-0 driver without a C library needs.
 *
 * MAC32 (OS2TCPIP project, mac32.h) replaces the NDIS 2 face and all of the 16-bit code of the earlier mixed build:
 *   - the template header (mac32hdr.asm) registers mac32_card at INIT and calls mac32_init at INITCOMPLETE and
 *     mac32_strategy for every other request packet (OPEN, CLOSE, READ, WRITE, GENIOCTL, SHUTDOWN);
 *   - the stack calls ops->open / transmit / close / poll; the driver calls svc->rx_get / rx_put / rx_deliver /
 *     tx_ready / link, and uses svc for PCI, the interrupt, the context hook ("defer"), DMA memory and BAR mapping.
 * The chip code (the ath directory) and the GenMAC device (genmac.c, dbg.c) are unchanged except for the names of the receive calls.
 *
 * Rules kept here (mac32.h Notes): the interrupt handler only acknowledges the chip, masks it and arms the defer; the
 * stack is called at task time only (from the defer, from poll, or inside an op); transmit never blocks and may be
 * called from inside rx_deliver.
 */
#include "ath10k.h"
#include "mac32.h"

#define LINK_BPS        300000000ULL    /* what the stack is told; the real rate changes with the signal */
#define RX_SLOTS        8               /* receive buffers held at once (get ... put in one go)          */
#define RX_PASS         256             /* frames per defer pass (the stack queues 512 for all cards)    */

static int  MAC32_CALL ath_open(struct mac32 *m);
static void MAC32_CALL ath_close(struct mac32 *m);
static int  MAC32_CALL ath_transmit(struct mac32 *m, const void *frame, unsigned len);
static void MAC32_CALL ath_poll(struct mac32 *m);

static const struct mac32_ops ath_ops = {
   ath_open, ath_close, NULL, ath_transmit, NULL, NULL, ath_poll    /* wifi: no rx mode, no station address, no reset */
};

/* The module name is DRIVERNAME in PROTOCOL.INI, and the device name of the GenMAC device (mac32cfg.inc) */
static int MAC32_CALL ath_fw_name(struct mac32 *m, unsigned i, char *name, unsigned len);

struct mac32 MAC32_CALL mac32_card = {
   sizeof(struct mac32), MAC32_VERSION, "WRND32$", &ath_ops,
   { 0, 0, 0, 0, 0, 0 }, { 0, 0, 0, 0, 0, 0 }, 1514, 0, MAC32_MEDIA_WIFI, NULL, NULL, NULL,
   ath_fw_name
};

#define SVC     (mac32_card.svc)
#define M       (&mac32_card)

/* ---- state ------------------------------------------------------------------------- */
static USHORT   g_opt_v, g_opt_q, g_opt_b;
static volatile USHORT g_open;
static int      g_linkup = -1;                  /* last link state given to the stack      */
static unsigned g_defid;
static USHORT   g_defid_ok;
static volatile USHORT g_txwait;                /* transmit answered BUSY: tell the stack  */
static USHORT   g_rx_pend;                      /* frames put since the last rx_deliver    */
static void    *g_rxh[RX_SLOTS];                /* stack handles of the buffers in use     */
static UCHAR   *g_rxp[RX_SLOTS];
static USHORT   g_dlock, g_dagain;

UCHAR  g_cfgmac;                                  /* the address is fixed (NETADDRESS, or made up): the firmware's is not adopted */
UCHAR  g_mac_gen;                               /* the address was made up (no NETADDRESS) */
USHORT g_lannum = 1;
ULONG  g_hook_runs, g_hook_ms, g_ind_frames, g_ind_batches;
USHORT g_hook_armfail, g_lat_max;
ULONG  g_lat_n, g_lat_sum;
ULONG  g_tx_calls, g_tx_why[8];
USHORT g_tx_last_len, g_tx_last_et;
int    g_tx_last_rc;

/* Boot-time firmware loading needs file access at INIT, which the MAC32 template does not offer: always off here. */
USHORT g_boot_f;
USHORT g_boot_fw_open = 0xFFFF, g_boot_fw_err;
USHORT g_boot_bd_open = 0xFFFF, g_boot_bd_err;
USHORT g_boot_up_rc   = 0xFFFF;
ULONG  g_boot_fw_len, g_boot_bd_len;
UCHAR  g_boot_mac_set;

extern ULONG g_irq_t;
extern volatile USHORT g_irq_arm;
extern USHORT g_use_msi;

/* ---- the small runtime ------------------------------------------------------------- */
void __cdecl rt_setmem(void *p, UCHAR c, USHORT n)
{
   UCHAR *d = (UCHAR *)p;

   while (n--)
      *d++ = c;
}

void __cdecl rt_movmem(void *dst, const void *src, USHORT n)
{
   UCHAR       *d = (UCHAR *)dst;
   const UCHAR *s = (const UCHAR *)src;

   if (d <= s || d >= s + n) {
      while (n--)
         *d++ = *s++;
   } else {
      d += n;
      s += n;
      while (n--)
         *--d = *--s;
   }
}

/* COM1, polled, for a machine with a serial port; harmless without one */
void __cdecl tcom_always(char c)
{
   ULONG k = 0xFFFFUL;

   while (k && !(dd_inpb(0x03FD) & 0x20))
      k--;
   dd_outpb(0x03F8, (UCHAR)c);
}

void __cdecl dd_iodelay(USHORT us)
{
   while (us--)
      dd_outpb(0x80, 0);
}

void __cdecl dd_speaker(USHORT on)
{
   if (on) {
      dd_outpb(0x43, 0xB6);
      dd_outpb(0x42, 0xA9);
      dd_outpb(0x42, 0x04);
      dd_outpb(0x61, (UCHAR)(dd_inpb(0x61) | 0x03));
   } else {
      dd_outpb(0x61, (UCHAR)(dd_inpb(0x61) & 0xFC));
   }
}

ULONG qc_ms(void)
{
   volatile ULONG *sis = (volatile ULONG *)_KernSISData;
   return sis[1];                               /* SIS_MsCount at byte offset +4 in GINFOSEG */
}

#define EVT_SLEEP 0x51434101UL

void qc_msleep(USHORT ms)
{
   KernBlock(EVT_SLEEP, (ULONG)ms, KEE_BLOCK_NOSIGNALS, NULL, NULL);
}

static ULONG rdtsc_lo(void);
#pragma aux rdtsc_lo = "rdtsc" value [eax] modify exact [eax edx];

/* ---- receive: the stack's buffers ----------------------------------------------------- */
UCHAR *mac_rx_get(USHORT *handle)
{
   USHORT i;
   void  *h = NULL, *p;

   if (!g_open || !SVC || g_rx_pend >= RX_PASS)
      return NULL;                              /* the stack queues 512 frames for all cards: 256 a pass at most */
   for (i = 0; i < RX_SLOTS && g_rxp[i]; i++)
      ;
   if (i == RX_SLOTS)
      return NULL;
   p = SVC->rx_get(M, &h);
   if (!p) {
      mac32_card.stats.rx_nobuf++;
      return NULL;
   }
   g_rxh[i] = h;
   g_rxp[i] = (UCHAR *)p;
   *handle = i;
   return (UCHAR *)p;
}

void mac_rx_put(USHORT h, USHORT len)
{
   UCHAR *d;

   if (h >= RX_SLOTS || !g_rxp[h])
      return;
   d = g_rxp[h];
   mac32_card.stats.rx_frames++;
   mac32_card.stats.rx_bytes += len;
   if (d[0] & 1) {
      if (d[0] == 0xFF && d[1] == 0xFF && d[2] == 0xFF && d[3] == 0xFF && d[4] == 0xFF && d[5] == 0xFF)
         mac32_card.stats.rx_bcast++;
      else
         mac32_card.stats.rx_mcast++;
   }
   SVC->rx_put(M, g_rxh[h], len);
   g_rxp[h] = NULL;
   g_rx_pend++;
   g_ind_frames++;
}

void mac_rx_free(USHORT h)
{
   if (h >= RX_SLOTS || !g_rxp[h])
      return;
   SVC->rx_free(M, g_rxh[h]);
   g_rxp[h] = NULL;
}

USHORT g_mac32_open(void) { return g_open; }
ULONG mac32_rx_nobuf(void) { return (ULONG)mac32_card.stats.rx_nobuf; }

/* Hand the queued frames to the stack: task time (the defer) only. */
static void rx_flush(void)
{
   if (g_rx_pend) {
      g_rx_pend = 0;
      g_ind_batches++;
      SVC->rx_deliver(M);
   }
}

/* The firmware reports the card's address once it runs; an address from PROTOCOL.INI wins (the core checks g_cfgmac). */
int mac_set_addr(UCHAR *a)
{
   USHORT i;

   if (g_open)
      return -1;                                /* the stack has seen the other one (it may be set until open) */
   g_mac_gen = 0;
   for (i = 0; i < 6; i++)
      mac32_card.perm_addr[i] = mac32_card.cur_addr[i] = a[i];
   return 0;
}

/* ---- link ------------------------------------------------------------------------------ */
static void link_update(int force)
{
   int up = (g_hw_ready && g_joined && (g_open_net || g_ptk_on)) ? 1 : 0;

   if (!g_open)
      return;
   if (force || up != g_linkup) {
      g_linkup = up;
      SVC->link(M, up, up ? LINK_BPS : 0ULL);
   }
}

/* ---- the defer: the interrupt's work at task time -------------------------------------------- */
static void defer_once(void)
{
   ULONG  t_in = qc_ms();

   if (g_irq_arm) {                             /* only a defer that an interrupt brought measures the delay */
      USHORT d = (USHORT)(t_in - g_irq_t);

      g_irq_arm = 0;
      if (d > g_lat_max) g_lat_max = d;
      g_lat_sum += d;
      g_lat_n++;
   }
   g_hook_runs++;
   if (g_hw_ready) {
      ath_service();                            /* received frames are queued with rx_put as they come */
      intx_enable();
   }
   rx_flush();
   link_update(0);
   if (g_txwait && htt_tx_room()) {              /* only when a slot is free: a completion interrupt brings the next defer */
      g_txwait = 0;
      SVC->tx_ready(M);
   }
   g_hook_ms += qc_ms() - t_in;
}

static void MAC32_CALL ath_defer(struct mac32 *m)
{
   USHORT id = (USHORT)(rt_cpu_id() + 1);

   (void)m;
   if (rt_lock_try(&g_dlock, id)) {             /* another CPU runs it: it runs once more */
      g_dagain = 1;
      return;
   }
   do {
      g_dagain = 0;
      defer_once();
   } while (g_dagain);
   rt_lock_release(&g_dlock);
}

/* Any time, interrupt time too (svc->defer): run the defer soon. */
void mac_kick(void)
{
   if (g_defid_ok && SVC)
      SVC->defer(M, g_defid);
}

/* No interrupt (irq_attach failed): the system tick runs the defer instead, at interrupt time, so only defer is called. */
static void MAC32_CALL ath_timer(struct mac32 *m)
{
   (void)m;
   mac_kick();
}

void mac_poll_timer(int on)
{
   if (SVC)
      (void)SVC->timer(M, on ? 64U : 0U, ath_timer);
}

/* ---- the card's calls --------------------------------------------------------------------- */
static int MAC32_CALL ath_open(struct mac32 *m)
{
   (void)m;
   g_open = 1;
   g_linkup = -1;
   link_update(1);                              /* the link, once after open */
   mac_kick();
   return 0;
}

static void MAC32_CALL ath_close(struct mac32 *m)
{
   USHORT i;

   (void)m;
   g_open = 0;
   for (i = 0; i < RX_SLOTS; i++)
      if (g_rxp[i]) {
         SVC->rx_free(M, g_rxh[i]);
         g_rxp[i] = NULL;
      }
}

/* One whole Ethernet frame (header, no CRC). Never blocks; any CPU; also from inside rx_deliver. */
static int MAC32_CALL ath_transmit(struct mac32 *m, const void *frame, unsigned len)
{
   int r;

   g_tx_calls++;
   if (!g_open || !g_hw_ready || !g_joined || len < 14 || len > 1514) {
      g_tx_why[len < 14 || len > 1514 ? 3 : 1]++;
      m->stats.tx_err++;
      return MAC32_NOLINK;
   }
   r = sta_tx((UCHAR *)frame, (USHORT)len);
   g_tx_last_rc  = r;
   g_tx_last_len = (USHORT)len;
   g_tx_last_et  = (USHORT)((((const UCHAR *)frame)[12] << 8) | ((const UCHAR *)frame)[13]);
   if (r == 0) {
      g_tx_why[7]++;
      m->stats.tx_frames++;
      m->stats.tx_bytes += len;
      if (((const UCHAR *)frame)[0] & 1) {
         if (((const UCHAR *)frame)[0] == 0xFF)
            m->stats.tx_bcast++;
         else
            m->stats.tx_mcast++;
      }
      return MAC32_OK;
   }
   if (r == -2) {                               /* no room: the defer frees slots and tells the stack */
      g_tx_why[6]++;
      g_txwait = 1;                             /* tx_ready comes from the defer, once a completion has freed a slot */
      if (htt_tx_room())                        /* ... unless it freed one just now */
         mac_kick();
      return MAC32_BUSY;
   }
   g_tx_why[5]++;                               /* -1: no link, or never send data in the clear */
   m->stats.tx_err++;
   return MAC32_NOLINK;
}

/* About once a second, task time: let the defer look at the link and the queues. */
static void MAC32_CALL ath_poll(struct mac32 *m)
{
   (void)m;
   mac_kick();
}

/* ---- PROTOCOL.INI (svc->ini_get) --------------------------------------------------------------- */
static char lc(char c) { return (char)((c >= 'A' && c <= 'Z') ? c + 32 : c); }

static ULONG ini_num(const char *key, ULONG dflt)
{
   char  s[16];
   ULONG v = 0;
   USHORT i, any = 0;

   if (SVC->ini_get(M, key, s, sizeof(s)) < 0)
      return dflt;
   for (i = 0; s[i]; i++)
      if (s[i] >= '0' && s[i] <= '9') {
         v = v * 10 + (ULONG)(s[i] - '0');
         any = 1;
      }
   return any ? v : dflt;
}

static void read_ini(void)
{
   char  s[40];
   UCHAR m[6];
   USHORT n = 0, i;

   if (SVC->ini_get(M, "NETADDRESS", s, sizeof(s)) >= 0) {
      for (i = 0; s[i] && n < 12; i++) {
         char c = s[i];

         if (c >= '0' && c <= '9') c = (char)(c - '0');
         else if (c >= 'a' && c <= 'f') c = (char)(c - 'a' + 10);
         else if (c >= 'A' && c <= 'F') c = (char)(c - 'A' + 10);
         else continue;
         if (n & 1) m[n >> 1] = (UCHAR)((m[n >> 1] << 4) | c);
         else       m[n >> 1] = (UCHAR)c;
         n++;
      }
      if (n == 12 && !(m[0] & 1)) {
         for (i = 0; i < 6; i++)
            g_mymac[i] = m[i];
         g_cfgmac = 1;
      } else {
         SVC->log(M, DRV_NAME ": NETADDRESS \"%s\" is not 12 hex digits of an individual address: not taken", s);
      }
   }
   if (SVC->ini_get(M, "MAXWIDTH", s, sizeof(s)) >= 0) {
      ULONG w = ini_num("MAXWIDTH", 80);

      g_maxw = (UCHAR)(w >= 80 ? 2 : (w >= 40 ? 1 : 0));
   }
   if (SVC->ini_get(M, "CHANNEL", s, sizeof(s)) >= 0) {
      ULONG w = ini_num("CHANNEL", 0);

      g_forcech = (UCHAR)(w < 255 ? w : 0);
   }
   if (SVC->ini_get(M, "DEDUP", s, sizeof(s)) >= 0)
      g_dedup = (UCHAR)(s[0] == '1' || (lc(s[0]) == 'o' && lc(s[1]) == 'n') || lc(s[0]) == 'y' || lc(s[0]) == 't');
   g_use_msi = (USHORT)(ini_num("MSI", 1) != 0);
   {
      ULONG q = ini_num("IRQ", 0);                /* overrides PCI register 3Ch (a board whose BIOS wrote the wrong level) */

      if (q && q < 16)
         g_pci_irq = (UCHAR)q;
   }
   g_lannum = (USHORT)ini_num("LANNUM", 1);       /* the interface number the stack gave this MAC (the supplicant asks) */
}

/* ---- firmware files (MAC32 1.2): named in INIT, taken from PROTMAN in mac32_init ------------------------------- */
#define FW_FILE         "firmware-6.bin"
#define FW_BOARD        "board-2.bin"

static char g_fwn[2][64];                       /* the names given to PROTMAN: [0] firmware, [1] board data   */
static char g_fwalt[2][64];                     /* the same files directly in the folder, if not in the chip's */
static char g_fwdir[32] = "ATH10K";             /* folder beside ATH10K32.OS2 (PROTOCOL.INI FWDIR)            */
static const char *g_fwchip;                    /* "QCA6174" / "QCA9377": the card's own subfolder            */
static USHORT g_fwalt_first = 2;                /* which of the two came first in the second round            */

static unsigned scpy(char *d, unsigned n, const char *s)
{
   unsigned i = 0;

   while (s[i] && i + 1 < n) {
      d[i] = s[i];
      i++;
   }
   d[i] = 0;
   return i;
}

static void fwpath(char *name, unsigned len, const char *chip, const char *file)
{
   unsigned n = scpy(name, len, g_fwdir);

   if (chip) {
      n += scpy(name + n, len - n, "\\");
      n += scpy(name + n, len - n, chip);
   }
   n += scpy(name + n, len - n, "\\");
   scpy(name + n, len - n, file);
}

/* Runs inside INIT (ring 0, after the registration): only pci_*, ini_get, log, file_get; the card is not touched.
 * The card's own folder first (ATH10K\QCA6174\ or ATH10K\QCA9377\, by PCI ID), then the file directly in ATH10K\ for
 * each one that did not come: File i is read before name i + 1 is asked for. */
static int MAC32_CALL ath_fw_name(struct mac32 *m, unsigned i, char *name, unsigned len)
{
   static const char *const file[2] = { FW_FILE, FW_BOARD };
   uint32_t loc;
   char     dir[32];
   USHORT   k;

   if (i == 0) {
      if (m->svc->ini_get(m, "FWDIR", dir, sizeof(dir)) >= 0 && dir[0] && dir[0] != '\\' && dir[1] != ':')
         scpy(g_fwdir, sizeof(g_fwdir), dir);
      g_fwchip = NULL;
      if (m->svc->pci_find(m, QCA_VENDOR_ID, QCA6174_DEV_ID, 0, &loc) == 0)
         g_fwchip = "QCA6174";
      else if (m->svc->pci_find(m, QCA_VENDOR_ID, QCA9377_DEV_ID, 0, &loc) == 0)
         g_fwchip = "QCA9377";
   }
   if (i < 2) {
      fwpath(g_fwn[i], sizeof(g_fwn[i]), g_fwchip, file[i]);
      scpy(name, len, g_fwn[i]);
      return 0;
   }
   if (!g_fwchip || i > 3)
      return -1;                                /* no card folder: nothing else to try */
   for (k = 0; k < 2; k++) {                    /* the next file that did not come */
      if (i == 3 && k <= g_fwalt_first)
         continue;
      if (m->svc->file_get(m, g_fwn[k], NULL) == NULL) {
         if (i == 2)
            g_fwalt_first = k;
         fwpath(g_fwalt[k], sizeof(g_fwalt[k]), NULL, file[k]);
         scpy(name, len, g_fwalt[k]);
         return 0;
      }
   }
   return -1;
}

static int fw_copy(BLOB *b, const void *p, ULONG len)
{
   const UCHAR *s = (const UCHAR *)p;

   blob_reset(b);
   while (len) {
      USHORT k = (USHORT)(len > 0x4000UL ? 0x4000UL : len);

      if (blob_write_flat(b, s, k))
         return -1;
      s += k;
      len -= k;
   }
   b->done = 1;
   return 0;
}

static void fw_free_all(void)
{
   USHORT k;

   for (k = 0; k < 2; k++) {
      SVC->file_free(M, g_fwn[k]);
      if (g_fwalt[k][0])
         SVC->file_free(M, g_fwalt[k]);
   }
}

/* The two files from PROTMAN into the blobs, then the card up. 0 when it runs. */
static int boot_firmware(void)
{
   const void *f, *bd;
   uint32_t    fl = 0, bl = 0;
   int         rc;

   if (!MAC32_HAS(M, file_get)) {
      SVC->log(M, DRV_NAME ": this PROTMAN has no firmware files (needs OS2TCPIP 1.0.0.18): copy them to \\DEV\\WRND32$");
      return -1;
   }
   f  = SVC->file_get(M, g_fwn[0], &fl);
   if (!f)
      f = SVC->file_get(M, g_fwalt[0], &fl);
   bd = SVC->file_get(M, g_fwn[1], &bl);
   if (!bd)
      bd = SVC->file_get(M, g_fwalt[1], &bl);
   if (!f || !bd) {
      SVC->log(M, DRV_NAME ": firmware files not found (%s%s) in %s\\%s or %s\\: see the PROTMAN log; copy them to \\DEV\\WRND32$ instead",
               f ? "" : FW_FILE " ", bd ? "" : FW_BOARD, g_fwdir, g_fwchip ? g_fwchip : "?", g_fwdir);
      goto done;
   }
   if (fw_copy(&g_fwblob, f, fl) || fw_copy(&g_bdblob, bd, bl)) {
      SVC->log(M, DRV_NAME ": no memory for the firmware");
      blob_reset(&g_fwblob);
      blob_reset(&g_bdblob);
      goto done;
   }
   fw_free_all();
   f = bd = NULL;
   nic_lock();
   rc = ath_up();
   nic_unlock();
   if (rc) {
      SVC->log(M, DRV_NAME ": the adapter did not start (step %u, rc %d)", (unsigned)g_hw_state, rc);
      return -2;
   }
   return 0;
done:
   fw_free_all();
   return -1;
}

/* ---- init --------------------------------------------------------------------------------- */
static void parse_args(const char *p)
{
   char c;

   if (!p)
      return;
   for (; *p; p++)
      if (*p == '/') {
         c = (char)(p[1] & 0xDF);
         if (c == 'V')      g_opt_v = 1;
         else if (c == 'Q') g_opt_q = 1;
         else if (c == 'B') g_opt_b = 1;
      }
}

/* Boot diagnostics for a machine without a serial port. With /B the driver beeps the step number. */
static void step(USHORT n)
{
   USHORT i;

   tcom_always('['); tcom_always('S'); tcom_always((char)('0' + n / 10)); tcom_always((char)('0' + n % 10));
   tcom_always(']');
   if (!g_opt_b)
      return;
   for (i = 0; i < n; i++) {
      dd_speaker(1);
      dd_iodelay(50000);
      dd_speaker(0);
      dd_iodelay(50000);
   }
   for (i = 0; i < 6; i++)
      dd_iodelay(60000);
}

/* INITCOMPLETE, ring 0, flat stack, svc set: find the card, take the memory, read PROTOCOL.INI.
 * The chip is not touched yet: it starts when the firmware files have been copied to \DEV\WRND32$. */
int MAC32_CALL mac32_init(struct mac32 *m, const char *args)
{
   USHORT i;

   parse_args(args);
   step(1);
   if (mem_init()) {
      m->svc->log(m, DRV_NAME ": no memory for the DMA buffers");
      return 1;
   }
   step(2);
   if (pci_find()) {
      m->svc->log(m, DRV_NAME ": no Qualcomm Atheros QCA6174 (168C:003E) or QCA9377 (168C:0042) found");
      mem_release();
      return 1;
   }
   if (!g_bar0) {
      m->svc->log(m, DRV_NAME ": the adapter's registers are above 4 GB (BAR0)");
      mem_release();
      return 1;
   }
   step(3);
   if (m->svc->defer_add(m, ath_defer, &g_defid) != 0) {
      m->svc->log(m, DRV_NAME ": no defer");
      mem_release();
      return 1;
   }
   g_defid_ok = 1;
   read_ini();
   for (i = 0; i < 6; i++)
      m->perm_addr[i] = m->cur_addr[i] = g_mymac[i];
   step(4);
   if (boot_firmware() == 0)                   /* firmware from PROTMAN: the card runs, its address is known */
      for (i = 0; i < 6; i++) {
         m->cur_addr[i] = g_mymac[i];
         if (g_cfgmac)
            m->perm_addr[i] = g_wmi_mac[i];
      }
   else if (!g_cfgmac) {                       /* no NETADDRESS and no card yet: a locally administered address; the */
      ULONG t = rdtsc_lo() ^ (qc_ms() << 8) ^ ((ULONG)g_pci_bdf << 16);   /* firmware's one replaces it until open */

      g_mymac[0] = 0x02;
      g_mymac[1] = (UCHAR)(t >> 24);
      g_mymac[2] = (UCHAR)(t >> 16);
      g_mymac[3] = (UCHAR)(t >> 8);
      g_mymac[4] = (UCHAR)t;
      g_mymac[5] = (UCHAR)(t >> 11);
      g_mac_gen = 1;
      for (i = 0; i < 6; i++)
         m->perm_addr[i] = m->cur_addr[i] = g_mymac[i];
   }
   m->max_frame = 1514;
   m->caps = 0;
   m->media = MAC32_MEDIA_WIFI;
   if (!g_opt_q)
      m->svc->log(m, DRV_NAME " " DRV_VERSION " (" DRV_BUILD "): QCA%s at PCI %02x:%02x.%x, IRQ %u, %02X-%02X-%02X-%02X-%02X-%02X%s",
                  g_pci_dev == QCA9377_DEV_ID ? "9377" : "6174", (unsigned)(g_pci_bdf >> 8),
                  (unsigned)((g_pci_bdf >> 3) & 0x1F), (unsigned)(g_pci_bdf & 7), (unsigned)g_pci_irq,
                  m->cur_addr[0], m->cur_addr[1], m->cur_addr[2], m->cur_addr[3], m->cur_addr[4], m->cur_addr[5],
                  g_mac_gen ? " (made up: set NETADDRESS in PROTOCOL.INI)" : "");
   if (g_hw_ready)
      m->svc->log(m, DRV_NAME ": adapter running, %s", g_msi ? "MSI interrupt" : "legacy interrupt line");
   if (g_opt_v && !g_opt_q)
      m->svc->log(m, DRV_NAME ": GenMAC device WRND32$; firmware from %s\\ beside the driver, or copy it to \\DEV\\WRND32$", g_fwdir);
   return 0;
}

/* Every other request packet (rp flat; an IOCtl's pointers stay 16:16). The result is the packet's status word. */
unsigned MAC32_CALL mac32_strategy(struct mac32 *m, void *rp)
{
   RPH *h = (RPH *)rp;

   (void)m;
   h->Status = 0;
   switch (h->Cmd) {
   case CMD_OPEN:
      qc_dev_open(((RP_OPENCLOSE *)rp)->sfn);
      break;
   case CMD_CLOSE:
      qc_dev_close(((RP_OPENCLOSE *)rp)->sfn);
      break;
   case CMD_WRITE: {
      RP_RW *w = (RP_RW *)rp;

      qc_dev_write(w->sfn, w->Xfer, w->Count);
      break;
   }
   case CMD_READ: {
      RP_RW *r = (RP_RW *)rp;

      r->Count = qc_dev_read(r->sfn, r->Xfer, r->Count);
      break;
   }
   case CMD_GENIOCTL:
      qc_genmac_ioctl((RP_GENIOCTL *)rp);
      mac_kick();                               /* a join or leave changed the link: the defer tells the stack */
      break;
   case CMD_SHUTDOWN:
      qc_shutdown();
      break;
   default:
      break;
   }
   h->Status |= STDON;
   return h->Status;
}
