/*
 * test_xadapt_pipes.c - host test of the xHCI core's adapter's device
 * layer as design record 0071 fills it (src/xhci/xhci_adapt_dev.c,
 * section 3): RdcuPipeOpen, RdcuPipeClose, RdcuDevSelectAlt,
 * RdcuPipeReset, RdcuDevReset and RdcuDevSelectConfig, on the fake host
 * (fakehost.c), through the front (src/common/rdcufront.c):
 *
 * - the selection (sections 2 and 3.1): every interface at alternate 0 and
 *   a subset, an interface at alternate 255, an interface named twice (at
 *   alternate 1 with an endpoint, then at 0 with none; and at two
 *   alternates with endpoints apart), each pair's endpoints reserved and
 *   opened and the interface at the last pair's alternate, an endpoint two
 *   pairs name refused, the device's own RdcuDevInfo Config given, the
 *   pairs reaching the core in one carrier in the caller's order; refused
 *   with nothing changed (the gate, each parameter, the copy out of
 *   memory, the absence) and failing unsettled (the old selection's
 *   deconfigure, the new endpoints' cleanup, a cancel, codes 7, 8 and 35
 *   answered RDCU_E_NOBW), the opens and selects refused until a selection
 *   or a port reset succeeds; the unconfigure;
 * - the opened mark (section 3.2): an open taking a reservation with no
 *   call of the core, an open with no record refused RDCU_E_IO, an open
 *   of another alternate, of endpoint 0, outside Config, not at an
 *   endpoint descriptor and of a pipe already open refused RDCU_E_PARAM,
 *   an isochronous endpoint opened (IsoOk); a close draining, closing the
 *   streams and leaving the reservation, its answers;
 * - the alternate (section 3.3): a success; each outcome of the core's
 *   select (refused before a change, the marks kept and RDCU_E_PARAM; a
 *   detach failing, the records paused and the opens refused, never
 *   RDCU_E_PARAM; a rollback, the old opens succeeding; a failure with
 *   none, the opens refused until a later select succeeds) with its USBD
 *   status; the request's source asked of the host (section 3.7);
 * - the pipe's reset (section 3.4) with both parts;
 * - bulk streams (record 0123): the query, the exact open and its
 *   refusals, the close, the handles kept through a port reset;
 * - the port reset (section 3.5): the three upcalls in order with the
 *   gate's refusals at each step, the restore's open giving the same
 *   handle and record, a select of the restored alternate sending
 *   nothing, a pipe not opened again having its streams closed; the
 *   hardware's restore failing and the host's Restore failing (each the
 *   cycle asked where the adapter asks it, End with the status, the
 *   absence told inside the call after End, once, the USBD status kept);
 *   the cycle (HcdEnumCycle with the device's place and group, the
 *   absence inside the call, no upcall); a reset inside a reset refused;
 * - the USBD status after each call (section 3.6), a reset's outermost
 *   over its Restore's nested calls;
 * - the presentation's configuration (section 3.1) with and without
 *   RDCU_CAP_SELECTS_CONFIG and for a hub;
 * - rdc-usb-dos's case through a copy of rdc-usb-function-drivers' adapter's
 *   calls (its record 0037, gap P): a port reset whose Begin closes the
 *   pipes, whose Restore selects the alternates, sends its class requests
 *   under the withdraw policy and opens the pipes again; the same with a
 *   cancel in the middle; a cycle, and a control request after it refused.
 *
 * The configuration's functions of xhci_cfgctl.c that the members call
 * are this file's fakes, each a model of the records it leaves (published
 * at their DCIs, freed to a graveyard checked for writes), its outcome
 * word (XHCI_CFG_OUT_*) and its USBD status scripted per case; the
 * functions' own answers are test_xhci_cfgctl.c's. The descriptor's walk
 * and the endpoint rules are the core's own (xhci_pipe.c, linked). The
 * file under test is included by XADAPT_DEV_SRC when it is defined, so
 * that an altered copy can be built against the same cases.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__WATCOMC__)
#pragma disable_message(202)
#endif
#include "fakehost.h"
#ifdef XADAPT_DEV_SRC
#include XADAPT_DEV_SRC
#else
#include "../../src/xhci/xhci_adapt_dev.c"
#endif

/* The address of a device's information (0.51): test_xadapt_dev.c's. */
ULONG XhciSlotContextOffset(const XHCI_HC_LAYOUT *layout, ULONG slotId,
                            ULONG *offset)
{
    (void)layout;
    (void)slotId;
    *offset = 0;
    return XHCI_LAYOUT_OK + 1;
}

volatile ULONG *XhciCommonAt(PXHCI_EXTENSION ext, ULONG offset)
{
    (void)ext;
    (void)offset;
    return NULL;
}

static RDCU_CORE TestCore;
const RDCU_CORE *const RdcuCoreList[] = { &TestCore, RDCU_NULL };

static int Fails;
static int Checks;
static const char *Case = "";

#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

static RDCU_HOST HostA;
static XHCI_ADAPT_CTL Obj;
static PXHCI_CORE Core;
static UCHAR Scratch[HCD_SCRATCH_BYTES];
static HCD_PIPE_HOST Ep0Host;
static PHCD_USB_DEVICE Dev;

/* ---- The records ----------------------------------------------------- */

/* A pipe record with its host part after it, as the core lays it out; a
 * freed one goes to the graveyard, filled with 0xEE, and must stay so. */
#define GRAVE_MAX 256
static PHCD_PIPE Grave[GRAVE_MAX];
static int Graves;
static int RecLive;
#define REC_BYTES (sizeof(HCD_PIPE) + sizeof(HCD_PIPE_HOST))

static PHCD_PIPE recNew(ULONG dci, ULONG address, ULONG iface)
{
    PHCD_PIPE rec;
    PHCD_PIPE_HOST ph;

    rec = (PHCD_PIPE)calloc(1, REC_BYTES);
    ph = (PHCD_PIPE_HOST)(rec + 1);
    rec->Host = ph;
    rec->Device = Dev;
    rec->Dci = dci;
    rec->EndpointAddress = address;
    rec->Interface = iface;
    ph->Head.Ctl = (RDCU_CTL *)(PVOID)&Obj;
    ph->Pipe = rec;
    InitializeListHead(&ph->Outstanding);
    RecLive++;
    return rec;
}

static void recFree(PHCD_PIPE rec)
{
    memset(rec, 0xEE, REC_BYTES);
    if (Graves < GRAVE_MAX)
        Grave[Graves++] = rec;
    RecLive--;
}

static int graveIntact(void)
{
    int i;
    ULONG b;

    for (i = 0; i < Graves; i++) {
        for (b = 0; b < REC_BYTES; b++) {
            if (((UCHAR *)Grave[i])[b] != 0xEE)
                return 0;
        }
    }
    return 1;
}

static void graveEmpty(void)
{
    int i;

    for (i = 0; i < Graves; i++)
        free(Grave[i]);
    Graves = 0;
}

/* ---- The configuration descriptor ------------------------------------ */

/*
 * Configuration 1: interface 0 at alternate 0 with a bulk IN 0x81 and a
 * bulk OUT 0x02; interface 1 at alternate 0 with none, at 1 with an
 * isochronous IN 0x83, at 255 with an interrupt IN 0x84; interface 2 at
 * alternate 0 with an interrupt IN 0x85.
 */
static UCHAR Cfg[128];
static ULONG CfgLen;
static ULONG OffEp81, OffEp02, OffEp83, OffEp84, OffEp85, OffIf0;

static void cfgIface(UCHAR number, UCHAR alt, UCHAR endpoints)
{
    UCHAR *d = Cfg + CfgLen;

    d[0] = 9; d[1] = 4; d[2] = number; d[3] = alt; d[4] = endpoints;
    d[5] = 0xFF; d[6] = 0; d[7] = 0; d[8] = 0;
    CfgLen += 9;
}

static ULONG cfgEp(UCHAR address, UCHAR type, USHORT mps, UCHAR interval)
{
    UCHAR *d = Cfg + CfgLen;
    ULONG at = CfgLen;

    d[0] = 7; d[1] = 5; d[2] = address; d[3] = type;
    d[4] = (UCHAR)(mps & 0xFF); d[5] = (UCHAR)(mps >> 8); d[6] = interval;
    CfgLen += 7;
    return at;
}

static void cfgBuild(void)
{
    memset(Cfg, 0, sizeof(Cfg));
    Cfg[0] = 9; Cfg[1] = 2; Cfg[4] = 3; Cfg[5] = 1; Cfg[7] = 0x80;
    CfgLen = 9;
    OffIf0 = CfgLen;
    cfgIface(0, 0, 2);
    OffEp81 = cfgEp(0x81, 2, 512, 0);
    OffEp02 = cfgEp(0x02, 2, 512, 0);
    cfgIface(1, 0, 0);
    cfgIface(1, 1, 1);
    OffEp83 = cfgEp(0x83, 1, 1024, 1);
    cfgIface(1, 255, 1);
    OffEp84 = cfgEp(0x84, 3, 64, 4);
    cfgIface(2, 0, 1);
    OffEp85 = cfgEp(0x85, 3, 64, 4);
    Cfg[2] = (UCHAR)(CfgLen & 0xFF);
    Cfg[3] = (UCHAR)(CfgLen >> 8);
}

/* ---- The core's configuration, faked --------------------------------- */

/* hcdCfgSelectOnce: the carrier as given, and the outcome scripted. */
#define ONCE_MODEL          0   /* select as the core does           */
#define ONCE_DECONFIG_FAILS 1   /* nothing dismantled: UNSETTLED     */
#define ONCE_FAILS_AFTER    2   /* dismantled, then fails: Outcome   */
static int OnceMode;
static LONG OnceUsbd;
static ULONG OnceOutcome;
static int OnceCalls;
static const UCHAR *OnceConfig;
static UCHAR OnceBytes[128];
static ULONG OnceCount;
static ULONG OnceNumber[16], OnceAlt[16], OnceCapacity[16];
static int OnceOpenAtCall;      /* pipes still marked open at the call */

/* hcdCfgSelectInterface */
#define IF_MODEL            0   /* the switch as the core makes it   */
#define IF_REFUSED          1   /* refused before a change           */
#define IF_DETACH_FAILS     2   /* records paused, UNSETTLED         */
#define IF_ROLLBACK         3   /* the old records back, ROLLEDBACK  */
#define IF_NO_ROLLBACK      4   /* the records gone, UNSETTLED       */
#define IF_UNSETTLED_KEPT   5   /* UNSETTLED, the records as they stand:
                             * an outcome the adapter cannot see into */
static int IfMode;
static LONG IfUsbd;
static int IfCalls;
static ULONG IfNumber, IfAlt, IfCapacity, IfCount, IfFunction, IfMask;
static const UCHAR *IfRecord;
static ULONG IfRecordLength;

static int AnswerCalls;
static int AnswerGone;          /* hcdCfgSelectAnswer: DEVICE_GONE */
static int ResetCalls;
static PHCD_PIPE ResetPipe;
static ULONG ResetParts;
static LONG ResetUsbd;
static int PortCalls;
static LONG PortUsbd;
static ULONG PortGate;
static int PortOpenAtCall;
static int StreamsCloses;
static PHCD_PIPE StreamsPipe;
static ULONG StreamsAnswer;
static int StreamsOpens;
static ULONG StreamsCloseFenced;    /* the fence as the close began */
static ULONG StreamsOpenAnswer;
static ULONG StreamsCan;            /* hcdCfgStreamsCount's answer */
static ULONG StreamsAsked, StreamsDecl;
static HCD_STREAMS StreamsBlock;
static int StreamsMade;
static int CfgCycles, EnumCycles;
static ULONG EnumPort, EnumSerial;
static int Pauses;
static int SourceCalls;
static RDCU_U32 SourceFunction, SourceMask;
static UCHAR SourceRecord[4] = { 1, 2, 3, 4 };
static int DrainCalls;
static RDCU_PIPE *DrainPipe;
static RDCU_STATUS DrainAnswer;
static int OutcomeCalls, SoftCalls;
static UCHAR SoftType, SoftRequest;
static ULONG SoftOutcome;
static int Seq;
static int SeqPort, SeqOnce;

static int openCount(void)
{
    ULONG dci;
    int n = 0;

    for (dci = 2; dci < 32; dci++) {
        if (Dev->Pipes[dci] != NULL && Dev->Pipes[dci]->Host->Opened)
            n++;
    }
    return n;
}

/* Every record of the device (or of one interface) freed. */
static void dismantle(ULONG iface)
{
    ULONG dci;

    for (dci = 2; dci < 32; dci++) {
        if (Dev->Pipes[dci] != NULL &&
            (iface >= 32 || Dev->Pipes[dci]->Interface == iface)) {
            recFree(Dev->Pipes[dci]);
            Dev->Pipes[dci] = NULL;
        }
    }
}

