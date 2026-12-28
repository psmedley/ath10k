/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * pci.c - PCI discovery and configuration space (MAC32 services pci_find / pci_read / pci_write), flat BAR0 MMIO
 * (mmio_map), and the interrupt (irq_attach, one shared legacy line).
 *
 * The interrupt handler does not touch the stack: it acknowledges the chip, masks its interrupts and arms the defer
 * (mac32.c), which runs the service loop at task time and unmasks again. The stack's EOI is sent by PROTMAN.
 * MSI is not offered by MAC32 1.0, so the interrupt is the shared legacy line.
 */
#include "ath10k.h"
#include "mac32.h"

extern struct mac32 mac32_card;
#define SVC     (mac32_card.svc)
#define M       (&mac32_card)

#define PCI_CMD_MEM     0x0002
#define PCI_CMD_MASTER  0x0004
#define PCI_CMD_INTXDIS 0x0400

USHORT g_pci_bdf = 0xFFFF;
USHORT g_pci_ven, g_pci_dev, g_pci_subven, g_pci_subdev;
UCHAR  g_pci_rev, g_pci_irq, g_pci_pin;
ULONG  g_bar0;
ULONG  g_bar_len = 0x00200000UL;                /* QCA6174/QCA9377 BAR0 is 2 MB                 */

static volatile UCHAR *g_bar0_va;
USHORT g_nbarsel;                               /* 1 when flat BAR0 mapping is active           */
USHORT g_irq_hooked, g_irq_spurious;
USHORT g_use_msi = 1;                           /* PROTOCOL.INI MSI = 0 turns it off                      */
USHORT g_msi;                                   /* the interrupt is an MSI vector                         */
ULONG  g_irq_count;
volatile USHORT g_irq_arm;                    /* set by the handler, cleared by the defer it armed          */
ULONG  g_irq_t;                                 /* ms of the last handled interrupt (mac32.c's defer measures the delay) */

/* ---- PCI configuration space through the stack's services --------------------------------- */
ULONG pci_cfg_rd32(UCHAR reg)
{
   uint32_t v = 0xFFFFFFFFUL;

   if (g_pci_bdf == 0xFFFF || SVC->pci_read(M, g_pci_bdf, reg, 4, &v))
      return 0xFFFFFFFFUL;
   return v;
}

void pci_cfg_wr32(UCHAR reg, ULONG v)
{
   if (g_pci_bdf != 0xFFFF)
      (void)SVC->pci_write(M, g_pci_bdf, reg, 4, v);
}

USHORT pci_cfg_rd16(UCHAR reg)
{
   uint32_t v = 0xFFFFUL;

   if (g_pci_bdf == 0xFFFF || SVC->pci_read(M, g_pci_bdf, reg, 2, &v))
      return 0xFFFF;
   return (USHORT)v;
}

void pci_cfg_wr16(UCHAR reg, USHORT val)
{
   if (g_pci_bdf != 0xFFFF)
      (void)SVC->pci_write(M, g_pci_bdf, reg, 2, val);
}

/* Find the first 168C:003E (QCA6174) or 168C:0042 (QCA9377) PCI function. */
int pci_find(void)
{
   static const USHORT ids[2] = { QCA6174_DEV_ID, QCA9377_DEV_ID };
   uint32_t loc = 0, v;
   USHORT   k;

   for (k = 0; k < 2; k++)
      if (SVC->pci_find(M, QCA_VENDOR_ID, ids[k], 0, &loc) == 0)
         break;
   if (k == 2)
      return -1;
   g_pci_bdf = (USHORT)loc;
   g_pci_ven = QCA_VENDOR_ID;
   g_pci_dev = ids[k];
   v = pci_cfg_rd32(0x08);
   g_pci_rev = (UCHAR)v;
   v = pci_cfg_rd32(0x2C);
   g_pci_subven = (USHORT)v;
   g_pci_subdev = (USHORT)(v >> 16);
   v = pci_cfg_rd32(0x3C);
   g_pci_irq = (UCHAR)v;
   g_pci_pin = (UCHAR)(v >> 8);
   v = pci_cfg_rd32(0x10);
   g_bar0 = v & 0xFFFFFFF0UL;
   if ((v & 0x06) == 0x04 && pci_cfg_rd32(0x14) != 0UL) {
      qc_err("BAR0 is above 4 GB, not reachable", pci_cfg_rd32(0x14));
      g_bar0 = 0;
   }
   return 0;
}

