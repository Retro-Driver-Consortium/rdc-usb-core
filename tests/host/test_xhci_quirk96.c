/*
 * test_xhci_quirk96.c - host test of two checks of the xHCI core against the
 * older systems' controller limits (design record 0025, section 8; windows
 * task 18.6):
 *
 * - the log line for a Renesas uPD720201 or uPD720202 whose Controller Not
 *   Ready never clears at a start, the card having no firmware: given for
 *   1912:0014 and 1912:0015 only, only at a start (not on the in-place
 *   recovery), only when CNR stays set, and with the identity as its value;
 *   a controller of another vendor, another Renesas device and the same
 *   words in the other order log nothing, a Renesas controller whose CNR
 *   clears logs nothing and resets as before;
 *
 * - TD Size on a controller below xHCI 1.0 against that revision's rule
 *   (4.11.2.4 of 0.96: the bytes of the TD from this TRB on, this TRB's
 *   included, in units of 1 KB, rounded down, at most 31, and no zeroing on
 *   the last TRB), at the revisions the form is chosen for, and at the
 *   boundaries of the rule: 1 KB less one byte, 1 KB, one byte over, the
 *   31 KB and 32 KB ends of the field, a TD cut at 1 KB and inside it, and
 *   the zero-length TD.
 *
 * xhci_init.c is compiled into this program unchanged, by #include, as
 * test_xhci_zero64.c does it, with test_cmd's files linked, and its outward
 * calls are this file's. Expected values are written out as literals, not
 * produced by the code under test.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <string.h>
#include "xhci.h"
#include "test_harness.h"

#define UNREFERENCED_PARAMETER(p) ((void)(p))

#include "rdcuhost.h"

RDCU_U32 RdcuSvcAtomicAdd(volatile RDCU_U32 *p, RDCU_I32 delta)
{
    *p = *p + (RDCU_U32)delta;
    return *p;
}

void RdcuSvcStall(RDCU_U32 us)
{
    (void)us;
}

RDCU_TOKEN RdcuSvcCtlLock(RDCU_HOST *host)
{
    (void)host;
    return 0;
}

void RdcuSvcCtlUnlock(RDCU_HOST *host, RDCU_TOKEN token)
{
    (void)host;
    (void)token;
}

/* This model exercises the non-start path. */
RDCU_U32 RdcuSvcSleep(RDCU_HOST *host, RDCU_U32 ms)
{
    (void)host;
    (void)ms;
    return RDCU_WAIT_ELAPSED;
}

RDCU_U32 RdcuSvcClockMs(void)
{
    return 0;
}

RDCU_U32 RdcuSvcWaitCancelled(RDCU_HOST *host)
{
    (void)host;
    return RDCU_CANCEL_NONE;
}

/* The notes xhci_init.c makes are kept here, by name, in place of the log's
 * ring (xhci_cmd.c, which holds the real one, is included first). */
static ULONG noteCount;
static ULONG noteNameHits;      /* notes named "start.renesas.nofirmware" */
static ULONG noteLastValue;     /* that note's value */
static VOID testLogNote(PXHCI_EXTENSION ext, const char *name, ULONG value)
{
    (void)ext;
    noteCount++;
    if (strcmp(name, "start.renesas.nofirmware") == 0) {
        noteNameHits++;
        noteLastValue = value;
    }
}

#include "xhci_cmd.c"
#define XhciLogNote testLogNote
#include "xhci_init.c"

/* ------------------------------------------------------------------ */
/* The modelled BAR and configuration space                            */
/* ------------------------------------------------------------------ */

#define OPS             0x20UL          /* CAPLENGTH of the modelled BAR */
#define RTS             0x600UL         /* RTSOFF                         */
#define R_USBCMD        (OPS + 0x00UL)
#define R_CRCR          (OPS + 0x18UL)
#define R_DCBAAP        (OPS + 0x30UL)
#define R_ERSTBA        (RTS + 0x20UL + 0x10UL)
#define R_ERDP          (RTS + 0x20UL + 0x18UL)
#define BAR_WORDS       0x400UL

#define BME             0x0004U

static XHCI_CORE gCore;
#define gExt (gCore.Hc)

