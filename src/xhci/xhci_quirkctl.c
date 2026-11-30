/*
 * xhci_quirkctl.c - the controller quirks' entries (xhci_quirk.c holds the
 * values, the lists, the match and the packed word). They moved here from
 * the bus driver's own files, rdc-usb-windows's src/wdm (rdcu_hcd_quirk.c),
 * by scripts/arrival/hcd-ranges.json: first the entries that reach the
 * extension's quirk state alone, then the remaining pieces of record 0025:
 * the ASMedia flow-control write, made through configuration space with a
 * stall between its reads; the AMD bit before a suspend and the shutdown
 * entry's body (the Intel routing handed back, the reset after the halt),
 * using private lifecycle permission facts and the host's verdict on
 * the port switchover's; the stuck-link arming after a resume; and the
 * link no-op test, which asks the host for a device's speed.
 *
 * What stays with the host: the reading of the quirk values (the host's
 * settings) and of the controller's identity through the configuration
 * service; the message-interrupt decision, whose identity cache serves the
 * host's resource filter; the shutdown's log flush, which waits for the
 * host's thread; and the test build's stand-in for a listed controller at
 * the shutdown.
 */

#include "xhci_hw.h"
#include "hcd_svc.h"
#include "rdcuxhc.h"
#include "xhci_quirkctl.h"
#include "xhci_core.h"
#include "xhci_hubctl.h"

/* The kit's macro, declared for the build host, whose suites have no
 * DDK. */
#ifndef UNREFERENCED_PARAMETER
#define UNREFERENCED_PARAMETER(p) ((VOID)(p))
#endif
/* The routing hand-back's registers (xhci_psw.h's, restated for the
 * write). */
#define HCD_QK_XUSB2PR              0xD0UL
#define HCD_QK_USB3_PSSEN           0xD8UL
/* The ASMedia write: the ASM1042A's vendor write: the control byte and its
 * write bit, the two data dwords, the command, address and data written. */
#define HCD_QK_ASM_CONTROL          0xE0UL
#define HCD_QK_ASM_WRITE_BIT        0x02UL
#define HCD_QK_ASM_DATA0            0xF8UL
#define HCD_QK_ASM_DATA1            0xFCUL
#define HCD_QK_ASM_CMD_WRITEREG     0x00010423UL
#define HCD_QK_ASM_FLOWCTL_ADDR     0x0000FA30UL
#define HCD_QK_ASM_FLOWCTL_DATA     0x000000BAUL
#define HCD_QK_ASM_PSEUDO_DATA      0x00000000UL
#define HCD_QK_ASM_WAIT_TRIES       1000UL
#define HCD_QK_ASM_WAIT_US          50UL

/* The AMD suspend bit: AMD Raven2's register and bit (Linux's
 * xhci-pci.c:27-28). */
#define HCD_QK_AMD_SPARSE_OFFSET    0xC12CUL
#define HCD_QK_AMD_SPARSE_BIT       0x00020000UL    /* bit 17            */
/* The start, just after the extension is zeroed: every quirk at its
 * default and unread. Context: work (the start); lock not held. */
VOID HcdQuirkStartBegin(PXHCI_EXTENSION ext)
{
    XhciQuirkInit(&ext->Quirk);
}

/* The host's choice of interrupt delivery found a message interrupt
 * refused under the quirk: counted, and the quirk's outcome recorded.
 * Context: work (the start); lock not held. */
VOID HcdQuirkMsiRefused(PXHCI_EXTENSION ext)
{
    ext->Quirk.MsiRefused++;
    XhciQuirkOutcome(&ext->Quirk, XHCI_QK_MSI_AVOID, XHCI_QK_OUT_DONE,
                     ext->Quirk.Why[XHCI_QK_MSI_AVOID]);
}

/* The counter block's copy of the quirk state: the packed words and the
 * counts. Context: deferred or work; lock held, or at the start before the
 * work entry runs. */
