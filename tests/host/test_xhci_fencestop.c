/*
 * test_xhci_fencestop.c - host test of the isochronous event-loss fence
 * through a cancel, a controller stop, a reset and a restart (design record
 * 0063, section 14.5; task 4.15), on the real event drain, device layer,
 * transfer engine and pipe drain:
 *
 * - a bounded drain retires two shorts while the fence holds their results;
 *   a cancel racing the drain marks the records and delivers nothing; the
 *   continuation reads Host Controller Event Ring Full, Host Controller
 *   Event Lost or Transfer Event Lost, suppresses the surviving tail and
 *   turns every held result over to recovery, one reset asked; publication
 *   is refused from the first pass through the loss until a clean event
 *   ring; the stop keeps the latch, the stop's drains release every record
 *   once with zero Actual, no staged copy and the loss status; the restart's
 *   event ring clears the fence, and a short after it is measured and
 *   retired normally;
 * - a reset and restart between two passes of a drain, with no loss read:
 *   the held results join the lost records at the new event ring, never
 *   retired by the next drain's verdict, and are released once;
 * - a cancel's drain between two passes: the pipe's held results released
 *   once as lost, the verdict that follows retiring nothing again.
 *
 * xhci_evt.c, xhci_init.c, xhci_devev.c and xhci_xferio.c are compiled into
 * this program by #include (XHCI_*_C_PATH replaces any of them, for an
 * altered copy); the engine and pipe units are linked. The BAR is a model:
 * USBCMD's halt and reset complete before the next read, and the event
 * producer writes the continuation's events at the first mid-drain ERDP
 * write, after the consumer has freed their slots. Offsets are from xHCI
 * 1.2, sections 5.4 and 5.5.2.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */
#include <stdio.h>
#include <string.h>
#include "xhci_core.h"
#include "xhci_xferio.h"
#include "test_harness.h"

#if defined(__WATCOMC__)
#pragma disable_message(202, 300)
#endif

#ifndef XHCI_EVT_C_PATH
#define XHCI_EVT_C_PATH "xhci_evt.c"
#endif
#ifndef XHCI_INIT_C_PATH
#define XHCI_INIT_C_PATH "xhci_init.c"
#endif
#ifndef XHCI_DEVEV_C_PATH
#define XHCI_DEVEV_C_PATH "xhci_devev.c"
#endif
#ifndef XHCI_XFERIO_C_PATH
#define XHCI_XFERIO_C_PATH "xhci_xferio.c"
#endif
#include XHCI_EVT_C_PATH
#include XHCI_INIT_C_PATH
#include XHCI_DEVEV_C_PATH
#include XHCI_XFERIO_C_PATH

#define OPS 0x20UL
#define RTS 0x600UL
#define ERDP (RTS + 0x20UL + 0x18UL)
#define EVENT_PA 0x100000UL
#define PIPE_PA 0x200000UL
#define RECORDS 4
#define VENDOR_EVENT 48UL

static XHCI_CORE Core;
static HCD_USB_DEVICE Device;
static HCD_PIPE Pipe;
static XHCI_TRB Events[XHCI_EVENT_RING_BIG_TRBS];
static XHCI_TRB Td[32];
static ULONG Common[1024];
static ULONG Regs[1024];
static USBPORT_ISO_TRANSFER Blocks[RECORDS];
static RDCU_XFER Clients[RECORDS];
static RDCU_ISO_PACKET Packets[RECORDS];
static UCHAR Stage[1024];
/* The continuation's events, written at the first mid-drain ERDP. */
static XHCI_TRB Next[2];
static ULONG NextCount;
static ULONG LockDepth, ResetRequests;
static ULONG ProbeCredits, Probes, ProbesRefused;
static ULONG CreditsAtErdp;

void RdcuSvcRegWrite32(volatile void *base, RDCU_U32 offset, RDCU_U32 value)
{
    ULONG i;

    (void)base;
    if (offset == OPS + XHCI_OP_USBCMD) {
        /* The model completes Halt and HCRST before the next read. */
        Regs[offset / 4] = value & ~XHCI_USBCMD_HCRST;
        Regs[(OPS + XHCI_OP_USBSTS) / 4] =
            (value & XHCI_USBCMD_RS) ? 0 : XHCI_USBSTS_HCH;
        return;
    }
    if (offset == OPS + XHCI_OP_USBSTS) {
        Regs[offset / 4] &= ~(value & ~XHCI_USBSTS_HCH);
        return;
    }
    if (offset / 4 < sizeof(Regs) / sizeof(Regs[0])) {
        Regs[offset / 4] = value;
    }
    if (offset != ERDP) {
        return;
    }
    CreditsAtErdp = Core.IsoCapOut;
    if (ProbeCredits && LockDepth) {
        /* Whether a record could publish into slots this drain retired,
         * asked at each ERDP write the drain makes under its lock. */
        Probes++;
        if (hcdIsoPublish(&Core, &Pipe, &Pipe.Xfers[RECORDS - 1]) ==
            XHCI_XFER_BUSY) {
            ProbesRefused++;
        }
    }
    if ((value & 8UL) == 0 && NextCount != 0) {
        /* The producer's second lap: the other cycle state. */
        for (i = 0; i < NextCount; i++) {
            Events[i] = Next[i];
            Events[i].Control &= ~XHCI_TRB_CYCLE;
        }
        NextCount = 0;
    }
}

RDCU_U32 RdcuSvcRegRead32(volatile void *base, RDCU_U32 offset)
{
    (void)base;
    return offset / 4 < sizeof(Regs) / sizeof(Regs[0])
         ? Regs[offset / 4] : 0xFFFFFFFFUL;
}

