/*
 * test_xhci_zero64.c - host test of the xHCI core's zeroing of the stale
 * high halves of its 64-bit base registers before the reset
 * (src/xhci/xhci_init.c, xhciZeroStaleBases; design record 0069):
 *
 * - nothing read non-zero: nothing written, bus mastering untouched;
 * - one high half left by a firmware (each of DCBAAP, CRCR, ERSTBA and
 *   ERDP alone): Bus Master Enable cleared and proven before any base is
 *   written, USBCMD written with every control off and its reserved bits
 *   kept, all four registers zeroed low half first, CRCR's and ERSTBA's
 *   reserved bits carried back, a wait after the last write, and the bit
 *   left for the start's restore step (BusMasterCleared);
 * - Bus Master Enable that will not clear: nothing written;
 * - a high half that reads all ones: nothing written;
 * - the in-place recovery (InitBelowPassive): nothing read or written;
 * - bus mastering already off by this driver's quiesce, or by something
 *   else: the zeroing made, the mark set for the restore;
 * - a reset still running (CNR or HCRST set): nothing written;
 * - the low half of CRCR or ERSTBA reading all ones: nothing written;
 * - a PCI Command register that reads all ones at the clear or at its
 *   read-back, with DMA staging off and on: nothing written;
 * - the whole start (XhciInitController) on a modelled controller whose
 *   firmware left DCBAAP's high half: the zeroing before HCRST, bus
 *   mastering off before it and put back after the reset by the restore
 *   step, the start reaching Run/Stop; and a start refused at the layout,
 *   the restore left owed with bus mastering off; and a restore whose
 *   read-back answers all ones, refused there with the restore owed;
 * - the host's grant of the set (design record 0108; the adapter's mark of
 *   RDCU_CAP_XHCI_RESTORE_BME): a start that finds Bus Master Enable clear
 *   sets it once, after the reset, before ERSTBA is written and before
 *   the run step, and reads it back; one already set is not written; without the
 *   grant the start refuses at the gate with nothing written; a Command
 *   register that answers all ones refuses there too; a write that does not
 *   take refuses at the restore step with no ERSTBA written after the
 *   reset.
 *
 * xhci_init.c is compiled into this program unchanged, by #include, as
 * tests/xhci98/test_cmd.c compiles it, with the same files linked; its
 * outward calls are this file's. Register offsets and expected values are
 * literals from xHCI 1.2, sections 5.4 and 5.5.2, so that a test does not
 * agree with the driver by sharing its constants. The model is this
 * project's reading of the registers, not a controller: whether a Renesas
 * uPD720201 or uPD720202 lets go of what it kept is not read here.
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

RDCU_U32 RdcuSvcClockMs(void)
{
    return 0;
}

/* The cancel word the start's wait for the firmware reads (design record
 * 0071, section 5), never set here: this suite starts with no resources,
 * which does not wait. */
RDCU_U32 RdcuSvcWaitCancelled(RDCU_HOST *host)
{
    (void)host;
    return RDCU_CANCEL_NONE;
}

#include "xhci_cmd.c"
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

#define WLOG_MAX 256
static ULONG wlogOff[WLOG_MAX];
static ULONG wlogVal[WLOG_MAX];
static ULONG wlogCount;

static USHORT pciCommand;
static ULONG pciStuck;          /* a write of Command does not take */
static ULONG pciAllOnes;        /* 1: every read of Command answers all ones;
                                 * 2: every read after a write does;
                                 * 3: every read after a write setting BME */
static ULONG pciSetSeen;
static ULONG wholeAllOnes;      /* pciAllOnes for the whole start */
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
static ULONG wholeNoStale;      /* the whole start: no high half left */
static USHORT wholeCommand;     /* the whole start: Command, when not 0 */
static ULONG wholeGrant;        /* the whole start: the host's grant */
static ULONG wholeStuck;        /* the whole start: pciStuck */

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
/* Scenarios                                                           */
/* ------------------------------------------------------------------ */

