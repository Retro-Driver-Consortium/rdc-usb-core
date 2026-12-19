/*
 * The legacy-control write, on a model BAR (design record 0073, section 7).
 * Link stubs follow test_xhci_fwhalt.c; XHCI_INIT_SRC selects an altered copy.
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */
#include <stdio.h>
#include <string.h>
#include "xhci.h"
#define XHCI_TEST_CHECK_ONLY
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

RDCU_U32 RdcuSvcWaitCancelled(RDCU_HOST *host)
{ (void)host; return RDCU_CANCEL_NONE; }

#include "xhci_cmd.c"
#ifndef XHCI_INIT_SRC
#define XHCI_INIT_SRC "xhci_init.c"
#endif
#include XHCI_INIT_SRC


/* xHCI 1.2, section 7.1.2: literal bit masks keep the oracle independent
 * of the implementation's masks. The ownership SMI may change bit 13. */
static ULONG leg[2], beforeWrite, written, writes, ownershipWrites;
static int changeEnable, loseControlDecode;
static ULONG supportReads, controlReads;

#ifdef XHCI_DBG_TRACE
VOID XhciDbgHostSink(const char *line, ULONG len) { (void)line; (void)len; }
#endif

ULONG XhciRead32(PXHCI_EXTENSION ext, ULONG off)
{
    (void)ext;
    if (off == 0x100) {
        supportReads++;
        /* A later trace read can see a different semaphore value. */
        return supportReads == 4 ? leg[0] ^ 0x00010000UL : leg[0];
    }
    if (off == 0x104) {
        controlReads++;
        if (loseControlDecode && controlReads == 2) {
            return 0xFFFFFFFFUL;
        }
        return controlReads == 4 ? leg[1] ^ 0x20000000UL : leg[1];
    }
    return 0;
}
VOID XhciWrite32(PXHCI_EXTENSION ext, ULONG off, ULONG value)
{
    (void)ext;
    if (off == 0x100) {
        ownershipWrites++;
        leg[0] = value & ~0x00010000UL; /* firmware relinquishes */
        if (changeEnable) {
            leg[1] ^= 0x00002000UL;
        }
    } else if (off == 0x104) {
        writes++;
        beforeWrite = leg[1];
        written = value;
        leg[1] = value & ~0xE0000000UL; /* RW1C */
    } else {
        CHECK(0, "only the legacy capability is written");
    }
}
VOID XhciDelayMs(PXHCI_EXTENSION ext, ULONG ms) { (void)ext; (void)ms; }
VOID XhciWrite64(PXHCI_EXTENSION ext, ULONG off, ULONG value)
{ XhciWrite32(ext, off, value); XhciWrite32(ext, off + 4, 0); }
ULONG XhciReadOp(PXHCI_EXTENSION ext, ULONG off) { return XhciRead32(ext, 0x20 + off); }
VOID XhciWriteOp(PXHCI_EXTENSION ext, ULONG off, ULONG value) { XhciWrite32(ext, 0x20 + off, value); }
ULONG XhciReadRt(PXHCI_EXTENSION ext, ULONG off) { return XhciRead32(ext, 0x600 + off); }
ULONG XhciReadIr0(PXHCI_EXTENSION ext, ULONG off) { return XhciRead32(ext, 0x620 + off); }
VOID XhciWriteIr0(PXHCI_EXTENSION ext, ULONG off, ULONG value) { XhciWrite32(ext, 0x620 + off, value); }
ULONG XhciReadPortsc(PXHCI_EXTENSION ext, ULONG port) { (void)ext; (void)port; return 0; }
VOID XhciWritePortsc(PXHCI_EXTENSION ext, ULONG port, ULONG value) { (void)ext; (void)port; (void)value; }
VOID XhciWriteDoorbell(PXHCI_EXTENSION ext, ULONG slot, ULONG value) { (void)ext; (void)slot; (void)value; }
ULONG XhciBarReader(PVOID ctx, ULONG off) { return XhciRead32((PXHCI_EXTENSION)ctx, off); }
MPSTATUS XhciReadPciConfig(PXHCI_EXTENSION ext, ULONG off, PVOID buf, ULONG len)
{ (void)ext; (void)off; memset(buf, 0, len); return MP_STATUS_SUCCESS; }
MPSTATUS XhciWritePciConfig(PXHCI_EXTENSION ext, ULONG off, PVOID buf, ULONG len)
{ (void)ext; (void)off; (void)buf; (void)len; return MP_STATUS_SUCCESS; }
ULONG XhciWaitForBits(PXHCI_EXTENSION ext, ULONG off, ULONG mask, ULONG want, ULONG ms, ULONG *last)
{ (void)ms; *last = XhciRead32(ext, off); return (*last & mask) == want; }

ULONG XhciWaitForBitsTimed(PXHCI_EXTENSION ext, ULONG barOffset, ULONG mask,
                           ULONG want, ULONG timeoutMs, ULONG *lastValue,
                           ULONG *waitedUs)
{
    *waitedUs = 0;
    return XhciWaitForBits(ext, barOffset, mask, want, timeoutMs, lastValue);
}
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



