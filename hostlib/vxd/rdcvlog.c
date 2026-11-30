/* rdcvlog.c - the VxD helpers' log: port E9h byte by byte, and COM1 when the host
   turns it on (design record 0035, section 3; question 78).

   Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.

   Source fingerprints for the rdc-usb-windows files as moved:
   src/vxd/rdcuvxd.c
     SHA-256 f63722bc3bb9c5141e5c2597c2599f768ecc04de90d925192f09ee0ef5f8a68e
     Git blob e89bcebeda54e8ac65a7e17f3febf9c128558984

   Moved from rdc-usb-windows's src/vxd/rdcuvxd.c (record 0035 snapshot), every line placed in
   scripts/arrival/vxdhost-ranges.json; the copy to COM1 added, its sink WINUSB's
   (rdcvcom.c). Callable in any context, interrupts on or off. */
#include "rdcvlib.h"
#include "rdcvcpu.h"

/* ---- the log: port E9h (rdc-usb-windows's record 0003, section 6.7), as that
   host writes it, a newline a line feed alone; COM1 as WINUSB writes it ---- */
void rdcv_log(const char *s)
{
    while (*s) {
        outb(0xE9, (u8)*s);
        if (rdcv_com_port) rdcv_com_putc(*s);
        s++;
    }
}
