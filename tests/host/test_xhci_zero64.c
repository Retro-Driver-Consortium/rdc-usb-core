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
 *   Run/Stop write, and reads it back; one already set is not written; without the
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

/* These cases do not enter a parking start wait. */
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

/* The cancel word the start's wait for the firmware reads (design record
 * 0071, section 5), never set here: this suite starts with no resources,
 * which does not wait. */
RDCU_U32 RdcuSvcWaitCancelled(RDCU_HOST *host)
{
    (void)host;
    return RDCU_CANCEL_NONE;
}

static ULONG capturePortMapEqual(const XHCI_PORT_MAP *a, const XHCI_PORT_MAP *b);

#include "xhci_cmd.c"
#define XhciPortMapEqual capturePortMapEqual
#include "xhci_init.c"
#undef XhciPortMapEqual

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
static ULONG writeSequence;
static ULONG wlogSeq[WLOG_MAX];
static ULONG hcrstClearAt;
static ULONG cnrClearAt;
static ULONG pciReadbackAt;
static ULONG haltedAt;
static ULONG pciLogSeq[WLOG_MAX];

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
static ULONG wholeIsoTbc;
static ULONG wholeHcc2;
static ULONG wholeRuns;         /* model HCH and USBSTS write-one-to-clear */
static ULONG wholeAmd149c;      /* the whole start: replay PCI 0f:00.3 */
static XHCI_INIT_EVIDENCE amdMapEvidence;

/* The recheck compares the maps before the next step clears these words. */
static ULONG capturePortMapEqual(const XHCI_PORT_MAP *a, const XHCI_PORT_MAP *b)
{
    if (wholeAmd149c) {
        amdMapEvidence = gExt.InitEvidence;
    }
    return XhciPortMapEqual(a, b);
}

static ULONG capDbOff = 0x00000800UL;
static ULONG readyRunning;
static ULONG resetRunning;

static ULONG capRead(ULONG off)
{
    switch (off) {
    case 0x00: return wholeAmd149c ? 0x01100020UL : 0x01000020UL; /* HCIVERSION, CAPLENGTH 20h */
    case 0x04: return wholeAmd149c ? 0x08000120UL : 0x04000120UL; /* MaxPorts, 1 interrupter, 32 slots */
    case 0x10: return wholeAmd149c ? 0x0278FFE5UL : 0x03000000UL; /* HCCPARAMS1 */
    case 0x14: return capDbOff;         /* DBOFF */
    case 0x18: return RTS;              /* RTSOFF */
    case XHCI_CAP_HCCPARAMS2: return wholeHcc2;
    default:   return 0;
    }
}

/* Context: model work, no lock. Reset completion must be read after HCRST. */
ULONG XhciRead32(PXHCI_EXTENSION ext, ULONG barOffset)
{
    ULONG value;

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
    value = bar[barOffset / 4UL];
    if (readyRunning && barOffset == OPS + 0x04UL && (value & 0x800UL) != 0) {
        /* the next read: ready, not halted, Port Change Detect set */
        bar[barOffset / 4UL] = (value & ~0x801UL) | 0x10UL;
    }
    if (resetRunning && barOffset == R_USBCMD && (value & 0x2UL) != 0) {
        /* the next read: the reset has ended */
        bar[barOffset / 4UL] = value & ~0x2UL;
    }
    if (resets != 0 && barOffset == R_USBCMD &&
        (value & 0x2UL) == 0 && hcrstClearAt == 0) {
        hcrstClearAt = ++writeSequence;
    }
    if (resets != 0 && barOffset == OPS + 0x04UL &&
        (value & 0x800UL) == 0 && cnrClearAt == 0) {
        cnrClearAt = ++writeSequence;
    }
    if (barOffset == OPS + 0x04UL && (value & 0x1UL) != 0 && haltedAt == 0) {
        haltedAt = ++writeSequence;
    }
    return value;
}

