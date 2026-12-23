/*
 * test_ct_iso.c - the shared layer's isochronous slice on the frame axis
 * (src/common/usbiso.c over src/common/rdcuiso.c; design record 0063,
 * sections 4.1, 4.2 and 5) on the fake host of the contract: UsbFrame and
 * UsbIsoInfo themselves, on a controller and a pipe made by hand with a
 * modelled frame counter. These are the cases of the interim seam's suite
 * test_isoseam.c that test_ctdev.c, which reads the slice through the
 * device layer's entries, does not cover (release 2's task 2.3-2;
 * docs/testing/seam-cases-common.md).
 *
 * Cases: a table without FrameRead refused with nothing written; the axis
 * over a 16-bit counter's wrap, a time unread beyond its whole lap taken
 * from the host's clock, one more a reading while the counter is stopped
 * or the controller is not running, asleep, failed, removed or retired,
 * the counter then not read, and forward to an 11-bit counter's bits when
 * it runs again; a pipe's limits at full and high speed, the window's
 * figures, and what is refused. The counter is read with the controller
 * lock held.
 *
 * Built with RDCU_ON_CONTRACT (scripts/test-usb.ps1).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <string.h>
#include "fakehost.h"
#include "usbnt.h"

static int Fails;
static int Checks;
static const char *Case = "";

#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL [%s] %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

/* The modelled counter */
static int Stopped;
static ULONG Raw, Mask, Uf;
static int Reads, ReadsUnlocked;

static BOOLEAN TFrameRead(USB_HC *Hc, ULONG *raw, ULONG *mask, ULONG *uf)
{
    (void)Hc;
    Reads++;
    if (!FhCtlHeld()) {
        ReadsUnlocked++;
    }
    if (Stopped) {
        return FALSE;
    }
    *raw = Raw;
    *mask = Mask;
    *uf = Uf;
    return TRUE;
}

/* Tables with and without the member; nothing else of them is called */
static HCD_OPS WithOps;
static HCD_OPS WithoutOps;

static struct RdcuHost Host;
static USB_HC Hc;
static USB_DEV Dev;
static USB_PIPE Iso;
static USB_PIPE Bulk;

static void Fresh(const char *name, const HCD_OPS *ops)
{
    Case = name;
    FhReset();
    FhHostInit(&Host);
    memset(&Hc, 0, sizeof(Hc));
    memset(&Dev, 0, sizeof(Dev));
    memset(&Iso, 0, sizeof(Iso));
    memset(&Bulk, 0, sizeof(Bulk));
    Hc.Host = &Host;
    Hc.Ops = ops;
    Hc.Running = 1;
    Hc.IsoMaxPackets = 40;
    Dev.Hc = &Hc;
    Dev.Speed = USB_SPEED_FULL;
    Iso.Dev = &Dev;
    Iso.Type = USB_EP_ISOCH;
    Iso.Opened = 1;
    Iso.MaxPacket = 192;
    Iso.Interval = 1;
    Iso.IsoSlots = 8;
    Bulk.Dev = &Dev;
    Bulk.Type = USB_EP_BULK;
    Bulk.Opened = 1;
    Stopped = 0;
    Raw = 0;
    Mask = 0x7FF;
    Uf = USB_NO_UFRAME;
    Reads = 0;
    ReadsUnlocked = 0;
    FhSetClock(0);
    FhSetContext(FH_CTX_WORK);
}

static void TestWithout(void)
{
    ULONG f = 77;
    ULONG u = 77;
    USB_ISO_INFO i;

    Fresh("a table without FrameRead", &WithoutOps);
    memset(&i, 0x5A, sizeof(i));
    CHECK(UsbFrame(&Hc, &f, &u) == USB_ERR_PARAM && f == 77 && u == 77, "UsbFrame refused, nothing written");
    CHECK(UsbIsoInfo(&Iso, &i) == USB_ERR_PARAM && i.MaxPackets == 0x5A5A5A5AUL, "UsbIsoInfo refused, nothing written");
}