static ULONG bar[BAR_WORDS];
static ULONG barReads;
static ULONG barAllOnesAt;      /* an offset that reads all ones, or 0 */

#define WLOG_MAX 64
static ULONG wlogOff[WLOG_MAX];
static ULONG wlogVal[WLOG_MAX];
static ULONG wlogCount;

static USHORT pciCommand;
static ULONG pciStuck;          /* a write of Command does not take */
static ULONG pciAllOnes;        /* 1: every read of Command answers all ones;
                                 * 2: every read after a write does;
                                 * 3: every read after a write setting BME */
static ULONG pciSetSeen;
static ULONG pciWrites;
static ULONG pciWriteAt;        /* wlogCount when Command was last written */
static USHORT pciLogVal[WLOG_MAX];
static ULONG pciLogAt[WLOG_MAX];  /* wlogCount at each write of Command */
static ULONG pciLogCount;
static ULONG resets;
static ULONG resetHadHigh;      /* DCBAAP's high half when HCRST was written */
static ULONG waits;
static ULONG delayMs;
static ULONG delayAt;           /* wlogCount at the last wait */

static ULONG capRead(ULONG off)
{
    switch (off) {
    case 0x00: return 0x01000020UL;     /* HCIVERSION 1.0, CAPLENGTH 20h */
    case 0x04: return 0x04000120UL;     /* 4 ports, 1 interrupter, 32 slots */
    case 0x10: return 0x03000000UL;     /* HCCPARAMS1: xECP at 0xC00 */
    case 0x14: return 0x00000800UL;     /* DBOFF */
    case 0x18: return RTS;              /* RTSOFF */
    default:   return 0;
    }
}

ULONG XhciRead32(PXHCI_EXTENSION ext, ULONG barOffset)
{
    (void)ext;
    barReads++;
    if (barAllOnesAt != 0 && barOffset == barAllOnesAt) {
        return 0xFFFFFFFFUL;
    }
    if (barOffset < OPS) {
        return capRead(barOffset);
    }
    if (barOffset / 4UL >= BAR_WORDS) {
        CHECK(0, "a read inside the modelled BAR");
        return 0;
    }
    return bar[barOffset / 4UL];
}

VOID XhciWrite32(PXHCI_EXTENSION ext, ULONG barOffset, ULONG value)
{
    (void)ext;
    if (wlogCount < WLOG_MAX) {
        wlogOff[wlogCount] = barOffset;
        wlogVal[wlogCount] = value;
    }
    wlogCount++;
    if (barOffset / 4UL < BAR_WORDS) {
        bar[barOffset / 4UL] = value;
    }
    /* A reset the model completes at once; the stale halves go with it
     * only where the zeroing took them (they are kept through it, as the
     * Renesas parts are said to keep them). */
    if (barOffset == R_USBCMD && (value & 0x2UL) != 0) {
        bar[R_USBCMD / 4] = value & ~0x2UL;
        resets++;
        resetHadHigh = bar[(R_DCBAAP + 4UL) / 4];
    }
}

VOID XhciWrite64(PXHCI_EXTENSION ext, ULONG barOffset, ULONG low)
{
    XhciWrite32(ext, barOffset, low);
    XhciWrite32(ext, barOffset + 4UL, 0);
}

ULONG XhciReadOp(PXHCI_EXTENSION ext, ULONG opOffset)
{
    return XhciRead32(ext, OPS + opOffset);
}

VOID XhciWriteOp(PXHCI_EXTENSION ext, ULONG opOffset, ULONG value)
{
    XhciWrite32(ext, OPS + opOffset, value);
}

ULONG XhciReadRt(PXHCI_EXTENSION ext, ULONG rtOffset)
{
    return XhciRead32(ext, RTS + rtOffset);
}

ULONG XhciReadIr0(PXHCI_EXTENSION ext, ULONG irOffset)
{
    return XhciRead32(ext, RTS + 0x20UL + irOffset);
}

VOID XhciWriteIr0(PXHCI_EXTENSION ext, ULONG irOffset, ULONG value)
{
    XhciWrite32(ext, RTS + 0x20UL + irOffset, value);
}