/* Context: model work, no lock. xHCI 1.2, sections 5.4.1 and 5.4.2. */
VOID XhciWrite32(PXHCI_EXTENSION ext, ULONG barOffset, ULONG value)
{
    (void)ext;
    writeSequence++;
    if (wlogCount < WLOG_MAX) {
        wlogOff[wlogCount] = barOffset;
        wlogVal[wlogCount] = value;
        wlogSeq[wlogCount] = writeSequence;
    }
    wlogCount++;
    if (wholeRuns && barOffset == OPS + 0x04UL) {
        bar[barOffset / 4UL] &= ~(value & 0x41CUL);
    } else if (barOffset / 4UL < BAR_WORDS) {
        bar[barOffset / 4UL] = value;
    }
    if (wholeRuns && barOffset == R_USBCMD) {
        if ((value & 0x1UL) != 0) {
            bar[(OPS + 0x04UL) / 4] &= ~0x1UL;
        } else {
            bar[(OPS + 0x04UL) / 4] |= 0x1UL;
        }
    }
    /* A reset the model completes at once; the stale halves go with it
     * only where the zeroing took them (they are kept through it, as the
     * Renesas parts are said to keep them). */
    if (barOffset == R_USBCMD && (value & 0x2UL) != 0) {
        bar[R_USBCMD / 4] = value & ~0x2UL;
        resets++;
        hcrstClearAt = cnrClearAt = 0;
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
    if (wholeRuns) {
        return XhciRead32(ext, OPS + 0x400UL + 0x10UL * (port - 1));
    }
    return 0;
}

VOID XhciWritePortsc(PXHCI_EXTENSION ext, ULONG port, ULONG value)
{
    if (wholeRuns) {
        XhciWrite32(ext, OPS + 0x400UL + 0x10UL * (port - 1), value);
    }
}

VOID XhciWriteDoorbell(PXHCI_EXTENSION ext, ULONG slot, ULONG value)
{
    if (wholeRuns) {
        XhciWrite32(ext, 0x800UL + 4UL * slot, value);
    } else {
        CHECK(0, "no doorbell is rung");
    }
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
        if (pciSetSeen && v != 0xFFFFU && (v & BME) != 0 &&
            pciReadbackAt == 0) {
            pciReadbackAt = ++writeSequence;
        }
    }
    return MP_STATUS_SUCCESS;
}