VOID HcdQuirkPublishLocked(PXHCI_EXTENSION ext, PXHCIHC_COUNTERS c)
{
    const XHCI_QUIRK_STATE *st;
    PULONG packed;
    ULONG i;

    st = &ext->Quirk;
    packed = &c->QuirkMsiAvoid;
    for (i = 0; i < XHCI_QK_COUNT_BLOCK; i++) {
        packed[i] = XhciQuirkPacked(st, i);
    }
    /* The fifteenth value's word, appended after the block's first
     * fourteen. */
    c->QuirkStreamDequeueAvoid = XhciQuirkPacked(st, XHCI_QK_DEQ_AVOID);
    c->QuirkPciRevision = st->PciRevision;
    c->QuirkIdentity = st->Identity;
    c->QuirkMsiRefused = st->MsiRefused;
    c->QuirkHaltsLong = st->HaltsLong;
    c->QuirkHaltDelays = st->HaltDelays;
    c->QuirkSavesSkipped = st->SavesSkipped;
    c->QuirkStuckLinkResets = st->StuckLinkResets;
    c->QuirkPaddedBlocks = st->PaddedBlocks;
    c->QuirkLinkNoOps = st->LinkNoOps;
    c->QuirkIsochDropped = st->IsochDropped;
    c->QuirkTiCapped = st->TiCapped;
    c->QuirkAsmWrites = st->AsmWrites;
    c->QuirkAsmGiveUps = st->AsmGiveUps;
    c->QuirkAmdBitClears = st->AmdBitClears;
    c->QuirkAmdBitSkips = st->AmdBitSkips;
    c->QuirkShutEhciWrites = st->ShutEhciWrites;
    c->QuirkShutResets = st->ShutResets;
    c->QuirkShutFlushes = st->ShutFlushes;
    c->QuirkShutFlushSinkOff = st->ShutFlushSinkOff;
    c->QuirkShutFlushUnacked = st->ShutFlushUnacked;
}

/* The same from a context that holds no lock. Context: deferred or work; no contract lock held. */
VOID hcdQuirkPublish(PXHCI_CORE hc)
{
    XHCI_LOCK_WORD oldIrql;

    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    HcdQuirkPublishLocked(&hc->Hc, &hc->Counters);
    XhciControllerLockRelease(&hc->Hc, oldIrql);
}

/* The packed word of one quirk to the log. Context: deferred or work; no contract lock held. */
VOID hcdQuirkNote(PXHCI_CORE hc, ULONG quirk)
{
    XhciLogNote(&hc->Hc, XhciQuirkLabel(quirk),
                XhciQuirkPacked(&hc->Hc.Quirk, quirk));
}

/* Whether a register write may be made: a window that decodes, not
 * latched unreadable. Context: any; no lock taken, caller serializes mutable state. */
static ULONG hcdQuirkWindow(PXHCI_CORE hc)
{
    return (hc->Hc.HcInfoStatus == XHCI_HC_OK && !hc->Hc.Tol.Unreadable)
               ? 1UL
               : 0UL;
}

/* One configuration byte, 0xFF when it cannot be read. Context: work; no contract lock held or taken. */
static UCHAR hcdQuirkConfigByte(PXHCI_CORE hc, ULONG offset)
{
    UCHAR b;

    b = 0xFF;
    if (HcdSvcConfigSpace(&hc->Hc, TRUE, &b, offset, sizeof(b)) !=
        MP_STATUS_SUCCESS) {
        b = 0xFF;
    }
    return b;
}

/* One configuration write of `length` bytes. Context: work; no contract lock held or taken. */
static ULONG hcdQuirkConfigWrite(PXHCI_CORE hc, ULONG offset,
                                 ULONG value, ULONG length)
{
    ULONG d;
    UCHAR b;

    if (length == 1) {
        b = (UCHAR)value;
        return HcdSvcConfigSpace(&hc->Hc, FALSE, &b, offset, 1) ==
               MP_STATUS_SUCCESS;
    }
    d = value;
    return HcdSvcConfigSpace(&hc->Hc, FALSE, &d, offset, sizeof(d)) ==
           MP_STATUS_SUCCESS;
}

/* The ASMedia write's wait, the caller's half: one read of the control byte, FFh when
 * the read fails. Context: work; no contract lock held or taken. */