/* The records of an interface's alternate made at their DCIs; 0 when an
 * endpoint's DCI is taken. */
static ULONG makeRecords(const UCHAR *cd, ULONG total, ULONG number,
                         ULONG alt, PXHCI_CFG_ENTRY en, PXHCI_CFG_PIPE pipes,
                         PHCD_PIPE *add)
{
    XHCI_PIPE_IFACE iface;
    ULONG e;
    ULONG addr;
    ULONG dci;

    if (XhciPipeFindInterface(cd, total, number, alt, &iface) !=
        XHCI_PIPE_OK)
        return 0;
    for (e = 0; e < iface.EndpointCount; e++) {
        addr = cd[iface.EndpointOffset[e] + 2];
        dci = XhciPipeDci(addr);
        if (add[dci] != NULL)
            return 0;
        add[dci] = recNew(dci, addr, number);
        if (en != NULL) {
            pipes[en->PipeFirst + e].Handle = add[dci];
            pipes[en->PipeFirst + e].Address = addr;
            en->PipesAnswered = e + 1;
        }
    }
    return 1;
}

LONG hcdCfgSelectOnce(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                      PXHCI_CFG_SELECT sel)
{
    PHCD_PIPE add[32];
    ULONG total;
    ULONG i;
    ULONG dci;

    OnceCalls++;
    SeqOnce = ++Seq;
    CHECK(hc == Core && dev == Dev, "the select's core and device");
    OnceConfig = sel->Config;
    OnceCount = sel->Count;
    OnceOpenAtCall = openCount();
    total = 0;
    if (sel->Config != NULL) {
        total = (ULONG)sel->Config[2] | ((ULONG)sel->Config[3] << 8);
        memcpy(OnceBytes, sel->Config, total < sizeof(OnceBytes) ? total : sizeof(OnceBytes));
    }
    for (i = 0; i < sel->Count && i < 16; i++) {
        OnceNumber[i] = sel->Entries[i].Number;
        OnceAlt[i] = sel->Entries[i].Alternate;
        OnceCapacity[i] = sel->Entries[i].Capacity;
    }
    sel->Outcome = XHCI_CFG_OUT_REFUSED;
    if (OnceMode == ONCE_DECONFIG_FAILS) {
        sel->Outcome = XHCI_CFG_OUT_UNSETTLED;
        for (dci = 2; dci < 32; dci++) {
            if (dev->Pipes[dci] != NULL)
                dev->Pipes[dci]->Paused = 1;
        }
        return HCD_USBD_INTERNAL_HC_ERROR;
    }
    /* The deconfigure: every record gone, the copy freed. */
    dismantle(32);
    dev->ConfigValue = 0;
    memset(dev->Alternate, 0, sizeof(dev->Alternate));
    free(dev->Selected);
    dev->Selected = NULL;
    dev->SelectedLength = 0;
    if (OnceMode == ONCE_FAILS_AFTER) {
        sel->Outcome = OnceOutcome;
        return OnceUsbd;
    }
    if (sel->Config == NULL) {
        sel->Outcome = XHCI_CFG_OUT_DONE;
        return XHCI_USBD_STATUS_SUCCESS;
    }
    for (dci = 0; dci < 32; dci++)
        add[dci] = NULL;
    for (i = 0; i < sel->Count; i++) {
        if (sel->Entries[i].Number >= 32 ||
            !makeRecords(sel->Config, total, sel->Entries[i].Number,
                         sel->Entries[i].Alternate, &sel->Entries[i],
                         sel->Pipes, add)) {
            for (dci = 2; dci < 32; dci++) {
                if (add[dci] != NULL)
                    recFree(add[dci]);
            }
            sel->Outcome = XHCI_CFG_OUT_CLEARED;
            return HCD_USBD_INVALID_PARAMETER;
        }
        dev->Alternate[sel->Entries[i].Number] =
            (UCHAR)sel->Entries[i].Alternate;
    }
    for (dci = 2; dci < 32; dci++)
        dev->Pipes[dci] = add[dci];
    dev->Selected = (PUCHAR)malloc(total);
    memcpy(dev->Selected, sel->Config, total);
    dev->SelectedLength = total;
    dev->ConfigValue = sel->Config[5];
    sel->Outcome = XHCI_CFG_OUT_DONE;
    return XHCI_USBD_STATUS_SUCCESS;
}

LONG hcdCfgSelectInterface(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                           PXHCI_CFG_SELECT sel)
{
    PHCD_PIPE add[32];
    XHCI_PIPE_IFACE iface;
    ULONG dci;

    IfCalls++;
    CHECK(hc == Core && dev == Dev, "the select's core and device");
    IfNumber = sel->Entries[0].Number;
    IfAlt = sel->Entries[0].Alternate;
    IfCapacity = sel->Entries[0].Capacity;
    IfCount = sel->Count;
    IfFunction = sel->Function;
    IfMask = sel->InterfaceMask;
    IfRecord = sel->RecBytes;
    IfRecordLength = sel->RecLength;
    if (IfMode == IF_REFUSED ||
        (sel->Function && (sel->InterfaceMask & (1UL << IfNumber)) == 0) ||
        XhciPipeFindInterface(dev->Selected, dev->SelectedLength, IfNumber,
                              IfAlt, &iface) != XHCI_PIPE_OK) {
        sel->Outcome = XHCI_CFG_OUT_REFUSED;
        return HCD_USBD_INVALID_PARAMETER;
    }
    if (IfMode == IF_DETACH_FAILS) {
        for (dci = 2; dci < 32; dci++) {
            if (dev->Pipes[dci] != NULL && dev->Pipes[dci]->Interface == IfNumber)
                dev->Pipes[dci]->Paused = 1;
        }
        sel->Outcome = XHCI_CFG_OUT_UNSETTLED;
        return HCD_USBD_INTERNAL_HC_ERROR;
    }
    if (IfMode == IF_ROLLBACK) {
        sel->Outcome = XHCI_CFG_OUT_ROLLEDBACK;
        return IfUsbd;
    }
    if (IfMode == IF_UNSETTLED_KEPT) {
        sel->Outcome = XHCI_CFG_OUT_UNSETTLED;
        return IfUsbd;
    }
    dismantle(IfNumber);
    dev->Alternate[IfNumber] = 0;
    if (IfMode == IF_NO_ROLLBACK) {
        sel->Outcome = XHCI_CFG_OUT_UNSETTLED;
        return IfUsbd;
    }
    for (dci = 0; dci < 32; dci++)
        add[dci] = NULL;
    (void)makeRecords(dev->Selected, dev->SelectedLength, IfNumber, IfAlt,
                      &sel->Entries[0], sel->Pipes, add);
    for (dci = 2; dci < 32; dci++) {
        if (add[dci] != NULL)
            dev->Pipes[dci] = add[dci];
    }
    dev->Alternate[IfNumber] = (UCHAR)IfAlt;
    sel->Outcome = XHCI_CFG_OUT_DONE;
    return XHCI_USBD_STATUS_SUCCESS;
}

LONG hcdCfgSelectAnswer(PXHCI_CORE hc, PHCD_USB_DEVICE dev, LONG usbd)
{
    (void)hc; (void)dev;
    AnswerCalls++;
    if (usbd != XHCI_USBD_STATUS_SUCCESS && AnswerGone)
        return HCD_USBD_DEVICE_GONE;
    return usbd;
}

LONG hcdCfgReset(PXHCI_CORE hc, PHCD_USB_DEVICE dev, PHCD_PIPE pipe,
                 ULONG parts)
{
    CHECK(hc == Core && dev == Dev, "the reset's core and device");
    ResetCalls++;
    ResetPipe = pipe;
    ResetParts = parts;
    return ResetUsbd;
}

LONG hcdCfgResetPort(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    CHECK(hc == Core && dev == Dev, "the port reset's core and device");
    PortCalls++;
    SeqPort = ++Seq;
    PortGate = dev->Host->Gate;
    PortOpenAtCall = openCount();
    if (PortUsbd != XHCI_USBD_STATUS_SUCCESS) {
        /* As hcdCfgRestore's failure leaves them: paused, its own cycle
         * asked (counted apart from the adapter's). */
        return PortUsbd;
    }
    return XHCI_USBD_STATUS_SUCCESS;
}

ULONG hcdCfgStreamsClose(PXHCI_CORE hc, PHCD_USB_DEVICE dev, PHCD_PIPE pipe)
{
    (void)hc; (void)dev;
    StreamsCloses++;
    StreamsCloseFenced = pipe->Host->Fenced;
    StreamsPipe = pipe;
    if (StreamsAnswer != RDCU_STREAMS_SUCCESS)
        return StreamsAnswer;   /* the streams left attached */
    pipe->Streams = NULL;
    return RDCU_STREAMS_SUCCESS;
}

ULONG hcdCfgStreamsCount(PXHCI_CORE hc, PHCD_USB_DEVICE dev, PHCD_PIPE pipe,
                         ULONG speedClass)
{
    (void)hc; (void)dev; (void)pipe; (void)speedClass;
    return StreamsCan;
}

/* As the core's: a block of child records on the endpoint, exact. */
ULONG hcdCfgStreamsOpen(PXHCI_CORE hc, PHCD_USB_DEVICE dev, PHCD_PIPE pipe,
                        ULONG speedClass, PRDCU_STREAMS_REQUEST rq, ULONG exact)
{
    PHCD_PIPE rec;
    ULONG id;

    (void)speedClass;
    CHECK(hc == Core && dev == Dev && exact == 1UL, "an exact open of the device");
    CHECK(hc->StreamsOpenAlone == 1UL && hc->IsolationApplies == 0,
          "the open's commands fail the device alone, no route leave");
    CHECK(pipe->Host->Fenced == 1UL, "the pipe fenced during the open");
    StreamsOpens++;
    StreamsAsked = rq->StreamsRequested;
    StreamsDecl = rq->Flags;
    if (StreamsOpenAnswer != RDCU_STREAMS_SUCCESS)
        return StreamsOpenAnswer;
    memset(&StreamsBlock, 0, sizeof(StreamsBlock));
    StreamsBlock.Count = rq->StreamsRequested;
    StreamsBlock.Live = 1;
    for (id = 1; id <= StreamsBlock.Count; id++) {
        rec = recNew(pipe->Dci, pipe->EndpointAddress, pipe->Interface);
        rec->StreamId = id;
        rec->Parent = pipe;
        StreamsBlock.Pipe[id] = rec;
    }
    StreamsMade = (int)StreamsBlock.Count;
    pipe->Streams = &StreamsBlock;
    pipe->StreamContract = (hc->StreamSetDeqUntrusted &&
                            (rq->Flags & RDCU_STREAMS_F_CLIENT_RECOVERS) != 0) ? 1UL : 0UL;
    rq->StreamsGranted = StreamsBlock.Count;
    return RDCU_STREAMS_SUCCESS;
}

RDCU_PIPE *RdcuXhciPipeHandle(struct _HCD_PIPE *pipe)
{
    return pipe == NULL ? (RDCU_PIPE *)RDCU_NULL
                        : (RDCU_PIPE *)(PVOID)pipe->Host;
}

VOID HcdCfgCycle(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    CHECK(hc == Core && dev == Dev, "the cycle's core and device");
    CfgCycles++;
}

VOID HcdEnumCycle(PXHCI_CORE hc, ULONG port, ULONG serial)
{
    CHECK(hc == Core, "the cycle's core");
    EnumCycles++;
    EnumPort = port;
    EnumSerial = serial;
}

VOID HcdIoPipePause(PXHCI_CORE hc, PHCD_PIPE pipe)
{
    (void)hc;
    Pauses++;
    pipe->Paused++;
}

void HcdCfgSelectSource(struct _HCD_CONTROLLER *hc,
                        struct _HCD_USB_DEVICE *dev, RDCU_U32 *function,
                        RDCU_U32 *mask, const RDCU_U8 **record,
                        RDCU_U32 *recordLength)
{
    CHECK(hc == (struct _HCD_CONTROLLER *)(PVOID)&HostA && dev == Dev,
          "the source asked with the host's handle");
    SourceCalls++;
    *function = SourceFunction;
    *mask = SourceMask;
    *record = SourceFunction ? SourceRecord : (const RDCU_U8 *)RDCU_NULL;
    *recordLength = SourceFunction ? 4 : 0;
}

RDCU_STATUS XhciAdaptPipeDrain(RDCU_PIPE *pipe)
{
    DrainCalls++;
    DrainPipe = pipe;
    return DrainAnswer;
}