ULONG XhciReadPortsc(PXHCI_EXTENSION ext, ULONG port)
{
    (void)ext;
    (void)port;
    return 0;
}

VOID XhciWritePortsc(PXHCI_EXTENSION ext, ULONG port, ULONG value)
{
    (void)ext;
    (void)port;
    (void)value;
}

VOID XhciWriteDoorbell(PXHCI_EXTENSION ext, ULONG slot, ULONG value)
{
    (void)ext;
    (void)slot;
    (void)value;
    CHECK(0, "no doorbell is rung");
}

ULONG XhciBarReader(PVOID context, ULONG byteOffset)
{
    return XhciRead32((PXHCI_EXTENSION)context, byteOffset);
}

MPSTATUS XhciReadPciConfig(PXHCI_EXTENSION ext, ULONG offset, PVOID buffer,
                           ULONG length)
{
    (void)ext;
    memset(buffer, 0, length);
    if (offset == 0x04UL && length == 2) {
        USHORT v = pciCommand;

        if (pciAllOnes == 1 || (pciAllOnes == 2 && pciWrites != 0) ||
            (pciAllOnes == 3 && pciSetSeen)) {
            v = 0xFFFFU;
        }
        memcpy(buffer, &v, 2);
    }
    return MP_STATUS_SUCCESS;
}

MPSTATUS XhciWritePciConfig(PXHCI_EXTENSION ext, ULONG offset, PVOID buffer,
                            ULONG length)
{
    USHORT v;

    (void)ext;
    CHECK(offset == 0x04UL && length == 2, "only Command is written");
    pciWrites++;
    pciWriteAt = wlogCount;
    memcpy(&v, buffer, 2);
    if ((v & BME) != 0) {
        pciSetSeen = 1;
    }
    if (pciLogCount < WLOG_MAX) {
        pciLogVal[pciLogCount] = v;
        pciLogAt[pciLogCount] = wlogCount;
    }
    pciLogCount++;
    if (!pciStuck) {
        pciCommand = v;
    }
    return MP_STATUS_SUCCESS;
}

/* One reading: a bit that is not as wanted stays so (a bounded wait that
 * runs out). */
ULONG XhciWaitForBits(PXHCI_EXTENSION ext, ULONG barOffset, ULONG mask,
                      ULONG want, ULONG timeoutMs, ULONG *lastValue)
{
    ULONG v;

    (void)timeoutMs;
    v = XhciRead32(ext, barOffset);
    waits++;
    if (lastValue != NULL) {
        *lastValue = v;
    }
    return (v & mask) == want;
}

ULONG XhciWaitForBitsTimed(PXHCI_EXTENSION ext, ULONG barOffset, ULONG mask,
                           ULONG want, ULONG timeoutMs, ULONG *lastValue,
                           ULONG *waitedUs)
{
    *waitedUs = 0;
    return XhciWaitForBits(ext, barOffset, mask, want, timeoutMs, lastValue);
}

VOID XhciDelayMs(PXHCI_EXTENSION ext, ULONG milliseconds)
{
    (void)ext;
    delayMs += milliseconds;
    delayAt = wlogCount;
}

/* ------------------------------------------------------------------ */
/* What xhci_cmd.c and xhci_init.c call that this test does not reach  */
/* ------------------------------------------------------------------ */

ULONG XhciResourcesRequired = 0;

ULONG XhciTimerArm(PXHCI_TIMERS t, ULONG index, ULONG milliseconds,
                   const VOID *context, ULONG contextLength,
                   XHCI_TIMER_FIRE *fire, XHCI_TIMER_OLDER *older,
                   XHCI_TIMER_ARMED *armed)
{
    (void)t;
    (void)index;
    (void)milliseconds;
    (void)context;
    (void)contextLength;
    (void)fire;
    (void)older;
    (void)armed;
    CHECK(0, "no timer is armed");
    return XHCI_TIMER_ARM_REFUSED;
}

ULONG XhciTimerRungPublish(XHCI_TIMER_RUNG *rung, const XHCI_TIMER_ARMED *armed,
                           ULONG epoch, ULONG generation, ULONG phase,
                           ULONG attempt)
{
    (void)rung;
    (void)armed;
    (void)epoch;
    (void)generation;
    (void)phase;
    (void)attempt;
    return 0;
}