static UCHAR hcdQuirkAsmControl(PVOID context)
{
    return hcdQuirkConfigByte((PXHCI_CORE)context, HCD_QK_ASM_CONTROL);
}

/* The 50 us stall after a read that found the write bit set. Context: work; no contract lock held or taken. */
static VOID hcdQuirkAsmStall(PVOID context)
{
    UNREFERENCED_PARAMETER(context);
    RdcuSvcStall(HCD_QK_ASM_WAIT_US);
}

/* The ASMedia write's wait for the write bit of the control byte to clear, bounded at
 * 1000 reads 50 us apart (XhciQuirkAsmWait, the pure loop): XHCI_QK_WHY_NONE
 * when clear, XHCI_QK_WHY_READ_FF at a read of FFh, XHCI_QK_WHY_BUSY at the
 * bound. Context: work; no contract lock held or taken. */
static ULONG hcdQuirkAsmWait(PXHCI_CORE hc)
{
    return XhciQuirkAsmWait(hcdQuirkAsmControl, hcdQuirkAsmStall, hc,
                            (UCHAR)HCD_QK_ASM_WRITE_BIT,
                            HCD_QK_ASM_WAIT_TRIES);
}

/*
 * The ASMedia write, RdcUsbXhciAsmediaFlowControl: the ASM1042A's
 * vendor flow-control setting, after every path that leaves the
 * controller reset or restored - the start, the recovery and both kinds of
 * resume - in work context, where a configuration access can be made (the
 * recovery's reset runs raised). Wait for the write bit; command and
 * address, write bit; wait; data and pseudo-data, write bit. A wait that
 * gives up or a failed access skips the rest; service goes on. A second
 * kind of configuration write above the standard header, beside the Intel
 * switchover's. Context: work, no contract lock held, in D0 (the start
 * after XhciInitController, or the host's power gate held). Two waits,
 * each bounded at 1,000 reads 50 us apart (50 ms of stalls), so at most
 * about 100 ms for the whole call (record 0025).
 */
VOID HcdQuirkAsmFlow(PXHCI_CORE hc)
{
    PXHCI_QUIRK_STATE st;
    ULONG why;

    st = &hc->Hc.Quirk;
    if (!XhciQuirkOn(st, XHCI_QK_ASM_FLOW)) {
        return;
    }
    if (!hcdQuirkWindow(hc)) {
        why = XHCI_QK_WHY_UNREADABLE;
        goto gaveUp;
    }
    why = hcdQuirkAsmWait(hc);
    if (why != XHCI_QK_WHY_NONE) {
        goto gaveUp;
    }
    if (!hcdQuirkConfigWrite(hc, HCD_QK_ASM_DATA0, HCD_QK_ASM_CMD_WRITEREG,
                             4) ||
        !hcdQuirkConfigWrite(hc, HCD_QK_ASM_DATA1, HCD_QK_ASM_FLOWCTL_ADDR,
                             4) ||
        !hcdQuirkConfigWrite(hc, HCD_QK_ASM_CONTROL, HCD_QK_ASM_WRITE_BIT,
                             1)) {
        why = XHCI_QK_WHY_WRITE_FAILED;
        goto gaveUp;
    }
    why = hcdQuirkAsmWait(hc);
    if (why != XHCI_QK_WHY_NONE) {
        goto gaveUp;
    }
    if (!hcdQuirkConfigWrite(hc, HCD_QK_ASM_DATA0, HCD_QK_ASM_FLOWCTL_DATA,
                             4) ||
        !hcdQuirkConfigWrite(hc, HCD_QK_ASM_DATA1, HCD_QK_ASM_PSEUDO_DATA,
                             4) ||
        !hcdQuirkConfigWrite(hc, HCD_QK_ASM_CONTROL, HCD_QK_ASM_WRITE_BIT,
                             1)) {
        why = XHCI_QK_WHY_WRITE_FAILED;
        goto gaveUp;
    }
    st->AsmWrites++;
    XhciQuirkOutcome(st, XHCI_QK_ASM_FLOW, XHCI_QK_OUT_DONE,
                     XHCI_QK_WHY_NONE);
    hcdQuirkNote(hc, XHCI_QK_ASM_FLOW);
    hcdQuirkPublish(hc);
    return;

gaveUp:
    st->AsmGiveUps++;
    XhciQuirkOutcome(st, XHCI_QK_ASM_FLOW,
                     (why == XHCI_QK_WHY_UNREADABLE) ? XHCI_QK_OUT_SKIPPED
                                                     : XHCI_QK_OUT_FAILED,
                     why);
    hcdQuirkNote(hc, XHCI_QK_ASM_FLOW);
    hcdQuirkPublish(hc);
}