/* A controller as the start's halt leaves it, with what a firmware left:
 * every low half a firmware's address, the reserved bits of CRCR (5:4),
 * ERSTBA (5:0) and USBCMD (31:17) set, USBCMD's INTE and HSEE still on. */
static void reset(void)
{
    memset(&gCore, 0, sizeof(gCore));
    memset(bar, 0, sizeof(bar));
    gExt.HcInfo.OperationalOffset = OPS;
    gExt.HcInfo.RuntimeOffset = RTS;
    gExt.IoSpaceLength = 0x1000UL;
    gExt.HcInfoStatus = XHCI_HC_OK;
    bar[R_USBCMD / 4] = 0x80000000UL | 0x04UL | 0x08UL;
    bar[R_DCBAAP / 4] = 0x7FFE0000UL;
    bar[R_CRCR / 4] = 0x00000030UL;     /* the pointer reads 0 (5.4.5) */
    bar[R_ERSTBA / 4] = 0x7FFD003FUL;
    bar[R_ERDP / 4] = 0x7FFC0008UL;
    barReads = 0;
    barAllOnesAt = 0;
    wlogCount = 0;
    pciCommand = 0x0006U;               /* MSE and BME, as the gate passed */
    pciStuck = 0;
    pciAllOnes = 0;
    pciSetSeen = 0;
    pciWrites = 0;
    pciLogCount = 0;
    waits = 0;
    resets = 0;
    resetHadHigh = 0xFFFFFFFFUL;
    pciWriteAt = 0;
    delayMs = 0;
    delayAt = 0;
}

/* The index in the write log of the first write to `off`, or WLOG_MAX. */
static ULONG firstWrite(ULONG off)
{
    ULONG i;

    for (i = 0; i < wlogCount && i < WLOG_MAX; i++) {
        if (wlogOff[i] == off) {
            return i;
        }
    }
    return WLOG_MAX;
}

static ULONG lastWrite(ULONG off)
{
    ULONG i;
    ULONG at;

    at = WLOG_MAX;
    for (i = 0; i < wlogCount && i < WLOG_MAX; i++) {
        if (wlogOff[i] == off) {
            at = i;
        }
    }
    return at;
}

/* What every zeroing must have done; `what` names the case. */
static void checkZeroed(const char *what)
{
    static const ULONG regs[4] = { R_DCBAAP, R_CRCR, R_ERSTBA, R_ERDP };
    ULONG i;
    ULONG lastBase;
    ULONG cmd;

    (void)what;
    CHECK(pciWrites >= 1, "Bus Master Enable written");
    CHECK((pciCommand & BME) == 0, "Bus Master Enable left clear");
    CHECK((pciCommand & 0x0002U) != 0, "Memory Space Enable kept");
    CHECK(gExt.BusMasterCleared == 1, "the restore step is told to put it back");
    CHECK(pciWriteAt == 0, "bus mastering off before any register write");

    cmd = firstWrite(R_USBCMD);
    CHECK(cmd != WLOG_MAX, "USBCMD written");
    if (cmd != WLOG_MAX) {
        CHECK_EQ(wlogVal[cmd] & 0x0000000CUL, 0, "INTE and HSEE off");
        CHECK_EQ(wlogVal[cmd] & 0x00000001UL, 0, "Run/Stop stays off");
        CHECK_EQ(wlogVal[cmd] & 0x00000002UL, 0, "no reset written here");
        CHECK_EQ(wlogVal[cmd] & 0xFFFE0000UL, 0x80000000UL,
                 "USBCMD's reserved bits carried back");
    }
    lastBase = 0;
    for (i = 0; i < 4; i++) {
        ULONG lo = lastWrite(regs[i]);
        ULONG hi = lastWrite(regs[i] + 4UL);

        CHECK(lo != WLOG_MAX && hi != WLOG_MAX, "both halves written");
        CHECK(lo < hi, "low half before high half (5.1)");
        CHECK(cmd != WLOG_MAX && cmd < firstWrite(regs[i]),
              "USBCMD written before the bases");
        CHECK_EQ(bar[(regs[i] + 4UL) / 4], 0, "the high half zeroed");
        if (hi != WLOG_MAX && hi > lastBase) {
            lastBase = hi;
        }
    }
    CHECK_EQ(bar[R_DCBAAP / 4], 0, "DCBAAP's low half zeroed");
    CHECK_EQ(bar[R_CRCR / 4], 0x00000030UL, "CRCR's pointer zeroed, 5:4 kept");
    CHECK_EQ(bar[R_ERSTBA / 4], 0x0000003FUL, "ERSTBA zeroed, 5:0 kept");
    CHECK_EQ(bar[R_ERDP / 4] & 0xFFFFFFF0UL, 0, "ERDP's pointer zeroed");
    CHECK(delayMs >= 1, "a wait after the zeroing");
    CHECK(delayAt > lastBase, "the wait after the last base write");
}