ULONG HcdThreadControlOutcome(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                              UCHAR requestType, UCHAR request,
                              USHORT value, USHORT index, ULONG length,
                              PULONG bytes)
{
    (void)hc; (void)dev; (void)requestType; (void)request; (void)value;
    (void)index; (void)length;
    OutcomeCalls++;
    *bytes = 0;
    return HCD_CTL_DONE;
}

ULONG HcdThreadControlSoft(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                           UCHAR requestType, UCHAR request, USHORT value,
                           USHORT index, ULONG length, PULONG bytes)
{
    (void)hc; (void)dev; (void)value; (void)index; (void)length;
    SoftCalls++;
    SoftType = requestType;
    SoftRequest = request;
    *bytes = 0;
    return SoftOutcome;
}

/* The controller lock, under which the gate and the absence's word are
 * written: never held across a call of the core or an upcall. */
static int LockDepth, LockFaults, LockTakes;

VOID XhciControllerLockAcquire(PXHCI_EXTENSION ext, XHCI_LOCK_WORD *oldIrql)
{
    (void)ext;
    *oldIrql = 0;
    LockTakes++;
    if (LockDepth++ != 0)
        LockFaults++;
}

VOID XhciControllerLockRelease(PXHCI_EXTENSION ext, XHCI_LOCK_WORD oldIrql)
{
    (void)ext;
    (void)oldIrql;
    if (LockDepth-- != 1)
        LockFaults++;
}

ULONG HcdDeviceSpeedClass(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    (void)hc; (void)dev;
    return XHCI_SPEED_HIGH;
}

/* ---- The objects ------------------------------------------------------ */

static RDCU_DEV *handle(void)
{
    return (RDCU_DEV *)(PVOID)Dev->Host;
}

static const RDCU_U8 *ep(ULONG offset)
{
    RDCU_DEV_INFO info;

    if (RdcuDevInfo(handle(), &info) != RDCU_OK || info.Config == RDCU_NULL)
        return (const RDCU_U8 *)RDCU_NULL;
    return info.Config + offset;
}

static RDCU_U32 usbd(void)
{
    return RdcuXhciDevUsbd(handle());
}

static void caseStart(const char *name)
{
    Case = name;
    FhReset();
    FhHostInit(&HostA);
    FhSetContext(FH_CTX_WORK);
    memset(&Obj, 0, sizeof(Obj));
    memset(Core, 0, sizeof(*Core));
    memset(Scratch, 0, sizeof(Scratch));
    Obj.Head.Core = &TestCore;
    Obj.Host = &HostA;
    Obj.Core = Core;
    Obj.Started = 1;
    Core->Host = (PVOID)&HostA;
    Core->CtlAdmitted = 1;
    Core->ScratchVa = Scratch;
    Dev = (PHCD_USB_DEVICE)calloc(1, sizeof(HCD_USB_DEVICE) +
                                         sizeof(HCD_DEVICE_HOST));
    Dev->Host = (struct _HCD_DEVICE_HOST *)(Dev + 1);
    Dev->Controller = (struct _HCD_CONTROLLER *)(PVOID)&HostA;
    Dev->Host->Head.Ctl = (RDCU_CTL *)(PVOID)&Obj;
    Dev->Host->Dev = Dev;
    Dev->Ep0Pipe.Host = &Ep0Host;
    Dev->Ep0Pipe.Device = Dev;
    Dev->Ep0Pipe.Dci = 1;
    Ep0Host.Pipe = &Dev->Ep0Pipe;
    Ep0Host.Head.Ctl = (RDCU_CTL *)(PVOID)&Obj;
    Dev->Location = 3;
    Dev->Port = 3;
    Core->Ports[2].Device = Dev;
    Dev->Presented = 1;
    Dev->PdoGroup = 0x77;
    cfgBuild();
    Dev->Config = (PUCHAR)malloc(CfgLen);
    memcpy(Dev->Config, Cfg, CfgLen);
    Dev->ConfigLength = CfgLen;
    XhciAdaptDevPresenting(Dev);
    OnceMode = ONCE_MODEL; OnceUsbd = 0; OnceOutcome = 0; OnceCalls = 0;
    OnceConfig = NULL; OnceCount = 0; OnceOpenAtCall = 0;
    IfMode = IF_MODEL; IfUsbd = 0; IfCalls = 0;
    AnswerCalls = 0; AnswerGone = 0;
    ResetCalls = 0; ResetPipe = NULL; ResetParts = 0;
    ResetUsbd = XHCI_USBD_STATUS_SUCCESS;
    PortCalls = 0; PortUsbd = XHCI_USBD_STATUS_SUCCESS; PortGate = 0;
    StreamsCloses = 0; StreamsPipe = NULL;
    StreamsAnswer = RDCU_STREAMS_SUCCESS;
    StreamsOpens = 0; StreamsOpenAnswer = RDCU_STREAMS_SUCCESS;
    StreamsCan = 4; StreamsAsked = StreamsDecl = 0; StreamsMade = 0;
    LockDepth = LockFaults = LockTakes = 0;
    CfgCycles = EnumCycles = 0; EnumPort = EnumSerial = 0;
    Pauses = 0; SourceCalls = 0; SourceFunction = 0; SourceMask = 0;
    DrainCalls = 0; DrainPipe = NULL; DrainAnswer = RDCU_OK;
    OutcomeCalls = SoftCalls = 0; SoftOutcome = HCD_CTL_DONE;
    Seq = SeqPort = SeqOnce = 0;
    RecLive = 0;
    HostA.DevHook = NULL;
}

static void caseEnd(void)
{
    int i;
    int svc;
    int why;
    ULONG dci;

    for (i = 0; FhViolationAt(i, &svc, &why); i++) {
        printf("FAIL %s: violation %s (%s)\n", Case, FhServiceName(svc),
               FhWhyName(why));
        Fails++;
    }
    for (dci = 1; dci <= (ULONG)StreamsMade; dci++) {
        recFree(StreamsBlock.Pipe[dci]);
    }
    CHECK(graveIntact(), "nothing written into a freed record");
    CHECK(LockDepth == 0 && LockFaults == 0, "the controller lock balanced");
    CHECK(Dev->Host->Calls == 0, "no call left counted");
    for (dci = 2; dci < 32; dci++) {
        if (Dev->Pipes[dci] != NULL)
            recFree(Dev->Pipes[dci]);
    }
    graveEmpty();
    free(Dev->Selected);
    free(Dev->Config);
    free(Dev);
    Dev = NULL;
}

/* The device configured with every interface at 0 (select RDCU_NULL). */
static RDCU_STATUS selectAll(void)
{
    return RdcuDevSelectConfig(handle(), Cfg, CfgLen, RDCU_NULL, 0);
}

static RDCU_STATUS openAt(ULONG offset, RDCU_PIPE **pipe)
{
    return RdcuPipeOpen(handle(), ep(offset), pipe);
}

static RDCU_PIPE *handleAt(ULONG dci)
{
    return (RDCU_PIPE *)(PVOID)Dev->Pipes[dci]->Host;
}

/* ---- The selection ---------------------------------------------------- */

static void testSelect(void)
{
    static const UCHAR subset[] = { 0, 0 };
    static const UCHAR at255[] = { 1, 255 };
    static const UCHAR twice[] = { 1, 1, 1, 0 };
    static const UCHAR apart[] = { 1, 1, 1, 255 };
    static const UCHAR again[] = { 2, 0, 2, 0 };
    static const UCHAR order[] = { 2, 0, 0, 0, 1, 1 };
    RDCU_DEV_INFO info;
    RDCU_PIPE *p;
    RDCU_PIPE *q;
    const RDCU_U8 *own;

    caseStart("select: every interface at alternate 0");
    CHECK(selectAll() == RDCU_OK, "selected");
    CHECK(OnceCalls == 1 && OnceCount == 3, "one carrier, three entries");
    CHECK(OnceNumber[0] == 0 && OnceNumber[1] == 1 && OnceNumber[2] == 2 &&
              OnceAlt[0] == 0 && OnceAlt[1] == 0 && OnceAlt[2] == 0,
          "each interface at 0, in the descriptor's order");
    CHECK(OnceCapacity[0] == 2 && OnceCapacity[1] == 0 && OnceCapacity[2] == 1,
          "each entry's room its endpoints");
    CHECK(OnceConfig != Cfg && memcmp(OnceBytes, Cfg, CfgLen) == 0,
          "the core given a copy of the descriptor");
    CHECK(usbd() == (RDCU_U32)XHCI_USBD_STATUS_SUCCESS, "USBD success");
    CHECK(RdcuDevInfo(handle(), &info) == RDCU_OK &&
              info.Config == Dev->Selected && info.ConfigLength == CfgLen,
          "RdcuDevInfo's Config the core's copy");
    CHECK(openAt(OffEp81, &p) == RDCU_OK && p == handleAt(3), "0x81 opened");
    CHECK(Dev->Pipes[3]->Host->Opened == 1, "its mark");
    CHECK(openAt(OffEp02, &q) == RDCU_OK && q == handleAt(4), "0x02 opened");
    CHECK(openAt(OffEp85, &q) == RDCU_OK && q == handleAt(11), "0x85 opened");
    CHECK(OnceCalls == 1 && IfCalls == 0 && ResetCalls == 0,
          "the opens made no call of the core");
    CHECK(openAt(OffEp83, &q) == RDCU_E_PARAM && q == RDCU_NULL,
          "an endpoint of an alternate not selected or reserved");
    CHECK(openAt(OffEp81, &q) == RDCU_E_PARAM, "a pipe already open");
    CHECK(usbd() == (RDCU_U32)HCD_USBD_INVALID_PARAMETER, "its USBD form");
    caseEnd();

    caseStart("select: a subset");
    CHECK(RdcuDevSelectConfig(handle(), Cfg, CfgLen, subset, 1) == RDCU_OK,
          "interface 0 alone");
    CHECK(Dev->Pipes[11] == NULL, "interface 2's endpoint not reserved");
    CHECK(openAt(OffEp85, &p) == RDCU_E_IO, "its open refused: no record");
    CHECK(usbd() == (RDCU_U32)HCD_USBD_INTERNAL_HC_ERROR, "USBD of the IO");
    CHECK(openAt(OffEp81, &p) == RDCU_OK, "interface 0's opened");
    caseEnd();

    caseStart("select: an interface at alternate 255");
    CHECK(RdcuDevSelectConfig(handle(), Cfg, CfgLen, at255, 1) == RDCU_OK &&
              Dev->Alternate[1] == 255, "at 255");
    CHECK(openAt(OffEp84, &p) == RDCU_OK && p == handleAt(9), "0x84 opened");
    caseEnd();

    caseStart("select: an interface named twice, ending at 0");
    CHECK(RdcuDevSelectConfig(handle(), Cfg, CfgLen, twice, 2) == RDCU_OK,
          "selected");
    CHECK(Dev->Alternate[1] == 0, "the interface at the last pair's alternate");
    CHECK(openAt(OffEp83, &p) == RDCU_OK && p == handleAt(7),
          "the first pair's endpoint reserved and opened");
    CHECK(Dev->Pipes[7]->Host->Opened, "marked");
    caseEnd();

    caseStart("select: an interface at two alternates with endpoints apart");
    CHECK(RdcuDevSelectConfig(handle(), Cfg, CfgLen, apart, 2) == RDCU_OK &&
              Dev->Alternate[1] == 255, "selected, at 255");
    CHECK(openAt(OffEp83, &p) == RDCU_OK, "alternate 1's reserved, opened");
    CHECK(openAt(OffEp84, &q) == RDCU_OK && p != q, "alternate 255's opened");
    caseEnd();

    caseStart("select: the caller's order");
    CHECK(RdcuDevSelectConfig(handle(), Cfg, CfgLen, order, 3) == RDCU_OK,
          "selected");
    CHECK(OnceNumber[0] == 2 && OnceNumber[1] == 0 && OnceNumber[2] == 1 &&
              OnceAlt[2] == 1, "the entries in the caller's order");
    caseEnd();

    caseStart("select: an endpoint two pairs name");
    CHECK(selectAll() == RDCU_OK && openAt(OffEp81, &p) == RDCU_OK, "set up");
    CHECK(RdcuDevSelectConfig(handle(), Cfg, CfgLen, again, 2) == RDCU_E_IO,
          "refused by the core after the change: RDCU_E_IO, not PARAM");
    CHECK(usbd() == (RDCU_U32)HCD_USBD_INVALID_PARAMETER && AnswerCalls == 1,
          "its USBD status finalized");
    CHECK(Dev->Host->Unsettled, "unsettled");
    CHECK(RdcuDevSelectAlt(handle(), 0, 0) == RDCU_E_IO && IfCalls == 0,
          "a select refused meanwhile, nothing sent");
    CHECK(selectAll() == RDCU_OK && !Dev->Host->Unsettled,
          "a selection settles it");
    CHECK(openAt(OffEp81, &p) == RDCU_OK, "opens again");
    caseEnd();

    caseStart("select: the device's own Config");
    CHECK(selectAll() == RDCU_OK && openAt(OffEp81, &p) == RDCU_OK, "set up");
    own = ep(0);
    CHECK(own == Dev->Selected, "its Config the core's copy");
    CHECK(RdcuDevSelectConfig(handle(), own, CfgLen, subset, 1) == RDCU_OK,
          "selected from it");
    CHECK(OnceConfig != own && memcmp(OnceBytes, Cfg, CfgLen) == 0,
          "copied before the core freed the old one");
    CHECK(OnceOpenAtCall == 0, "every pipe unmarked before the core's call");
    caseEnd();

    caseStart("select: the unconfigure");
    CHECK(selectAll() == RDCU_OK && openAt(OffEp81, &p) == RDCU_OK, "set up");
    CHECK(RdcuDevSelectConfig(handle(), RDCU_NULL, 0, RDCU_NULL, 0) == RDCU_OK,
          "unconfigured");
    CHECK(OnceConfig == NULL && OnceCount == 0, "the core given none");
    CHECK(RdcuDevInfo(handle(), &info) == RDCU_OK && info.Config == Dev->Config,
          "Config the enumeration's again");
    CHECK(openAt(OffEp81, &p) == RDCU_E_IO, "nothing to open");
    caseEnd();
}