/* Exclusive lifecycle work; no lock held or taken; nonwaiting.
 * Mapping and started belong only to the adapter. */
static ULONG hcdQuirkReady(PXHCI_CORE hc)
{
    if (!hc->QuirkStarted || !hc->QuirkMapped) return XHCI_QK_WHY_NOT_STARTED;
    if (!hc->QuirkPowerAllowed) return XHCI_QK_WHY_NOT_D0;
    return XHCI_QK_WHY_NONE;
}

/* Exclusive lifecycle work; no lock held or taken; nonwaiting.
 * Caller excludes mapping, reset and register operations through return. */
VOID HcdQuirkPowerAccess(PXHCI_CORE hc, ULONG allowed)
{
    if (!hc->QuirkMapped) return;
    hc->QuirkPowerAllowed = allowed ? 1UL : 0UL;
    hc->QuirkPowerOwned = 1;
}

/*
 * The AMD suspend bit, RdcUsbXhciAmdSuspendBitClear: bit 17 of BAR
 * offset C12Ch cleared before each suspend on AMD Raven2, as Linux does;
 * the record claims no knowledge of what the bit does. One read-modify-
 * write, made only when the private readiness verdict is XHCI_QK_WHY_NONE
 * (a started lifetime with its registers mapped and power allowed: a stopped host
 * keeps IoSpaceLength, HcInfoStatus and its recorded D0 with the
 * registers unmapped), on a window that reaches the dword and decodes,
 * and a read other than all ones; otherwise skipped and logged. Before
 * XhciSuspendController, inside the host's guarded suspend. Context:
 * exclusive lifecycle work, no contract lock held or taken; mapping and
 * actual power transitions excluded through return (record 0082).
 */
VOID HcdQuirkSuspendRun(PXHCI_CORE hc)
{
    PXHCI_EXTENSION ext;
    PXHCI_QUIRK_STATE st;
    ULONG value;
    ULONG why;

    ext = &hc->Hc;
    st = &ext->Quirk;
    if (!XhciQuirkOn(st, XHCI_QK_AMD_BIT)) {
        return;
    }
    why = hcdQuirkReady(hc);
    if (why != XHCI_QK_WHY_NONE) {
        /* The lifetime verdict precedes every register/configuration access. */
    } else if (!hcdQuirkWindow(hc)) {
        why = XHCI_QK_WHY_UNREADABLE;
    } else if (ext->IoSpaceLength < HCD_QK_AMD_SPARSE_OFFSET + 4UL) {
        why = XHCI_QK_WHY_WINDOW_SMALL;
    } else {
        value = XhciRead32(ext, HCD_QK_AMD_SPARSE_OFFSET);
        if (value == 0xFFFFFFFFUL) {
            why = XHCI_QK_WHY_ALL_ONES;
        } else {
            XhciWrite32(ext, HCD_QK_AMD_SPARSE_OFFSET,
                        value & ~HCD_QK_AMD_SPARSE_BIT);
            st->AmdBitClears++;
            XhciQuirkOutcome(st, XHCI_QK_AMD_BIT, XHCI_QK_OUT_DONE,
                             XHCI_QK_WHY_NONE);
            hcdQuirkNote(hc, XHCI_QK_AMD_BIT);
            hcdQuirkPublish(hc);
            return;
        }
    }
    st->AmdBitSkips++;
    XhciQuirkOutcome(st, XHCI_QK_AMD_BIT, XHCI_QK_OUT_SKIPPED, why);
    hcdQuirkNote(hc, XHCI_QK_AMD_BIT);
    hcdQuirkPublish(hc);
}