/* What the rest of xhci_init.c and xhci_xferio.c call outside this model:
 * linked so that each compiler links the included files whole; a call is
 * counted in Unexpected, which the cases check stays zero. */
static ULONG Unexpected;
static const char *LastStub = "";
static ULONG Wakes;

static void Stub(const char *name)
{
    Unexpected++;
    LastStub = name;
}

RDCU_U32 RdcuSvcAtomicAdd(volatile RDCU_U32 *p, RDCU_I32 delta)
{
    *p += (RDCU_U32)delta;
    return *p;
}

void RdcuSvcWakeWork(RDCU_HOST *host)
{
    (void)host;
    Wakes++;
}

VOID HcdCfgFailDevice(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev)
{
    (void)hc; (void)dev; Stub("HcdCfgFailDevice");
}
ULONG HcdDeviceVidPid(PHCD_USB_DEVICE dev) { (void)dev; return 0; }
VOID HcdDmaMapQueue(struct _HCD_CONTROLLER *hc, PHCD_XFER x)
{
    (void)hc; (void)x; Stub("HcdDmaMapQueue");
}
VOID HcdDmaUnmap(struct _HCD_CONTROLLER *hc, PHCD_XFER x)
{
    (void)hc; (void)x; Stub("HcdDmaUnmap");
}
VOID HcdDoorFlushDevice(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev)
{
    (void)hc; (void)dev; Stub("HcdDoorFlushDevice");
}
VOID HcdEnumLeftHcrstLocked(PXHCI_CORE hc)
{
    (void)hc; Stub("HcdEnumLeftHcrstLocked");
}
VOID HcdHubXferRetired(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    (void)hc; (void)dev; Stub("HcdHubXferRetired");
}
ULONG HcdIoCancelsRunning(struct _HCD_CONTROLLER *hc) { (void)hc; return 0; }
VOID HcdIoDeferred(struct _HCD_CONTROLLER *hc) { (void)hc; }
ULONG HcdIoRecordReleaseLocked(PHCD_PIPE pipe, PHCD_XFER x)
{
    (void)pipe; (void)x; Stub("HcdIoRecordReleaseLocked"); return 0;
}
VOID HcdIoReleased(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev, PHCD_XFER next)
{
    (void)hc; (void)dev; (void)next; Stub("HcdIoReleased");
}
VOID HcdIoWaitTick(struct _HCD_CONTROLLER *hc) { (void)hc; }
VOID HcdIoXferEnding(struct _HCD_CONTROLLER *hc, PHCD_XFER x, PHCD_USB_DEVICE dev, LONG status)
{
    (void)hc; (void)x; (void)dev; (void)status; Stub("HcdIoXferEnding");
}
ULONG HcdPipeWaiting(PHCD_PIPE pipe) { (void)pipe; return 0; }
ULONG HcdQuirkLinkNoOp(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    (void)hc; (void)dev; return 0;
}
VOID HcdQuirkLinkPadded(PXHCI_EXTENSION ext, ULONG padded)
{
    (void)ext; (void)padded;
}
VOID HcdStageCancelLocked(PXHCI_CORE hc, PHCD_XFER x, LONG usbd)
{
    (void)hc; (void)x; (void)usbd; Stub("HcdStageCancelLocked");
}
ULONG HcdStageComplete(PXHCI_CORE hc, PHCD_XFER x, PULONG budget)
{
    (void)hc; (void)x; (void)budget; Stub("HcdStageComplete"); return 0;
}
ULONG HcdStageIsoFill(PXHCI_CORE hc, PHCD_XFER x)
{
    (void)hc; (void)x; Stub("HcdStageIsoFill"); return 0;
}
ULONG HcdStageMulti(PHCD_XFER x) { (void)x; Stub("HcdStageMulti"); return 0; }
VOID HcdStagePublishedLocked(PXHCI_CORE hc, PHCD_XFER x)
{
    (void)hc; (void)x; Stub("HcdStagePublishedLocked");
}
VOID HcdStageSubmit(PXHCI_CORE hc, PHCD_XFER x)
{
    (void)hc; (void)x; Stub("HcdStageSubmit");
}
VOID HcdTolCycleMark(PXHCI_CORE hc, PHCD_USB_DEVICE dev, ULONG reason, ULONG dci)
{
    (void)hc; (void)dev; (void)reason; (void)dci; Stub("HcdTolCycleMark");
}
void RdcuSvcEventSet(RDCU_HOST *host, RDCU_EVENT *ev)
{
    (void)host; (void)ev; Stub("RdcuSvcEventSet");
}
void *RdcuSvcMemAlloc(RDCU_SIZE size)
{
    (void)size; Stub("RdcuSvcMemAlloc"); return 0;
}
VOID XhciBotXferRetired(PXHCI_CORE core, PHCD_USB_DEVICE dev)
{
    (void)core; (void)dev; Stub("XhciBotXferRetired");
}
void XhciCfgQueueFlushDevice(PXHCI_CORE hc, PHCD_USB_DEVICE dev, RDCU_U32 reason)
{
    (void)hc; (void)dev; (void)reason; Stub("XhciCfgQueueFlushDevice");
}
ULONG XhciCtlHoldDevice(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    (void)hc; (void)dev; Stub("XhciCtlHoldDevice"); return 0;
}
ULONG XhciCtlKeptLocked(PHCD_XFER x) { (void)x; return 0; }
ULONG XhciFrameaxAdvance(ULONG published, ULONG frame, ULONG last, ULONG elapsedMs)
{
    (void)published; (void)frame; (void)last; (void)elapsedMs; Stub("XhciFrameaxAdvance"); return 0;
}
VOID XhciIsoTimingDry(PXHCI_ISO_TIMING t, ULONG at) { (void)t; (void)at; }
ULONG XhciIsoTimingPublish(PXHCI_ISO_TIMING t, const XHCI_XSTAT_STAMP *claim, const XHCI_XSTAT_STAMP *now, ULONG waited, ULONG before, ULONG after)
{
    (void)t; (void)claim; (void)now; (void)waited; (void)before; (void)after; return 0;
}
ULONG XhciLogErrorBudget(PXHCI_LOG log, ULONG completionCode)
{
    (void)log; (void)completionCode; return 0;
}
VOID XhciMemFree(PVOID p) { (void)p; Stub("XhciMemFree"); }
/* The start wait counter and the log line of xhci_core.c and the host fake are not
 * linked into this fixture; the code under test only reaches them from paths it
 * does not drive. */