static void testSelectRefused(void)
{
    static const UCHAR big[] = { 32, 0 };
    static const UCHAR none[] = { 2, 1 };
    RDCU_PIPE *p;
    UCHAR bad[128];

    caseStart("select refused: each parameter, nothing changed");
    CHECK(selectAll() == RDCU_OK && openAt(OffEp81, &p) == RDCU_OK, "set up");
    OnceCalls = 0;
    CHECK(RdcuDevSelectConfig(handle(), Cfg, 8, RDCU_NULL, 0) == RDCU_E_PARAM,
          "short of the fixed part");
    memcpy(bad, Cfg, CfgLen);
    bad[0] = 8;
    CHECK(RdcuDevSelectConfig(handle(), bad, CfgLen, RDCU_NULL, 0) == RDCU_E_PARAM,
          "a bLength short of 9");
    CHECK(RdcuDevSelectConfig(handle(), Cfg, CfgLen - 1, RDCU_NULL, 0) == RDCU_E_PARAM,
          "wTotalLength not length");
    CHECK(RdcuDevSelectConfig(handle(), Cfg, CfgLen, big, 1) == RDCU_E_PARAM,
          "an interface of 32");
    CHECK(RdcuDevSelectConfig(handle(), Cfg, CfgLen, none, 1) == RDCU_E_PARAM,
          "an alternate the descriptor lacks");
    CHECK(usbd() == (RDCU_U32)HCD_USBD_INVALID_PARAMETER, "USBD form");
    CHECK(OnceCalls == 0 && Dev->Pipes[3]->Host->Opened, "nothing changed");
    caseEnd();

    caseStart("select refused: the copy out of memory");
    CHECK(selectAll() == RDCU_OK && openAt(OffEp81, &p) == RDCU_OK, "set up");
    OnceCalls = 0;
    FhMemFailAt = 1;
    CHECK(selectAll() == RDCU_E_NOMEM, "RDCU_E_NOMEM");
    CHECK(usbd() == (RDCU_U32)HCD_USBD_NO_MEMORY, "USBD NO_MEMORY");
    CHECK(OnceCalls == 0 && Dev->Pipes[3]->Host->Opened, "nothing changed");
    CHECK(FhMemLive == 0, "nothing kept");
    {
        /* More pairs than a copy is counted for: refused before the pairs
         * are read (none are given here) or anything is allocated. */
        static const UCHAR one[] = { 1, 0 };

        CHECK(RdcuDevSelectConfig(handle(), Cfg, CfgLen, one, 0x10000UL) ==
                  RDCU_E_NOMEM && OnceCalls == 0 && FhMemLive == 0 &&
                  Dev->Pipes[3]->Host->Opened,
              "65536 pairs: RDCU_E_NOMEM, nothing changed");
        CHECK(RdcuDevSelectConfig(handle(), Cfg, CfgLen, one, 0xFFFFFFFFUL) ==
                  RDCU_E_NOMEM && OnceCalls == 0,
              "2^32 - 1 pairs: the same");
    }
    caseEnd();

    caseStart("select refused: the absence begun");
    CHECK(selectAll() == RDCU_OK, "set up");
    OnceCalls = 0;
    XhciAdaptDevAbsenting(Dev);
    CHECK(selectAll() == RDCU_E_GONE && OnceCalls == 0, "RDCU_E_GONE");
    CHECK(RdcuPipeOpen(handle(), Dev->Selected + OffEp81, &p) == RDCU_E_GONE,
          "an open refused too");
    caseEnd();

    caseStart("select refused: a controller that sends nothing");
    Obj.Started = 0;
    CHECK(selectAll() == RDCU_E_GONE && OnceCalls == 0, "RDCU_E_GONE");
    caseEnd();
}

static void testSelectFails(void)
{
    static const ULONG codes[3] = { 7, 8, 35 };
    RDCU_PIPE *p;
    int i;

    caseStart("select fails: the old selection's deconfigure");
    CHECK(selectAll() == RDCU_OK && openAt(OffEp81, &p) == RDCU_OK, "set up");
    OnceMode = ONCE_DECONFIG_FAILS;
    CHECK(selectAll() == RDCU_E_IO, "RDCU_E_IO");
    CHECK(usbd() == (RDCU_U32)HCD_USBD_INTERNAL_HC_ERROR, "USBD kept");
    CHECK(Dev->Host->Unsettled && openCount() == 0, "unsettled, nothing open");
    CHECK(openAt(OffEp81, &p) == RDCU_E_IO, "the old record refused");
    CHECK(RdcuDevSelectAlt(handle(), 0, 0) == RDCU_E_IO, "a select refused");
    OnceMode = ONCE_MODEL;
    CHECK(selectAll() == RDCU_OK && openAt(OffEp81, &p) == RDCU_OK,
          "a selection that succeeds settles it");
    caseEnd();

    caseStart("select fails: the cleanup after a refused SET_CONFIGURATION");
    OnceMode = ONCE_FAILS_AFTER;
    OnceOutcome = XHCI_CFG_OUT_UNSETTLED;
    OnceUsbd = HCD_USBD_INTERNAL_HC_ERROR;
    CHECK(selectAll() == RDCU_E_IO && Dev->Host->Unsettled, "unsettled");
    caseEnd();

    caseStart("select fails: cancelled, and a device gone during it");
    OnceMode = ONCE_FAILS_AFTER;
    OnceOutcome = XHCI_CFG_OUT_CLEARED;
    OnceUsbd = HCD_USBD_CANCELED;
    CHECK(selectAll() == RDCU_E_CANCELLED, "RDCU_E_CANCELLED");
    OnceUsbd = HCD_USBD_INTERNAL_HC_ERROR;
    AnswerGone = 1;
    CHECK(selectAll() == RDCU_E_GONE, "finalized as gone: RDCU_E_GONE");
    CHECK(usbd() == (RDCU_U32)HCD_USBD_DEVICE_GONE, "USBD DEVICE_GONE");
    caseEnd();

    for (i = 0; i < 3; i++) {
        caseStart("select fails: no bandwidth by the command's code");
        OnceMode = ONCE_FAILS_AFTER;
        OnceOutcome = XHCI_CFG_OUT_CLEARED;
        OnceUsbd = (LONG)XhciPipeConfigureUsbdStatus(codes[i]);
        CHECK(selectAll() == RDCU_E_NOBW, "RDCU_E_NOBW");
        CHECK(usbd() == (RDCU_U32)OnceUsbd, "its USBD status");
        caseEnd();
    }

    caseStart("select fails: a port reset settles it");
    OnceMode = ONCE_FAILS_AFTER;
    OnceOutcome = XHCI_CFG_OUT_UNSETTLED;
    OnceUsbd = HCD_USBD_INTERNAL_HC_ERROR;
    CHECK(selectAll() == RDCU_E_IO, "unsettled");
    CHECK(RdcuDevReset(handle(), RDCU_RESET_PORT) == RDCU_OK &&
              !Dev->Host->Unsettled, "a port reset that succeeds settles it");
    caseEnd();
}

/* ---- The opens and the closes ----------------------------------------- */

static void testOpenClose(void)
{
    RDCU_PIPE *p;
    RDCU_PIPE *q;
    RDCU_DEV_INFO info;
    static UCHAR streams[8];

    caseStart("open: its refusals");
    CHECK(selectAll() == RDCU_OK, "set up");
    CHECK(RdcuPipeOpen(handle(), ep(OffIf0), &p) == RDCU_E_PARAM,
          "an interface descriptor");
    CHECK(RdcuPipeOpen(handle(), ep(OffEp81 + 1), &p) == RDCU_E_PARAM,
          "inside an endpoint descriptor");
    CHECK(RdcuPipeOpen(handle(), Cfg + OffEp81, &p) == RDCU_E_PARAM,
          "outside RdcuDevInfo's Config");
    CHECK(RdcuPipeOpen(handle(), ep(0) + CfgLen, &p) == RDCU_E_PARAM,
          "past its end");
    Dev->Selected[OffEp85 + 2] = 0x80;
    CHECK(openAt(OffEp85, &p) == RDCU_E_PARAM, "endpoint 0");
    Dev->Selected[OffEp85 + 2] = 0x85;
    Dev->Pipes[11]->Paused = 1;
    CHECK(openAt(OffEp85, &p) == RDCU_E_IO, "a paused record");
    Dev->Pipes[11]->Paused = 0;
    CHECK(openAt(OffEp81, &p) == RDCU_OK, "an open, for the USBD status");
    CHECK(RdcuPipeOpen(handle(), ep(OffEp02), RDCU_NULL) == RDCU_E_PARAM &&
              usbd() == (RDCU_U32)HCD_USBD_INVALID_PARAMETER,
          "no answer's storage: its USBD form");
    CHECK(openAt(OffEp02, &p) == RDCU_OK, "an open, for the USBD status");
    CHECK(RdcuPipeOpen(handle(), RDCU_NULL, &p) == RDCU_E_PARAM &&
              usbd() == (RDCU_U32)HCD_USBD_INVALID_PARAMETER,
          "no endpoint: its USBD form");
    caseEnd();

    caseStart("open: an isochronous endpoint");
    {
        static const UCHAR iso[] = { 1, 1 };

        CHECK(RdcuDevSelectConfig(handle(), Cfg, CfgLen, iso, 1) == RDCU_OK,
              "interface 1 at 1");
        CHECK(RdcuDevInfo(handle(), &info) == RDCU_OK && info.IsoOk == RDCU_TRUE,
              "IsoOk");
        CHECK(openAt(OffEp83, &p) == RDCU_OK, "0x83 opened");
    }
    caseEnd();

    caseStart("close: the drain, the streams, the reservation kept");
    CHECK(selectAll() == RDCU_OK && openAt(OffEp81, &p) == RDCU_OK, "set up");
    Dev->Pipes[3]->Streams = (struct _HCD_STREAMS *)(PVOID)streams;
    CHECK(RdcuPipeClose(p) == RDCU_OK, "closed");
    CHECK(DrainCalls == 1 && DrainPipe == p, "drained by the cancel's work form");
    CHECK(StreamsCloses == 1 && StreamsPipe == Dev->Pipes[3], "its streams closed");
    CHECK(Dev->Pipes[3] != NULL && !Dev->Pipes[3]->Host->Opened,
          "the record stays, unmarked");
    CHECK(openAt(OffEp81, &q) == RDCU_OK && q == p, "opened again, the same handle");
    CHECK(RdcuPipeClose(RdcuDevPipe0(handle())) == RDCU_E_PARAM,
          "the default pipe refused");
    CHECK(DrainCalls == 1, "not drained");
    CHECK(RdcuPipeClose(handleAt(4)) == RDCU_OK && DrainCalls == 2,
          "a record not opened here (a part's) closed: the mark not read");
    DrainAnswer = RDCU_E_KEPT;
    CHECK(RdcuPipeClose(q) == RDCU_E_KEPT && !Dev->Pipes[3]->Host->Opened,
          "a kept transfer: RDCU_E_KEPT, closed");
    CHECK(openAt(OffEp81, &q) == RDCU_OK, "open again");
    DrainAnswer = RDCU_E_CANCELLED;
    Dev->Pipes[3]->Streams = (struct _HCD_STREAMS *)(PVOID)streams;
    StreamsCloses = 0;
    CHECK(RdcuPipeClose(q) == RDCU_E_CANCELLED && StreamsCloses == 0,
          "the cancel word ended it: RDCU_E_CANCELLED, no streams' close");
    Dev->Pipes[3]->Streams = NULL;
    caseEnd();

    caseStart("close: the streams' close fails");
    CHECK(selectAll() == RDCU_OK && openAt(OffEp81, &p) == RDCU_OK, "set up");
    Dev->Pipes[3]->Streams = (struct _HCD_STREAMS *)(PVOID)streams;
    StreamsAnswer = RDCU_STREAMS_FAILED;
    CHECK(RdcuPipeClose(p) == RDCU_E_IO, "RDCU_E_IO");
    CHECK(!Dev->Pipes[3]->Host->Opened &&
              (Dev->Host->UnsettledIf & 1UL) != 0, "closed, the interface unsettled");
    CHECK(openAt(OffEp81, &q) == RDCU_E_IO, "no open of the endpoint");
    CHECK(openAt(OffEp02, &q) == RDCU_E_IO, "nor of its interface's others");
    CHECK(openAt(OffEp85, &q) == RDCU_OK, "another interface's opens");
    StreamsAnswer = RDCU_STREAMS_SUCCESS;
    Dev->Pipes[3]->Streams = NULL;
    CHECK(RdcuDevSelectAlt(handle(), 0, 0) == RDCU_OK &&
              (Dev->Host->UnsettledIf & 1UL) == 0, "a select of it settles it");
    CHECK(openAt(OffEp81, &q) == RDCU_OK, "opens again");
    caseEnd();
}