/* One routing register of the hand-back: written 0 and read back. Context: work; no contract lock held or taken. */
static ULONG hcdQuirkEhciWrite(PXHCI_CORE hc, ULONG offset)
{
    ULONG back;

    if (!hcdQuirkConfigWrite(hc, offset, 0, 4)) {
        return XHCI_QK_WHY_WRITE_FAILED;
    }
    back = 0xFFFFFFFFUL;
    if (HcdSvcConfigSpace(&hc->Hc, TRUE, &back, offset, sizeof(back)) !=
        MP_STATUS_SUCCESS) {
        return XHCI_QK_WHY_WRITE_FAILED;
    }
    return (back == 0) ? XHCI_QK_WHY_NONE : XHCI_QK_WHY_READBACK;
}

/*
 * The shutdown entry's body (record 0006, G13; record 0025), from the
 * host's shutdown after its flush and switchover release and before the
 * controller is powered down:
 *
 *   - the routing hand-back, RdcUsbXhciIntelShutdownToEhci: on Panther
 *     Point, Lynx Point-LP and Wildcat Point-LP, USB3_PSSEN (D8h) and
 *     XUSB2PR (D0h) written 0 and read back, whatever
 *     RdcUsbIntelPortSwitch says, with no Sony exemption, as Linux's
 *     shutdown write has none;
 *   - the reset, RdcUsbXhciShutdownReset (off by default): an HCRST after
 *     the halt, only on a halt proven (xhci_init.c's reset at shutdown),
 *     then the saved image invalidated.
 *
 * Each when the private readiness verdict is XHCI_QK_WHY_NONE (started,
 * mapped, in D0), on a window that decodes; the hand-back only when the
 * port switchover allows it (`pswAllowed`). A skip or failure is logged
 * and the shutdown goes on. Returns 1 when either was attempted, so the
 * host flushes the log once its power gate is left. Context: work, no
 * other entry of the controller running.
 */
ULONG HcdQuirkShutdownRun(PXHCI_CORE hc, ULONG pswAllowed)
{
    PXHCI_EXTENSION ext;
    PXHCI_QUIRK_STATE st;
    ULONG attempted;
    ULONG ready;
    ULONG why;
    ULONG why2;

    ext = &hc->Hc;
    st = &ext->Quirk;
    attempted = 0;
    why = hcdQuirkReady(hc);
    if (why == XHCI_QK_WHY_NONE && !hcdQuirkWindow(hc)) {
        why = XHCI_QK_WHY_UNREADABLE;
    }
    ready = (why == XHCI_QK_WHY_NONE) ? 1UL : 0UL;

    if (XhciQuirkOn(st, XHCI_QK_SHUT_TO_EHCI)) {
        attempted = 1;
        if (!pswAllowed) {
            /* A lifetime the port switchover held writes nothing to the
             * routing registers at all, at shutdown included. */
            XhciQuirkOutcome(st, XHCI_QK_SHUT_TO_EHCI, XHCI_QK_OUT_SKIPPED,
                             XHCI_QK_WHY_PSW_HELD);
            XhciLogNote(ext, "quirk.shutdown.held", 1);
        } else if (ready) {
            /* Both registers whatever the first's outcome: a USB3_PSSEN
             * that would not clear does not keep the USB 2.0 pairs on the
             * xHCI. The first failure is the one reported. */
            why = hcdQuirkEhciWrite(hc, HCD_QK_USB3_PSSEN);
            why2 = hcdQuirkEhciWrite(hc, HCD_QK_XUSB2PR);
            if (why == XHCI_QK_WHY_NONE) {
                why = why2;
            }
            if (why == XHCI_QK_WHY_NONE) {
                st->ShutEhciWrites++;
            }
            XhciQuirkOutcome(st, XHCI_QK_SHUT_TO_EHCI,
                             (why == XHCI_QK_WHY_NONE) ? XHCI_QK_OUT_DONE
                                                       : XHCI_QK_OUT_FAILED,
                             why);
        } else {
            XhciQuirkOutcome(st, XHCI_QK_SHUT_TO_EHCI, XHCI_QK_OUT_SKIPPED,
                             why);
        }
        hcdQuirkNote(hc, XHCI_QK_SHUT_TO_EHCI);
    }

    if (XhciQuirkOn(st, XHCI_QK_SHUT_RESET)) {
        attempted = 1;
        if (ready) {
            why = XhciShutdownReset(ext);
            if (why == XHCI_QK_WHY_NONE) {
                st->ShutResets++;
                XhciQuirkOutcome(st, XHCI_QK_SHUT_RESET, XHCI_QK_OUT_DONE,
                                 XHCI_QK_WHY_NONE);
            } else {
                XhciQuirkOutcome(st, XHCI_QK_SHUT_RESET,
                                 (why == XHCI_QK_WHY_RESET_REFUSED)
                                     ? XHCI_QK_OUT_FAILED
                                     : XHCI_QK_OUT_SKIPPED,
                                 why);
            }
        } else {
            /* Not ready: `why` is the verdict's own, never NONE here, since
             * `ready` is derived from it. */
            XhciQuirkOutcome(st, XHCI_QK_SHUT_RESET, XHCI_QK_OUT_SKIPPED,
                             why);
        }
        hcdQuirkNote(hc, XHCI_QK_SHUT_RESET);
    }
    if (attempted) {
        hcdQuirkPublish(hc);
    }
    return attempted;
}