VOID XhciWaitArm(PXHCI_DEADLINE d, ULONG limitMs, ULONG stepMs)
{ (void)d; (void)limitMs; (void)stepMs; Stub("XhciWaitArm"); }
ULONG XhciWaitStartPollsSpent(PXHCI_DEADLINE d, ULONG stallUs, const char *trace)
{ (void)d; (void)stallUs; (void)trace; Stub("XhciWaitStartPollsSpent"); return 0; }
RDCU_BOOL RdcuSvcLogLine(const char *line)
{ (void)line; return RDCU_TRUE; }
ULONG XhciPagesToSg(PUSBPORT_SCATTER_GATHER_ELEMENT el, ULONG cap, const RDCU_DEVADDR *pages, ULONG pageCount, ULONG pageOffset, ULONG start, ULONG length)
{
    (void)el; (void)cap; (void)pages; (void)pageCount; (void)pageOffset; (void)start; (void)length; Stub("XhciPagesToSg"); return 0;
}
ULONG XhciQuirkMatches(ULONG quirk, ULONG vendorDevice)
{
    (void)quirk; (void)vendorDevice; return 0;
}
ULONG XhciReadRt(PXHCI_EXTENSION ext, ULONG rtOffset)
{
    (void)ext; (void)rtOffset; return 0;
}
ULONG XhciTdSizeFormOf(ULONG hciVersion) { (void)hciVersion; return 0; }
VOID XhciWriteDoorbell(PXHCI_EXTENSION ext, ULONG slot, ULONG value)
{
    (void)ext; (void)slot; (void)value; Stub("XhciWriteDoorbell");
}
VOID XhciXstatAddTime(PXHCI_XSTAT_TIME t, ULONG counts)
{
    (void)t; (void)counts;
}
VOID XhciXstatClear(PXHCI_XSTAT_STAMP s) { (void)s; }
ULONG XhciXstatDiff(PULONG discarded, PULONG crossed, const XHCI_XSTAT_STAMP *from, const XHCI_XSTAT_STAMP *to, PULONG counts)
{
    (void)discarded; (void)crossed; (void)from; (void)to; (void)counts; return 0;
}
ULONG XhciXstatInterval(PXHCI_XSTAT_TIME t, PULONG discarded, PULONG crossed, const XHCI_XSTAT_STAMP *from, const XHCI_XSTAT_STAMP *to)
{
    (void)t; (void)discarded; (void)crossed; (void)from; (void)to; return 0;
}
ULONG XhciXstatStamped(const XHCI_XSTAT_STAMP *s) { (void)s; return 0; }
VOID XhciXstatUrb(PXHCI_XSTAT s, ULONG length, ULONG chunks)
{
    (void)s; (void)length; (void)chunks;
}
ULONG hcdSysUnitsNow(VOID) {  return 0; }
VOID hcdWaitingFlush(PHCD_PIPE pipe, PLIST_ENTRY out)
{
    (void)pipe; (void)out;
}
VOID hcdWaitingRefuse(PLIST_ENTRY list, PHCD_USB_DEVICE dev, LONG usbd, ULONG contained)
{
    (void)list; (void)dev; (void)usbd; (void)contained;
}
VOID HcdTscStamp(PXHCI_XSTAT_STAMP s) { (void)s; }
ULONG XhciResourcesRequired = 0;
ULONG XhciDeriveHcInfo(ULONG capDword0, ULONG hcsparams1, ULONG hcsparams2,
                       ULONG hccparams1, ULONG hccparams2, ULONG dboff,
                       ULONG rtsoff, ULONG mappedBytes, ULONG floor,
                       PXHCI_HC_INFO info)
{
    (VOID)capDword0; (VOID)hcsparams1; (VOID)hcsparams2; (VOID)hccparams1;
    (VOID)hccparams2; (VOID)dboff; (VOID)rtsoff; (VOID)mappedBytes; (VOID)floor;
    (VOID)info; Stub("XhciDeriveHcInfo"); return 0;
}
VOID HcdSvcDmaNotStopped(PXHCI_EXTENSION ext) { (VOID)ext; Stub("HcdSvcDmaNotStopped"); }
VOID XhciQuirkOutcome(PXHCI_QUIRK_STATE st, ULONG quirk, ULONG outcome, ULONG why)
{
    (VOID)st; (VOID)quirk; (VOID)outcome; (VOID)why; Stub("XhciQuirkOutcome");
}
ULONG XhciHcInfoEqual(const XHCI_HC_INFO *a, const XHCI_HC_INFO *b) { (VOID)a; (VOID)b; Stub("XhciHcInfoEqual"); return 0; }
MPSTATUS XhciWritePciConfig(PXHCI_EXTENSION ext, ULONG offset, PVOID buffer, ULONG length)
{
    (VOID)ext; (VOID)offset; (VOID)buffer; (VOID)length; Stub("XhciWritePciConfig"); return 0;
}
ULONG XhciStageCommandProof(ULONG command, ULONG staging) { (VOID)command; (VOID)staging; Stub("XhciStageCommandProof"); return 0; }
ULONG XhciPortClass(const XHCI_PORT_MAP *map, ULONG port) { (VOID)map; (VOID)port; Stub("XhciPortClass"); return 0; }
ULONG XhciPortMapEqual(const XHCI_PORT_MAP *a, const XHCI_PORT_MAP *b) { (VOID)a; (VOID)b; Stub("XhciPortMapEqual"); return 0; }
ULONG XhciPortscNeutral(ULONG portsc) { (VOID)portsc; Stub("XhciPortscNeutral"); return 0; }
ULONG XhciPortscWith(ULONG portsc, ULONG bits) { (VOID)portsc; (VOID)bits; Stub("XhciPortscWith"); return 0; }
ULONG XhciReadPortsc(PXHCI_EXTENSION ext, ULONG port) { (VOID)ext; (VOID)port; Stub("XhciReadPortsc"); return 0; }
VOID XhciWritePortsc(PXHCI_EXTENSION ext, ULONG port, ULONG value) { (VOID)ext; (VOID)port; (VOID)value; Stub("XhciWritePortsc"); }
VOID XhciDelayMs(PXHCI_EXTENSION ext, ULONG milliseconds) { (VOID)ext; (VOID)milliseconds; Stub("XhciDelayMs"); }
ULONG XhciFindExtendedCap(XHCI_READ32 read, PVOID context, ULONG xecpDwords,
                          ULONG mappedBytes, ULONG capabilityId,
                          ULONG requiredBytes, ULONG *byteOffset)
{
    (VOID)read; (VOID)context; (VOID)xecpDwords; (VOID)mappedBytes;
    (VOID)capabilityId; (VOID)requiredBytes; (VOID)byteOffset;
    Stub("XhciFindExtendedCap"); return 0;
}
ULONG XhciParseExtendedCaps(XHCI_READ32 read, PVOID context, ULONG xecpDwords,
                            ULONG mappedBytes, ULONG maxPorts,
                            PXHCI_PORT_MAP map)
{
    (VOID)read; (VOID)context; (VOID)xecpDwords; (VOID)mappedBytes;
    (VOID)maxPorts; (VOID)map; Stub("XhciParseExtendedCaps"); return 0;
}
ULONG XhciBarReader(PVOID context, ULONG byteOffset) { (VOID)context; (VOID)byteOffset; Stub("XhciBarReader"); return 0; }
ULONG XhciCheckCapDword0(ULONG capDword0, ULONG mappedBytes, ULONG floor,
                         ULONG *capLength, ULONG *hciVersion)
{
    (VOID)capDword0; (VOID)mappedBytes; (VOID)floor; (VOID)capLength;
    (VOID)hciVersion; Stub("XhciCheckCapDword0"); return 0;
}
ULONG XhciCommandNoOpSelfTest(PXHCI_EXTENSION ext, ULONG armMode) { (VOID)ext; (VOID)armMode; Stub("XhciCommandNoOpSelfTest"); return 0; }
ULONG XhciComputeLayout(ULONG contextSize, ULONG hwMaxSlots,
                        ULONG scratchpadCount, ULONG hcPageSizeMask,
                        PXHCI_HC_LAYOUT layout)
{
    (VOID)contextSize; (VOID)hwMaxSlots; (VOID)scratchpadCount;
    (VOID)hcPageSizeMask; (VOID)layout; Stub("XhciComputeLayout"); return 0;
}
ULONG XhciCheckResourceRange(ULONG_PTR startVA, ULONG startPA, ULONG bytes) { (VOID)startVA; (VOID)startPA; (VOID)bytes; Stub("XhciCheckResourceRange"); return 0; }
VOID XhciPoolInit(PXHCI_RING_POOL pool) { (VOID)pool; Stub("XhciPoolInit"); }
ULONG XhciScratchpadPageOffset(const XHCI_HC_LAYOUT *layout, ULONG index, ULONG *offset)
{
    (VOID)layout; (VOID)index; (VOID)offset; Stub("XhciScratchpadPageOffset"); return 0;
}