/* ---- The alternate ---------------------------------------------------- */

static void testSelectAlt(void)
{
    RDCU_PIPE *p;
    RDCU_PIPE *old;
    PHCD_PIPE rec;

    caseStart("alternate: a success");
    CHECK(selectAll() == RDCU_OK, "set up");
    CHECK(RdcuDevSelectAlt(handle(), 1, 255) == RDCU_OK, "selected");
    CHECK(IfCalls == 1 && IfNumber == 1 && IfAlt == 255 && IfCount == 1 &&
              IfCapacity == XHCI_PIPE_MAX_ENDPOINTS, "the one-entry carrier");
    CHECK(SourceCalls == 1 && IfFunction == 0 && IfRecord == NULL,
          "the source asked once, none given");
    CHECK(AnswerCalls == 0 && usbd() == (RDCU_U32)XHCI_USBD_STATUS_SUCCESS,
          "USBD success");
    CHECK(openAt(OffEp84, &p) == RDCU_OK, "the new alternate's opened");
    caseEnd();

    caseStart("alternate: the source a function's");
    CHECK(selectAll() == RDCU_OK, "set up");
    SourceFunction = 1;
    SourceMask = 0x6;
    CHECK(RdcuDevSelectAlt(handle(), 1, 1) == RDCU_OK, "selected");
    CHECK(IfFunction == 1 && IfMask == 0x6 && IfRecord == SourceRecord &&
              IfRecordLength == 4, "the function, its mask and its record");
    CHECK(openAt(OffEp81, &p) == RDCU_OK, "set up an open of interface 0");
    CHECK(RdcuDevSelectAlt(handle(), 0, 0) == RDCU_E_PARAM,
          "an interface not the function's: the core's refusal");
    CHECK(Dev->Pipes[3]->Host->Opened, "the marks preserved");
    CHECK(usbd() == (RDCU_U32)HCD_USBD_INVALID_PARAMETER && AnswerCalls == 1,
          "its USBD status finalized");
    caseEnd();

    caseStart("alternate: the adapter's refusals, nothing changed");
    CHECK(selectAll() == RDCU_OK && openAt(OffEp81, &p) == RDCU_OK, "set up");
    CHECK(RdcuDevSelectAlt(handle(), 32, 0) == RDCU_E_NOT_SUPPLIED, "32");
    CHECK(RdcuDevSelectAlt(handle(), 0, 1) == RDCU_E_PARAM, "no such alternate");
    CHECK(RdcuDevSelectAlt(handle(), 3, 0) == RDCU_E_PARAM, "no such interface");
    CHECK(RdcuDevSelectAlt(handle(), 0, 256) == RDCU_E_PARAM, "past 255");
    CHECK(IfCalls == 0 && SourceCalls == 0 && Dev->Pipes[3]->Host->Opened,
          "nothing sent or asked, the mark kept");
    caseEnd();

    caseStart("alternate: the core's validation refuses");
    CHECK(selectAll() == RDCU_OK && openAt(OffEp81, &p) == RDCU_OK, "set up");
    IfMode = IF_REFUSED;
    CHECK(RdcuDevSelectAlt(handle(), 0, 0) == RDCU_E_PARAM, "RDCU_E_PARAM");
    CHECK(Dev->Pipes[3]->Host->Opened, "the pipe still open");
    caseEnd();

    caseStart("alternate: the detach fails");
    CHECK(selectAll() == RDCU_OK && openAt(OffEp81, &p) == RDCU_OK, "set up");
    rec = Dev->Pipes[3];
    IfMode = IF_DETACH_FAILS;
    CHECK(RdcuDevSelectAlt(handle(), 0, 0) == RDCU_E_IO, "RDCU_E_IO, not PARAM");
    CHECK(usbd() == (RDCU_U32)HCD_USBD_INTERNAL_HC_ERROR, "its USBD status");
    CHECK(Dev->Pipes[3] == rec && rec->Paused && !rec->Host->Opened,
          "the record paused and unopened");
    CHECK(openAt(OffEp81, &p) == RDCU_E_IO, "its open refused");
    CHECK(openAt(OffEp85, &p) == RDCU_OK, "another interface's opens");
    IfMode = IF_MODEL;
    CHECK(RdcuDevSelectAlt(handle(), 0, 0) == RDCU_OK, "a select of it again succeeds");
    CHECK(openAt(OffEp81, &p) == RDCU_OK, "its opens again");
    caseEnd();

    caseStart("alternate: a rollback");
    CHECK(selectAll() == RDCU_OK && openAt(OffEp81, &old) == RDCU_OK, "set up");
    IfMode = IF_ROLLBACK;
    IfUsbd = XHCI_USBD_STATUS_STALL_PID;
    CHECK(RdcuDevSelectAlt(handle(), 0, 0) == RDCU_E_IO, "the STALL: RDCU_E_IO");
    CHECK(usbd() == (RDCU_U32)XHCI_USBD_STATUS_STALL_PID, "USBD STALL kept");
    CHECK(!Dev->Pipes[3]->Host->Opened, "unopened");
    CHECK(openAt(OffEp81, &p) == RDCU_OK && p == old,
          "the old record opened again");
    IfMode = IF_MODEL;
    caseEnd();

    caseStart("alternate: unsettled, the records as they stand");
    CHECK(selectAll() == RDCU_OK && openAt(OffEp81, &old) == RDCU_OK, "set up");
    IfMode = IF_UNSETTLED_KEPT;
    IfUsbd = HCD_USBD_INTERNAL_HC_ERROR;
    CHECK(RdcuDevSelectAlt(handle(), 0, 0) == RDCU_E_IO, "RDCU_E_IO");
    CHECK(openAt(OffEp81, &p) == RDCU_E_IO,
          "a record still standing refused: the interface unsettled");
    CHECK(openAt(OffEp85, &p) == RDCU_OK, "another interface's opens");
    IfMode = IF_MODEL;
    caseEnd();

    caseStart("alternate: a failure with no rollback");
    CHECK(selectAll() == RDCU_OK && openAt(OffEp81, &old) == RDCU_OK, "set up");
    IfMode = IF_NO_ROLLBACK;
    IfUsbd = XHCI_USBD_STATUS_NO_BANDWIDTH;
    CHECK(RdcuDevSelectAlt(handle(), 0, 0) == RDCU_E_NOBW, "RDCU_E_NOBW");
    CHECK(openAt(OffEp81, &p) == RDCU_E_IO, "the open refused");
    IfMode = IF_MODEL;
    CHECK(RdcuDevSelectAlt(handle(), 0, 0) == RDCU_OK,
          "a later select of it succeeds");
    CHECK(openAt(OffEp81, &p) == RDCU_OK, "the open again");
    caseEnd();
}

/* ---- The pipe's reset ------------------------------------------------- */

static void testPipeReset(void)
{
    RDCU_PIPE *p;

    caseStart("pipe reset");
    CHECK(selectAll() == RDCU_OK && openAt(OffEp81, &p) == RDCU_OK, "set up");
    CHECK(RdcuPipeReset(p) == RDCU_OK, "reset");
    CHECK(ResetCalls == 1 && ResetPipe == Dev->Pipes[3] &&
              ResetParts == (XHCI_PIPE_RESET_HOST | XHCI_PIPE_RESET_DEVICE),
          "hcdCfgReset with both parts");
    ResetUsbd = XHCI_USBD_STATUS_STALL_PID;
    CHECK(RdcuPipeReset(p) == RDCU_E_STALL &&
              usbd() == (RDCU_U32)XHCI_USBD_STATUS_STALL_PID,
          "the device's STALL");
    ResetUsbd = HCD_USBD_INTERNAL_HC_ERROR;
    CHECK(RdcuPipeReset(p) == RDCU_E_IO, "another failure");
    CHECK(RdcuPipeReset(RdcuDevPipe0(handle())) == RDCU_E_PARAM && ResetCalls == 3,
          "the default pipe refused, nothing done");
    ResetUsbd = XHCI_USBD_STATUS_SUCCESS;
    CHECK(RdcuPipeReset(handleAt(11)) == RDCU_OK && ResetCalls == 4 &&
              ResetPipe == Dev->Pipes[11],
          "a record not opened here (a part's) reset: the mark not read");
    caseEnd();
}

/* ---- The port reset and the cycle ------------------------------------- */

/* What the hook does at each upcall. */
static int HookSteps[8];
static int HookCount;
static int HookSeqEnd, HookSeqAbsent;
static RDCU_PIPE *HookPipe[4];
static RDCU_STATUS HookAnswer[8];
static RDCU_U32 HookUsbd;
static int HookMode;
#define HOOK_GATES      1   /* each step's refusals                 */
#define HOOK_REOPEN     2   /* Restore opens 0x81 alone             */
#define HOOK_CLASS      3   /* the class adapter's calls            */
#define HOOK_CANCEL     4   /* the class adapter's, a cancel inside */
#define HOOK_STREAMS    5   /* the streams opened again in Restore  */
static RDCU_PIPE *Opened81;
static RDCU_PIPE *Opened02;

static RDCU_PIPE *HookStreams[RDCU_STREAMS_MAX];
static RDCU_U32 HookAck;