/* Context: model work, no lock. PCI and BAR writes share sequence numbers. */
MPSTATUS XhciWritePciConfig(PXHCI_EXTENSION ext, ULONG offset, PVOID buffer,
                            ULONG length)
{
    USHORT v;

    (void)ext;
    CHECK(offset == 0x04UL && length == 2, "only Command is written");
    pciWrites++;
    writeSequence++;
    pciWriteAt = wlogCount;
    memcpy(&v, buffer, 2);
    if ((v & BME) != 0) {
        pciSetSeen = 1;
    }
    if (pciLogCount < WLOG_MAX) {
        pciLogVal[pciLogCount] = v;
        pciLogAt[pciLogCount] = wlogCount;
        pciLogSeq[pciLogCount] = writeSequence;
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
    CHECK(wholeRuns && index == XHCI_TIMER_WATCHDOG,
          "only the No Op watchdog can be armed");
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
    writeSequence = hcrstClearAt = cnrClearAt = pciReadbackAt = haltedAt = 0;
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

/* The eight-port capture uses xECP 0x278 (xHCI 1.2, sections 5.3.6
 * and 7.2). A synthetic non-protocol capability ends the captured chain. */
static void putAmd149cCaps(void)
{
    ULONG dw;
    ULONG port;

    dw = 0x278UL;
    bar[dw] = 0x02000402UL;
    bar[dw + 1] = 0x20425355UL;
    bar[dw + 2] = 0x00180401UL;
    bar[dw + 3] = 0;
    dw += 4;
    for (port = 5; port <= 8; port++) {
        bar[dw] = 0x03100802UL;
        bar[dw + 1] = 0x20425355UL;
        bar[dw + 2] = 0x10000100UL | port;
        bar[dw + 3] = 0;
        bar[dw + 4] = 0x00050134UL;
        dw += 8;
    }
    bar[dw] = 0x000000FFUL;
}

/* Single-threaded fixture, no lock held. */
static ULONG startWholeLayout(ULONG withBuffer)
{
    reset();
    memset(commonBuf, 0, sizeof(commonBuf));
    if (withBuffer) {
        gExt.StartVA = ((ULONG_PTR)commonBuf + 0xFFFUL) & ~(ULONG_PTR)0xFFFUL;
        gExt.StartPA = 0x10000000UL;
    }
    if (wholeRuns) {
        gExt.Signature = XHCI_EXTENSION_SIGNATURE;
    }
    gExt.EndpointDoorbells[5] = 1UL << 4;
    gExt.EndpointDoorbells[XHCI_MAX_SLOTS] = 1UL << 31;
    gExt.IsoTbcRequested = wholeIsoTbc;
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
    if (wholeAmd149c) {
        putAmd149cCaps();
    } else {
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
    }
    return (ULONG)XhciInitController(&gExt, NULL);
}

static ULONG startWhole(void)
{
    return startWholeLayout(1);
}

/* Single-threaded fixture, no lock held. */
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
    CHECK_EQ(gExt.EndpointDoorbells[5], 0, "HCRST forgets doorbells");
    CHECK_EQ(gExt.EndpointDoorbells[XHCI_MAX_SLOTS], 0, "including the last slot");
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
    CHECK_EQ(gExt.InitEvidence.Step, XHCI_INIT_STEP_BUS_MASTER_RESTORE,
             "restore evidence step");
    CHECK_EQ(gExt.InitEvidence.Valid, 0x03F7, "restore evidence valid mask");
    CHECK_EQ(gExt.InitEvidence.StepWord[XHCI_INIT_PCI_COMMAND], 0xFFFFU,
             "restore evidence keeps the Command read-back");
    CHECK_EQ(gExt.InitEvidence.StepWord[XHCI_INIT_PCI_INTERRUPT_PIN], 0,
             "restore evidence keeps the start's Interrupt Pin");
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

/* Context: host test, no lock. */
static void test_bme_grant(void)
{
    ULONG resetAt;
    ULONG erstAt;
    ULONG runAt;

    /* Granted, found clear: set once after the reset and before ERSTBA, and
     * read back before the event ring can fetch or the controller runs. */
    wholeNoStale = 1;
    wholeRuns = 1;
    wholeCommand = 0x0002U;
    wholeGrant = 1;
    CHECK_EQ(startWhole(), MP_STATUS_SUCCESS, "granted: the start succeeded");
    CHECK(wlogCount <= WLOG_MAX, "granted: every write logged");
    resetAt = resetWrite();
    erstAt = resetAt == WLOG_MAX ? WLOG_MAX : writeAfter(R_ERSTBA, resetAt);
    CHECK(resetAt != WLOG_MAX, "granted: HCRST written");
    CHECK(erstAt != WLOG_MAX, "granted: ERSTBA programmed after the reset");
    CHECK_EQ(pciLogCount, 1, "granted: Command written once");
    CHECK_EQ(pciLogVal[0], 0x0006U, "granted: Bus Master Enable set, Memory Space kept");
    runAt = runWrite();
    CHECK(runAt != WLOG_MAX, "granted: Run/Stop written");
    CHECK(resetAt != WLOG_MAX && wlogSeq[resetAt] < hcrstClearAt &&
          wlogSeq[resetAt] < cnrClearAt &&
          hcrstClearAt < pciLogSeq[0] && cnrClearAt < pciLogSeq[0],
          "granted: no Command write before HCRST and CNR read clear");
    CHECK(erstAt != WLOG_MAX && pciLogSeq[0] < wlogSeq[erstAt],
          "granted: bus mastering set before ERSTBA");
    CHECK(runAt != WLOG_MAX && pciLogSeq[0] < wlogSeq[runAt],
          "granted: bus mastering set before Run/Stop");
    CHECK(pciLogSeq[0] < pciReadbackAt && erstAt != WLOG_MAX &&
          pciReadbackAt < wlogSeq[erstAt], "granted: BME read back before ERSTBA");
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

    wholeNoStale = wholeRuns = 0;
    wholeCommand = 0;
    wholeGrant = 0;
}

/* Context: host work, no lock. The mark at resume represents the adapter's
 * grant. Exercise the real core on both sides of the saved-state decision. */
static void test_bme_core_resume(void)
{
    ULONG saved;
    ULONG erstAt;
    ULONG runAt;
    ULONG resetAt;

    wholeNoStale = wholeRuns = wholeGrant = 1;
    wholeCommand = 0x0002U;
    for (saved = 0; saved < 2; saved++) {
        CHECK_EQ(startWhole(), MP_STATUS_SUCCESS, "core resume: started");
        XhciSuspendController(&gExt);
        CHECK_EQ(bar[(OPS + 0x04UL) / 4] & 1UL, 1, "core resume: halted");
        /* The model has no FSC. Supply a saved image for the CRS path. */
        gExt.SavedStateValid = saved;
        gExt.BusMasterCleared = 1;
        pciCommand &= ~BME;
        pciLogCount = pciSetSeen = pciReadbackAt = wlogCount = haltedAt = 0;
        CHECK_EQ(XhciResumeController(&gExt), MP_STATUS_SUCCESS, "core resume: restarted");
        CHECK_EQ(gExt.Quirk.Restores, saved, "core resume: restore path matched saved state");
        CHECK_EQ(gExt.ResumeReinits, 1UL - saved, "core resume: reinit path matched saved state");
        CHECK_EQ(pciLogCount, 1, "core resume: one Command write");
        CHECK(haltedAt != 0 && haltedAt < pciLogSeq[0],
              "core resume: halted before the Command write");
        CHECK_EQ(pciCommand, 0x0006U, "core resume: BME restored");
        erstAt = firstWrite(R_ERSTBA);
        runAt = runWrite();
        CHECK(pciLogSeq[0] < pciReadbackAt && erstAt != WLOG_MAX &&
              pciReadbackAt < wlogSeq[erstAt], "core resume: BME read back before ERSTBA");
        CHECK(runAt != WLOG_MAX && pciReadbackAt < wlogSeq[runAt],
              "core resume: BME read back before Run/Stop");
    }
    /* A saved state whose controller never gets ready (0), is another one
     * (1), gets ready running (2), is ready and halted but still in a
     * reset (3) or runs from the start (4): the restore is refused with
     * Command untouched. In 0 the reinitialisation refuses too, at its
     * reset. In the others it goes on and sets the bit once HCRST and CNR
     * read clear. */
    for (saved = 0; saved < 5; saved++) {
        ULONG status;

        CHECK_EQ(startWhole(), MP_STATUS_SUCCESS, "refused restore: started");
        XhciSuspendController(&gExt);
        gExt.SavedStateValid = 1;
        gExt.BusMasterCleared = 1;
        pciCommand &= ~BME;
        pciWrites = pciLogCount = wlogCount = 0;
        if (saved == 1) {
            capDbOff = 0x00000C00UL;
        } else if (saved == 3) {
            bar[R_USBCMD / 4] |= 0x2UL;
            resetRunning = 1;
            bar[(OPS + 0x04UL) / 4] |= 0x11UL;
        } else if (saved == 4) {
            bar[(OPS + 0x04UL) / 4] = 0x10UL;
            bar[R_USBCMD / 4] |= 0x1UL;
        } else {
            bar[(OPS + 0x04UL) / 4] |= 0x801UL;
            readyRunning = saved == 2;
            bar[R_USBCMD / 4] |= saved == 2 ? 0x1UL : 0;
        }
        gExt.LastSaveRestoreStatus = 0xA5UL;
        haltedAt = 0;
        status = XhciResumeController(&gExt);
        readyRunning = resetRunning = 0;
        capDbOff = 0x00000800UL;
        CHECK_EQ(gExt.Quirk.Restores, 0, "refused restore: no restore");
        if (saved == 0) {
            CHECK(status != MP_STATUS_SUCCESS && gExt.InitStep == XHCI_INIT_STEP_RESET,
                  "never ready: the reinitialisation refuses at the reset");
            CHECK_EQ(pciWrites, 0, "never ready: Command never written");
            CHECK_EQ(gExt.BusMasterCleared, 1, "never ready: the set still owed");
            CHECK((gExt.LastSaveRestoreStatus & 0x801UL) == 0x801UL,
                  "never ready: the status that refused is the one reported");
        } else {
            resetAt = resetWrite();
            CHECK_EQ(status, MP_STATUS_SUCCESS, "refused restore: reinitialised");
            CHECK_EQ(pciWrites, 1, "refused restore: Command written once");
            CHECK(resetAt != WLOG_MAX && hcrstClearAt != 0 && cnrClearAt != 0 &&
                  wlogSeq[resetAt] < pciLogSeq[0] && hcrstClearAt < pciLogSeq[0] &&
                  cnrClearAt < pciLogSeq[0],
                  "refused restore: the bit set once HCRST and CNR read clear");
            CHECK_EQ(pciCommand, 0x0006U, "refused restore: bus mastering on");
            if (saved == 2 || saved == 4) {
                ULONG haltWrite = firstWrite(R_USBCMD);

                CHECK(haltWrite != WLOG_MAX && haltWrite < resetAt && (wlogVal[haltWrite] & 0x3UL) == 0,
                      "running: Run/Stop cleared before the reset");
                CHECK(saved == 2 || (haltedAt > wlogSeq[haltWrite] && haltedAt < wlogSeq[resetAt]),
                      "running: HCHalted read before the reset");
            }
            if (saved != 1) {
                CHECK_EQ(gExt.LastSaveRestoreStatus, saved == 3 ? 0x11UL : 0x10UL,
                         "refused restore: the status that refused is the one reported");
            }
        }
    }
    wholeNoStale = wholeRuns = wholeGrant = 0;
    wholeCommand = 0;
}

static void test_amd149c_start(void)
{
    ULONG wordMask;

    memset(&amdMapEvidence, 0, sizeof(amdMapEvidence));
    wholeAmd149c = 1;
    startWhole();
    wholeAmd149c = 0;
    CHECK_EQ(gExt.InitStep, XHCI_INIT_STEP_RUN,
             "AMD start reaches Run/Stop, where the model stays halted");
    CHECK_EQ(gExt.PortMapStatus, XHCI_CAPS_OK, "AMD post-reset port map accepted");
    CHECK_EQ(gExt.PortMap.ManagedPortCount, 8, "AMD start manages all eight ports");
    CHECK_EQ(amdMapEvidence.Step, XHCI_INIT_STEP_PORT_MAP_RECHECK,
             "AMD evidence captured during post-reset map comparison");
    wordMask = XHCI_INIT_VALID_STEP_WORD(XHCI_INIT_MAP_STATUS) |
               XHCI_INIT_VALID_STEP_WORD(XHCI_INIT_MAP_PROTOCOLS) |
               XHCI_INIT_VALID_STEP_WORD(XHCI_INIT_MAP_SKIPPED) |
               XHCI_INIT_VALID_STEP_WORD(XHCI_INIT_MAP_TRIMMED);
    CHECK_EQ(amdMapEvidence.Valid & wordMask, wordMask, "AMD map words all valid");
    CHECK_EQ(amdMapEvidence.StepWord[XHCI_INIT_MAP_STATUS], XHCI_CAPS_OK, "AMD map status");
    CHECK_EQ(amdMapEvidence.StepWord[XHCI_INIT_MAP_PROTOCOLS], 5, "AMD map protocols");
    CHECK_EQ(amdMapEvidence.StepWord[XHCI_INIT_MAP_SKIPPED], 0, "AMD map skipped");
    CHECK_EQ(amdMapEvidence.StepWord[XHCI_INIT_MAP_TRIMMED], 0, "AMD map trimmed");
}

static void test_extended_tbc_start(void)
{
    static const ULONG caps[] = { 0x50, 0x10, 0x40, 0x50, 0xD0, 0xFFFFFFFFUL };
    ULONG i;
    ULONG j;
    ULONG run;
    ULONG before;
    ULONG expected;

    wholeRuns = wholeNoStale = 1;
    for (i = 0; i < sizeof(caps) / sizeof(caps[0]); i++) {
        wholeHcc2 = caps[i];
        wholeIsoTbc = i != 0;
        expected = (i == 3 || i == 4) ? XHCI_USBCMD_ETE : 0UL;
        CHECK_EQ(startWhole(), MP_STATUS_SUCCESS, "ETE mode start succeeds");
        run = runWrite();
        CHECK(run < WLOG_MAX, "R/S write observed");
        before = WLOG_MAX;
        for (j = 0; j < run; j++) {
            if (wlogOff[j] == R_USBCMD && (wlogVal[j] & XHCI_USBCMD_ETE)) {
                before = j;
            }
        }
        CHECK((before < run) == (expected != 0), "ETE set while halted before R/S");
        CHECK_EQ(bar[R_USBCMD / 4] & (XHCI_USBCMD_ETE | XHCI_USBCMD_TSC_EN),
                 expected, "run mode agrees with ETC and opt-in, TSC_EN clear");
        XhciSuspendController(&gExt);
        CHECK_EQ(bar[R_USBCMD / 4] & XHCI_USBCMD_ETE,
                 expected, "halt preserves the selected ETE mode");
        gExt.SavedStateValid = i == 4;
        CHECK_EQ(XhciResumeController(&gExt), MP_STATUS_SUCCESS, "ETE mode resume succeeds");
        CHECK_EQ(bar[R_USBCMD / 4] & (XHCI_USBCMD_ETE | XHCI_USBCMD_TSC_EN),
                 expected, "resume preserves the selected ETE mode");
    }
    wholeRuns = wholeNoStale = wholeIsoTbc = wholeHcc2 = 0;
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
    test_bme_core_resume();
    test_extended_tbc_start();
    test_amd149c_start();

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
