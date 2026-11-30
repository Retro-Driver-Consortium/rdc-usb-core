/*
 * rdcuhcwin.h - pure PCI controller window decode (record 0082, E2).
 * Moved from rdc-usb-windows rdcu_ehci_pure.c/.h.
 * Copyright (c) 2026 Retro Driver Consortium.
 */
#ifndef RDCUHCWIN_H
#define RDCUHCWIN_H

#include "rdcuhost.h"

/* Any context; no locks held/taken, services or waits. Start is nonnull,
   live and caller-exclusive. No retention. ClassReg is the raw DWORD at
   PCI 08h, Bar0 at 10h and Bar4 at 20h. Zero *Start first; return
   RDCU_WINDOW_IO for UHCI I/O with nonzero (Bar4 & FFE0h), MEMORY for
   OHCI/EHCI memory with nonzero (Bar0 & FFFFFFF0h); else NONE, *Start 0.
   No sizing, 64-bit BAR discovery or resource ownership is performed. */
RDCU_U32 RdcuHcWindow(RDCU_U32 ClassReg, RDCU_U32 Bar0,
                      RDCU_U32 Bar4, RDCU_U32 *Start);

#endif