/*
 * A resume's end, either branch, the host's power gate held: the
 * stuck-link arming, RdcUsbXhciStuckLinkReset - after a resume that
 * restored (`restoresBefore` is Quirk.Restores before it), the first
 * reading of each USB3 root port is armed to warm-reset one stuck in
 * Polling with no CAS; a reinitialization starts from HCRST and needs
 * nothing - then the ASMedia write. Context: work.
 */
VOID HcdQuirkResumed(PXHCI_CORE hc, ULONG restoresBefore)
{
    PXHCI_EXTENSION ext;
    ULONG i;

    ext = &hc->Hc;
    if (ext->Quirk.Restores != restoresBefore &&
        XhciQuirkOn(&ext->Quirk, XHCI_QK_STUCK_LINK)) {
        for (i = 0; i < XHCI_MAX_ROOT_PORTS; i++) {
            if (i + 1 <= ext->PortMap.PortCount &&
                XhciPortIsUsb3(&ext->PortMap, i + 1)) {
                hc->Ports[i].Link.StuckCheck = 1;
            }
        }
    }
    HcdQuirkAsmFlow(hc);
}

/* The link no-op's input: the quirk applies and the device is SuperSpeed or faster.
 * Context: any; no lock taken, caller serializes mutable state. */
ULONG HcdQuirkLinkNoOp(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    if (!XhciQuirkOn(&hc->Hc.Quirk, XHCI_QK_LINK_NOOP) || dev == NULL) {
        return 0;
    }
    return (HcdDeviceSpeedClass(hc, dev) >= XHCI_SPEED_SUPER) ? 1UL : 0UL;
}

/* The link no-op quirk's count, beside a submission that padded a block.
 * Context: deferred or work; lock held or not: a count lost to a race
 * costs nothing. */
VOID HcdQuirkLinkPadded(PXHCI_EXTENSION ext, ULONG padded)
{
    if (!padded) {
        return;
    }
    ext->Quirk.LinkNoOps++;
    XhciQuirkOutcome(&ext->Quirk, XHCI_QK_LINK_NOOP, XHCI_QK_OUT_DONE,
                     XHCI_QK_WHY_NONE);
}

/* Raw pairs have already been set by the host. The early identity is
 * this attempt's private diagnostic observation. Context: exclusive
 * start work, no contract lock held; configuration access may wait. */