/* The register helpers of xhci_pci.c, on the modelled BAR. */
ULONG XhciRead32(PXHCI_EXTENSION ext, ULONG barOffset)
{
    (void)ext;
    return RdcuSvcRegRead32(Regs, barOffset);
}

VOID XhciWrite64(PXHCI_EXTENSION ext, ULONG barOffset, ULONG low)
{
    (void)ext;
    RdcuSvcRegWrite32(Regs, barOffset, low);
    RdcuSvcRegWrite32(Regs, barOffset + 4, 0);
}

ULONG XhciReadOp(PXHCI_EXTENSION ext, ULONG opOffset)
{
    return XhciRead32(ext, OPS + opOffset);
}

VOID XhciWriteOp(PXHCI_EXTENSION ext, ULONG opOffset, ULONG value)
{
    (void)ext;
    RdcuSvcRegWrite32(Regs, OPS + opOffset, value);
}

ULONG XhciReadIr0(PXHCI_EXTENSION ext, ULONG irOffset)
{
    return XhciRead32(ext, RTS + 0x20UL + irOffset);
}

VOID XhciWriteIr0(PXHCI_EXTENSION ext, ULONG irOffset, ULONG value)
{
    (void)ext;
    RdcuSvcRegWrite32(Regs, RTS + 0x20UL + irOffset, value);
}