static void hook(RDCU_HOST *host, RDCU_DEV *dev, int step)
{
    RDCU_PIPE *p;
    RDCU_U8 setup[8];
    RDCU_U32 bytes;

    CHECK(host == &HostA && dev == handle(), "the upcall's host and device");
    CHECK(LockDepth == 0, "no lock held across an upcall");
    if (HookCount < 8)
        HookSteps[HookCount++] = step;
    if (step == FH_DEV_END)
        HookSeqEnd = ++Seq;
    if (step == FH_DEV_ABSENT)
        HookSeqAbsent = ++Seq;
    if (HookMode == HOOK_GATES && step == FH_DEV_BEGIN) {
        HookAnswer[0] = openAt(OffEp02, &p);
        HookAnswer[1] = RdcuDevSelectAlt(dev, 1, 1);
        HookAnswer[2] = selectAll();
        HookAnswer[3] = RdcuPipeReset(Opened81);
        HookAnswer[4] = RdcuDevReset(dev, RDCU_RESET_PORT);
        memset(setup, 0, sizeof(setup));
        setup[0] = 0x80; setup[1] = 6; setup[3] = 1; setup[6] = 18;
        HookAnswer[5] = (RDCU_STATUS)RdcuDevControl(dev, setup, 18,
                                                    RDCU_CTL_POLICY_RECOVER,
                                                    &bytes);
        HookAnswer[6] = RdcuPipeClose(Opened81);
    }
    if (HookMode == HOOK_GATES && step == FH_DEV_RESTORE) {
        HookAnswer[7] = RdcuPipeClose(Opened02);
    }
    if (HookMode == HOOK_REOPEN && step == FH_DEV_RESTORE) {
        HookAnswer[0] = RdcuDevSelectAlt(dev, 0, 0);
        HookAnswer[1] = openAt(OffEp81, &HookPipe[0]);
        HookAnswer[2] = openAt(OffEp81, &HookPipe[1]);  /* already open */
        HookUsbd = usbd();          /* a nested call writes no status */
        HookAnswer[3] = selectAll();
        HookAnswer[4] = RdcuPipeReset(HookPipe[0]);
    }
    if (HookMode == HOOK_STREAMS && step == FH_DEV_BEGIN) {
        HookAnswer[0] = RdcuPipeStreamsOpen(Opened81, 2, 0, HookStreams, &HookAck);
    }
    if (HookMode == HOOK_STREAMS && step == FH_DEV_RESTORE) {
        HookAnswer[1] = openAt(OffEp81, &HookPipe[0]);
        HookAnswer[2] = RdcuPipeStreamsClose(HookPipe[0]);
        HookAnswer[3] = RdcuPipeStreamsOpen(HookPipe[0], 3,
                                            RDCU_STREAM_CLIENT_RECOVERS,
                                            HookStreams, &HookAck);
        HookAnswer[4] = RdcuPipeStreamsOpen(HookPipe[0], 2, 0, HookStreams,
                                            &HookAck);
        HookAnswer[5] = RdcuPipeStreamsOpen(HookPipe[0], 2,
                                            RDCU_STREAM_CLIENT_RECOVERS,
                                            HookStreams, &HookAck);
    }
    if ((HookMode == HOOK_CLASS || HookMode == HOOK_CANCEL) &&
        step == FH_DEV_BEGIN) {
        /* rdc-usb-function-drivers' adapter: its pipes closed inside Begin */
        if (Opened81 != NULL)
            HookAnswer[0] = RdcuPipeClose(Opened81);
        if (Opened02 != NULL)
            HookAnswer[1] = RdcuPipeClose(Opened02);
    }
    if ((HookMode == HOOK_CLASS || HookMode == HOOK_CANCEL) &&
        step == FH_DEV_RESTORE) {
        /* its restore: the alternates, the class requests under the
         * withdraw policy, the pipes opened again */
        HookAnswer[2] = RdcuDevSelectAlt(dev, 0, 0);
        memset(setup, 0, sizeof(setup));
        setup[0] = 0x21; setup[1] = 0x0A; setup[4] = 0;
        if (HookMode == HOOK_CANCEL)
            host->Cancel = RDCU_CANCEL_STOPPING;
        HookAnswer[3] = (RDCU_STATUS)RdcuDevControl(dev, setup, 0,
                                                    RDCU_CTL_POLICY_WITHDRAW,
                                                    &bytes);
        if (HookAnswer[3] != (RDCU_STATUS)RDCU_CTL_DONE) {
            host->RestoreAnswer = RDCU_E_IO;
            return;
        }
        HookAnswer[4] = openAt(OffEp81, &HookPipe[0]);
        HookAnswer[5] = openAt(OffEp02, &HookPipe[1]);
        host->RestoreAnswer = (HookAnswer[4] == RDCU_OK && HookAnswer[5] == RDCU_OK)
                                  ? RDCU_OK : RDCU_E_IO;
    }
}

static void hookStart(int mode)
{
    memset(HookSteps, 0, sizeof(HookSteps));
    memset(HookPipe, 0, sizeof(HookPipe));
    memset(HookAnswer, 0, sizeof(HookAnswer));
    HookCount = 0;
    HookSeqEnd = HookSeqAbsent = 0;
    HookMode = mode;
    HostA.DevHook = hook;
}

static void testPortReset(void)
{
    static UCHAR streams[8];
    RDCU_PIPE *p;

    caseStart("port reset: the gate at each step");
    CHECK(selectAll() == RDCU_OK && openAt(OffEp81, &Opened81) == RDCU_OK &&
              openAt(OffEp02, &Opened02) == RDCU_OK, "set up");
    hookStart(HOOK_GATES);
    CHECK(RdcuDevReset(handle(), RDCU_RESET_PORT) == RDCU_OK, "reset");
    CHECK(HookCount == 3 && HookSteps[0] == FH_DEV_BEGIN &&
              HookSteps[1] == FH_DEV_RESTORE && HookSteps[2] == FH_DEV_END,
          "Begin, Restore, End");
    CHECK(HostA.ResetEndStatus == RDCU_OK, "End told RDCU_OK");
    CHECK(HookAnswer[0] == RDCU_E_BUSY && HookAnswer[1] == RDCU_E_BUSY &&
              HookAnswer[2] == RDCU_E_BUSY && HookAnswer[3] == RDCU_E_BUSY &&
              HookAnswer[4] == RDCU_E_BUSY,
          "in Begin: an open, the selects, a pipe reset, a reset refused");
    CHECK(HookAnswer[5] == (RDCU_STATUS)RDCU_CTL_NOT_SENT,
          "in Begin: a control transfer not sent");
    CHECK(HookAnswer[6] == RDCU_OK, "in Begin: the host's close passes");
    CHECK(HookAnswer[7] == RDCU_E_BUSY, "in Restore: a close refused");
    CHECK(PortCalls == 1 && PortGate == XHCI_ADAPT_GATE_CORE &&
              PortOpenAtCall == 0, "the core's reset inside the gate, nothing open");
    CHECK(Dev->Host->Gate == XHCI_ADAPT_GATE_OPEN && !Dev->Host->Reset,
          "the gate lifted");
    CHECK(HostA.Absents == 0 && CfgCycles == 0, "no absence, no cycle");
    CHECK(usbd() == (RDCU_U32)XHCI_USBD_STATUS_SUCCESS, "USBD success");
    caseEnd();

    caseStart("port reset: the restore reopens the kept record");
    CHECK(selectAll() == RDCU_OK && openAt(OffEp81, &Opened81) == RDCU_OK &&
              openAt(OffEp02, &Opened02) == RDCU_OK, "set up");
    Dev->Pipes[4]->Streams = (struct _HCD_STREAMS *)(PVOID)streams;
    hookStart(HOOK_REOPEN);
    CHECK(RdcuDevReset(handle(), RDCU_RESET_PORT) == RDCU_OK, "reset");
    CHECK(HookAnswer[0] == RDCU_OK && IfCalls == 0,
          "the restored alternate's select: nothing sent");
    CHECK(HookAnswer[1] == RDCU_OK && HookPipe[0] == Opened81 &&
              ((PHCD_PIPE_HOST)(PVOID)HookPipe[0])->Pipe == Dev->Pipes[3],
          "the same handle, the same record");
    CHECK(HookAnswer[2] == RDCU_E_PARAM, "an open of it again refused");
    CHECK(HookUsbd == (RDCU_U32)XHCI_USBD_STATUS_SUCCESS,
          "inside the reset, the nested refusal wrote no USBD status");
    CHECK(HookAnswer[3] == RDCU_E_BUSY && HookAnswer[4] == RDCU_E_BUSY,
          "in Restore: a selection and a pipe reset refused");
    CHECK(OnceCalls == 1 && ResetCalls == 0, "neither reached the core");
    CHECK(StreamsCloses == 1 && StreamsPipe == Dev->Pipes[4],
          "the pipe not opened again: its streams closed");
    CHECK(Dev->Pipes[4] != NULL && !Dev->Pipes[4]->Host->Opened,
          "its record a reservation");
    CHECK(usbd() == (RDCU_U32)XHCI_USBD_STATUS_SUCCESS,
          "the outermost call's USBD, not the nested refusal's");
    CHECK(openAt(OffEp02, &p) == RDCU_OK && p == Opened02, "opened after");
    caseEnd();

    caseStart("port reset: the streams' close of a pipe not opened again fails");
    CHECK(selectAll() == RDCU_OK && openAt(OffEp81, &Opened81) == RDCU_OK &&
              openAt(OffEp02, &Opened02) == RDCU_OK, "set up");
    Dev->Pipes[4]->Streams = (struct _HCD_STREAMS *)(PVOID)streams;
    StreamsAnswer = RDCU_STREAMS_FAILED;
    hookStart(HOOK_REOPEN);
    CHECK(RdcuDevReset(handle(), RDCU_RESET_PORT) == RDCU_E_IO, "RDCU_E_IO");
    CHECK(StreamsCloses == 1 && CfgCycles == 1 && HostA.ResetEndStatus == RDCU_E_IO,
          "the cycle asked, End told it");
    CHECK(openCount() == 0 && Dev->Pipes[4]->Paused, "unopened and paused");
    CHECK(HostA.Absents == 1 && HookSeqAbsent > HookSeqEnd,
          "the absence inside the call, after End");
    Dev->Pipes[4]->Streams = NULL;
    caseEnd();

    caseStart("port reset: the hardware's restore fails");
    CHECK(selectAll() == RDCU_OK && openAt(OffEp81, &Opened81) == RDCU_OK, "set up");
    hookStart(0);
    PortUsbd = HCD_USBD_INTERNAL_HC_ERROR;
    HostA.AbsentTicket = 0x55;
    CHECK(RdcuDevReset(handle(), RDCU_RESET_PORT) == RDCU_E_GONE, "RDCU_E_GONE");
    CHECK(HookCount == 3 && HookSteps[0] == FH_DEV_BEGIN &&
              HookSteps[1] == FH_DEV_END && HookSteps[2] == FH_DEV_ABSENT,
          "Begin, End, then the absence inside the call");
    CHECK(HostA.ResetRestores == 0 && HostA.ResetEndStatus == RDCU_E_GONE,
          "no Restore, End told the status");
    CHECK(HostA.Absents == 1 && Dev->Host->AbsentTold &&
              Dev->Host->AbsentTicket == 0x55 && Dev->Presented == 1,
          "told once, its ticket kept, Presented kept for the cycle");
    CHECK(CfgCycles == 0, "the core's restore asked its own cycle");
    CHECK(usbd() == (RDCU_U32)HCD_USBD_INTERNAL_HC_ERROR, "the USBD status kept");
    CHECK(RdcuPipeOpen(handle(), Dev->Selected + OffEp81, &p) == RDCU_E_GONE,
          "the device refused from then");
    CHECK(RdcuDevReset(handle(), RDCU_RESET_PORT) == RDCU_E_GONE &&
              HostA.Absents == 1, "a reset after it refused, nothing told");
    caseEnd();

    caseStart("port reset: the device not on its port");
    hookStart(0);
    PortUsbd = HCD_USBD_DEVICE_GONE;
    CHECK(RdcuDevReset(handle(), RDCU_RESET_PORT) == RDCU_E_GONE &&
              HostA.Absents == 1 && usbd() == (RDCU_U32)HCD_USBD_DEVICE_GONE,
          "RDCU_E_GONE, the absence inside, USBD DEVICE_GONE");
    caseEnd();

    caseStart("port reset: the host's Restore fails");
    CHECK(selectAll() == RDCU_OK && openAt(OffEp81, &Opened81) == RDCU_OK, "set up");
    hookStart(HOOK_REOPEN);
    HostA.RestoreAnswer = RDCU_E_IO;
    CHECK(RdcuDevReset(handle(), RDCU_RESET_PORT) == RDCU_E_IO, "the host's status");
    CHECK(HostA.ResetEndStatus == RDCU_E_IO, "End told it");
    CHECK(CfgCycles == 1, "the cycle asked");
    CHECK(openCount() == 0 && Dev->Pipes[3]->Paused && Dev->Pipes[4]->Paused &&
              Dev->Pipes[11]->Paused, "every pipe unopened and paused");
    CHECK(HostA.Absents == 1 && HookSeqAbsent > HookSeqEnd,
          "the absence inside the call, after End");
    CHECK(usbd() == (RDCU_U32)HCD_USBD_INTERNAL_HC_ERROR, "its USBD form");
    caseEnd();

    caseStart("port reset: refusals");
    CHECK(RdcuDevReset(handle(), 3) == RDCU_E_PARAM, "an unknown kind");
    XhciAdaptDevAbsenting(Dev);
    CHECK(RdcuDevReset(handle(), RDCU_RESET_PORT) == RDCU_E_GONE &&
              PortCalls == 0 && HostA.ResetBegins == 0, "the absence begun");
    caseEnd();

    caseStart("cycle");
    CHECK(selectAll() == RDCU_OK && openAt(OffEp81, &Opened81) == RDCU_OK, "set up");
    hookStart(0);
    HostA.AbsentTicket = 0x66;
    CHECK(RdcuDevReset(handle(), RDCU_RESET_CYCLE) == RDCU_OK, "admitted");
    CHECK(DrainCalls == 1 && DrainPipe == Opened81 && openCount() == 0,
          "the open pipe drained and unmarked");
    CHECK(EnumCycles == 1 && EnumPort == 3 && EnumSerial == 0x77,
          "the location cycled with its group");
    CHECK(HostA.ResetBegins == 0 && HostA.ResetEnds == 0, "none of the upcalls");
    CHECK(HostA.Absents == 1 && Dev->Host->AbsentTicket == 0x66 &&
              Dev->Presented == 1, "the absence inside the call, Presented kept");
    caseEnd();

    caseStart("cycle: the device no longer on its port");
    Core->Ports[2].Device = NULL;
    CHECK(RdcuDevReset(handle(), RDCU_RESET_CYCLE) == RDCU_E_GONE &&
              EnumCycles == 0 && HostA.Absents == 1, "RDCU_E_GONE, told absent");
    caseEnd();
}

