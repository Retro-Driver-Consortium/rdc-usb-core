/* rdcvpci.c - the VxD helpers' PCI configuration: mechanism #1, its probe, the
   answers for a function the host keeps, and the fence (design record 0035,
   section 3.5).

   Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.

   Source fingerprints for the rdc-usb-windows files as moved:
   src/vxd/rdcuos.c
     SHA-256 ccd75071ea26b1e7c923b4a063c758968403997f12b46460c74872be5bdcf198
     Git blob e25fa57b7d6a65d395af3baf7cca99dda2879276
   src/vxd/rdcuvxd.c
     SHA-256 f63722bc3bb9c5141e5c2597c2599f768ecc04de90d925192f09ee0ef5f8a68e
     Git blob e89bcebeda54e8ac65a7e17f3febf9c128558984

   Moved from rdc-usb-windows's src/vxd/rdcuos.c and rdcuvxd.c (record 0035 snapshot), every line placed in
   scripts/arrival/vxdhost-ranges.json: the host's rdcu_pci_hidden become its
   callback pci_kept, the seam's names rdcv_. Callable in any context, interrupts
   on or off. */
#include "rdcvlib.h"
#include "rdcvcpu.h"

static int kept(u32 bus, u32 dev, u32 fn)
{
    return rdcv_host->pci_kept != NULL && rdcv_host->pci_kept(bus, dev, fn);
}

/* a dword of configuration space as the bus has it, kept functions or not: the
   host's own walk (its devnodes, its EHCI rules) reads through this */
u32 rdcv_pci_raw(u32 bus, u32 dev, u32 fn, u32 off)
{
    u32 f = cpu_save_cli(), save = inl(0xCF8), v;
    outl(0xCF8, 0x80000000UL | (bus << 16) | (dev << 11) | (fn << 8) | (off & 0xFC));
    v = inl(0xCFC);
    outl(0xCF8, save);
    cpu_restore(f);
    return v;
}

/* ---- PCI configuration: mechanism #1 through ports 0CF8h and 0CFCh, interrupts off
   across each address-and-data pair and the address register put back
   (rdc-usb-windows's record 0003, section 6.6). A function the host keeps from
   the core (pci_kept) answers as rdc-usb-core's record 0014 asks
   (RDCV_PCI_ID_HIDDEN, usbos.h's OS_PCI_ID_HIDDEN): its identity the marker, its
   header type the function's own, read from the bus, since the scan visits the
   device's other functions by that byte; every other read all ones, and a write
   changes nothing. ---- */
static u32 pci_addr(u8 Bus, u8 Dev, u8 Fn, u32 Off)
{
    return 0x80000000UL | ((u32)Bus << 16) | ((u32)(Dev & 31) << 11) | ((u32)(Fn & 7) << 8) | (Off & 0xFC);
}

u32 rdcv_pci_read(u8 Bus, u8 Dev, u8 Fn, u32 Off, int Size)
{
    u32 f, save, v;
    if (kept(Bus, Dev, Fn) && Off == 0 && Size == 4) return RDCV_PCI_ID_HIDDEN;
    if (kept(Bus, Dev, Fn) && !(Off == 0x0E && Size == 1)) v = 0xFFFFFFFFUL;
    else {
        f = cpu_save_cli();
        save = inl(0xCF8);
        outl(0xCF8, pci_addr(Bus, Dev, Fn, Off));
        v = inl(0xCFC);
        outl(0xCF8, save);
        cpu_restore(f);
    }
    v >>= (Off & 3) * 8;
    if (Size == 1) v &= 0xFF;
    else if (Size == 2) v &= 0xFFFF;
    return v;
}

void rdcv_pci_write(u8 Bus, u8 Dev, u8 Fn, u32 Off, u32 Val, int Size)
{
    u32 f, save;
    if (kept(Bus, Dev, Fn)) return;
    f = cpu_save_cli();
    save = inl(0xCF8);
    outl(0xCF8, pci_addr(Bus, Dev, Fn, Off));
    if (Size == 1) outb((u16)(0xCFC + (Off & 3)), (u8)Val);
    else if (Size == 2) outw((u16)(0xCFC + (Off & 2)), (u16)Val);
    else outl(0xCFC, Val);
    outl(0xCF8, save);
    cpu_restore(f);
}

/* The core's fence (rdc-usb-core record 0018, sections 2 and 6; record 0019,
   question 3): Bus Master Enable, bit 2 of the PCI command register, cleared by a
   two-byte write, which leaves the status register's write-one-to-clear bits
   alone, then read back. A command register reading all ones is a function gone
   from the bus. A function the host keeps from the core is never one the core
   drives; a write to it changes nothing, so it answers 0. */
int rdcv_pci_bm_off(u8 Bus, u8 Dev, u8 Fn)
{
    u32 cmd, now;
    if (kept(Bus, Dev, Fn)) return 0;
    cmd = rdcv_pci_read(Bus, Dev, Fn, 4, 2);
    if (cmd != 0xFFFFUL) rdcv_pci_write(Bus, Dev, Fn, 4, cmd & ~4UL, 2);
    now = rdcv_pci_read(Bus, Dev, Fn, 4, 2);
    rdcv_host->logf(RDCV_LOG_INFO, "vxd: %02x:%02x.%u: bus mastering off: PCI command %04x, now %04x\n", Bus, Dev, Fn, cmd, now);
    return (now == 0xFFFFUL || !(now & 4)) ? 1 : 0;
}

/* the probe of mechanism #1: the enable bit of the address register holds. Made
   once; a host whose own walk needs it before rdcv_prepare calls it first, and
   rdcv_prepare then takes its answer. */
static u32 probed;              /* 0 not yet, 1 present, 2 absent */

int rdcv_pci_probe(void)
{
    if (probed) return probed == 1;
    {
        u32 f = cpu_save_cli(), save = inl(0xCF8), v;
        outl(0xCF8, 0x80000000UL);
        v = inl(0xCF8);
        outl(0xCF8, save);
        cpu_restore(f);
        if (v != 0x80000000UL) {
            probed = 2;
            return 0;
        }
    }
    probed = 1;
    return 1;
}