ULONG XhciWaitForBitsTimed(PXHCI_EXTENSION ext, ULONG barOffset, ULONG mask,
                           ULONG want, ULONG timeoutMs, ULONG *lastValue,
                           ULONG *waitedUs)
{
    ULONG value;

    (void)timeoutMs;
    value = XhciRead32(ext, barOffset);
    if (lastValue != NULL) {
        *lastValue = value;
    }
    if (waitedUs != NULL) {
        *waitedUs = 0;
    }
    return (value & mask) == want;
}

ULONG XhciCommandEvent(PXHCI_EXTENSION ext, const XHCI_TRB *event)
{
    (void)ext;
    (void)event;
    CHECK(0, "no command event in this model");
    return 0;
}

VOID XhciLogNote(PXHCI_EXTENSION ext, const char *label, ULONG value)
{
    (void)ext; (void)label; (void)value;
}

VOID XhciLogNoteLocked(PXHCI_EXTENSION ext, const char *label, ULONG value)
{
    (void)ext; (void)label; (void)value;
}

VOID XhciRequestControllerResetWhy(PXHCI_EXTENSION ext, ULONG reason,
                                   ULONG slot, ULONG extra)
{
    (void)ext; (void)reason; (void)slot; (void)extra;
    CHECK_EQ(LockDepth, 0, "reset request made with the lock released");
    ResetRequests++;
}

void RdcuSvcStall(RDCU_U32 us) { (void)us; }
RDCU_U32 RdcuSvcClockMs(void) { return 0; }
RDCU_U32 RdcuSvcSleep(RDCU_HOST *host, RDCU_U32 ms) { (void)host; (void)ms; return 0; }
RDCU_U32 RdcuSvcWaitCancelled(RDCU_HOST *host) { (void)host; return 0; }

/* What the stop and the run reach of xhci_pci.c, xhci_cmd.c and
 * xhci_quirk.c, modelled: register writes on the BAR, the flag update under
 * the lock, no quirk, a PCI command word with bus mastering on, and a
 * quiesce whose command and port halves this model has no part of. */
VOID XhciWrite32(PXHCI_EXTENSION ext, ULONG barOffset, ULONG value)
{
    (void)ext;
    RdcuSvcRegWrite32(Regs, barOffset, value);
}

ULONG XhciWaitForBits(PXHCI_EXTENSION ext, ULONG barOffset, ULONG mask,
                      ULONG want, ULONG timeoutMs, ULONG *lastValue)
{
    return XhciWaitForBitsTimed(ext, barOffset, mask, want, timeoutMs,
                                lastValue, NULL);
}

ULONG XhciQuirkOn(const XHCI_QUIRK_STATE *st, ULONG quirk)
{
    (void)st;
    (void)quirk;
    return 0;
}

ULONG XhciControllerUpdateFlags(PXHCI_EXTENSION ext, ULONG clearMask,
                                ULONG setMask)
{
    XHCI_LOCK_WORD old;
    ULONG previous;

    XhciControllerLockAcquire(ext, &old);
    previous = ext->Flags;
    ext->Flags = (previous & ~clearMask) | setMask;
    XhciControllerLockRelease(ext, old);
    return previous;
}

VOID XhciControllerBeginQuiesce(PXHCI_EXTENSION ext)
{
    (void)ext;
}

MPSTATUS XhciReadPciConfig(PXHCI_EXTENSION ext, ULONG offset, PVOID buffer,
                           ULONG length)
{
    ULONG i;

    (void)ext;
    for (i = 0; i < length; i++) {
        ((PUCHAR)buffer)[i] = 0;
    }
    if (offset == XHCI_PCI_COMMAND && length >= 2) {
        ((PUCHAR)buffer)[0] = 0x06;
    }
    return MP_STATUS_SUCCESS;
}

VOID XhciControllerLockAcquire(PXHCI_EXTENSION ext, XHCI_LOCK_WORD *old)
{
    (void)ext;
    CHECK_EQ(LockDepth, 0, "controller lock acquired once");
    LockDepth++;
    *old = 0;
}

VOID XhciControllerLockRelease(PXHCI_EXTENSION ext, XHCI_LOCK_WORD old)
{
    (void)ext;
    (void)old;
    CHECK_EQ(LockDepth, 1, "controller lock released once");
    LockDepth--;
}

ULONG HcdSvcEventRing(PXHCI_EXTENSION ext, volatile XHCI_TRB **va, PULONG pa)
{
    (void)ext;
    *va = Events;
    *pa = EVENT_PA;
    return sizeof(Events) / sizeof(Events[0]);
}

VOID XhciRequestControllerResetPlaced(PXHCI_EXTENSION ext, ULONG reason,
                                      ULONG extra, const XHCI_RESET_REC *place)
{
    (void)ext;
    (void)reason;
    (void)extra;
    (void)place;
    CHECK_EQ(LockDepth, 0, "reset asked after the drain's lock is released");
    ResetRequests++;
}

/* Record i given one 1,024-byte IN packet and published through the real
 * engine; *event is its short with residual 100 (924 bytes). */