static void test_nothing_stale(void)
{
    ULONG r;

    reset();
    r = xhciZeroStaleBases(&gExt);
    CHECK_EQ(r, 0, "nothing found");
    CHECK_EQ(wlogCount, 0, "nothing written");
    CHECK_EQ(pciWrites, 0, "bus mastering untouched");
    CHECK_EQ(pciCommand, 0x0006U, "Command as it was");
    CHECK_EQ(gExt.BusMasterCleared, 0, "no restore owed");
    CHECK_EQ(delayMs, 0, "no wait");
}

static void test_one_stale(ULONG off, ULONG bit, const char *what)
{
    ULONG r;

    reset();
    bar[(off + 4UL) / 4] = 0x00000001UL;
    r = xhciZeroStaleBases(&gExt);
    CHECK_EQ(r, bit | 0x100UL, what);
    checkZeroed(what);
}

static void test_all_stale(void)
{
    ULONG r;

    reset();
    bar[(R_DCBAAP + 4UL) / 4] = 0x00000002UL;
    bar[(R_CRCR + 4UL) / 4] = 0x00000002UL;
    bar[(R_ERSTBA + 4UL) / 4] = 0x00000002UL;
    bar[(R_ERDP + 4UL) / 4] = 0x00000002UL;
    r = xhciZeroStaleBases(&gExt);
    CHECK_EQ(r, 0x10FUL, "all four found and zeroed");
    checkZeroed("all four");
}

static void test_no_fence(void)
{
    ULONG r;

    reset();
    pciStuck = 1;
    bar[(R_ERSTBA + 4UL) / 4] = 0x00000001UL;
    r = xhciZeroStaleBases(&gExt);
    CHECK_EQ(r, 0x004UL | 0x200UL, "found, not zeroed: no fence");
    CHECK_EQ(wlogCount, 0, "no register written without the fence");
    CHECK_EQ(bar[(R_ERSTBA + 4UL) / 4], 0x00000001UL, "the high half left");
    CHECK_EQ(delayMs, 0, "no wait");
}

static void test_all_ones(void)
{
    ULONG r;

    reset();
    bar[(R_DCBAAP + 4UL) / 4] = 0x00000001UL;
    barAllOnesAt = R_ERDP + 4UL;
    r = xhciZeroStaleBases(&gExt);
    CHECK_EQ(r, 0x400UL, "a window not decoding");
    CHECK_EQ(wlogCount, 0, "nothing written");
    CHECK_EQ(pciWrites, 0, "bus mastering untouched");
}

static void test_below_passive(void)
{
    ULONG r;

    reset();
    gExt.InitBelowPassive = 1;
    bar[(R_DCBAAP + 4UL) / 4] = 0x00000001UL;
    r = xhciZeroStaleBases(&gExt);
    CHECK_EQ(r, 0, "the recovery does nothing");
    CHECK_EQ(barReads, 0, "nothing read");
    CHECK_EQ(wlogCount, 0, "nothing written");
    CHECK_EQ(pciWrites, 0, "configuration space not reached");
}