VOID HcdQuirkStartRun(PXHCI_CORE hc)
{
    PXHCI_EXTENSION ext;
    PXHCI_QUIRK_STATE st;
    UCHAR revision;
    ULONG i;

    ext = &hc->Hc;
    st = &ext->Quirk;
    revision = 0xFF;
    if (HcdSvcConfigSpace(ext, TRUE, &revision, 0x08UL,
                          sizeof(revision)) == MP_STATUS_SUCCESS) {
        st->PciRevision = (ULONG)revision;
    }
    XhciQuirkMatchAll(st, ext->PciVendorDevice);
    XhciLogNote(ext, "hc.pci.rev", st->PciRevision);
    XhciLogNote(ext, "quirk.identity", st->Identity);
    if (hc->QuirkAttemptKnown &&
        hc->QuirkAttemptIdentity != ext->PciVendorDevice) {
        XhciLogNote(ext, "quirk.msiavoid.idmismatch", hc->QuirkAttemptIdentity);
    }
    for (i = 0; i < XHCI_QK_COUNT; i++) {
        hcdQuirkNote(hc, i);
    }
    hcdQuirkPublish(hc);
    HcdQuirkAsmFlow(hc);
    hc->StreamSetDeqUntrusted = XhciQuirkOn(st, XHCI_QK_DEQ_AVOID);
#if defined(XHCI_FLAVOUR_QEMU)
    hc->TestFault.ResyncOff = 0;
#endif
    hc->Counters.StreamDeqUntrusted = hc->StreamSetDeqUntrusted;
    HcdCtlStartStreamHook((struct _HCD_CONTROLLER *)hc->Host);
}

/* Early delivery decision. Context: exclusive start work, no contract
 * lock held or taken; configuration access may wait. No buffer retained. */
ULONG HcdQuirkMsiAvoidRun(PXHCI_CORE hc, ULONG found, ULONG value,
                          ULONG interruptMode, ULONG strips, XHCI_QUIRK_ID_READ *id)
{
    PXHCI_QUIRK_STATE st;
    ULONG identity;
    ULONG fresh;
    ULONG known;
    ULONG avoid;
    ULONG matched;

    st = &hc->Hc.Quirk;
    XhciQuirkSetValue(st, XHCI_QK_MSI_AVOID, found, value);
    identity = 0xFFFFFFFFUL;
    fresh = (HcdSvcConfigSpace(&hc->Hc, TRUE, &identity, 0,
                               sizeof(identity)) == MP_STATUS_SUCCESS &&
             identity != 0 && identity != 0xFFFFFFFFUL) ? 1UL : 0UL;
    if (fresh) {
        id->Identity = identity;
        id->Known = 1;
    }
    id->Fresh = fresh;
    known = id->Known;
    hc->QuirkAttemptIdentity = id->Identity;
    hc->QuirkAttemptKnown = known;
    hc->MsiAvoidDecided = 1;
    avoid = XhciQuirkMsiAvoidDecide(st->Mode[XHCI_QK_MSI_AVOID], known,
                                    id->Identity);
    matched = known ? XhciQuirkMatches(XHCI_QK_MSI_AVOID, id->Identity)
                    : 0UL;
    if (!known) {
        XhciQuirkOutcome(st, XHCI_QK_MSI_AVOID, XHCI_QK_OUT_NONE,
                         XHCI_QK_WHY_ID_UNREAD);
    } else if (!fresh) {
        XhciQuirkOutcome(st, XHCI_QK_MSI_AVOID, XHCI_QK_OUT_NONE,
                         XHCI_QK_WHY_ID_KEPT);
    }
    if (interruptMode == XHCI_POLL_MODE_MESSAGE) {
        XhciQuirkSetEffective(st, XHCI_QK_MSI_AVOID, matched, 0, avoid);
        return 0;
    }
    if (interruptMode == XHCI_POLL_MODE_MSG4) {
        /* Mode 4 obeys avoidance and has no fallback. */
        XhciQuirkSetEffective(st, XHCI_QK_MSI_AVOID, matched, avoid, 0);
        return avoid;
    }
    XhciQuirkSetEffective(st, XHCI_QK_MSI_AVOID, matched, avoid, 0);
    /* The requirements filter that ran before this start stripped the
     * messages at the quirk's asking: the quirk acted there, so the line
     * this start was given is its doing. */
    if (strips != 0) {
        st->MsiRefused += strips;
        XhciQuirkOutcome(st, XHCI_QK_MSI_AVOID, XHCI_QK_OUT_DONE,
                         st->Why[XHCI_QK_MSI_AVOID]);
    }
    return (interruptMode == XHCI_POLL_MODE_AUTO) ? avoid : 0UL;
}
