/* rdcvcom.c - the VxD helpers' COM1 sink (design record 0035, section 7; question
   78).

   Adapted from WINUSB 1.2's src/vxd/platvxd.c in the WINUSB 1.2 snapshot,
   which carries no notice of its own: plat_putc, lines 98 to 108. The source lines and pins are in
   docs/provenance/vxd-ranges.json. The port E9h write is rdcvlog.c's, so it is
   left out here; the name is rdcv_. The wait for the transmitter is bounded, as
   WINUSB bounds it, so that a port with nothing behind it cannot hold the caller. */
#include "rdcvlib.h"
#include "rdcvcpu.h"

u16 rdcv_com_port;              /* the port's base (3F8h for COM1), 0 when off */

void rdcv_com_putc(char c)
{
    if (c == '\n') rdcv_com_putc('\r');
    {
        int i;
        for (i = 0; i < 10000 && !(inb((u16)(rdcv_com_port + 5)) & 0x20); i++) ;
        outb(rdcv_com_port, (u8)c);
    }
}

/* Serialized qualified startup, either IF state, no lock or IRQ depth.
   The startup allowance covers this bounded direct sink. */
void rdcv_startup_log(const char *message)
{
    while (*message) outb(0xE9, (u8)*message++);
}