static int submit(ULONG i, XHCI_TRB *event)
{
    XHCI_ISO_REQUEST req;
    XHCI_ISO_LAYOUT layout;
    XHCI_TRB scratch[2];
    PHCD_XFER x;
    PUSBPORT_ISO_TRANSFER block;

    x = &Pipe.Xfers[i];
    block = &Blocks[i];
    memset(x, 0, sizeof(*x));
    memset(block, 0, sizeof(*block));
    memset(&Clients[i], 0, sizeof(Clients[i]));
    memset(&Packets[i], 0, sizeof(Packets[i]));
    memset(&req, 0, sizeof(req));
    block->Signature = USBPORT_ISO_SIGNATURE;
    block->NumberOfPackets = 1;
    block->Packet[0].Length = 1024;
    block->Packet[0].FragmentCount = 1;
    block->Packet[0].Fragment0Length = 1024;
    block->Packet[0].Fragment0AddressLo = 0x300000UL + 4096UL * i;
    req.Iso = block;
    req.DirectionIn = 1;
    req.MaxPacketSize = 1024;
    req.MaxEsitPayload = 1024;
    req.TdSizeForm = XHCI_TD_SIZE_FORM_PACKETS;
    x->Pipe = &Pipe;
    x->Client = &Clients[i];
    x->State = HCD_XFER_ON_RING;
    x->Engine = 1;
    x->Isoch = 1;
    x->In = 1;
    x->StageCount = 1;
    x->Length = 1024;
    x->StageSeg[0] = Stage;
    x->Client->Length = 1024;
    x->Client->PacketCount = 1;
    x->Client->Packets = &Packets[i];
    Packets[i].Length = 1024;
    if (XhciXferSubmitIso(Pipe.Queue, Pipe.Ring, &req, 1, &x->Xfer,
                          x, scratch, 2, &layout) != XHCI_XFER_OK) {
        CHECK(0, "submit a real isochronous TD");
        return 0;
    }
    memset(event, 0, sizeof(*event));
    event->Param0 = XhciRingTrbPA(Pipe.Ring, x->Xfer.FirstIndex);
    event->Status = (XHCI_CC_SHORT_PACKET << 24) | 100;
    event->Control = XHCI_TRB_TYPE(XHCI_TRB_TYPE_TRANSFER_EVENT) |
                     (Device.SlotId << 24) | (Pipe.Dci << 16) |
                     XHCI_TRB_CYCLE;
    return 1;
}

static void arm_pipe(void)
{
    memset(&Pipe, 0, sizeof(Pipe));
    memset(Td, 0, sizeof(Td));
    Device.SlotId = 1;
    Device.Pipes[2] = &Pipe;
    Core.SlotDevice[1] = &Device;
    Pipe.Device = &Device;
    Pipe.TransferType = XHCI_PIPE_XFER_ISOCH;
    Pipe.Dci = 2;
    Pipe.XferCount = RECORDS;
    Pipe.Ring = &Pipe.OwnRing;
    Pipe.Queue = &Pipe.OwnQueue;
    InitializeListHead(&Pipe.Held);
    XhciXferQueueInit(Pipe.Queue);
    CHECK_EQ(XhciRingInit(Pipe.Ring, Td, PIPE_PA, 32, XHCI_RING_KIND_ISOCH),
             XHCI_RING_OK, "initialize the isochronous ring");
}

/* A running controller with the fence on, a clean event ring and the pipe
 * armed; record 3 is the publication probe's. */
static int fresh(void)
{
    memset(&Core, 0, sizeof(Core));
    memset(&Device, 0, sizeof(Device));
    memset(Regs, 0, sizeof(Regs));
    memset(Stage, 0xA5, sizeof(Stage));
    InitializeListHead(&Core.DoneList);
    Core.Hc.ResourceBase = (ULONG_PTR)Regs;
    Core.Hc.IoSpaceLength = sizeof(Regs);
    Core.Hc.StartVA = (ULONG_PTR)Common;
    Core.Hc.StartPA = 0x400000UL;
    Core.Hc.HcInfo.OperationalOffset = OPS;
    Core.Hc.HcInfo.RuntimeOffset = RTS;
    Core.Hc.HcInfo.MaxSlots = 1;
    Core.Hc.Signature = XHCI_EXTENSION_SIGNATURE;
    Core.Hc.IsoFenceEnabled = 1;
    Core.Hc.Flags = XHCI_EXT_FLAG_INITIALIZED | XHCI_EXT_FLAG_RUNNING;
    Regs[(OPS + XHCI_OP_USBCMD) / 4] = XHCI_USBCMD_RS;
    if (xhciProgramEventRing(&Core.Hc) != XHCI_RING_OK) {
        CHECK(0, "program the initial event ring");
        return 0;
    }
    arm_pipe();
    ResetRequests = Probes = ProbesRefused = 0;
    NextCount = 0;
    Unexpected = 0;
    Wakes = 0;
    return 1;
}

/* The first pass's events: shorts on records 0 and 1, then vendor events
 * to the drain's bound; record 2 stays queued, *tail its short. */
static int load_first(XHCI_TRB *tail)
{
    XHCI_TRB event;
    ULONG i;

    for (i = 0; i < 2; i++) {
        if (!submit(i, &event)) {
            return 0;
        }
        Events[i] = event;
    }
    if (!submit(2, tail)) {
        return 0;
    }
    for (i = 2; i < XHCI_DPC_MAX_EVENTS; i++) {
        memset(&Events[i], 0, sizeof(Events[i]));
        Events[i].Control = XHCI_TRB_TYPE(VENDOR_EVENT) | XHCI_TRB_CYCLE;
    }
    /* By default the continuation holds one vendor event. */
    memset(&Next[0], 0, sizeof(Next[0]));
    Next[0].Control = XHCI_TRB_TYPE(VENDOR_EVENT);
    NextCount = 1;
    return 1;
}

/* The first pass: it ends at its bound with the continuation's events
 * (Next, written at its first mid-drain ERDP) pending. */
