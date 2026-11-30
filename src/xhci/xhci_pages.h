/*
 * xhci_pages.h - a page list converted to the engine's input (design
 * record 0058, section 4; its question 891): the device address of each
 * page a buffer spans, in order, as the contract's Pages and PageOffset
 * give them (src/include/rdcuhost.h, RDCU_XFER), turned into the record's
 * scatter/gather list for one chunk of the buffer, one element for each
 * page the chunk touches. Written new.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#ifndef XHCI_PAGES_H
#define XHCI_PAGES_H

#include "xhci_types.h"
#include "xhci_usbport.h"
#include "rdcuhost.h"

/*
 * The chunk of `length` bytes that starts `start` bytes into a buffer,
 * the buffer beginning `pageOffset` bytes (less than RDCU_PAGE_SIZE) into
 * pages[0] and running through pages[1..pageCount) in order, written into
 * el[0..) as one element for each page the chunk touches: the element's
 * address the byte's device address, its length the bytes of that page
 * the chunk holds, its offset the bytes of the chunk before it, its high
 * part 0. The first element starts where the chunk does; every element
 * after it starts on a page.
 *
 * Returns the count of elements written, 1 or more; or 0, el untouched,
 * when `length` is 0, `pageOffset` is not less than a page, the chunk's
 * end does not fit in 32 bits, the list holds fewer pages than the chunk
 * reaches, the elements would be more than `cap`, or a page the chunk
 * touches is not aligned to RDCU_PAGE_SIZE. A page address is 32 bits
 * (RDCU_DEVADDR) and aligned, so no element's bytes pass 4 GB.
 *
 * Context: any; no lock. It reads its arguments and writes el alone.
 */
ULONG XhciPagesToSg(PUSBPORT_SCATTER_GATHER_ELEMENT el, ULONG cap,
                    const RDCU_DEVADDR *pages, ULONG pageCount,
                    ULONG pageOffset, ULONG start, ULONG length);

#endif