static void test_already_fenced(void)
{
    ULONG r;

    reset();
    pciCommand = 0x0002U;               /* this driver's quiesce cleared it */
    gExt.BusMasterCleared = 1;
    bar[(R_DCBAAP + 4UL) / 4] = 0x00000001UL;
    r = xhciZeroStaleBases(&gExt);
    CHECK_EQ(r, 0x101UL, "found and zeroed");
    CHECK_EQ(pciWrites, 0, "nothing to clear");
    CHECK_EQ(gExt.BusMasterCleared, 1, "the restore still owed");
    CHECK_EQ(bar[(R_DCBAAP + 4UL) / 4], 0, "the high half zeroed");
}

/* Nothing written: the common shape of a refusal. */
static void checkNothing(ULONG r, ULONG want, const char *what)
{
    CHECK_EQ(r, want, what);
    CHECK_EQ(wlogCount, 0, "nothing written");
    CHECK_EQ(delayMs, 0, "no wait");
}

static void test_not_ready(void)
{
    reset();
    bar[(R_DCBAAP + 4UL) / 4] = 0x00000001UL;
    bar[(OPS + 0x04UL) / 4] = 0x00000801UL;     /* HCHalted, CNR */
    checkNothing(xhciZeroStaleBases(&gExt), 0x1001UL, "CNR set: not ready");
    CHECK_EQ(pciWrites, 0, "bus mastering untouched while CNR is set");

    reset();
    bar[(R_DCBAAP + 4UL) / 4] = 0x00000001UL;
    bar[R_USBCMD / 4] |= 0x00000002UL;          /* a reset running */
    checkNothing(xhciZeroStaleBases(&gExt), 0x1001UL, "HCRST set: not ready");
    CHECK_EQ(pciWrites, 0, "bus mastering untouched while HCRST is set");
}

static void test_low_unread(void)
{
    reset();
    bar[(R_DCBAAP + 4UL) / 4] = 0x00000001UL;
    barAllOnesAt = R_CRCR;
    checkNothing(xhciZeroStaleBases(&gExt), 0x401UL, "CRCR low all ones");
    CHECK_EQ(pciWrites, 0, "no fence for a write not made");

    reset();
    bar[(R_DCBAAP + 4UL) / 4] = 0x00000001UL;
    barAllOnesAt = R_ERSTBA;
    checkNothing(xhciZeroStaleBases(&gExt), 0x401UL, "ERSTBA low all ones");
}

static void test_fence_unreadable(void)
{
    /* All ones at the first read: the quiesce takes it as off the bus. */
    reset();
    bar[(R_DCBAAP + 4UL) / 4] = 0x00000001UL;
    pciAllOnes = 1;
    checkNothing(xhciZeroStaleBases(&gExt), 0x201UL, "Command all ones");

    /* All ones at the read-back, without staging and with it. */
    reset();
    bar[(R_DCBAAP + 4UL) / 4] = 0x00000001UL;
    pciAllOnes = 2;
    checkNothing(xhciZeroStaleBases(&gExt), 0x201UL,
                 "Command all ones after the clear");

    reset();
    bar[(R_DCBAAP + 4UL) / 4] = 0x00000001UL;
    pciAllOnes = 2;
    gExt.DmaStaging = 1;
    checkNothing(xhciZeroStaleBases(&gExt), 0x201UL,
                 "Command all ones after the clear, staging on");
}

static void test_cleared_elsewhere(void)
{
    ULONG r;

    reset();
    pciCommand = 0x0002U;               /* off, and not by this driver */
    bar[(R_ERDP + 4UL) / 4] = 0x00000001UL;
    r = xhciZeroStaleBases(&gExt);
    CHECK_EQ(r, 0x108UL, "found and zeroed");
    CHECK_EQ(gExt.BusMasterCleared, 1, "the restore owed for what the start found");
}