static void first_pass(VOID)
{
    ULONG done;

    ProbeCredits = 1;
    done = 0;
    (void)XhciEventDpcDrained(&Core.Hc, FALSE, &done);
    CHECK_EQ(done, XHCI_DPC_MAX_EVENTS, "the first pass ends at its bound");
    CHECK_EQ(Core.Hc.IsoDrainPending, 1, "the verdict waits for the continuation");
    CHECK(Core.Hc.IsoDrainHead == &Pipe.Xfers[0].Xfer &&
          Pipe.Xfers[0].Xfer.Next == &Pipe.Xfers[1].Xfer &&
          Core.Hc.IsoDrainTail == &Pipe.Xfers[1].Xfer,
          "both retired results held, in order");
    CHECK_EQ(Blocks[0].Packet[0].LengthTransferred, 924,
             "the short measured provisionally");
    CHECK(IsListEmpty(&Core.DoneList), "no completion before the verdict");
    CHECK(Probes != 0 && ProbesRefused == Probes,
          "no publication into retired slots at any ERDP of the pass");
    CHECK_EQ(NextCount, 0, "the continuation's events written");
}

/* Context: the test's. How often record i is on the done list. */
static ULONG done_count(ULONG i)
{
    PLIST_ENTRY e;
    ULONG n;

    n = 0;
    for (e = Core.DoneList.Flink; e != &Core.DoneList; e = e->Flink) {
        n += (e == &Pipe.Xfers[i].Link);
    }
    return n;
}

/* The records 0 to 2 released once each with zero Actual, no staged copy
 * and status `status` (the loss status for 0 and 1; `last` for 2). */
static void check_released(LONG last)
{
    ULONG i;

    for (i = 0; i < 3; i++) {
        CHECK_EQ(done_count(i), 1, "each record released once");
        CHECK_EQ(Pipe.Xfers[i].Xfer.BytesTransferred, 0,
                 "no untrusted Actual at release");
        CHECK_EQ(Blocks[i].Packet[0].LengthTransferred, 0,
                 "the packet's Actual discarded");
        CHECK_EQ(Pipe.Xfers[i].StageEvent, 0, "no staged copy at release");
    }
    CHECK_EQ(Pipe.Xfers[0].Xfer.UsbdStatus, XHCI_USBD_STATUS_INTERNAL_HC_ERROR,
             "a held result released with the loss status");
    CHECK_EQ(Pipe.Xfers[1].Xfer.UsbdStatus, XHCI_USBD_STATUS_INTERNAL_HC_ERROR,
             "the second held result released with the loss status");
    CHECK_EQ(Pipe.Xfers[2].Xfer.UsbdStatus, last,
             "the queued record drained with its status");
    CHECK(Core.Hc.IsoDrainHead == NULL && Core.Hc.IsoDrainTail == NULL &&
          Core.Hc.IsoLostHead == NULL, "no held or lost link left");
}

/* The restart: a clean event ring, the controller run, then one short on a
 * fresh ring measured and retired normally. */
static void restart_and_short(void)
{
    XHCI_TRB event;
    ULONG done;
    PLIST_ENTRY e;

    ProbeCredits = 0;
    CHECK_EQ(xhciProgramEventRing(&Core.Hc), XHCI_RING_OK,
             "the restart programs a clean event ring");
    CHECK_EQ(Core.Hc.IsoLossLatched, 0, "the clean ring clears the latch");
    CHECK_EQ(Core.Hc.IsoDrainPending, 0, "and the owed verdict");
    CHECK(xhciRunController(&Core.Hc, &done, NULL, 0), "the controller runs again");
    Core.Hc.Flags |= XHCI_EXT_FLAG_INITIALIZED;
    InitializeListHead(&Core.DoneList);
    arm_pipe();
    if (!submit(3, &event)) {
        return;
    }
    Events[0] = event;
    (void)XhciEventDpc(&Core.Hc, FALSE);
    CHECK_EQ(Blocks[3].Packet[0].LengthTransferred, 924,
             "a short after the restart measured normally");
    e = Core.DoneList.Flink;
    CHECK(e == &Pipe.Xfers[3].Link && e->Flink == &Core.DoneList,
          "only the new short retired after the restart");
    CHECK_EQ(Pipe.Xfers[3].Xfer.Flags & XHCI_XFER_FLAG_ISO_LOST, 0,
             "the new result not marked lost");
}