VOID HcdSvcRequestResetWhy(PXHCI_EXTENSION ext, ULONG reason, ULONG slot,
                           ULONG port, ULONG extra)
{
    (void)ext;
    (void)reason;
    (void)slot;
    (void)port;
    (void)extra;
}

VOID HcdSvcRequestResetPlaced(PXHCI_EXTENSION ext, ULONG reason, ULONG extra,
                              const XHCI_RESET_REC *place)
{
    (void)ext;
    (void)reason;
    (void)extra;
    (void)place;
}

VOID HcdSvcWhyStageLocked(PXHCI_EXTENSION ext, ULONG reason, ULONG slot,
                          ULONG extra)
{
    (void)ext;
    (void)reason;
    (void)slot;
    (void)extra;
}

VOID HcdSvcDmaNotStopped(PXHCI_EXTENSION ext)
{
    (void)ext;
}

/* The controller block's own page, as a host with no larger ring answers. */
ULONG HcdSvcEventRing(PXHCI_EXTENSION ext, volatile XHCI_TRB **va, PULONG pa)
{
    *va = (volatile XHCI_TRB *)XhciCommonAt(ext, ext->Layout.EventRingOffset);
    *pa = XhciCommonPA(ext, ext->Layout.EventRingOffset);
    return ext->Layout.EventRingTrbs;
}

VOID XhciRootHubRetireOperations(PXHCI_EXTENSION ext)
{
    (void)ext;
}

VOID XhciRootHubDeferredWork(PXHCI_EXTENSION ext, ULONG armMode)
{
    (void)ext;
    (void)armMode;
}

ULONG XhciRootHubInit(PXHCI_EXTENSION ext, ULONG afterRestore)
{
    (void)ext;
    (void)afterRestore;
    return 0;
}

VOID XhciSlotCommandEvent(PXHCI_EXTENSION ext, ULONG completionCode,
                          ULONG control)
{
    (void)ext;
    (void)completionCode;
    (void)control;
}

VOID XhciSlotCommandAbortEnded(PXHCI_EXTENSION ext)
{
    (void)ext;
}

VOID XhciSlotCommandLost(PXHCI_EXTENSION ext)
{
    (void)ext;
}

VOID XhciSlotCommandSlotFatal(PXHCI_EXTENSION ext, ULONG completionCode,
                              ULONG control)
{
    (void)ext;
    (void)completionCode;
    (void)control;
}

VOID XhciSlotDeferredWorkForced(PXHCI_EXTENSION ext, ULONG armMode)
{
    (void)ext;
    (void)armMode;
}

VOID XhciSlotInit(PXHCI_EXTENSION ext)
{
    (void)ext;
}

VOID XhciSlotInvalidateAll(PXHCI_EXTENSION ext, ULONG controllerStopped)
{
    (void)ext;
    (void)controllerStopped;
}

VOID XhciSlotResumeSweep(PXHCI_EXTENSION ext)
{
    (void)ext;
}

ULONG XhciSlotSaveBusy(PXHCI_EXTENSION ext)
{
    (void)ext;
    return 0;
}

ULONG XhciSlotSaveCommit(PXHCI_EXTENSION ext)
{
    (void)ext;
    return 1;
}

ULONG XhciSlotSaveSpoiled(PXHCI_EXTENSION ext)
{
    (void)ext;
    return 0;
}

VOID XhciEnableInterrupts(PXHCI_EXTENSION ext)
{
    (void)ext;
}

ULONG XhciEventDiscardStale(PXHCI_EXTENSION ext, PULONG fatalEvent)
{
    (void)ext;
    *fatalEvent = XHCI_RESTORE_FATAL_NONE;
    return 0;
}


/* ------------------------------------------------------------------ */
/* The Renesas log line                                                */
/* ------------------------------------------------------------------ */

/* Run xhciReset on a controller of `vendorDevice` whose USBSTS reads
 * `usbsts`, at a start or (belowPassive) on the in-place recovery, and
 * answer what it returned. */
