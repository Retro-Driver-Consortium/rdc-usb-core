/*
 * rdcuhcwin.c - PCI controller window decode (record 0082, E2).
 * Moved from rdc-usb-windows rdcu_ehci_pure.c, written there for record 0052.
 * Copyright (c) 2026 Retro Driver Consortium.
 */
#include "rdcuhcwin.h"

/* Any context; no locks held/taken, services or waits. Start is live,
   nonnull and caller-exclusive; no input or output is retained.
   UHCI 1.1 sections 2.2.1-2.2.2; OHCI 1.0a Appendix A tables A-1/A-3/A-4;
   EHCI 1.0 sections 2.1.2-2.1.3; PCI 2.3 section 6.2.5.1.
   Preserve the original masks even for nonstandard BAR attribute inputs. */
RDCU_U32 RdcuHcWindow(RDCU_U32 ClassReg, RDCU_U32 Bar0,
                      RDCU_U32 Bar4, RDCU_U32 *Start)
{
    RDCU_U32 cls = ClassReg >> 8;

    *Start = 0;
    if (cls == RDCU_PCI_CLASS_UHCI) {
        if ((Bar4 & 1UL) == 0 || (Bar4 & 0xFFE0UL) == 0) {
            return RDCU_WINDOW_NONE;
        }
        *Start = Bar4 & 0xFFE0UL;
        return RDCU_WINDOW_IO;
    }
    if (cls == RDCU_PCI_CLASS_OHCI || cls == RDCU_PCI_CLASS_EHCI) {
        if ((Bar0 & 1UL) != 0 || (Bar0 & ~0xFUL) == 0) {
            return RDCU_WINDOW_NONE;
        }
        *Start = Bar0 & ~0xFUL;
        return RDCU_WINDOW_MEMORY;
    }
    return RDCU_WINDOW_NONE;
}