static void loss_case(ULONG type, ULONG code)
{
    XHCI_TRB tail;
    LONG usbd;

    if (!fresh() || !load_first(&tail)) {
        return;
    }
    /* The loss and the surviving tail, written once the pass freed slots. */
    memset(&Next[0], 0, sizeof(Next[0]));
    Next[0].Control = XHCI_TRB_TYPE(type);
    Next[0].Status = code << 24;
    if (type == XHCI_TRB_TYPE_TRANSFER_EVENT) {
        Next[0].Param0 = tail.Param0;
        Next[0].Control |= (Device.SlotId << 24) | (Pipe.Dci << 16);
    }
    Next[1] = tail;
    NextCount = 2;
    first_pass();

    /* A cancel racing the drain: every record marked, nothing delivered. */
    CHECK_EQ(HcdIoPipeCancelAll(&Core, &Pipe, HCD_USBD_CANCELED), 3,
             "the cancel marks the held and the queued records");
    CHECK(IsListEmpty(&Core.DoneList), "the cancel delivers no held result");
    CHECK(Core.Hc.IsoDrainHead == &Pipe.Xfers[0].Xfer,
          "the held results stay held through the cancel's marks");

    ProbesRefused = Probes = 0;
    (void)XhciEventDpc(&Core.Hc, FALSE);
    CHECK_EQ(Core.Hc.IsoLossLatched, 1, "the loss latched");
    CHECK_EQ(ResetRequests, 1, "one reset asked for the loss");
    CHECK(Probes != 0 && ProbesRefused == Probes,
          "publication refused through the loss");
    CHECK_EQ(Blocks[2].Packet[0].LengthTransferred, 0,
             "the surviving tail not measured");
    CHECK(Core.Hc.IsoDrainHead == NULL && Core.Hc.IsoDrainTail == NULL,
          "the verdict empties the held list");
    CHECK(Core.Hc.IsoLostHead != NULL, "the held results go to recovery");
    CHECK((Pipe.Xfers[2].Xfer.Flags & XHCI_XFER_FLAG_ISO_LOST) != 0,
          "the outstanding record marked lost");
    CHECK(IsListEmpty(&Core.DoneList), "the verdict releases no DMA");

    CHECK_EQ(XhciStopController(&Core.Hc), 1, "the controller stop proves halt");
    CHECK_EQ(Core.Hc.IsoLossLatched, 1, "the stop keeps the latch");
    CHECK_EQ(hcdIsoPublish(&Core, &Pipe, &Pipe.Xfers[RECORDS - 1]),
             XHCI_XFER_BUSY, "no credit reused before the clean ring");

    /* The stop's drain of the device, met twice. */
    usbd = XHCI_USBD_STATUS_DEV_NOT_RESPONDING;
    HcdIoDrainPipe(&Core, &Pipe, usbd);
    HcdIoDrainPipe(&Core, &Pipe, usbd);
    check_released(XHCI_USBD_STATUS_INTERNAL_HC_ERROR);
    restart_and_short();
    CHECK_EQ(ResetRequests, 1, "only the one reset asked");
    CHECK_EQ(Unexpected, 0, "no stub reached");
    if (Unexpected != 0) {
        printf("  last stub reached: %s\n", LastStub);
    }
}

static void reset_case(void)
{
    XHCI_TRB tail;
    XHCI_TRB event;
    ULONG i;

    if (!fresh() || !load_first(&tail)) {
        return;
    }
    first_pass();
    CHECK_EQ(XhciStopController(&Core.Hc), 1, "the controller stop proves halt");
    CHECK_EQ(xhciProgramEventRing(&Core.Hc), XHCI_RING_OK,
             "the reset's restart programs a clean event ring");
    CHECK(Core.Hc.IsoDrainHead == NULL && Core.Hc.IsoDrainTail == NULL,
          "the clean ring leaves no held result");
    CHECK(Core.Hc.IsoLostHead == &Pipe.Xfers[1].Xfer &&
          Pipe.Xfers[1].Xfer.Next == &Pipe.Xfers[0].Xfer,
          "the held results join the lost records");
    for (i = 0; i < 2; i++) {
        CHECK((Pipe.Xfers[i].Xfer.Flags & XHCI_XFER_FLAG_ISO_LOST) != 0,
              "a held result marked lost at the reset");
        CHECK_EQ(Blocks[i].Packet[0].LengthTransferred, 0,
                 "its provisional Actual discarded");
    }
    CHECK_EQ(Core.Hc.IsoDrainPending, 0, "no verdict owed on the new ring");
    /* A drain on the new ring with no loss: its verdict retires only what
     * it held itself. */
    memset(&event, 0, sizeof(event));
    event.Control = XHCI_TRB_TYPE(VENDOR_EVENT) | XHCI_TRB_CYCLE;
    Events[0] = event;
    (void)XhciEventDpc(&Core.Hc, FALSE);
    CHECK(IsListEmpty(&Core.DoneList),
          "the next verdict retires no result of the old ring");
    HcdIoDrainPipe(&Core, &Pipe, XHCI_USBD_STATUS_DEV_NOT_RESPONDING);
    HcdIoDrainPipe(&Core, &Pipe, XHCI_USBD_STATUS_DEV_NOT_RESPONDING);
    check_released(XHCI_USBD_STATUS_DEV_NOT_RESPONDING);
    CHECK_EQ(Unexpected, 0, "no stub reached");
    if (Unexpected != 0) {
        printf("  last stub reached: %s\n", LastStub);
    }
}

static void cancel_case(void)
{
    XHCI_TRB tail;

    if (!fresh() || !load_first(&tail)) {
        return;
    }
    first_pass();
    CHECK_EQ(HcdIoPipeCancelAll(&Core, &Pipe, HCD_USBD_CANCELED), 3,
             "the cancel marks the held and the queued records");
    /* The thread's drain once the endpoint stopped. */
    HcdIoDrainPipe(&Core, &Pipe, HCD_USBD_CANCELED);
    CHECK(Core.Hc.IsoDrainHead == NULL && Core.Hc.IsoDrainTail == NULL,
          "the cancel's drain takes the pipe's held results");
    CHECK_EQ(Core.Hc.IsoDrainPending, 1, "the drain's verdict still owed");
    (void)XhciEventDpc(&Core.Hc, FALSE);
    CHECK_EQ(Core.Hc.IsoDrainPending, 0, "the continuation's verdict given");
    check_released(HCD_USBD_CANCELED);
    CHECK_EQ(ResetRequests, 0, "no reset without a loss");
    CHECK_EQ(Unexpected, 0, "no stub reached");
    if (Unexpected != 0) {
        printf("  last stub reached: %s\n", LastStub);
    }
}

int main(void)
{
    loss_case(XHCI_TRB_TYPE_HOST_CONTROLLER, XHCI_CC_EVENT_RING_FULL);
    loss_case(XHCI_TRB_TYPE_HOST_CONTROLLER, XHCI_CC_EVENT_LOST);
    loss_case(XHCI_TRB_TYPE_TRANSFER_EVENT, XHCI_CC_EVENT_LOST);
    reset_case();
    cancel_case();
    printf("test_xhci_fencestop: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
