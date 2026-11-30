/*
 * xhci_pages.c - a page list converted to the engine's input (design
 * record 0058, section 4; its question 891). One element for each page a
 * chunk touches, as the bus driver's channel routine cut each mapped run
 * at page bounds (rdc-usb-windows's rdcu_hcd_dma.c, hcdMapExecute) and as
 * XhciXpipeAppendRun (xhci_xpipe.c) cuts one contiguous run, so that the
 * engine (XhciXferSubmitNormal, XhciXferSubmitControlEx and the
 * isochronous fill) takes the same list from a page list as from the
 * runs. Pages are not joined: the engine and its TD planner take one
 * element a page. Written new.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include "xhci_pages.h"

ULONG XhciPagesToSg(PUSBPORT_SCATTER_GATHER_ELEMENT el, ULONG cap,
                    const RDCU_DEVADDR *pages, ULONG pageCount,
                    ULONG pageOffset, ULONG start, ULONG length)
{
    ULONG first;
    ULONG skip;
    ULONG need;
    ULONG i;
    ULONG n;
    ULONG piece;
    ULONG done;

    if (length == 0 || pageOffset >= RDCU_PAGE_SIZE) {
        return 0;
    }
    /* The chunk's first byte and its last, counted from pages[0]'s
     * start; refused when either would not fit in 32 bits. */
    if (start > 0xFFFFFFFFUL - pageOffset ||
        length - 1UL > 0xFFFFFFFFUL - pageOffset - start) {
        return 0;
    }
    first = (pageOffset + start) / RDCU_PAGE_SIZE;
    skip = (pageOffset + start) & (RDCU_PAGE_SIZE - 1UL);
    /* Pages touched: from the first byte's page to the last byte's. */
    need = (pageOffset + start + (length - 1UL)) / RDCU_PAGE_SIZE - first +
           1UL;
    if (first >= pageCount || need > pageCount - first || need > cap) {
        return 0;
    }
    for (i = 0; i < need; i++) {
        if ((pages[first + i] & (RDCU_PAGE_SIZE - 1UL)) != 0) {
            return 0;
        }
    }
    done = 0;
    for (n = 0; n < need; n++) {
        piece = RDCU_PAGE_SIZE - skip;
        if (piece > length - done) {
            piece = length - done;
        }
        el[n].SgPhysicalAddressLo = (ULONG)pages[first + n] + skip;
        el[n].SgPhysicalAddressHi = 0;
        el[n].SgTransferLength = piece;
        el[n].SgOffset = done;
        done += piece;
        skip = 0;
    }
    return n;
}