/* ------------------------------------------------------------------ */
/* The whole start                                                     */
/* ------------------------------------------------------------------ */

/* XhciInitController run on the modelled controller as a firmware left it:
 * halted, a stale high half in DCBAAP. The start goes as far as the model
 * lets it; what is read is the order of its writes up to there. */
static UCHAR commonBuf[XHCI_HC_RESOURCES_SIZE + 0x1000UL];

static ULONG startWholeLayout(ULONG withBuffer)
{
    reset();
    memset(commonBuf, 0, sizeof(commonBuf));
    if (withBuffer) {
        gExt.StartVA = ((ULONG_PTR)commonBuf + 0xFFFUL) & ~(ULONG_PTR)0xFFFUL;
        gExt.StartPA = 0x10000000UL;
    }
    gExt.ResourceBase = 0x1000UL;
    gExt.EventDelivery = XHCI_POLL_DELIVERY_POLL;
    pciAllOnes = wholeAllOnes;
    pciStuck = wholeStuck;
    bar[(OPS + 0x04UL) / 4] = 0x00000001UL;     /* HCHalted */
    bar[(OPS + 0x08UL) / 4] = 0x00000001UL;     /* PAGESIZE 4 KB */
    bar[R_USBCMD / 4] = 0x80000000UL;
    if (!wholeNoStale) {
        bar[(R_DCBAAP + 4UL) / 4] = 0x00000001UL;
    }
    if (wholeCommand != 0) {
        pciCommand = wholeCommand;
    }
    /* What RdcuCtlStart leaves for a host stating the grant. */
    gExt.BusMasterCleared = wholeGrant;
    /* Supported Protocol capabilities at 0xC00 (xECP 0x300 dwords):
     * USB 3.0 on ports 1-2, USB 2.0 on ports 3-4 (xHCI 1.2, 7.2). */
    bar[0xC00 / 4] = 0x03000402UL;              /* 3.0, next 4 dwords on */
    bar[0xC04 / 4] = 0x20425355UL;              /* "USB " */
    bar[0xC08 / 4] = 0x00000201UL;              /* ports 1-2 */
    bar[0xC0C / 4] = 0;
    bar[0xC10 / 4] = 0x02000002UL;              /* 2.0, last */
    bar[0xC14 / 4] = 0x20425355UL;
    bar[0xC18 / 4] = 0x00000203UL;              /* ports 3-4 */
    bar[0xC1C / 4] = 0;
    return (ULONG)XhciInitController(&gExt, NULL);
}

static ULONG startWhole(void)
{
    return startWholeLayout(1);
}