static void TestAxis(void)
{
    ULONG f = 0;
    ULONG u = 0;
    ULONG last;

    Fresh("the axis on the host's clock", &WithOps);
    CHECK(UsbFrame(&Hc, NULL, &u) == USB_ERR_PARAM && UsbFrame(&Hc, &f, NULL) == USB_ERR_PARAM &&
          UsbFrame(NULL, &f, &u) == USB_ERR_PARAM, "no room, no controller");
    /* OHCI's 16-bit counter, no microframe */
    Mask = 0xFFFF;
    Raw = 0xFFF0;
    FhSetClock(500);
    CHECK(UsbFrame(&Hc, &f, &u) == USB_OK && f == 0xFFF0 && u == USB_NO_UFRAME, "rule 4: the first reading");
    Raw = 0x0010;
    FhSetClock(532);
    CHECK(UsbFrame(&Hc, &f, &u) == USB_OK && f == 0x10010UL, "rule 2: the 16-bit wrap carried");
    /* seventy seconds unread, more than OHCI's whole lap */
    Raw = (0x10010UL + 70000) & 0xFFFF;
    FhSetClock(532 + 70000);
    CHECK(UsbFrame(&Hc, &f, &u) == USB_OK && f == 0x10010UL + 70000, "rule 5: the host's clock taken, no lap lost");
    last = f;
    Stopped = 1;
    CHECK(UsbFrame(&Hc, &f, &u) == USB_OK && f == last + 1 && u == USB_NO_UFRAME, "rule 3: the counter stopped");
    Stopped = 0;
    Hc.Running = 0;
    CHECK(UsbFrame(&Hc, &f, &u) == USB_OK && f == last + 2, "rule 3: not running");
    Hc.Running = 1;
    Hc.Sleeping = 1;
    CHECK(UsbFrame(&Hc, &f, &u) == USB_OK && f == last + 3, "rule 3: asleep");
    Hc.Sleeping = 0;
    Hc.Failed = 1;
    CHECK(UsbFrame(&Hc, &f, &u) == USB_OK && f == last + 4, "rule 3: failed");
    Hc.Failed = 0;
    Hc.Removed = 1;
    CHECK(UsbFrame(&Hc, &f, &u) == USB_OK && f == last + 5, "rule 3: removed");
    Hc.Removed = 0;
    Hc.Retired = 1;
    CHECK(UsbFrame(&Hc, &f, &u) == USB_OK && f == last + 6, "rule 3: retired");
    Hc.Retired = 0;
    CHECK(Reads == 4, "the counter read only while the controller runs");
    /* an 11-bit counter with its microframe, running again */
    Mask = 0x7FF;
    Raw = 0x123;
    Uf = 6;
    FhSetClock(532 + 70010);
    CHECK(UsbFrame(&Hc, &f, &u) == USB_OK && (f & 0x7FF) == 0x123 && (LONG)(f - (last + 6)) > 0 &&
          f - (last + 6) <= 0x800 && u == 6, "rule 4: forward to the counter's bits within a lap, its microframe");
    CHECK(ReadsUnlocked == 0 && !FhCtlHeld(), "read with the lock held, the lock let go");
    CHECK(FhViolations() == 0, "no call the contract forbids");
}

static void TestInfo(void)
{
    USB_ISO_INFO i;

    Fresh("a pipe's limits", &WithOps);
    Raw = 0x200;
    FhSetClock(100);
    memset(&i, 0, sizeof(i));
    CHECK(UsbIsoInfo(&Iso, &i) == USB_OK && i.Frame == 0x200 && i.Microframe == USB_NO_UFRAME,
          "the frame read in the same hold");
    CHECK(i.IntervalUframes == 8 && i.MaxPackets == 40 && i.MaxPacketBytes == 192, "full speed: the figures");
    Iso.Mult = 3;
    CHECK(UsbIsoInfo(&Iso, &i) == USB_OK && i.MaxPacketBytes == 192, "full speed: no transactions counted");
    Iso.Mult = 0;
    CHECK(i.Lead == USB_ISO_LEAD_FRAMES && i.Ahead == USB_ISO_AHEAD_FRAMES && i.Behind == USB_ISO_BEHIND_FRAMES &&
          i.Span == USB_ISO_SPAN_FRAMES && i.Flags == 0, "the three cores' window, no start moved");
    CHECK(i.Lead == 2 && i.Ahead == 900 && i.Behind == 1024 && i.Span == 900, "record 0063, section 5's figures");
    Dev.Speed = USB_SPEED_HIGH;
    Iso.MaxPacket = 1024;
    Iso.Mult = 3;
    Iso.IsoSlots = 1;
    Uf = 4;
    CHECK(UsbIsoInfo(&Iso, &i) == USB_OK && i.MaxPacketBytes == 3072 && i.IntervalUframes == 1 && i.Microframe == 4,
          "high speed: three transactions a microframe");
    Iso.Mult = 1;
    CHECK(UsbIsoInfo(&Iso, &i) == USB_OK && i.MaxPacketBytes == 1024, "high speed: one transaction");
    CHECK(UsbIsoInfo(&Iso, NULL) == USB_ERR_PARAM && UsbIsoInfo(NULL, &i) == USB_ERR_PARAM, "no room, no pipe");
    CHECK(UsbIsoInfo(&Bulk, &i) == USB_ERR_PARAM, "a pipe not isochronous");
    Iso.Opened = 0;
    CHECK(UsbIsoInfo(&Iso, &i) == USB_ERR_PARAM, "a pipe not open");
    Iso.Opened = 1;
    /* the boundary is the absence notice, which comes after Gone
       (record 0063; RdcuPipeIsoInfo) */
    Dev.Gone = 1;
    CHECK(UsbIsoInfo(&Iso, &i) == USB_OK, "a device gone, its absence not told: still answered");
    Dev.Absent = 1;
    CHECK(UsbIsoInfo(&Iso, &i) == USB_ERR_NODEV, "a device whose absence was told");
    Dev.Gone = Dev.Absent = 0;
    CHECK(!FhCtlHeld(), "the lock let go on every answer");
    CHECK(FhViolations() == 0, "no call the contract forbids");
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    WithOps.Name = "with FrameRead";
    WithOps.FrameRead = TFrameRead;
    WithoutOps.Name = "without";
    TestWithout();
    TestAxis();
    TestInfo();
    if (Fails == 0) {
        printf("test_ct_iso: all %d checks passed\n", Checks);
        return 0;
    }
    printf("test_ct_iso: %d of %d checks failed\n", Fails, Checks);
    return 1;
}