int main(void)
{
    static XHCI_CORE core;
    const XHCI_INIT_EVIDENCE *evidence;
    ULONG enable, change, expected, validControlWords;
    ULONG traceReads = 0;
#ifdef XHCI_DBG_TRACE
    traceReads = 1;
#endif
    for (enable = 0; enable < 2; enable++) {
        for (change = 0; change < 2; change++) {
            memset(&core, 0, sizeof(core));
            core.Hc.HcInfo.XecpDwords = 0x40;
            core.Hc.IoSpaceLength = 0x1000;
            leg[0] = 0x00010001UL;
            leg[1] = 0x3FDFFFFFUL & ~0x00002000UL;
            leg[1] |= enable ? 0x00002000UL : 0;
            changeEnable = (int)change;
            writes = ownershipWrites = supportReads = controlReads = 0;
            CHECK(xhciBiosHandoff(&core.Hc, 0) == XHCI_CAPS_OK, "take-over succeeds");
            CHECK(ownershipWrites == 1 && writes == 1, "ownership then one control write");
            CHECK((beforeWrite & 0x2000UL) == ((enable ^ change) ? 0x2000UL : 0),
                  "fresh read after the ownership SMI's enable change");
            expected = (beforeWrite & 0x000E1FEEUL) | 0xE0000000UL;
            expected |= beforeWrite & 0x00002000UL;
            CHECK(written == expected, "bit 13 and RsvdP kept, other enables and RsvdZ zero, RW1C ones");
            CHECK((written & 0x0000DFFFUL) == (beforeWrite & 0x00001FEEUL),
                  "every other low enable cleared, low RsvdP preserved");
            CHECK((written & 0x1FF10000UL) == 0, "read-only and RsvdZ not asserted");
            evidence = &core.Hc.InitEvidence;
            CHECK(supportReads == 3 + traceReads, "ownership register read count");
            CHECK(controlReads == 3 + traceReads, "control register read count");
            CHECK(evidence->StepWord[XHCI_INIT_HANDOFF_LEGSUP_AFTER] == leg[0],
                     "USBLEGSUP from the ownership poll");
            CHECK(evidence->StepWord[XHCI_INIT_HANDOFF_LEGCTL_AFTER] == leg[1],
                     "USBLEGCTLSTS from the first post-mask read");
        }
    }
    memset(&core, 0, sizeof(core));
    core.Hc.HcInfo.XecpDwords = 0x40;
    core.Hc.IoSpaceLength = 0x1000;
    leg[0] = 0x01000001UL;
    leg[1] = 0;
    writes = ownershipWrites = supportReads = controlReads = 0;
    CHECK(xhciBiosHandoff(&core.Hc, 0) == XHCI_CAPS_OK, "already owned");
    CHECK(ownershipWrites == 0, "no ownership write");
    CHECK(supportReads == 2 + traceReads, "already-owned support read count");
    CHECK(controlReads == 3 + traceReads, "already-owned control read count");
    CHECK(!(core.Hc.InitEvidence.Valid &
            XHCI_INIT_VALID_STEP_WORD(XHCI_INIT_HANDOFF_LEGSUP_AFTER)),
             "USBLEGSUP after ownership requires a poll");

    leg[0] = 0x01000101UL;
    leg[1] = 0x00000002UL; /* NEXT names a Supported Protocol header. */
    writes = ownershipWrites = supportReads = controlReads = 0;
    CHECK(xhciBiosHandoff(&core.Hc, 0) == XHCI_CAPS_OUT_OF_RANGE,
          "handoff refuses legacy control overlapping the next header");
    CHECK(writes == 0 && leg[1] == 0x00000002UL,
          "the neighbouring header is never written");
    CHECK(ownershipWrites == 0 && controlReads == 0,
          "handoff refuses before ownership or a control read");

    leg[0] = 0x01000001UL;
    leg[1] = 0x00002001UL;
    writes = ownershipWrites = supportReads = controlReads = 0;
    loseControlDecode = 1;
    xhciInitBeginStep(&core.Hc, XHCI_INIT_STEP_HANDOFF);
    CHECK(xhciBiosHandoff(&core.Hc, 0) == XHCI_CAPS_NOT_DECODING,
          "the second control read stops decoding");
    CHECK(writes == 0 && ownershipWrites == 0 && controlReads == 2,
          "handoff stops on the failed read without a write");
    evidence = &core.Hc.InitEvidence;
    validControlWords = XHCI_INIT_VALID_STEP_WORD(XHCI_INIT_HANDOFF_LEGCTL_BEFORE) |
                        XHCI_INIT_VALID_STEP_WORD(XHCI_INIT_HANDOFF_LEGCTL_AFTER);
    CHECK(evidence->Step == XHCI_INIT_STEP_HANDOFF,
          "failure evidence belongs to handoff");
    CHECK((evidence->Valid & validControlWords) == validControlWords,
          "both control reads are valid evidence");
    CHECK(evidence->StepWord[XHCI_INIT_HANDOFF_LEGCTL_BEFORE] == leg[1],
          "first control read remains in word 2");
    CHECK(evidence->StepWord[XHCI_INIT_HANDOFF_LEGCTL_AFTER] == 0xFFFFFFFFUL,
          "failed control read is recorded in word 3");
    printf("test_xhci_legctl: %d checks, %d failures\n", checks, failures);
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