/* Memory decode and bus mastering on, INTx allowed; ASPM off (ath10k hif_power_up). */
int pci_enable(void)
{
   USHORT cmd, st;
   UCHAR  cap;
   USHORT guard = 0;

   cmd = pci_cfg_rd16(0x04);
   cmd |= PCI_CMD_MEM | PCI_CMD_MASTER;
   cmd &= ~PCI_CMD_INTXDIS;
   pci_cfg_wr16(0x04, cmd);

   st = pci_cfg_rd16(0x06);
   if (!(st & 0x0010))
      return 0;
   cap = (UCHAR)(pci_cfg_rd16(0x34) & 0xFC);
   while (cap && guard++ < 48) {
      U32 c;

      c.l = pci_cfg_rd32(cap);
      if (c.b[0] == 0x10) {
         USHORT lc = pci_cfg_rd16((UCHAR)(cap + 0x10));

         pci_cfg_wr16((UCHAR)(cap + 0x10), (USHORT)(lc & ~0x0003));
         break;
      }
      cap = (UCHAR)(c.b[1] & 0xFC);
   }
   return 0;
}

/* ---- Flat 32-bit BAR0 MMIO (single 2 MB mapping) ------------------------------------ */
int bar_map(void)
{
   if (g_bar0_va)
      return 0;
   if (!g_bar0)
      return -1;
   g_bar0_va = (volatile UCHAR *)SVC->mmio_map(M, g_bar0, g_bar_len ? g_bar_len : 0x00200000UL);
   if (!g_bar0_va)
      return -2;
   g_nbarsel = 1;
   return 0;
}

ULONG ath_rd(ULONG off)
{
   if (!g_bar0_va || off + 4 > g_bar_len)
      return 0xFFFFFFFFUL;
   return *(volatile ULONG *)(g_bar0_va + off);
}

void ath_wr(ULONG off, ULONG v)
{
   if (!g_bar0_va || off + 4 > g_bar_len)
      return;
   *(volatile ULONG *)(g_bar0_va + off) = v;
}

/* ---- legacy interrupt (ath10k pci.c) ------------------------------------------------ */
void intx_disable_clear(void)
{
   ath_wr(SOC_CORE_BASE + PCIE_INTR_ENABLE_ADDRESS, 0UL);
   ath_wr(SOC_CORE_BASE + PCIE_INTR_CLR_ADDRESS, PCIE_INTR_FIRMWARE_MASK | PCIE_INTR_CE_MASK_ALL);
   (void)ath_rd(SOC_CORE_BASE + PCIE_INTR_ENABLE_ADDRESS);
}

void intx_enable(void)
{
   ath_wr(SOC_CORE_BASE + PCIE_INTR_ENABLE_ADDRESS, PCIE_INTR_FIRMWARE_MASK | PCIE_INTR_CE_MASK_ALL);
   (void)ath_rd(SOC_CORE_BASE + PCIE_INTR_ENABLE_ADDRESS);
}

/* ---- the defer (mac32.c) --------------------------------------------------------------- */
int hook_init(void)
{
   return 0;                                    /* svc->defer_add was done in mac32_init */
}

void hook_arm(void)
{
   mac_kick();
}

/* Interrupt time, on PROTMAN's flat stack, shared line: 1 when the chip was the reason. Only the chip, the defer and
 * the log are touched here (the stack's calls are for task time). */
static int MAC32_CALL ath_isr(struct mac32 *m)
{
   ULONG cause;

   (void)m;
   if (!g_bar0_va)
      return 0;
   cause = ath_rd(SOC_CORE_BASE + PCIE_INTR_CAUSE_ADDRESS);
   if (cause == 0xFFFFFFFFUL || !(cause & (PCIE_INTR_FIRMWARE_MASK | PCIE_INTR_CE_MASK_ALL))) {
      g_irq_spurious++;
      return 0;
   }
   intx_disable_clear();
   g_irq_count++;
   g_irq_t = qc_ms();
   g_irq_arm = 1;
   mac_kick();
   return 1;
}

int irq_hook(void)
{
   if (g_irq_hooked)
      return 0;
   if (g_pci_irq == 0 || g_pci_irq == 0xFF)
      return -1;
   intx_disable_clear();                        /* nobody takes the card's interrupts between the calls */
   if (g_use_msi && MAC32_HAS(M, irq_attach_msi) && SVC->irq_attach_msi(M, (uint32_t)g_pci_bdf, ath_isr) == 0) {
      g_irq_hooked = 1;
      g_msi = 1;                                /* its own vector: PROTMAN sends the EOI, also when the handler says 0 */
      return 0;
   }
   g_msi = 0;
   if (SVC->irq_attach(M, g_pci_irq, ath_isr)) {
      mac_poll_timer(1);                        /* polled: the tick runs the defer */
      return -2;
   }
   g_irq_hooked = 1;
   return 0;
}

void irq_unhook(void)
{
   if (g_irq_hooked) {
      intx_disable_clear();
      SVC->irq_detach(M);
      g_irq_hooked = 0;
      g_msi = 0;
   }
   mac_poll_timer(0);
}