static ULONG runReset(ULONG vendorDevice, ULONG usbsts, ULONG belowPassive)
{
    memset(&gCore, 0, sizeof(gCore));
    memset(bar, 0, sizeof(bar));
    gExt.HcInfo.OperationalOffset = OPS;
    gExt.HcInfo.RuntimeOffset = RTS;
    gExt.IoSpaceLength = 0x1000UL;
    gExt.HcInfoStatus = XHCI_HC_OK;
    gExt.PciVendorDevice = vendorDevice;
    gExt.InitBelowPassive = belowPassive;
    bar[(OPS + 0x04UL) / 4] = usbsts;
    barReads = 0;
    barAllOnesAt = 0;
    wlogCount = 0;
    resets = 0;
    waits = 0;
    noteCount = 0;
    noteNameHits = 0;
    noteLastValue = 0;
    return xhciReset(&gExt, NULL, 0);
}

static void test_renesas_line(void)
{
    ULONG r;

    /* uPD720201 and uPD720202, CNR (bit 11) stuck with HCHalted: refused,
     * no HCRST written, one line with the identity. */
    r = runReset(0x00141912UL, 0x00000801UL, 0);
    CHECK_EQ(r, 0, "1912:0014 with CNR stuck: the start is refused");
    CHECK_EQ(resets, 0, "no HCRST is written");
    CHECK_EQ(wlogCount, 0, "nothing is written");
    CHECK_EQ(noteNameHits, 1, "one no-firmware line");
    CHECK_EQ(noteLastValue, 0x00141912UL, "its value is the identity");
    CHECK_EQ(noteCount, 1, "and no other note");

    r = runReset(0x00151912UL, 0x00000800UL, 0);
    CHECK_EQ(r, 0, "1912:0015 with CNR stuck: refused");
    CHECK_EQ(noteNameHits, 1, "one no-firmware line");
    CHECK_EQ(noteLastValue, 0x00151912UL, "its value is the identity");

    /* The same words in the other order, the neighbours of both devices,
     * the NEC id of the earlier part, other vendors: no line, the refusal
     * as before. */
    r = runReset(0x19120014UL, 0x00000801UL, 0);
    CHECK_EQ(r, 0, "vendor 0014, device 1912: refused");
    CHECK_EQ(noteNameHits, 0, "no line for the words reversed");
    (void)runReset(0x00131912UL, 0x00000801UL, 0);
    CHECK_EQ(noteNameHits, 0, "no line for 1912:0013");
    (void)runReset(0x00161912UL, 0x00000801UL, 0);
    CHECK_EQ(noteNameHits, 0, "no line for 1912:0016");
    (void)runReset(0x01941033UL, 0x00000801UL, 0);
    CHECK_EQ(noteNameHits, 0, "no line for 1033:0194, the NEC part");
    (void)runReset(0x1E318086UL, 0x00000801UL, 0);
    CHECK_EQ(noteNameHits, 0, "no line for an Intel controller");
    r = runReset(0, 0x00000801UL, 0);
    CHECK_EQ(r, 0, "an identity never read: refused");
    CHECK_EQ(noteNameHits, 0, "no line when the identity is unread");

    /* A USBSTS that reads all ones is not a controller waiting for its
     * firmware: refused, no line. */
    r = runReset(0x00151912UL, 0xFFFFFFFFUL, 0);
    CHECK_EQ(r, 0, "all ones: refused");
    CHECK_EQ(noteNameHits, 0, "no line for a controller that does not answer");

    /* The in-place recovery is not a start: no line. */
    r = runReset(0x00151912UL, 0x00000801UL, 1);
    CHECK_EQ(r, 0, "recovery with CNR stuck: refused");
    CHECK_EQ(noteNameHits, 0, "no line below PASSIVE_LEVEL");

    /* A Renesas controller that is ready resets as every other and says
     * nothing. */
    r = runReset(0x00151912UL, 0x00000001UL, 0);
    CHECK_EQ(r, 1, "1912:0015 ready: the reset completes");
    CHECK_EQ(resets, 1, "one HCRST");
    CHECK_EQ(noteNameHits, 0, "no line");
}