static void test_whole_start(void)
{
    ULONG zeroCmdAt;
    ULONG resetAt;
    ULONG i;
    ULONG fenceOff;
    ULONG fenceOn;

    /* A start that reaches Run/Stop, which the model never lets clear
     * HCHalted: past the restore step. */
    startWhole();
    CHECK(gExt.InitStep >= XHCI_INIT_STEP_RUN, "the start passed the restore step");
    CHECK_EQ(resets, 1, "one reset");
    CHECK_EQ(resetHadHigh, 0, "the stale half zeroed before the reset");
    resetAt = WLOG_MAX;
    zeroCmdAt = WLOG_MAX;
    for (i = 0; i < wlogCount && i < WLOG_MAX; i++) {
        if (wlogOff[i] == R_USBCMD && (wlogVal[i] & 0x2UL) != 0 &&
            resetAt == WLOG_MAX) {
            resetAt = i;
        }
        if (wlogOff[i] == R_USBCMD && zeroCmdAt == WLOG_MAX) {
            zeroCmdAt = i;
        }
    }
    CHECK(resetAt != WLOG_MAX, "HCRST written");
    CHECK(zeroCmdAt < resetAt, "the zeroing's USBCMD before the reset");
    CHECK(firstWrite(R_DCBAAP + 4UL) < resetAt, "DCBAAP's half zeroed before the reset");
    CHECK(firstWrite(R_ERDP + 4UL) < resetAt, "ERDP's half zeroed before the reset");
    fenceOff = WLOG_MAX;
    fenceOn = WLOG_MAX;
    for (i = 0; i < pciLogCount && i < WLOG_MAX; i++) {
        if ((pciLogVal[i] & BME) == 0 && fenceOff == WLOG_MAX) {
            fenceOff = i;
        }
        if ((pciLogVal[i] & BME) != 0 && fenceOff != WLOG_MAX && fenceOn == WLOG_MAX) {
            fenceOn = i;
        }
    }
    CHECK(fenceOff != WLOG_MAX && pciLogAt[fenceOff] <= zeroCmdAt,
          "bus mastering off before the zeroing");
    CHECK(fenceOn != WLOG_MAX && pciLogAt[fenceOn] > resetAt,
          "bus mastering put back after the reset, by the restore step");

    /* A start refused before the restore step: the restore stays owed. */
    startWholeLayout(0);
    CHECK_EQ(gExt.InitStep, XHCI_INIT_STEP_LAYOUT, "refused at the layout");
    CHECK_EQ(resetHadHigh, 0, "zeroed before that reset too");
    CHECK_EQ(gExt.BusMasterCleared, 1, "the restore owed to the next start");
    CHECK_EQ(pciCommand & BME, 0, "bus mastering still off");

    /* The restore's read-back answering all ones: refused there, the
     * restore still owed, Run/Stop never written. */
    wholeAllOnes = 3;
    startWhole();
    wholeAllOnes = 0;
    CHECK_EQ(gExt.InitStep, XHCI_INIT_STEP_BUS_MASTER_RESTORE,
             "refused at the restore");
    CHECK_EQ(gExt.BusMasterCleared, 1, "the restore still owed");
    for (i = 0; i < wlogCount && i < WLOG_MAX; i++) {
        CHECK(!(wlogOff[i] == R_USBCMD && (wlogVal[i] & 0x1UL) != 0),
              "no Run/Stop written");
    }
}

/* The index in the write log of the first write to `off` after `after`,
 * or WLOG_MAX. */
static ULONG writeAfter(ULONG off, ULONG after)
{
    ULONG i;

    for (i = after + 1UL; i < wlogCount && i < WLOG_MAX; i++) {
        if (wlogOff[i] == off) {
            return i;
        }
    }
    return WLOG_MAX;
}

/* The index of the HCRST write, or WLOG_MAX. */
static ULONG resetWrite(void)
{
    ULONG i;

    for (i = 0; i < wlogCount && i < WLOG_MAX; i++) {
        if (wlogOff[i] == R_USBCMD && (wlogVal[i] & 0x2UL) != 0) {
            return i;
        }
    }
    return WLOG_MAX;
}

/* The index of the first USBCMD write with Run/Stop set, or WLOG_MAX. */
static ULONG runWrite(void)
{
    ULONG i;

    for (i = 0; i < wlogCount && i < WLOG_MAX; i++) {
        if (wlogOff[i] == R_USBCMD && (wlogVal[i] & 0x1UL) != 0) {
            return i;
        }
    }
    return WLOG_MAX;
}