/* ---- Streams (record 0123) -------------------------------------------- */

static void testStreams(void)
{
    RDCU_PIPE *p;
    RDCU_PIPE *q;
    RDCU_PIPE *s[RDCU_STREAMS_MAX];
    RDCU_PIPE *t[RDCU_STREAMS_MAX];
    RDCU_U32 count;
    RDCU_U32 ack;

    caseStart("streams: query and open");
    CHECK(selectAll() == RDCU_OK && openAt(OffEp81, &p) == RDCU_OK, "set up");
    count = 99; ack = 99;
    CHECK(RdcuPipeStreamsQuery(p, &count, &ack) == RDCU_OK && count == 4 && ack == 0,
          "the core's count, no restriction");
    Core->StreamSetDeqUntrusted = 1;
    CHECK(RdcuPipeStreamsQuery(p, &count, &ack) == RDCU_OK &&
              ack == RDCU_STREAM_HC_RESTRICTED, "the restriction told");
    memset(s, 0, sizeof(s));
    CHECK(RdcuPipeStreamsOpen(p, 0, 0, s, &ack) == RDCU_E_PARAM, "a count of 0");
    CHECK(RdcuPipeStreamsQuery(RDCU_NULL, &count, &ack) == RDCU_E_PARAM &&
              RdcuPipeStreamsOpen(RDCU_NULL, 2, 0, s, &ack) == RDCU_E_PARAM &&
              RdcuPipeStreamsClose(RDCU_NULL) == RDCU_E_PARAM, "no pipe");
    CHECK(RdcuPipeStreamsOpen(p, RDCU_STREAMS_MAX + 1UL, 0, s, &ack) == RDCU_E_PARAM,
          "above the limit");
    CHECK(RdcuPipeStreamsOpen(p, 2, 2, s, &ack) == RDCU_E_PARAM, "an unknown declaration");
    CHECK(RdcuPipeStreamsOpen(p, 5, 0, s, &ack) == RDCU_E_PARAM, "above the query's");
    CHECK(RdcuPipeStreamsOpen(RdcuDevPipe0(handle()), 2, 0, s, &ack) == RDCU_E_PARAM,
          "the default pipe");
    CHECK(RdcuPipeStreamsOpen(handleAt(4), 2, 0, s, &ack) == RDCU_E_PARAM,
          "a pipe not open");
    CHECK(StreamsOpens == 0 && s[0] == RDCU_NULL, "nothing sent, nothing written");
    CHECK(RdcuPipeStreamsOpen(p, 2, RDCU_STREAM_CLIENT_RECOVERS, s, &ack) == RDCU_OK,
          "two opened");
    CHECK(StreamsAsked == 2 && StreamsDecl == RDCU_STREAMS_F_CLIENT_RECOVERS,
          "the request as asked");
    CHECK(Core->StreamsOpenAlone == 0, "for the open only");
    CHECK(ack == (RDCU_STREAM_HC_RESTRICTED | RDCU_STREAM_EP_ACKNOWLEDGED),
          "acknowledged");
    CHECK(s[0] == (RDCU_PIPE *)(PVOID)StreamsBlock.Pipe[1]->Host &&
              s[1] == (RDCU_PIPE *)(PVOID)StreamsBlock.Pipe[2]->Host &&
              s[2] == RDCU_NULL, "Stream ID n at index n - 1");
    CHECK(RdcuPipeStreamsOpen(p, 2, RDCU_STREAM_CLIENT_RECOVERS, t, &ack) == RDCU_E_PARAM &&
              StreamsOpens == 1, "open already, outside a reset");
    CHECK(RdcuPipeStreamsOpen(s[0], 2, 0, t, &ack) == RDCU_E_PARAM, "of a stream");
    CHECK(RdcuPipeStreamsClose(s[0]) == RDCU_E_PARAM && StreamsCloses == 0,
          "a stream's close refused");
    CHECK(RdcuPipeClose(s[0]) == RDCU_E_PARAM && DrainCalls == 0,
          "a stream is no pipe to close");
    CHECK(RdcuPipeReset(s[1]) == RDCU_OK && ResetPipe == Dev->Pipes[3],
          "a stream's reset is the endpoint's");
    CHECK(Dev->Pipes[3]->Host->Fenced == 1UL, "fenced while open");
    CHECK(RdcuPipeStreamsClose(p) == RDCU_OK && StreamsCloses == 1 &&
              StreamsPipe == Dev->Pipes[3] && Dev->Pipes[3]->Host->Opened,
          "closed, the pipe still open");
    CHECK(Dev->Pipes[3]->Host->Fenced == 0UL, "the pipe itself again");
    CHECK(RdcuPipeStreamsClose(p) == RDCU_E_PARAM, "none open");
    caseEnd();

    caseStart("streams: the refusals of an open");
    CHECK(selectAll() == RDCU_OK && openAt(OffEp81, &p) == RDCU_OK &&
              openAt(OffEp85, &q) == RDCU_OK, "set up");
    memset(s, 0, sizeof(s));
    StreamsCan = 0;
    CHECK(RdcuPipeStreamsOpen(p, 2, 0, s, &ack) == RDCU_E_NOT_SUPPLIED &&
              StreamsOpens == 0, "none here");
    StreamsCan = 4;
    StreamsOpenAnswer = RDCU_STREAMS_NO_RESOURCES;
    CHECK(RdcuPipeStreamsOpen(p, 2, 0, s, &ack) == RDCU_E_NOMEM, "no memory");
    StreamsOpenAnswer = RDCU_STREAMS_NO_CONTROLLER;
    CHECK(RdcuPipeStreamsOpen(p, 2, 0, s, &ack) == RDCU_E_NOT_SUPPLIED, "no controller");
    CHECK((Dev->Host->UnsettledIf & 1UL) == 0, "the interface still settled");
    StreamsOpenAnswer = RDCU_STREAMS_FAILED;
    CHECK(RdcuPipeStreamsOpen(p, 2, 0, s, &ack) == RDCU_E_IO, "failed: unknown state");
    CHECK((Dev->Host->UnsettledIf & 1UL) != 0, "the interface unsettled");
    CHECK(s[0] == RDCU_NULL, "nothing written");
    caseEnd();

    caseStart("streams: the close fails");
    CHECK(selectAll() == RDCU_OK && openAt(OffEp81, &p) == RDCU_OK &&
              RdcuPipeStreamsOpen(p, 2, 0, s, &ack) == RDCU_OK, "set up");
    StreamsAnswer = RDCU_STREAMS_FAILED;
    CHECK(RdcuPipeStreamsClose(p) == RDCU_E_IO &&
              (Dev->Host->UnsettledIf & 1UL) != 0, "RDCU_E_IO, unsettled");
    CHECK(Dev->Pipes[3]->Host->Fenced == 1UL, "a failed close keeps the fence");
    StreamsAnswer = RDCU_STREAMS_SUCCESS;
    Dev->Pipes[3]->Streams = NULL;
    caseEnd();

    caseStart("streams: kept through a port reset");
    CHECK(selectAll() == RDCU_OK && openAt(OffEp81, &Opened81) == RDCU_OK, "set up");
    Core->StreamSetDeqUntrusted = 1;
    CHECK(RdcuPipeStreamsOpen(Opened81, 2, RDCU_STREAM_CLIENT_RECOVERS, s, &ack) == RDCU_OK,
          "opened");
    memset(HookStreams, 0, sizeof(HookStreams));
    hookStart(HOOK_STREAMS);
    CHECK(RdcuDevReset(handle(), RDCU_RESET_PORT) == RDCU_OK, "reset");
    CHECK(HookAnswer[0] == RDCU_E_BUSY, "in Begin: no open");
    CHECK(HookAnswer[1] == RDCU_OK && HookAnswer[2] == RDCU_E_BUSY, "in Restore: no close");
    CHECK(HookAnswer[3] == RDCU_E_PARAM, "another count refused");
    CHECK(HookAnswer[4] == RDCU_E_PARAM, "another declaration refused");
    CHECK(HookAnswer[5] == RDCU_OK && HookStreams[0] == s[0] && HookStreams[1] == s[1],
          "the same handles");
    CHECK(Dev->Pipes[3]->Host->Fenced == 1UL, "the kept streams' pipe fenced after the reset");
    CHECK(StreamsOpens == 1 && StreamsCloses == 0, "nothing sent");
    Dev->Pipes[3]->Streams = NULL;
    caseEnd();

    caseStart("streams: the declaration at a Restore, no restriction");
    CHECK(selectAll() == RDCU_OK && openAt(OffEp81, &Opened81) == RDCU_OK, "set up");
    Core->StreamSetDeqUntrusted = 0;
    CHECK(RdcuPipeStreamsOpen(Opened81, 2, RDCU_STREAM_CLIENT_RECOVERS, s, &ack) == RDCU_OK,
          "opened");
    hookStart(HOOK_STREAMS);
    CHECK(RdcuDevReset(handle(), RDCU_RESET_PORT) == RDCU_OK, "reset");
    CHECK(HookAnswer[4] == RDCU_E_PARAM, "another declaration refused");
    CHECK(HookAnswer[5] == RDCU_OK, "the same one served");
    Dev->Pipes[3]->Streams = NULL;
    caseEnd();
}

/* ---- Record 0123, "What each state answers": every cell ---------------- */

enum {
    ST_CLOSED, ST_OPEN, ST_CLOSE_FAILED, ST_UNSETTLED, ST_BEGIN, ST_RUN,
    ST_RESTORE, ST_FROZEN, ST_GONE, ST_ABSENT, ST_SUSPENDED, ST_STOPPED,
    ST_ASLEEP, ST_UNSETTLED_OPEN, ST_COUNT
};
enum { EN_QUERY, EN_OPEN, EN_CLOSE, EN_PIPE_CLOSE, EN_COUNT };

static const char *const CellState[ST_COUNT] = {
    "closed", "open", "a close failed", "interface unsettled", "reset Begin",
    "reset running", "reset Restore", "frozen", "gone", "told absent",
    "suspended", "controller gone", "controller suspended",
    "interface unsettled, streams open"
};

/* The answers of the record's table. */
static const RDCU_STATUS Cell[ST_COUNT][EN_COUNT] = {
    /* query           open            close           pipe close */
    { RDCU_OK,         RDCU_OK,        RDCU_E_PARAM,   RDCU_OK },
    { RDCU_OK,         RDCU_E_PARAM,   RDCU_OK,        RDCU_OK },
    { RDCU_OK,         RDCU_E_IO,      RDCU_OK,        RDCU_OK },
    { RDCU_OK,         RDCU_E_IO,      RDCU_E_PARAM,   RDCU_OK },
    { RDCU_E_BUSY,     RDCU_E_BUSY,    RDCU_OK,        RDCU_OK },
    { RDCU_E_PARAM,    RDCU_E_PARAM,   RDCU_E_PARAM,   RDCU_E_BUSY },
    { RDCU_OK,         RDCU_OK,        RDCU_E_BUSY,    RDCU_E_BUSY },
    { RDCU_E_GONE,     RDCU_E_GONE,    RDCU_E_GONE,    RDCU_OK },
    { RDCU_E_GONE,     RDCU_E_GONE,    RDCU_E_GONE,    RDCU_OK },
    { RDCU_E_GONE,     RDCU_E_GONE,    RDCU_E_GONE,    RDCU_OK },
    { RDCU_OK,         RDCU_E_BUSY,    RDCU_E_BUSY,    RDCU_E_BUSY },
    { RDCU_E_GONE,     RDCU_E_GONE,    RDCU_E_GONE,    RDCU_OK },
    { RDCU_E_BUSY,     RDCU_E_BUSY,    RDCU_E_BUSY,    RDCU_E_BUSY },
    { RDCU_OK,         RDCU_E_IO,      RDCU_OK,        RDCU_OK },
};

/* The states are set in the records by hand, not reached: a reset's run
   takes the pipe's open mark with it, as here; a cycle or a failed reset
   does too, and those are not walked. */