static void test_renesas_ids(void)
{
    CHECK_EQ(xhciRenesasNoRomId(0x00141912UL), 1, "uPD720201");
    CHECK_EQ(xhciRenesasNoRomId(0x00151912UL), 1, "uPD720202");
    CHECK_EQ(xhciRenesasNoRomId(0x00131912UL), 0, "device below");
    CHECK_EQ(xhciRenesasNoRomId(0x00161912UL), 0, "device above");
    CHECK_EQ(xhciRenesasNoRomId(0x00140000UL), 0, "no vendor");
    CHECK_EQ(xhciRenesasNoRomId(0x00141911UL), 0, "vendor below");
    CHECK_EQ(xhciRenesasNoRomId(0x00141913UL), 0, "vendor above");
    CHECK_EQ(xhciRenesasNoRomId(0x01941033UL), 0, "NEC uPD720200");
    CHECK_EQ(xhciRenesasNoRomId(0), 0, "unread");
    CHECK_EQ(xhciRenesasNoRomId(0xFFFFFFFFUL), 0, "all ones");
}

/* ------------------------------------------------------------------ */
/* TD Size below xHCI 1.0                                              */
/* ------------------------------------------------------------------ */

typedef struct _SGB {
    USBPORT_SCATTER_GATHER_LIST List;
    USBPORT_SCATTER_GATHER_ELEMENT More[XHCI_XFER_MAX_DATA_TRBS];
} SGB;

static void sgbAdd(SGB *sg, ULONG pa, ULONG length, ULONG offset)
{
    USBPORT_SCATTER_GATHER_ELEMENT *e;

    e = &sg->List.SgElement[sg->List.SgElementCount];
    e->SgPhysicalAddressLo = pa;
    e->SgTransferLength = length;
    e->SgOffset = offset;
    sg->List.SgElementCount++;
}

/* A bulk OUT TD of fragments `a` and `b` (b may be 0) at Max Packet Size
 * 512, its TD Size form chosen from `hciVersion` as the controller's start
 * chooses it. Answers the TD Size field of TRB `which`. */
static ULONG tdSizeOf(ULONG hciVersion, ULONG a, ULONG b, ULONG which)
{
    XHCI_NORMAL_REQUEST req;
    XHCI_TRB out[XHCI_XFER_MAX_DATA_TRBS];
    SGB sg;
    ULONG count;

    memset(&sg, 0, sizeof(sg));
    if (a != 0) {
        sgbAdd(&sg, 0x0D000000UL, a, 0);
    }
    if (b != 0) {
        sgbAdd(&sg, 0x0D010000UL, b, a);
    }
    memset(&req, 0, sizeof(req));
    req.TransferLength = a + b;
    req.MaxPacketSize = 512;
    req.SgList = &sg.List;
    req.TdSizeForm = XhciTdSizeFormOf(hciVersion);
    count = 0;
    CHECK_EQ(XhciXferBuildNormal(&req, 0, out, XHCI_XFER_MAX_DATA_TRBS,
                                 &count), XHCI_XFER_OK, "the TD is built");
    CHECK(which < count, "the TRB asked for exists");
    return XHCI_TRB_GET_TD_SIZE(out[which].Status);
}

static void test_form_by_version(void)
{
    static const ULONG below[] = { 0x0000, 0x0090, 0x0095, 0x0096, 0x0099,
                                   0x00FE, 0x00FF };
    static const ULONG from[] = { 0x0100, 0x0110, 0x0120, 0x0200 };
    ULONG i;

    for (i = 0; i < sizeof(below) / sizeof(below[0]); i++) {
        CHECK_EQ(XhciTdSizeFormOf(below[i]), XHCI_TD_SIZE_FORM_KIB,
                 "below 1.0: 1 KB units");
    }
    for (i = 0; i < sizeof(from) / sizeof(from[0]); i++) {
        CHECK_EQ(XhciTdSizeFormOf(from[i]), XHCI_TD_SIZE_FORM_PACKETS,
                 "from 1.0: packets");
    }
}