static void test_bme_grant(void)
{
    ULONG resetAt;
    ULONG erstAt;

    /* Granted, found clear: set once after the reset and before ERSTBA, and
     * read back. The run step comes after (the step reached); the model
     * never shows HCHalted at it, so Run/Stop itself is not written. */
    wholeNoStale = 1;
    wholeCommand = 0x0002U;
    wholeGrant = 1;
    startWhole();
    CHECK(gExt.InitStep >= XHCI_INIT_STEP_RUN, "granted: the start reached Run/Stop");
    CHECK(wlogCount <= WLOG_MAX, "granted: every write logged");
    resetAt = resetWrite();
    erstAt = resetAt == WLOG_MAX ? WLOG_MAX : writeAfter(R_ERSTBA, resetAt);
    CHECK(resetAt != WLOG_MAX, "granted: HCRST written");
    CHECK(erstAt != WLOG_MAX, "granted: ERSTBA programmed after the reset");
    CHECK_EQ(pciLogCount, 1, "granted: Command written once");
    CHECK_EQ(pciLogVal[0], 0x0006U, "granted: Bus Master Enable set, Memory Space kept");
    CHECK(pciLogAt[0] > resetAt, "granted: bus mastering set after the reset");
    CHECK(pciLogAt[0] <= erstAt, "granted: bus mastering set before ERSTBA");
    CHECK((pciCommand & BME) != 0, "granted: bus mastering on");
    CHECK_EQ(gExt.BusMasterCleared, 0, "granted: nothing owed after the read-back");

    /* Granted, found set: nothing to write. */
    wholeCommand = 0x0006U;
    startWhole();
    CHECK(gExt.InitStep >= XHCI_INIT_STEP_RUN, "granted, already set: reached Run/Stop");
    CHECK_EQ(pciWrites, 0, "granted, already set: Command not written");
    CHECK_EQ(gExt.BusMasterCleared, 0, "granted, already set: nothing owed");

    /* No grant, found clear: refused at the gate, nothing written. */
    wholeCommand = 0x0002U;
    wholeGrant = 0;
    startWhole();
    CHECK_EQ(gExt.InitStep, XHCI_INIT_STEP_BUS_MASTER, "no grant: refused at the gate");
    CHECK_EQ(gExt.InitStatus, 0x0002UL, "no grant: the Command read recorded");
    CHECK_EQ(wlogCount, 0, "no grant: no register written");
    CHECK_EQ(pciWrites, 0, "no grant: Command not written");

    /* Granted, Command answering all ones: refused at the gate. */
    wholeGrant = 1;
    wholeAllOnes = 1;
    startWhole();
    wholeAllOnes = 0;
    CHECK_EQ(gExt.InitStep, XHCI_INIT_STEP_BUS_MASTER, "granted, all ones: refused at the gate");
    CHECK_EQ(wlogCount, 0, "granted, all ones: no register written");
    CHECK_EQ(pciWrites, 0, "granted, all ones: Command not written");

    /* Granted, the write does not take: refused at the restore step,
     * before ERSTBA and Run/Stop, the set still owed. */
    wholeStuck = 1;
    startWhole();
    wholeStuck = 0;
    CHECK_EQ(gExt.InitStep, XHCI_INIT_STEP_BUS_MASTER_RESTORE, "stuck: refused at the restore");
    CHECK_EQ(gExt.BusMasterCleared, 1, "stuck: the set still owed");
    CHECK(pciWrites >= 1, "stuck: the set attempted");
    resetAt = resetWrite();
    CHECK(resetAt != WLOG_MAX, "stuck: the reset made");
    CHECK(resetAt == WLOG_MAX || writeAfter(R_ERSTBA, resetAt) == WLOG_MAX,
          "stuck: no ERSTBA written after the reset");
    CHECK(runWrite() == WLOG_MAX, "stuck: no Run/Stop written");

    wholeNoStale = 0;
    wholeCommand = 0;
    wholeGrant = 0;
}

int main(void)
{
    test_nothing_stale();
    test_one_stale(R_DCBAAP, 0x1UL, "DCBAAP alone");
    test_one_stale(R_CRCR, 0x2UL, "CRCR alone");
    test_one_stale(R_ERSTBA, 0x4UL, "ERSTBA alone");
    test_one_stale(R_ERDP, 0x8UL, "ERDP alone");
    test_all_stale();
    test_no_fence();
    test_all_ones();
    test_below_passive();
    test_already_fenced();
    test_not_ready();
    test_low_unread();
    test_fence_unreadable();
    test_cleared_elsewhere();
    test_whole_start();
    test_bme_grant();

    printf("test_xhci_zero64: %d checks, %d failures\n", checks, failures);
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