static void testStreamCells(void)
{
    static char name[96];
    RDCU_PIPE *p;
    RDCU_PIPE *s[2];
    RDCU_U32 count;
    RDCU_U32 ack;
    RDCU_STATUS got;
    int state;
    int entry;
    int closes;

    for (state = 0; state < ST_COUNT; state++) {
        for (entry = 0; entry < EN_COUNT; entry++) {
            /* a pipe with no streams has nothing a suspend or a restore
               holds back at its own close: those cells are the streams' */
            int streams = entry >= EN_CLOSE && state != ST_CLOSED &&
                          state != ST_UNSETTLED;

            sprintf(name, "streams cell: %s, entry %d", CellState[state], entry);
            caseStart(name);
            CHECK(selectAll() == RDCU_OK && openAt(OffEp81, &p) == RDCU_OK, "set up");
            if (state == ST_OPEN || state == ST_CLOSE_FAILED || streams) {
                CHECK(RdcuPipeStreamsOpen(p, 2, 0, s, &ack) == RDCU_OK, "opened");
            }
            if (state == ST_CLOSE_FAILED) {
                StreamsAnswer = RDCU_STREAMS_FAILED;
                CHECK(RdcuPipeStreamsClose(p) == RDCU_E_IO, "the close that fails");
                StreamsAnswer = RDCU_STREAMS_SUCCESS;
            }
            switch (state) {
            case ST_UNSETTLED:
            case ST_UNSETTLED_OPEN: Dev->Host->UnsettledIf |= 1UL; break;
            case ST_BEGIN: Dev->Host->Gate = XHCI_ADAPT_GATE_BEGIN; break;
            case ST_RUN:
                Dev->Host->Gate = XHCI_ADAPT_GATE_CORE;
                Dev->Pipes[3]->Host->Opened = 0;
                break;
            case ST_RESTORE: Dev->Host->Gate = XHCI_ADAPT_GATE_RESTORE; break;
            case ST_FROZEN: Dev->FailedAlone = 1; break;
            case ST_GONE: Dev->Gone = 1; break;
            case ST_ABSENT: Dev->Host->Absent = 1; break;
            case ST_SUSPENDED: Dev->Susp.State = XHCI_SUSP_ACTIVE + 1; break;
            case ST_STOPPED: Obj.Gone = 1; break;
            case ST_ASLEEP: Obj.Suspended = 1; break;
            }
            closes = StreamsCloses;
            switch (entry) {
            case EN_QUERY: got = RdcuPipeStreamsQuery(p, &count, &ack); break;
            case EN_OPEN: got = RdcuPipeStreamsOpen(p, 2, 0, s, &ack); break;
            case EN_CLOSE: got = RdcuPipeStreamsClose(p); break;
            default: got = RdcuPipeClose(p); break;
            }
            CHECK(got == Cell[state][entry], "the table's answer");
            if (got != RDCU_OK || state == ST_FROZEN || state == ST_GONE ||
                state == ST_ABSENT || state == ST_STOPPED) {
                CHECK(StreamsCloses == closes, "no close reaches the controller");
            }
            Dev->Host->Gate = XHCI_ADAPT_GATE_OPEN;
            Dev->Host->Absent = 0;
            Dev->Host->UnsettledIf = 0;
            Dev->FailedAlone = 0;
            Dev->Gone = 0;
            Dev->Susp.State = XHCI_SUSP_ACTIVE;
            Obj.Gone = 0;
            Obj.Suspended = 0;
            Dev->Pipes[3]->Streams = NULL;
            caseEnd();
        }
        /* a pipe with no streams: its close is PARAM whatever the device is */
        sprintf(name, "streams cell: %s, close with none", CellState[state]);
        caseStart(name);
        CHECK(selectAll() == RDCU_OK && openAt(OffEp81, &p) == RDCU_OK, "set up");
        Dev->FailedAlone = (state == ST_FROZEN);
        Dev->Gone = (state == ST_GONE);
        Obj.Suspended = (state == ST_ASLEEP);
        CHECK(RdcuPipeStreamsClose(p) == RDCU_E_PARAM && StreamsCloses == 0,
              "no streams to close");
        Dev->FailedAlone = 0;
        Dev->Gone = 0;
        Obj.Suspended = 0;
        caseEnd();
    }

    /* a setting rolled back keeps the pipe's record, its streams attached:
       opened again it is fenced, and only a close lets it take a transfer */
    caseStart("streams: a rolled-back alternate setting");
    CHECK(selectAll() == RDCU_OK && openAt(OffEp81, &p) == RDCU_OK &&
              RdcuPipeStreamsOpen(p, 2, 0, s, &ack) == RDCU_OK, "set up");
    IfMode = IF_ROLLBACK;
    IfUsbd = XHCI_USBD_STATUS_STALL_PID;
    CHECK(RdcuDevSelectAlt(handle(), 0, 0) == RDCU_E_IO, "rolled back");
    IfMode = IF_MODEL;
    Dev->Pipes[3]->Host->Fenced = 0;
    CHECK(openAt(OffEp81, &p) == RDCU_OK && Dev->Pipes[3]->Streams != NULL &&
              Dev->Pipes[3]->Host->Fenced == 1UL, "opened again, fenced");
    Dev->Host->UnsettledIf = 0;
    CHECK(RdcuPipeStreamsOpen(p, 2, 0, s, &ack) == RDCU_E_PARAM, "open already");
    Dev->Pipes[3]->Host->Fenced = 0;
    CHECK(RdcuPipeStreamsClose(p) == RDCU_OK && StreamsCloseFenced == 1UL &&
              Dev->Pipes[3]->Host->Fenced == 0UL, "a close fences before it begins");
    caseEnd();

    caseStart("streams: an open with a transfer of the pipe outstanding");
    CHECK(selectAll() == RDCU_OK && openAt(OffEp81, &p) == RDCU_OK, "set up");
    {
        LIST_ENTRY own;

        InsertTailList(&Dev->Pipes[3]->Host->Outstanding, &own);
        CHECK(RdcuPipeStreamsOpen(p, 2, 0, s, &ack) == RDCU_E_BUSY && StreamsOpens == 0 &&
                  Dev->Pipes[3]->Host->Fenced == 0, "busy, nothing done");
        RemoveEntryList(&own);
        Dev->Pipes[3]->Host->Gate = 1;
        CHECK(RdcuPipeStreamsOpen(p, 2, 0, s, &ack) == RDCU_E_BUSY && StreamsOpens == 0,
              "a cancel owed: busy");
        Dev->Pipes[3]->Host->Gate = 0;
    }
    caseEnd();
}

/* ---- The presentation ------------------------------------------------- */

static void testPresent(void)
{
    struct _HCD_HUB *hub;

    caseStart("presentation: the host does not select");
    CHECK(XhciAdaptDevConfigure(Dev) == RDCU_OK, "configured");
    CHECK(OnceCalls == 1 && OnceCount == 3 && OnceAlt[0] == 0 &&
              OnceAlt[1] == 0 && OnceAlt[2] == 0,
          "the enumerated configuration, every interface at 0");
    CHECK(Dev->ConfigValue == 1, "selected");
    caseEnd();

    caseStart("presentation: the host selects");
    Obj.StartCaps = RDCU_CAP_SELECTS_CONFIG;
    CHECK(XhciAdaptDevConfigure(Dev) == RDCU_OK && OnceCalls == 0,
          "nothing selected");
    caseEnd();

    caseStart("presentation: a hub");
    hub = (struct _HCD_HUB *)calloc(1, 64);
    Dev->Hub = hub;
    CHECK(XhciAdaptDevConfigure(Dev) == RDCU_OK && OnceCalls == 0,
          "a hub the core configures itself");
    Dev->Hub = NULL;
    free(hub);
    caseEnd();

    caseStart("presentation: the selection fails");
    OnceMode = ONCE_FAILS_AFTER;
    OnceOutcome = XHCI_CFG_OUT_CLEARED;
    OnceUsbd = HCD_USBD_INTERNAL_HC_ERROR;
    CHECK(XhciAdaptDevConfigure(Dev) == RDCU_E_IO, "the presentation refused");
    caseEnd();
}

/* ---- rdc-usb-dos's case: rdc-usb-function-drivers' adapter's calls ------- */

static void testClassAdapter(void)
{
    RDCU_U8 setup[8];
    RDCU_U32 bytes;

    caseStart("class adapter: a port reset and its restore");
    CHECK(selectAll() == RDCU_OK && openAt(OffEp81, &Opened81) == RDCU_OK &&
              openAt(OffEp02, &Opened02) == RDCU_OK, "set up");
    hookStart(HOOK_CLASS);
    CHECK(RdcuDevReset(handle(), RDCU_RESET_PORT) == RDCU_OK, "reset");
    CHECK(HookAnswer[0] == RDCU_OK && HookAnswer[1] == RDCU_OK && DrainCalls == 2,
          "Begin's closes drained");
    CHECK(HookAnswer[2] == RDCU_OK && IfCalls == 0, "the alternate restored, nothing sent");
    CHECK(HookAnswer[3] == (RDCU_STATUS)RDCU_CTL_DONE && SoftCalls == 1 &&
              SoftType == 0x21 && SoftRequest == 0x0A,
          "the class request under the withdraw policy reached the device");
    CHECK(HookAnswer[4] == RDCU_OK && HookAnswer[5] == RDCU_OK &&
              HookPipe[0] == Opened81 && HookPipe[1] == Opened02,
          "the pipes opened again, the same handles");
    CHECK(HostA.ResetEndStatus == RDCU_OK && HostA.Absents == 0, "End OK");
    caseEnd();

    caseStart("class adapter: a cancel in the middle");
    CHECK(selectAll() == RDCU_OK && openAt(OffEp81, &Opened81) == RDCU_OK &&
              openAt(OffEp02, &Opened02) == RDCU_OK, "set up");
    hookStart(HOOK_CANCEL);
    CHECK(RdcuDevReset(handle(), RDCU_RESET_PORT) == RDCU_E_IO, "the restore failed");
    CHECK(HookAnswer[3] == (RDCU_STATUS)RDCU_CTL_NOT_SENT && SoftCalls == 0,
          "the class request not sent once the cancel word is set");
    CHECK(HostA.ResetEndStatus == RDCU_E_IO && HostA.Absents == 1,
          "End with the status, the absence inside the call");
    caseEnd();

    caseStart("class adapter: a cycle, then a control request");
    CHECK(selectAll() == RDCU_OK, "set up");
    hookStart(0);
    CHECK(RdcuDevReset(handle(), RDCU_RESET_CYCLE) == RDCU_OK, "cycled");
    memset(setup, 0, sizeof(setup));
    setup[0] = 0x80; setup[1] = 6; setup[3] = 1; setup[6] = 18;
    CHECK(RdcuDevControl(handle(), setup, 18, RDCU_CTL_POLICY_RECOVER, &bytes) ==
              RDCU_CTL_NOT_SENT && OutcomeCalls == 0,
          "a control request after it not sent");
    caseEnd();
}

int main(void)
{
    TestCore.Version = RDCU_CONTRACT_VERSION;
    TestCore.Class = RDCU_PCI_CLASS_XHCI;
    TestCore.DevControl = XhciAdaptDevControl;
    TestCore.DevControlData = XhciAdaptDevControlData;
    TestCore.DevInfo = XhciAdaptDevInfo;
    TestCore.DevPipe0 = XhciAdaptDevPipe0;
    TestCore.PipeOpen = XhciAdaptPipeOpen;
    TestCore.PipeClose = XhciAdaptPipeClose;
    TestCore.DevSelectAlt = XhciAdaptDevSelectAlt;
    TestCore.PipeReset = XhciAdaptPipeReset;
    TestCore.DevReset = XhciAdaptDevReset;
    TestCore.DevSelectConfig = XhciAdaptDevSelectConfig;
    TestCore.StreamsQuery = XhciAdaptStreamsQuery;
    TestCore.StreamsOpen = XhciAdaptStreamsOpen;
    TestCore.StreamsClose = XhciAdaptStreamsClose;
    Core = (PXHCI_CORE)calloc(1, sizeof(XHCI_CORE));
    if (Core == NULL) {
        printf("FAIL: no memory\n");
        return 1;
    }
    testSelect();
    testSelectRefused();
    testSelectFails();
    testOpenClose();
    testSelectAlt();
    testPipeReset();
    testPortReset();
    testStreams();
    testStreamCells();
    testPresent();
    testClassAdapter();
    free(Core);
    if (Fails != 0) {
        printf("test_xadapt_pipes: %d failures of %d checks\n", Fails, Checks);
        return 1;
    }
    printf("test_xadapt_pipes: all passed, %d checks\n", Checks);
    return 0;
}