static void test_kib_boundaries(void)
{
    static const struct {
        ULONG Length;
        ULONG Want;
    } one[] = {
        { 1, 0 }, { 511, 0 }, { 512, 0 }, { 1023, 0 }, { 1024, 1 },
        { 1025, 1 }, { 2047, 1 }, { 2048, 2 }, { 31743, 30 },
        { 31744, 31 }, { 32767, 31 }, { 32768, 31 }
    };
    ULONG i;

    /* The last TRB, which is the whole TD, carries its own length in KB:
     * the specification does not clear it below 1.0. */
    for (i = 0; i < sizeof(one) / sizeof(one[0]); i++) {
        CHECK_EQ(tdSizeOf(0x0096, one[i].Length, 0, 0), one[i].Want,
                 "one TRB: its length / 1024, held to 31");
    }
    CHECK_EQ(tdSizeOf(0x0096, 0, 0, 0), 0, "a zero-length TD: 0");

    /* A TD of two TRBs cut at 1 KB and inside it: the first TRB counts the
     * bytes from itself to the end of the TD, the second its own. */
    CHECK_EQ(tdSizeOf(0x0096, 512, 512, 0), 1, "512+512: first 1024 / 1024");
    CHECK_EQ(tdSizeOf(0x0096, 512, 512, 1), 0, "512+512: last 512 / 1024");
    CHECK_EQ(tdSizeOf(0x0096, 1024, 1, 0), 1, "1024+1: first 1025 / 1024");
    CHECK_EQ(tdSizeOf(0x0096, 1024, 1, 1), 0, "1024+1: last 1 / 1024");
    CHECK_EQ(tdSizeOf(0x0096, 1, 1023, 0), 1, "1+1023: first 1024 / 1024");
    CHECK_EQ(tdSizeOf(0x0096, 1, 1022, 0), 0, "1+1022: first 1023 / 1024");
    CHECK_EQ(tdSizeOf(0x0096, 1024, 1024, 0), 2, "1024+1024: first");
    CHECK_EQ(tdSizeOf(0x0096, 1024, 1024, 1), 1, "1024+1024: last");
    CHECK_EQ(tdSizeOf(0x0096, 1000, 2000, 0), 2, "1000+2000: first");
    CHECK_EQ(tdSizeOf(0x0096, 1000, 2000, 1), 1, "1000+2000: last");
    CHECK_EQ(tdSizeOf(0x0096, 32768, 32768, 0), 31, "64 KB held to 31");
    CHECK_EQ(tdSizeOf(0x0096, 32768, 32768, 1), 31, "32 KB held to 31");
    CHECK_EQ(tdSizeOf(0x0096, 32768, 31743, 1), 30, "last of 32 KB+31743");

    /* A controller of 1.0 or later is not this form: packets, and 0 on
     * the last TRB. */
    CHECK_EQ(tdSizeOf(0x0100, 1024, 1024, 0), 2, "1.0: two packets left");
    CHECK_EQ(tdSizeOf(0x0100, 1024, 1024, 1), 0, "1.0: the last is 0");
    CHECK_EQ(tdSizeOf(0x0100, 512, 512, 0), 1, "1.0: one packet left");
    CHECK_EQ(tdSizeOf(0x0100, 1024, 1, 0), 1, "1.0: 3 packets, 2 sent, 1 left");
}

int main(void)
{
    test_renesas_ids();
    test_renesas_line();
    test_form_by_version();
    test_kib_boundaries();

    printf("test_xhci_quirk96: %d checks, %d failures\n", checks, failures);
    return failures;
}

/* Synthetic retry clock; context: any, no lock acquired. */
RDCU_U32 RdcuSvcClockUnits(void) { return 0; }
/* Retry disabled model; context: work/deferred, controller lock held. */
void RdcuSvcRetryFacts(RDCU_HOST *host, RDCU_RETRY_FACTS *out)
{
    (void)host;
    out->MessageLost = 0;
    out->MessageBarred = 0;
    out->MessageQueryReleased = 0;
    out->MessageRemoval = 0;
    out->Powered = 0;
    out->SuspendedWhilePowered = 0;
    out->Started = 0;
    out->WindowLive = 0;
    out->LifetimeAdmitted = 0;
}
