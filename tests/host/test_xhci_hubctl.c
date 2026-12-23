/*
 * test_xhci_hubctl.c - host test of the two hub classes that design record
 * 0050's pair 3 moved into the xHCI core (src/xhci/xhci_hubctl.c and
 * xhci_sshubctl.c, from rdc-usb-windows's rdcu_hcd_hub.c and
 * rdcu_hcd_sshub.c), which it includes, as they are after the move: the
 * controller the core's (PXHCI_CORE), the sleeps the
 * contract's RdcuSvcSleep with the host's handle, the waits' bounds the
 * core's deadlines, the host's remaining files called with the host's
 * handle. A fake endpoint 0 records every request (bmRequestType,
 * bRequest, wValue, wIndex, wLength) and answers it from a model of the
 * hub's ports; every sleep is recorded with the handle it was given and
 * moves the modelled clock (RdcuSvcClockMs) by what it asked.
 *
 * The cases follow rdc-usb-windows's src/wdm/rdcu_hcd_hub.c ("rdcu N")
 * and src/wdm/rdcu_hcd_sshub.c ("ss N"), fingerprinted in
 * docs/provenance/range-sources.tsv under record 0050, pair 3.
 * Each oracle states the source line numbers and call order:
 *
 * - a USB 2.0 hub's bring-up on a root port (HcdHubStart, rdcu 1888-1997,
 *   with hcdHubConfigure 1741-1817 and hcdHubDescriptor 1680-1734):
 *   SET_CONFIGURATION, GET_DESCRIPTOR(Hub), the status endpoint opened
 *   (HcdCfgHubOpen, with the host's handle), SetPortFeature(PORT_POWER) on
 *   each port served, one sleep of XhciHubPowerWaitMs of the descriptor's
 *   power-on time, the status-change transfer published and its doorbell
 *   rung; the same with the multi-TT alternate selected (SET_INTERFACE 1
 *   after SET_CONFIGURATION), with a port's power refused (only noted, the
 *   bring-up goes on), with a descriptor of 16 ports (ports 15 and 16
 *   unpowered with ClearPortFeature(PORT_POWER) and read, rdcu 1983-1986),
 *   with the first GET_DESCRIPTOR stalled (sent again with wValue 0), and
 *   with a power-on time below the floor of 20 ms;
 * - a SuperSpeed hub's bring-up (HcdSsHubConfigure, ss 210-311):
 *   SET_CONFIGURATION, SET_HUB_DEPTH (bmRequestType 0x20, bRequest 12,
 *   wValue the hub's tier, ss 250-252), GET_DESCRIPTOR(SuperSpeed hub),
 *   the endpoint opened, then HcdHubStart's ports, sleep and transfer; at
 *   tier 0 on a root port and at tier 1 below that hub's port 1; and
 *   SET_HUB_DEPTH refused: nothing more sent, the hub not started;
 * - a port's debounce (HcdHubPortDebounce, rdcu 421-473): a read every
 *   25 ms, stable after 100 ms; a connect change cleared and the count
 *   started again; a port stably empty; given up at the 1,500 ms deadline,
 *   read on the clock between reads, a reading 1 ms before it not due;
 * - a USB 2.0 port's reset (HcdHubPortReset, rdcu 790-861): PORT_RESET,
 *   20 ms, reads every 10 ms, C_PORT_RESET cleared, 10 ms recovery; given
 *   up after the read at 500 ms; a place held unanswered not reset;
 * - a suspended port resumed before its reset (hcdHubPortResume, rdcu
 *   699-780): ClearPortFeature(PORT_SUSPEND), 20 ms, the read,
 *   C_PORT_SUSPEND cleared, 10 ms recovery, then the reset; a resume
 *   that never ends given up at its 100 ms deadline, read on the clock
 *   between reads, a reading 1 ms before it not due;
 * - a SuperSpeed port's warm reset (HcdSsHubPortReset, ss 407-482):
 *   BH_PORT_RESET, 20 ms, reads every 10 ms, the changes cleared, 10 ms
 *   recovery; given up after the read at 1,000 ms;
 * - a given-up SuperSpeed port's re-arm (HcdHubPortDisable rdcu 1254-1282,
 *   hcdHubRearmPorts 1161-1243): PORT_LINK_STATE SS.Disabled, the re-arm
 *   to RxDetect two ticks of 1,000 ms later on the core's deadline, not at
 *   the first and not 1 ms before it; the backoff's waits 2, 4, 8, 16, 32,
 *   64 ticks, capped at 64 (hcdHubRearmBackoff, rdcu 1115-1123);
 * - CLEAR_TT_BUFFER (HcdHubClearTt, rdcu 1390-1447): bmRequestType
 *   00100011B, bRequest 8, wLength 0, wValue's fields where USB 2.0's
 *   Table 11-18 places them (section 11.24.2.3, printed page 424), wIndex
 *   the TT port on a multi-TT hub and 1 on a single-TT one; a control
 *   endpoint's direction 0; a device spoken to at address 0; an interrupt
 *   endpoint asking nothing; a refusal sent once more, a STALL not;
 * - the status-change transfer retired (HcdHubXferRetired, rdcu
 *   1456-1461): the record's marks and RdcuSvcWakeWork with the host's
 *   handle;
 * - the oracle's own ground: CLEAR_TT_BUFFER's wValue from the core's
 *   XhciHubClearTtValue for every field at its bounds against Table
 *   11-18; the request types, codes and selectors the tables use against
 *   the core's and USB 2.0's Tables 11-15 to 11-17; the fake endpoint's
 *   recording, answers and refusals.
 *
 * Every sleep, and every call into the host's remaining files, is checked
 * to carry the host's handle (hc->Host).
 *
 * The moved files are built in this unit (XHCI_HUBCTL_C_PATH and
 * XHCI_SSHUBCTL_C_PATH name them, so that an altered copy can be built in
 * a file's place). The altered copies this suite must fail: the debounce
 * deadline 1 ms early;
 * the power-good sleep dropped; SET_CONFIGURATION after the hub
 * descriptor; SET_HUB_DEPTH dropped; the warm reset's wait shortened; the
 * TT clear's direction bit inverted; RdcuSvcSleep given another handle;
 * the re-arm backoff's cap off by one.
 *
 * The core's pure files are linked: xhci_core.c (the deadlines),
 * xhci_hub.c, xhci_sshub.c, xhci_topo.c, xhci_pipe.c, xhci_enum.c,
 * xhci_link.c, xhci_tol.c and xhci_caps.c; every other call is a fake
 * here.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__WATCOMC__)
#pragma disable_message(202, 300)
#endif

#ifndef XHCI_HUBCTL_C_PATH
#define XHCI_HUBCTL_C_PATH "../../src/xhci/xhci_hubctl.c"
#endif
#ifndef XHCI_SSHUBCTL_C_PATH
#define XHCI_SSHUBCTL_C_PATH "../../src/xhci/xhci_sshubctl.c"
#endif
#include XHCI_HUBCTL_C_PATH
#include XHCI_SSHUBCTL_C_PATH

static int Fails;
static const char *Case = "";

#define CHECK(cond, what) \
    do { if (!(cond)) { if (Fails < 60) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); } Fails++; } } while (0)

/* ---- The oracle's numbers, from today's code ------------------------ */

/* Request types and codes (USB 2.0 Tables 11-15 and 11-16, printed pages
 * 420-421; SET_HUB_DEPTH as rdcu_hcd_sshub.c sends it). */
#define O_RT_STD_OUT        0x00UL  /* SET_CONFIGURATION (rdcu 1759)     */
#define O_RT_IFACE_OUT      0x01UL  /* SET_INTERFACE (rdcu 1770)         */
#define O_RT_HUB_OUT        0x20UL  /* 00100000B: SET_HUB_DEPTH (ss 250) */
#define O_RT_HUB_IN         0xA0UL  /* 10100000B: GetHubDescriptor       */
#define O_RT_PORT_OUT       0x23UL  /* 00100011B: Set/ClearPortFeature,
                                     * ClearTTBuffer                     */
#define O_RT_PORT_IN        0xA3UL  /* 10100011B: GetPortStatus          */
#define O_GET_STATUS        0UL
#define O_CLEAR_FEATURE     1UL
#define O_SET_FEATURE       3UL
#define O_GET_DESCRIPTOR    6UL
#define O_SET_CONFIG        9UL
#define O_SET_INTERFACE     11UL
#define O_CLEAR_TT_BUFFER   8UL
#define O_SET_HUB_DEPTH     12UL
/* Feature selectors (USB 2.0 Table 11-17; the SuperSpeed ones as
 * rdcu_hcd_sshub.c and hcdHubRearmPorts send them). */
#define O_PORT_ENABLE       1UL
#define O_PORT_SUSPEND      2UL
#define O_PORT_RESET        4UL
#define O_PORT_LINK_STATE   5UL
#define O_PORT_POWER        8UL
#define O_C_PORT_CONNECTION 16UL
#define O_C_PORT_SUSPEND    18UL
#define O_C_PORT_RESET      20UL
#define O_BH_PORT_RESET     28UL
#define O_C_BH_PORT_RESET   29UL
/* Times, in ms (rdcu 64-84; ss 65-69; the resume's from xhci_hub.h). */
#define O_DEBOUNCE_STEP     25UL    /* rdcu 71, slept at rdcu 451        */
#define O_DEBOUNCE_STABLE   100UL   /* rdcu 68, read at rdcu 466         */
#define O_DEBOUNCE_LIMIT    1500UL  /* rdcu 72, armed at rdcu 438        */
#define O_RESET_FIRST       20UL    /* rdcu 64, rdcu 835; ss 65, ss 349  */
#define O_RESET_WAIT        500UL   /* rdcu 65, rdcu 845                 */
#define O_POLL_STEP         10UL    /* rdcu 66, rdcu 849; ss 68, ss 359  */
#define O_RESET_RECOVERY    10UL    /* rdcu 67, rdcu 859; ss 69, ss 480  */
#define O_WARM_WAIT         1000UL  /* ss 67, ss 458                     */
#define O_RESUME_FIRST      20UL    /* rdcu 731                          */
#define O_RESUME_WAIT       100UL   /* xhci_hub.h, armed at rdcu 727-729 */
#define O_RESUME_RECOVERY   10UL    /* rdcu 768                          */
#define O_REARM_TICK        1000UL  /* rdcu 82, rdcu 1131                */

/* ---- The fake host -------------------------------------------------- */

static XHCI_CORE Core;
static int HostToken;
#define HOST ((struct _HCD_CONTROLLER *)&HostToken)

static ULONG Frozen, ClockReadsLeft;
static ULONG Now;               /* RdcuSvcClockMs                         */
static ULONG WrongHost;         /* a host call given another handle       */

/* What was asked, in order. */
#define EV_REQ      1UL     /* A..E: bmRequestType bRequest wValue wIndex wLength */
#define EV_SLEEP    2UL     /* A: ms                                          */
#define EV_OPEN     3UL     /* HcdCfgHubOpen; A: interface number             */
#define EV_ARM      4UL     /* the status-change TD; A: length, B: IN         */
#define EV_RING     5UL     /* a doorbell; A: slot, B: DCI                    */
#define EV_WAKE     6UL     /* RdcuSvcWakeWork                                */

typedef struct _EV {
    ULONG Kind;
    ULONG A, B, C, D, E;
    ULONG At;               /* the clock when it was asked                     */
} EV;

#define MAX_EV 1024
static EV Log[MAX_EV];
static ULONG LogN;

static void logEv(ULONG kind, ULONG a, ULONG b, ULONG c, ULONG d, ULONG e)
{
    if (LogN < MAX_EV) {
        Log[LogN].Kind = kind;
        Log[LogN].A = a;
        Log[LogN].B = b;
        Log[LogN].C = c;
        Log[LogN].D = d;
        Log[LogN].E = e;
        Log[LogN].At = Now;
    }
    LogN++;
}

/* The oracle of one case: the rows it expects, each with its citation. */
typedef struct _OROW {
    ULONG Kind;
    ULONG A, B, C, D, E;
    const char *Cite;
} OROW;

static OROW Want[MAX_EV];
static ULONG WantN;

static void want(ULONG kind, ULONG a, ULONG b, ULONG c, ULONG d, ULONG e,
                 const char *cite)
{
    if (WantN < MAX_EV) {
        Want[WantN].Kind = kind;
        Want[WantN].A = a;
        Want[WantN].B = b;
        Want[WantN].C = c;
        Want[WantN].D = d;
        Want[WantN].E = e;
        Want[WantN].Cite = cite;
    }
    WantN++;
}

static void wantReq(ULONG t, ULONG r, ULONG v, ULONG i, ULONG l, const char *cite)
{
    want(EV_REQ, t, r, v, i, l, cite);
}

static void wantSleep(ULONG ms, const char *cite)
{
    want(EV_SLEEP, ms, 0, 0, 0, 0, cite);
}

static void wantTable(const OROW *rows, ULONG n)
{
    ULONG i;

    for (i = 0; i < n; i++) {
        want(rows[i].Kind, rows[i].A, rows[i].B, rows[i].C, rows[i].D,
             rows[i].E, rows[i].Cite);
    }
}

/* The log against the oracle, row by row: 1 with the first difference
 * named in `what`, 0 when they agree. */
static int diffLog(char *what)
{
    ULONG i;
    ULONG n;

    n = (LogN < WantN) ? LogN : WantN;
    for (i = 0; i < n && i < MAX_EV; i++) {
        if (Log[i].Kind != Want[i].Kind || Log[i].A != Want[i].A ||
            Log[i].B != Want[i].B || Log[i].C != Want[i].C ||
            Log[i].D != Want[i].D || Log[i].E != Want[i].E) {
            sprintf(what, "row %lu: asked %lu (%lx %lx %lx %lx %lx), the oracle %lu (%lx %lx %lx %lx %lx) at %s",
                    (unsigned long)i, (unsigned long)Log[i].Kind,
                    (unsigned long)Log[i].A, (unsigned long)Log[i].B,
                    (unsigned long)Log[i].C, (unsigned long)Log[i].D,
                    (unsigned long)Log[i].E, (unsigned long)Want[i].Kind,
                    (unsigned long)Want[i].A, (unsigned long)Want[i].B,
                    (unsigned long)Want[i].C, (unsigned long)Want[i].D,
                    (unsigned long)Want[i].E, Want[i].Cite);
            return 1;
        }
    }
    if (LogN != WantN) {
        sprintf(what, "%lu rows asked, the oracle has %lu (the next: %s)",
                (unsigned long)LogN, (unsigned long)WantN,
                (LogN < WantN && LogN < MAX_EV) ? Want[LogN].Cite : "none");
        return 1;
    }
    return 0;
}

static void expectLog(void)
{
    char what[400];

    if (diffLog(what)) {
        CHECK(0, what);
    }
}

static ULONG countReq(ULONG type, ULONG request, ULONG value)
{
    ULONG i;
    ULONG c;

    c = 0;
    for (i = 0; i < LogN && i < MAX_EV; i++) {
        if (Log[i].Kind == EV_REQ && Log[i].A == type && Log[i].B == request &&
            Log[i].C == value) {
            c++;
        }
    }
    return c;
}

/* ---- The hub's ports, as GET_STATUS reads them ---------------------- */

#define NPORTS 17
#define FOREVER 0xFFFFFFFFUL

typedef struct _FPORT {
    ULONG St;               /* wPortStatus                                */
    ULONG Ch;               /* wPortChange                                */
    ULONG InReset;          /* 1 a USB 2.0 reset, 2 a warm one            */
    ULONG ResetReads;       /* reads that still find the reset going      */
    ULONG Reads;            /* GET_STATUS reads of this port              */
    ULONG ResumeAsked;      /* ClearPortFeature(PORT_SUSPEND) taken       */
} FPORT;

static FPORT P[NPORTS];
static ULONG WarmFails;
static ULONG ResetReadsGiven;   /* ResetReads given to each reset         */
static ULONG StableAfter;       /* debounce: reads that find it empty     */
static ULONG BounceAt;          /* debounce: the read that sees a change  */
static ULONG FlapForever;       /* debounce: the connection toggles       */
static ULONG FirstReadCost;     /* ms the first GET_STATUS takes          */
static ULONG SecondReadCost;    /* ms the second GET_STATUS takes         */
static ULONG ResumeStuck;       /* a resume asked leaves the port suspended */

/* Requests answered by a refusal: the one matched (type, request, value,
 * index; FOREVER any) and how: stalled or not, how many times. */
static ULONG RefType, RefReq, RefValue, RefIndex, RefTimes, RefStall;

/* Descriptors the fake endpoint gives. */
static UCHAR HubDesc[16];
static ULONG HubDescLen;
static ULONG DescStallFirst;    /* the first GET_DESCRIPTOR(Hub) stalls   */
static UCHAR SsHubDesc[12];

static UCHAR Scratch[HCD_SCRATCH_CONTROL_BYTES + HCD_MAX_HUBS * HCD_HUB_STATUS_BYTES];

static void putStatus(FPORT *q)
{
    Scratch[0] = (UCHAR)(q->St & 0xFF);
    Scratch[1] = (UCHAR)((q->St >> 8) & 0xFF);
    Scratch[2] = (UCHAR)(q->Ch & 0xFF);
    Scratch[3] = (UCHAR)((q->Ch >> 8) & 0xFF);
}

/* One GET_STATUS(port n): the model moved on, then read. */
static void readPort(ULONG n)
{
    FPORT *q;

    q = &P[n];
    q->Reads++;
    if (q->Reads == 1 && FirstReadCost != 0) {
        Now += FirstReadCost;
    }
    if (q->Reads == 2 && SecondReadCost != 0) {
        Now += SecondReadCost;
    }
    if (FlapForever) {
        q->St ^= XHCI_HUB_PORT_CONNECTION;
    } else if (StableAfter != 0 || BounceAt != 0) {
        if (q->Reads == BounceAt) {
            q->Ch |= XHCI_HUB_C_PORT_CONNECTION;
        }
        if (StableAfter == FOREVER || q->Reads <= StableAfter) {
            q->St &= ~XHCI_HUB_PORT_CONNECTION;
        } else {
            q->St |= XHCI_HUB_PORT_CONNECTION;
        }
    }
    if (q->ResumeAsked && !ResumeStuck) {
        q->ResumeAsked = 0;
        q->St &= ~XHCI_HUB_PORT_SUSPEND;
        q->Ch |= XHCI_HUB_C_PORT_SUSPEND;
    }
    if (q->InReset != 0) {
        if (q->ResetReads != 0) {
            if (q->ResetReads != FOREVER) {
                q->ResetReads--;
            }
            q->St |= XHCI_HUB_PORT_RESET;
        } else {
            q->St &= ~XHCI_HUB_PORT_RESET;
            q->St |= XHCI_HUB_PORT_ENABLE;
            if (q->InReset == 1) {
                q->St |= XHCI_HUB_PORT_HIGH_SPEED;
                q->Ch |= XHCI_HUB_C_PORT_RESET;
            } else {
                q->St &= ~XHCI_SSHUB_PORT_LINK_MASK;
                q->St |= XHCI_SSHUB_LINK_U0 << XHCI_SSHUB_PORT_LINK_SHIFT;
                q->Ch |= XHCI_SSHUB_C_BH_PORT_RESET | XHCI_SSHUB_C_PORT_RESET;
                if (WarmFails) {
                    q->St &= ~(XHCI_SSHUB_PORT_ENABLE | XHCI_SSHUB_PORT_LINK_MASK);
                    q->St |= XHCI_SSHUB_LINK_INACTIVE << XHCI_SSHUB_PORT_LINK_SHIFT;
                    q->Ch |= XHCI_SSHUB_C_PORT_LINK_STATE;
                }
            }
            q->InReset = 0;
        }
    }
    putStatus(q);
}

/* A feature set or cleared on port n. */
static void portFeature(ULONG set, ULONG selector, ULONG n)
{
    FPORT *q;

    if ((n & 0xFFUL) == 0 || (n & 0xFFUL) >= NPORTS) {
        return;
    }
    q = &P[n & 0xFFUL];
    if (set) {
        if (selector == O_PORT_RESET) {
            q->InReset = 1;
            q->ResetReads = ResetReadsGiven;
        } else if (selector == O_BH_PORT_RESET) {
            q->InReset = 2;
            q->ResetReads = ResetReadsGiven;
        } else if (selector == O_PORT_LINK_STATE) {
            q->St &= ~XHCI_SSHUB_PORT_LINK_MASK;
            q->St |= ((n >> 8) << XHCI_SSHUB_PORT_LINK_SHIFT);
        } else if (selector == O_PORT_POWER) {
            q->St |= XHCI_HUB_PORT_POWER;
        }
        return;
    }
    switch (selector) {
    case O_PORT_SUSPEND:
        q->ResumeAsked = 1;
        break;
    case O_C_PORT_CONNECTION:
        q->Ch &= ~XHCI_HUB_C_PORT_CONNECTION;
        break;
    case O_C_PORT_SUSPEND:
        q->Ch &= ~XHCI_HUB_C_PORT_SUSPEND;
        break;
    case O_C_PORT_RESET:
        q->Ch &= ~XHCI_HUB_C_PORT_RESET;
        break;
    case XHCI_SSHUB_FEAT_C_PORT_LINK_STATE:
        q->Ch &= ~XHCI_SSHUB_C_PORT_LINK_STATE;
        break;
    case O_C_BH_PORT_RESET:
        q->Ch &= ~XHCI_SSHUB_C_BH_PORT_RESET;
        break;
    case O_PORT_POWER:
        q->St &= ~XHCI_HUB_PORT_POWER;
        break;
    default:
        break;
    }
}

static ULONG refused(ULONG t, ULONG r, ULONG v, ULONG i, PULONG stalled)
{
    if (RefTimes != 0 && (RefType == FOREVER || RefType == t) &&
        (RefReq == FOREVER || RefReq == r) &&
        (RefValue == FOREVER || RefValue == v) &&
        (RefIndex == FOREVER || RefIndex == i)) {
        RefTimes--;
        *stalled = RefStall;
        return 1;
    }
    return 0;
}

/* The fake endpoint 0: pair 2's HcdThreadControlEx as the moved code
 * calls it, the core's controller first. */
ULONG HcdThreadControlEx(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                         UCHAR requestType, UCHAR request, USHORT value,
                         USHORT index, ULONG length, PULONG bytes,
                         PULONG stalled)
{
    ULONG t;
    ULONG r;
    ULONG n;

    (VOID)dev;
    if (hc != &Core) {
        WrongHost++;
    }
    t = requestType;
    r = request;
    *bytes = 0;
    *stalled = 0;
    logEv(EV_REQ, t, r, value, index, length);
    if (refused(t, r, value, index, stalled)) {
        return 0;
    }
    n = index & 0xFFUL;
    if (t == O_RT_PORT_IN && r == O_GET_STATUS) {
        if (value != 0 || n == 0 || n >= NPORTS) {
            return 0;
        }
        readPort(n);
        *bytes = (length < 4) ? length : 4;
        return 1;
    }
    if (t == O_RT_PORT_OUT && (r == O_SET_FEATURE || r == O_CLEAR_FEATURE)) {
        portFeature(r == O_SET_FEATURE, value, index);
        return 1;
    }
    if (t == O_RT_HUB_IN && r == O_GET_DESCRIPTOR) {
        if (value == 0x2900U && DescStallFirst) {
            DescStallFirst = 0;
            *stalled = 1;
            return 0;
        }
        if (value == 0x2A00U) {
            memcpy(Scratch, SsHubDesc, sizeof(SsHubDesc));
            *bytes = (length < sizeof(SsHubDesc)) ? length : sizeof(SsHubDesc);
            return 1;
        }
        memcpy(Scratch, HubDesc, HubDescLen);
        *bytes = (length < HubDescLen) ? length : HubDescLen;
        return 1;
    }
    return 1;
}

ULONG HcdThreadControl(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                       UCHAR requestType, UCHAR request, USHORT value,
                       USHORT index, ULONG length, PULONG bytes)
{
    ULONG stalled;

    return HcdThreadControlEx(hc, dev, requestType, request, value, index,
                              length, bytes, &stalled);
}

RDCU_U32 RdcuSvcClockMs(void)
{
    if (Frozen) {
        if (ClockReadsLeft-- == 0) {
            fprintf(stderr, "frozen hub clock retry limit exceeded\n");
            exit(1);
        }
        return 1000;
    }
    return Now;
}

RDCU_U32 RdcuSvcSleep(RDCU_HOST *host, RDCU_U32 ms)
{
    if (host != (RDCU_HOST *)HOST) {
        WrongHost++;
    }
    logEv(EV_SLEEP, ms, 0, 0, 0, 0);
    Now += ms;
    return RDCU_WAIT_ELAPSED;
}

/* The host's remaining files, called with its handle; the configuration's
 * hub endpoint, the core's since record 0050's pair 5, with the core's. */
static HCD_PIPE StatusPipe;
static ULONG OpenRefused;
static ULONG HeldUnanswered;
static ULONG Observed;

PHCD_PIPE HcdCfgHubOpen(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                        const XHCI_PIPE_EP *ep, ULONG number)
{
    (VOID)dev;
    (VOID)ep;
    if (hc != &Core) {
        WrongHost++;
    }
    logEv(EV_OPEN, number, 0, 0, 0, 0);
    if (OpenRefused) {
        return NULL;
    }
    StatusPipe.Dci = 3;
    StatusPipe.MaxPacketSize = 2;
    StatusPipe.Ep.MaxBurstSize = 3;
    Core.Hc.PacketAlign = 1;
    return &StatusPipe;
}

/* The rest of the enumeration's (xhci_enumctl.c), the core's since record
 * 0050's pair 4, called core to core: each fake checks it is given the
 * core's state. */
ULONG HcdEnumSettleDeferredAt(PXHCI_CORE hc, ULONG rootPort, ULONG route,
                              ULONG n)
{
    (VOID)rootPort;
    (VOID)route;
    (VOID)n;
    if (hc != &Core) {
        WrongHost++;
    }
    return 0;
}

ULONG HcdTolHeldUnanswered(PXHCI_CORE hc, PHCD_PORT q)
{
    (VOID)q;
    if (hc != &Core) {
        WrongHost++;
    }
    return HeldUnanswered;
}

VOID HcdTolLocObserve(PXHCI_CORE hc, PHCD_PORT q, ULONG connected,
                      ULONG powered, ULONG connectChange)
{
    (VOID)q;
    (VOID)connected;
    (VOID)powered;
    (VOID)connectChange;
    if (hc != &Core) {
        WrongHost++;
    }
    Observed++;
}

void RdcuSvcWakeWork(RDCU_HOST *host)
{
    if ((struct _HCD_CONTROLLER *)(PVOID)host != HOST) {
        WrongHost++;
    }
    logEv(EV_WAKE, 0, 0, 0, 0, 0);
}

/* What the moved files call that no case reaches: each a stray call,
 * counted, which every case must leave at 0 (the quiesce's Stop Endpoint
 * and restart, a port's look, the SuperSpeed recovery, the root port's
 * read). */
static ULONG Stray;

ULONG XhciEndpointContextOffset(const XHCI_HC_LAYOUT *layout, ULONG slotId,
                                ULONG dci, ULONG *offset)
{
    (VOID)layout;
    (VOID)slotId;
    (VOID)dci;
    *offset = 0;
    Stray++;
    return 0;
}

ULONG XhciTrbStopEndpoint(XHCI_TRB *trb, ULONG slotId, ULONG dci,
                          ULONG suspend)
{
    (VOID)trb;
    (VOID)slotId;
    (VOID)dci;
    (VOID)suspend;
    Stray++;
    return 0;
}

ULONG HcdThreadCommand(PXHCI_CORE hc, const XHCI_TRB *trb, PULONG control)
{
    (VOID)hc;
    (VOID)trb;
    *control = 0;
    Stray++;
    return 0;
}

VOID HcdSvcRequestResetWhy(PXHCI_EXTENSION ext, ULONG reason, ULONG slot,
                           ULONG port, ULONG extra)
{
    (VOID)ext;
    (VOID)reason;
    (VOID)slot;
    (VOID)port;
    (VOID)extra;
    Stray++;
}

VOID HcdIoPipePause(PXHCI_CORE hc, PHCD_PIPE pipe)
{
    (VOID)hc;
    (VOID)pipe;
    Stray++;
}

VOID HcdIoPipeResume(PXHCI_CORE hc, PHCD_PIPE pipe)
{
    (VOID)hc;
    (VOID)pipe;
    Stray++;
}

ULONG XhciStreamDoorbell(ULONG dci, ULONG streamId)
{
    (VOID)dci;
    (VOID)streamId;
    Stray++;
    return 0;
}

ULONG XhciReadPortsc(PXHCI_EXTENSION ext, ULONG port)
{
    (VOID)ext;
    (VOID)port;
    Stray++;
    return 0;
}

VOID HcdTolLocRecovery(PXHCI_CORE hc, PHCD_PORT p)
{
    (VOID)p;
    if (hc != &Core) {
        WrongHost++;
    }
}

ULONG XhciSuspOwnsPort(PXHCI_CORE hc, PHCD_PORT q)
{
    (VOID)q;
    if (hc != &Core) {
        WrongHost++;
    }
    return 0;
}

VOID XhciSuspHubSample(PXHCI_CORE hc, PHCD_PORT q, ULONG status,
                      ULONG acked, ULONG lost)
{
    (VOID)q;
    (VOID)status;
    (VOID)acked;
    (VOID)lost;
    if (hc != &Core) {
        WrongHost++;
    }
    Stray++;
}

VOID XhciSuspSsHubSample(PXHCI_CORE hc, PHCD_PORT q,
                        ULONG status, ULONG acked, ULONG lost)
{
    (VOID)q;
    (VOID)status;
    (VOID)acked;
    (VOID)lost;
    if (hc != &Core) {
        WrongHost++;
    }
    Stray++;
}

ULONG HcdTolNow(struct _HCD_CONTROLLER *hc)
{
    if (hc != HOST) {
        WrongHost++;
    }
    return Now / 100UL;
}

/* The core's files not linked. */
static ULONG LockHeld;
static ULONG LockFaults;

VOID XhciControllerLockAcquire(PXHCI_EXTENSION ext, XHCI_LOCK_WORD *oldIrql)
{
    if (ext != &Core.Hc || LockHeld) {
        LockFaults++;
    }
    LockHeld = 1;
    *oldIrql = 0;
}

VOID XhciControllerLockRelease(PXHCI_EXTENSION ext, XHCI_LOCK_WORD oldIrql)
{
    (VOID)oldIrql;
    if (ext != &Core.Hc || !LockHeld) {
        LockFaults++;
    }
    LockHeld = 0;
}

static ULONG ArmUnlocked;

ULONG XhciXferSubmitNormal(PXHCI_TRANSFER_QUEUE queue, PXHCI_RING ring,
                           const XHCI_NORMAL_REQUEST *request,
                           ULONG transferFlagsIn, PXHCI_TRANSFER transfer,
                           PVOID transferParameters, XHCI_TRB *scratch,
                           ULONG scratchCount)
{
    (VOID)queue;
    (VOID)ring;
    (VOID)transferFlagsIn;
    (VOID)transfer;
    (VOID)transferParameters;
    (VOID)scratch;
    (VOID)scratchCount;
    if (!LockHeld) {
        ArmUnlocked++;
    }
    CHECK(request->PacketAlign == 1 && request->MaxPacketSize == 2 &&
          request->MaxBurstSize == 3, "hub interrupt uses programmed burst");
    logEv(EV_ARM, request->TransferLength, request->DirectionIn, 0, 0, 0);
    return XHCI_XFER_OK;
}

VOID XhciWriteDoorbell(PXHCI_EXTENSION ext, ULONG slot, ULONG value)
{
    (VOID)ext;
    logEv(EV_RING, slot, value, 0, 0, 0);
}

static ULONG SlotCtx[XHCI_MAX_SLOTS + 1][8];

ULONG XhciSlotContextOffset(const XHCI_HC_LAYOUT *layout, ULONG slotId,
                            PULONG offset)
{
    (VOID)layout;
    *offset = slotId * 32UL;
    return XHCI_LAYOUT_OK;
}

volatile ULONG *XhciCommonAt(PXHCI_EXTENSION ext, ULONG offset)
{
    (VOID)ext;
    return &SlotCtx[offset / 32UL][0];
}

static void (*NoteObserver)(const char *, ULONG);

VOID XhciLogNote(PXHCI_EXTENSION ext, const char *label, ULONG value)
{
    (VOID)ext;
    if (NoteObserver != NULL) NoteObserver(label, value);
}

void *RdcuSvcMemAlloc(RDCU_SIZE bytes)
{
    (VOID)bytes;
    return NULL;
}

void RdcuSvcMemFree(void *p)
{
    (VOID)p;
}

/* ---- Set-up ---------------------------------------------------------- */

/* A USB 2.0 group on root ports 1-4 and a USB 3 group on 5-8, each with
 * the default speed IDs. */
static void setPortMap(void)
{
    PXHCI_PORT_MAP m;
    ULONG i;

    m = &Core.Hc.PortMap;
    memset(m, 0, sizeof(*m));
    m->PortCount = 8;
    m->ProtocolCount = 2;
    m->ManagedPortCount = 8;
    m->Protocols[0].Major = 2;
    m->Protocols[0].PortOffset = 1;
    m->Protocols[0].PortCount = 4;
    m->Protocols[1].Major = 3;
    m->Protocols[1].PortOffset = 5;
    m->Protocols[1].PortCount = 4;
    for (i = 0; i < XHCI_MAX_ROOT_PORTS; i++) {
        m->Protocol[i] = (UCHAR)XHCI_PORT_NO_PROTOCOL;
    }
    for (i = 0; i < 8; i++) {
        m->Protocol[i] = (UCHAR)(i < 4 ? 0 : 1);
    }
}

static void resetAll(const char *name)
{
    /* The case before: every host call it made with the host's handle,
     * whether or not it checked so itself. */
    if (Case != NULL) {
        CHECK(WrongHost == 0, "every host call of the case with the host's handle");
    }
    Case = name;
    memset(&Core, 0, sizeof(Core));
    Core.Host = HOST;
    Core.ScratchVa = Scratch;
    Core.ScratchPa = 0x100000UL;
    setPortMap();
    XhciTopoReset(&Core.Hc.Topology);
    memset(P, 0, sizeof(P));
    memset(SlotCtx, 0, sizeof(SlotCtx));
    memset(&StatusPipe, 0, sizeof(StatusPipe));
    LogN = 0;
    WantN = 0;
    Now = 1000UL;
    Frozen = 0;
    WrongHost = 0;
    ResetReadsGiven = 0;
    WarmFails = 0;
    StableAfter = 0;
    BounceAt = 0;
    FlapForever = 0;
    FirstReadCost = 0;
    SecondReadCost = 0;
    ResumeStuck = 0;
    RefTimes = 0;
    RefStall = 0;
    DescStallFirst = 0;
    OpenRefused = 0;
    HeldUnanswered = 0;
    Observed = 0;
    LockHeld = 0;
    LockFaults = 0;
    ArmUnlocked = 0;
}

static void refuse(ULONG t, ULONG r, ULONG v, ULONG i, ULONG times, ULONG stall)
{
    RefType = t;
    RefReq = r;
    RefValue = v;
    RefIndex = i;
    RefTimes = times;
    RefStall = stall;
}

/* A USB 2.0 hub descriptor of `ports` ports (USB 2.0 11.23.2.1):
 * bPwrOn2PwrGood in 2 ms units. */
static void setHubDesc(ULONG ports, ULONG pwrOn2PwrGood)
{
    ULONG bitmap;
    ULONG i;

    bitmap = (ports + 1UL + 7UL) / 8UL;
    memset(HubDesc, 0, sizeof(HubDesc));
    HubDescLen = 7UL + 2UL * bitmap;
    HubDesc[0] = (UCHAR)HubDescLen;
    HubDesc[1] = 0x29;
    HubDesc[2] = (UCHAR)ports;
    HubDesc[3] = 0x09;
    HubDesc[4] = 0x00;
    HubDesc[5] = (UCHAR)pwrOn2PwrGood;
    HubDesc[6] = 100;
    for (i = 0; i < bitmap; i++) {
        HubDesc[7 + bitmap + i] = 0xFF;
    }
}

/* A SuperSpeed hub descriptor (USB 3.2 10.15.2.1): 12 bytes, type 0x2A. */
static void setSsHubDesc(ULONG ports, ULONG pwrOn2PwrGood)
{
    memset(SsHubDesc, 0, sizeof(SsHubDesc));
    SsHubDesc[0] = 12;
    SsHubDesc[1] = 0x2A;
    SsHubDesc[2] = (UCHAR)ports;
    SsHubDesc[3] = 0x09;
    SsHubDesc[5] = (UCHAR)pwrOn2PwrGood;
    SsHubDesc[7] = 4;
    SsHubDesc[8] = 0x10;
}

/* Configurations: one interface of class 9 and its interrupt IN
 * endpoint; the multi-TT one with alternate 1 of protocol 2 after it;
 * the SuperSpeed one with the endpoint's companion. */
static UCHAR CfgSingle[] = {
    9, 2, 25, 0, 1, 1, 0, 0xE0, 0,
    9, 4, 0, 0, 1, 9, 0, 0, 0,
    7, 5, 0x81, 3, 1, 0, 12
};
static UCHAR CfgMulti[] = {
    9, 2, 41, 0, 1, 1, 0, 0xE0, 0,
    9, 4, 0, 0, 1, 9, 0, 1, 0,
    7, 5, 0x81, 3, 1, 0, 12,
    9, 4, 0, 1, 1, 9, 0, 2, 0,
    7, 5, 0x81, 3, 1, 0, 12
};
static UCHAR CfgSs[] = {
    9, 2, 31, 0, 1, 1, 0, 0xE0, 0,
    9, 4, 0, 0, 1, 9, 0, 0, 0,
    7, 5, 0x81, 3, 2, 0, 8,
    6, 0x30, 0, 0, 2, 0
};

static HCD_USB_DEVICE HubDev;
static HCD_USB_DEVICE HubDev2;

static void setHubDev(PHCD_USB_DEVICE dev, ULONG slot, ULONG port,
                      ULONG psiv, UCHAR *cfg, ULONG cfgLen, ULONG protocol)
{
    memset(dev, 0, sizeof(*dev));
    dev->SlotId = slot;
    dev->Port = port;
    dev->Speed = psiv;
    dev->Config = cfg;
    dev->ConfigLength = cfgLen;
    dev->DeviceDesc[0] = 18;
    dev->DeviceDesc[1] = 1;
    dev->DeviceDesc[2] = 0x00;
    dev->DeviceDesc[3] = (UCHAR)(psiv == XHCI_PSIV_SS ? 3 : 2);
    dev->DeviceDesc[4] = 9;
    dev->DeviceDesc[6] = (UCHAR)protocol;
    Core.SlotDevice[slot] = dev;
}

/* A hub object of `ports` ports already brought up, for the port cases. */
static PHCD_HUB setHub(ULONG usb3, ULONG ports)
{
    PHCD_HUB hub;
    ULONG n;

    setHubDev(&HubDev, 2, usb3 ? 5 : 1, usb3 ? XHCI_PSIV_SS : XHCI_PSIV_HS,
              usb3 ? CfgSs : CfgSingle,
              usb3 ? sizeof(CfgSs) : sizeof(CfgSingle), 1);
    hub = &Core.Hubs[0];
    hub->Used = 1;
    hub->Index = 0;
    hub->Device = &HubDev;
    hub->SlotId = 2;
    hub->SpeedClass = usb3 ? XHCI_SPEED_SUPER : XHCI_SPEED_HIGH;
    hub->Usb3 = usb3;
    hub->Ports = ports;
    hub->Desc.Ports = ports;
    hub->Desc.Managed = ports;
    HubDev.Hub = hub;
    for (n = 1; n <= ports; n++) {
        HcdHubPort(&Core, hub, n)->Hub = hub;
        HcdHubPort(&Core, hub, n)->Number = n;
    }
    return hub;
}

/* ---- The bring-up oracles ------------------------------------------- */

/* A USB 2.0 hub of 4 ports on root port 1, bPwrOn2PwrGood 50 (100 ms),
 * single TT: hcdHubConfigure then HcdHubStart's ports. */
static const OROW BringUp2[] = {
    { EV_REQ, O_RT_STD_OUT, O_SET_CONFIG, 1, 0, 0, "SET_CONFIGURATION, wValue bConfigurationValue (rdcu 1759-1760)" },
    { EV_REQ, O_RT_HUB_IN, O_GET_DESCRIPTOR, 0x2900, 0, 71, "GET_DESCRIPTOR(Hub), wValue 0x2900, 71 bytes (rdcu 1695-1703)" },
    { EV_OPEN, 0, 0, 0, 0, 0, "the status endpoint opened with the hub marking (rdcu 1806)" },
    { EV_REQ, O_RT_PORT_OUT, O_SET_FEATURE, O_PORT_POWER, 1, 0, "SetPortFeature(PORT_POWER) port 1 (rdcu 1978)" },
    { EV_REQ, O_RT_PORT_OUT, O_SET_FEATURE, O_PORT_POWER, 2, 0, "SetPortFeature(PORT_POWER) port 2 (rdcu 1978)" },
    { EV_REQ, O_RT_PORT_OUT, O_SET_FEATURE, O_PORT_POWER, 3, 0, "SetPortFeature(PORT_POWER) port 3 (rdcu 1978)" },
    { EV_REQ, O_RT_PORT_OUT, O_SET_FEATURE, O_PORT_POWER, 4, 0, "SetPortFeature(PORT_POWER) port 4 (rdcu 1978)" },
    { EV_SLEEP, 100, 0, 0, 0, 0, "one sleep of XhciHubPowerWaitMs(100) (rdcu 1987)" },
    { EV_ARM, 1, 1, 0, 0, 0, "the status-change TD, IN, a report of 1 byte for 4 ports (HcdHubRearm, rdcu 1991, 1528)" },
    { EV_RING, 2, 3, 0, 0, 0, "its doorbell, the hub's slot and the pipe's DCI (rdcu 1533)" }
};

/* A SuperSpeed hub of 4 ports on root port 5 at tier 0: HcdSsHubConfigure
 * then HcdHubStart's ports. */
static const OROW BringUpSs[] = {
    { EV_REQ, O_RT_STD_OUT, O_SET_CONFIG, 1, 0, 0, "SET_CONFIGURATION (ss 232-233)" },
    { EV_REQ, O_RT_HUB_OUT, O_SET_HUB_DEPTH, 0, 0, 0, "SET_HUB_DEPTH, wValue the tier, 0 on a root port (ss 250-252)" },
    { EV_REQ, O_RT_HUB_IN, O_GET_DESCRIPTOR, 0x2A00, 0, 12, "GET_DESCRIPTOR(SuperSpeed hub), 12 bytes (ss 162-168)" },
    { EV_OPEN, 0, 0, 0, 0, 0, "the status endpoint opened (ss 284)" },
    { EV_REQ, O_RT_PORT_OUT, O_SET_FEATURE, O_PORT_POWER, 1, 0, "SetPortFeature(PORT_POWER) port 1 (rdcu 1978)" },
    { EV_REQ, O_RT_PORT_OUT, O_SET_FEATURE, O_PORT_POWER, 2, 0, "SetPortFeature(PORT_POWER) port 2 (rdcu 1978)" },
    { EV_REQ, O_RT_PORT_OUT, O_SET_FEATURE, O_PORT_POWER, 3, 0, "SetPortFeature(PORT_POWER) port 3 (rdcu 1978)" },
    { EV_REQ, O_RT_PORT_OUT, O_SET_FEATURE, O_PORT_POWER, 4, 0, "SetPortFeature(PORT_POWER) port 4 (rdcu 1978)" },
    { EV_SLEEP, 100, 0, 0, 0, 0, "one sleep of XhciHubPowerWaitMs(100) (rdcu 1987)" },
    { EV_ARM, 1, 1, 0, 0, 0, "the status-change TD, a report of 1 byte (rdcu 1991, 1528)" },
    { EV_RING, 2, 3, 0, 0, 0, "its doorbell (rdcu 1533)" }
};

#define ROWS(t) ((ULONG)(sizeof(t) / sizeof((t)[0])))

static void testBringUp2(void)
{
    PHCD_HUB hub;
    ULONG n;

    resetAll("USB 2.0 hub bring-up on a root port");
    setHubDev(&HubDev, 2, 1, XHCI_PSIV_HS, CfgSingle, sizeof(CfgSingle), 1);
    setHubDesc(4, 50);
    CHECK(HcdHubStart(&Core, &Core.Ports[0], &HubDev) == 1, "started");
    wantTable(BringUp2, ROWS(BringUp2));
    expectLog();
    hub = HubDev.Hub;
    CHECK(hub != NULL && hub->Ports == 4, "four ports served");
    CHECK(hub != NULL && hub->Changed == 0x1FUL, "the hub and every port to be looked at (rdcu 1990)");
    CHECK(hub != NULL && hub->Alternate == 0, "single TT");
    CHECK(Core.Counters.HubsStarted == 1, "counted started");
    CHECK(LogN == ROWS(BringUp2) && Log[8].At == Log[7].At + 100UL,
          "the transfer published after the power-good time");
    CHECK(WrongHost == 0, "every host call with the host's handle");
    CHECK(LockFaults == 0 && ArmUnlocked == 0, "the TD published under the controller lock");

    resetAll("USB 2.0 hub bring-up, multi-TT alternate");
    setHubDev(&HubDev, 2, 1, XHCI_PSIV_HS, CfgMulti, sizeof(CfgMulti), 2);
    setHubDesc(4, 50);
    CHECK(HcdHubStart(&Core, &Core.Ports[0], &HubDev) == 1, "started");
    wantTable(BringUp2, 1);
    wantReq(O_RT_IFACE_OUT, O_SET_INTERFACE, 1, 0, 0, "SET_INTERFACE alternate 1 after SET_CONFIGURATION (rdcu 1769-1772)");
    wantTable(BringUp2 + 1, ROWS(BringUp2) - 1);
    expectLog();
    CHECK(HubDev.Hub != NULL && HubDev.Hub->Alternate == 1, "the multi-TT alternate selected");

    resetAll("USB 2.0 hub bring-up, a port's power refused");
    setHubDev(&HubDev, 2, 1, XHCI_PSIV_HS, CfgSingle, sizeof(CfgSingle), 1);
    setHubDesc(4, 50);
    refuse(O_RT_PORT_OUT, O_SET_FEATURE, O_PORT_POWER, 2, 1, 0);
    CHECK(HcdHubStart(&Core, &Core.Ports[0], &HubDev) == 1, "started all the same (rdcu 1978-1981)");
    wantTable(BringUp2, ROWS(BringUp2));
    expectLog();

    resetAll("USB 2.0 hub bring-up, 16 ports declared");
    setHubDev(&HubDev, 2, 1, XHCI_PSIV_HS, CfgSingle, sizeof(CfgSingle), 1);
    setHubDesc(16, 50);
    P[15].Ch = XHCI_HUB_C_PORT_CONNECTION;
    CHECK(HcdHubStart(&Core, &Core.Ports[0], &HubDev) == 1, "started");
    wantTable(BringUp2, 3);
    for (n = 1; n <= 14; n++) {
        wantReq(O_RT_PORT_OUT, O_SET_FEATURE, O_PORT_POWER, n, 0, "SetPortFeature(PORT_POWER) each served port (rdcu 1963-1982)");
    }
    wantReq(O_RT_PORT_OUT, O_CLEAR_FEATURE, O_PORT_POWER, 15, 0, "ClearPortFeature(PORT_POWER) past those served (rdcu 1984)");
    wantReq(O_RT_PORT_IN, O_GET_STATUS, 0, 15, 4, "its status read (HcdHubSilence, rdcu 1985, 1561)");
    wantReq(O_RT_PORT_OUT, O_CLEAR_FEATURE, O_C_PORT_CONNECTION, 15, 0, "its connect change cleared (rdcu 1564-1572)");
    wantReq(O_RT_PORT_OUT, O_CLEAR_FEATURE, O_PORT_POWER, 16, 0, "ClearPortFeature(PORT_POWER) port 16 (rdcu 1984)");
    wantReq(O_RT_PORT_IN, O_GET_STATUS, 0, 16, 4, "its status read (rdcu 1985)");
    wantTable(BringUp2 + 7, 1);
    want(EV_ARM, 3, 1, 0, 0, 0, "the report 3 bytes for 16 ports (XhciHubStatusBytes, rdcu 1812, 1513)");
    wantTable(BringUp2 + 9, 1);
    expectLog();
    CHECK(HubDev.Hub != NULL && HubDev.Hub->Ports == 14, "fourteen served (XHCI_HUB_MAX_PORTS)");

    resetAll("USB 2.0 hub bring-up, the first GET_DESCRIPTOR stalled");
    setHubDev(&HubDev, 2, 1, XHCI_PSIV_HS, CfgSingle, sizeof(CfgSingle), 1);
    setHubDesc(4, 50);
    DescStallFirst = 1;
    CHECK(HcdHubStart(&Core, &Core.Ports[0], &HubDev) == 1, "started");
    wantTable(BringUp2, 2);
    wantReq(O_RT_HUB_IN, O_GET_DESCRIPTOR, 0x0000, 0, 71, "sent again with wValue 0 after the STALL (rdcu 1704-1710)");
    wantTable(BringUp2 + 2, ROWS(BringUp2) - 2);
    expectLog();

    resetAll("USB 2.0 hub bring-up, the power-on time's floor");
    setHubDev(&HubDev, 2, 1, XHCI_PSIV_HS, CfgSingle, sizeof(CfgSingle), 1);
    setHubDesc(4, 5);
    CHECK(HcdHubStart(&Core, &Core.Ports[0], &HubDev) == 1, "started");
    CHECK(LogN == ROWS(BringUp2) && Log[7].Kind == EV_SLEEP && Log[7].A == 20UL,
          "10 ms declared: 20 ms slept (XhciHubPowerWaitMs's floor, rdcu 1987)");
}

static void testBringUpSs(void)
{
    PHCD_HUB hub;
    PHCD_PORT p;

    resetAll("SuperSpeed hub bring-up on a root port");
    setHubDev(&HubDev, 2, 5, XHCI_PSIV_SS, CfgSs, sizeof(CfgSs), 3);
    setSsHubDesc(4, 50);
    CHECK(HcdHubStart(&Core, &Core.Ports[4], &HubDev) == 1, "started");
    wantTable(BringUpSs, ROWS(BringUpSs));
    expectLog();
    hub = HubDev.Hub;
    CHECK(hub != NULL && hub->Usb3 && hub->Tier == 0, "a SuperSpeed hub at tier 0");
    CHECK(Core.Counters.SsHubsStarted == 1, "counted");
    CHECK(WrongHost == 0, "every host call with the host's handle");

    Case = "SuperSpeed hub bring-up at tier 1";
    CHECK(hub != NULL, "the first hub up");
    if (hub != NULL) {
        p = HcdHubPort(&Core, hub, 1);
        LogN = 0;
        WantN = 0;
        setHubDev(&HubDev2, 3, 5, XHCI_PSIV_SS, CfgSs, sizeof(CfgSs), 3);
        HubDev2.Route = 1;
        CHECK(HcdHubStart(&Core, p, &HubDev2) == 1, "started");
        wantReq(O_RT_STD_OUT, O_SET_CONFIG, 1, 0, 0, "SET_CONFIGURATION (ss 232-233)");
        wantReq(O_RT_HUB_OUT, O_SET_HUB_DEPTH, 1, 0, 0, "SET_HUB_DEPTH, wValue 1 below a root-port hub (ss 250-252)");
        wantTable(BringUpSs + 2, ROWS(BringUpSs) - 3);
        want(EV_RING, 3, 3, 0, 0, 0, "its doorbell, the second hub's slot (rdcu 1533)");
        expectLog();
        CHECK(HubDev2.Hub != NULL && HubDev2.Hub->Tier == 1, "tier 1");
    }

    resetAll("SuperSpeed hub bring-up, SET_HUB_DEPTH refused");
    setHubDev(&HubDev, 2, 5, XHCI_PSIV_SS, CfgSs, sizeof(CfgSs), 3);
    setSsHubDesc(4, 50);
    refuse(O_RT_HUB_OUT, O_SET_HUB_DEPTH, FOREVER, FOREVER, 1, 1);
    CHECK(HcdHubStart(&Core, &Core.Ports[4], &HubDev) == 0, "not started (ss 250-257)");
    wantTable(BringUpSs, 2);
    expectLog();
    CHECK(Core.Counters.SsHubDepthRefused == 1, "counted refused");
    CHECK(HubDev.Hub == NULL && !Core.Hubs[0].Used, "the hub object undone (rdcu 1958-1961)");
}

/* ---- A port's debounce ---------------------------------------------- */

static void testDebounce(void)
{
    PHCD_HUB hub;
    ULONG i;

    resetAll("debounce: connected and still");
    hub = setHub(0, 4);
    P[2].St = XHCI_HUB_PORT_CONNECTION | XHCI_HUB_PORT_POWER;
    CHECK(HcdHubPortDebounce(&Core, hub, 2) == 1, "stable and connected");
    for (i = 0; i < O_DEBOUNCE_STABLE / O_DEBOUNCE_STEP; i++) {
        wantSleep(O_DEBOUNCE_STEP, "a sleep of the step (rdcu 451)");
        wantReq(O_RT_PORT_IN, O_GET_STATUS, 0, 2, 4, "GET_STATUS(port) (rdcu 452, 396-398)");
    }
    expectLog();
    CHECK(WrongHost == 0, "each sleep with the host's handle");

    resetAll("debounce: a bounce starts it again");
    hub = setHub(0, 4);
    P[2].St = XHCI_HUB_PORT_CONNECTION | XHCI_HUB_PORT_POWER;
    BounceAt = 2;
    CHECK(HcdHubPortDebounce(&Core, hub, 2) == 1, "stable after the bounce");
    wantSleep(O_DEBOUNCE_STEP, "rdcu 451");
    wantReq(O_RT_PORT_IN, O_GET_STATUS, 0, 2, 4, "rdcu 452");
    wantSleep(O_DEBOUNCE_STEP, "rdcu 451");
    wantReq(O_RT_PORT_IN, O_GET_STATUS, 0, 2, 4, "rdcu 452: the change seen");
    wantReq(O_RT_PORT_OUT, O_CLEAR_FEATURE, O_C_PORT_CONNECTION, 2, 0, "C_PORT_CONNECTION cleared, the count from 0 (rdcu 456-459)");
    for (i = 0; i < O_DEBOUNCE_STABLE / O_DEBOUNCE_STEP; i++) {
        wantSleep(O_DEBOUNCE_STEP, "rdcu 451");
        wantReq(O_RT_PORT_IN, O_GET_STATUS, 0, 2, 4, "rdcu 452");
    }
    expectLog();

    resetAll("debounce: empty and still");
    hub = setHub(0, 4);
    StableAfter = FOREVER;
    CHECK(HcdHubPortDebounce(&Core, hub, 2) == 0, "stable and empty: 0");
    CHECK(P[2].Reads == 1UL + O_DEBOUNCE_STABLE / O_DEBOUNCE_STEP,
          "one read that finds it gone (was 1, rdcu 442), then the 100 ms");

    /* Every read 25 ms apart, the first 24 ms longer: at the 60th check
     * the clock is 1,499 ms past the arm, not yet due; due at the 61st. */
    resetAll("debounce: given up at its deadline, not 1 ms before");
    hub = setHub(0, 4);
    FlapForever = 1;
    FirstReadCost = 24;
    CHECK(HcdHubPortDebounce(&Core, hub, 2) == 0, "never stable: 0");
    CHECK(P[2].Reads == O_DEBOUNCE_LIMIT / O_DEBOUNCE_STEP, "60 reads: the deadline due at 1,500 ms and not at 1,499 (rdcu 438, 445-446)");
    CHECK(Now == 1000UL + 24UL + 60UL * O_DEBOUNCE_STEP, "the clock at the give-up");
    CHECK(WrongHost == 0, "each sleep with the host's handle");
}

/* ---- Resets and resume ---------------------------------------------- */

static void testReset2(void)
{
    PHCD_HUB hub;
    ULONG cls;
    ULONG i;

    resetAll("USB 2.0 port reset");
    hub = setHub(0, 4);
    P[3].St = XHCI_HUB_PORT_CONNECTION | XHCI_HUB_PORT_POWER;
    ResetReadsGiven = 3;
    CHECK(HcdHubPortReset(&Core, hub, 3, &cls) == 1, "came back enabled");
    CHECK(cls == XHCI_SPEED_HIGH, "its speed from wPortStatus (rdcu 858)");
    wantReq(O_RT_PORT_IN, O_GET_STATUS, 0, 3, 4, "the port read first (rdcu 809)");
    wantReq(O_RT_PORT_OUT, O_SET_FEATURE, O_PORT_RESET, 3, 0, "SetPortFeature(PORT_RESET) (rdcu 832)");
    wantSleep(O_RESET_FIRST, "20 ms before the first read (rdcu 835)");
    for (i = 0; i < 3; i++) {
        wantReq(O_RT_PORT_IN, O_GET_STATUS, 0, 3, 4, "a read, still in reset (rdcu 838)");
        wantSleep(O_POLL_STEP, "10 ms between reads (rdcu 849)");
    }
    wantReq(O_RT_PORT_IN, O_GET_STATUS, 0, 3, 4, "the read that sees it end (rdcu 838)");
    wantReq(O_RT_PORT_OUT, O_CLEAR_FEATURE, O_C_PORT_RESET, 3, 0, "C_PORT_RESET cleared (rdcu 853)");
    wantSleep(O_RESET_RECOVERY, "the reset recovery (rdcu 859)");
    expectLog();
    CHECK(WrongHost == 0, "each sleep and the held check with the host's handle");

    resetAll("USB 2.0 port reset given up at 500 ms");
    hub = setHub(0, 4);
    P[3].St = XHCI_HUB_PORT_CONNECTION | XHCI_HUB_PORT_POWER;
    ResetReadsGiven = FOREVER;
    CHECK(HcdHubPortReset(&Core, hub, 3, &cls) == 0, "given up");
    wantReq(O_RT_PORT_IN, O_GET_STATUS, 0, 3, 4, "rdcu 809");
    wantReq(O_RT_PORT_OUT, O_SET_FEATURE, O_PORT_RESET, 3, 0, "rdcu 832");
    wantSleep(O_RESET_FIRST, "rdcu 835");
    for (i = O_RESET_FIRST; i < O_RESET_WAIT; i += O_POLL_STEP) {
        wantReq(O_RT_PORT_IN, O_GET_STATUS, 0, 3, 4, "rdcu 838");
        wantSleep(O_POLL_STEP, "rdcu 849");
    }
    wantReq(O_RT_PORT_IN, O_GET_STATUS, 0, 3, 4, "the read at 500 ms, then given up (rdcu 845-847)");
    expectLog();

    resetAll("USB 2.0 port reset, a place held unanswered");
    hub = setHub(0, 4);
    P[3].St = XHCI_HUB_PORT_CONNECTION | XHCI_HUB_PORT_POWER;
    HeldUnanswered = 1;
    CHECK(HcdHubPortReset(&Core, hub, 3, &cls) == 0, "not reset (rdcu 801-804)");
    CHECK(LogN == 0 && cls == XHCI_SPEED_UNKNOWN, "nothing sent");
}

static void testResume(void)
{
    PHCD_HUB hub;
    ULONG cls;
    ULONG i;

    resetAll("a suspended port resumed before its reset");
    hub = setHub(0, 4);
    P[1].St = XHCI_HUB_PORT_CONNECTION | XHCI_HUB_PORT_ENABLE |
              XHCI_HUB_PORT_SUSPEND | XHCI_HUB_PORT_POWER;
    ResetReadsGiven = 0;
    CHECK(HcdHubPortReset(&Core, hub, 1, &cls) == 1, "resumed and reset");
    wantReq(O_RT_PORT_IN, O_GET_STATUS, 0, 1, 4, "the port read: suspended (rdcu 809, 818)");
    wantReq(O_RT_PORT_OUT, O_CLEAR_FEATURE, O_PORT_SUSPEND, 1, 0, "ClearPortFeature(PORT_SUSPEND) (rdcu 721)");
    wantSleep(O_RESUME_FIRST, "TDRSMDN (rdcu 731)");
    wantReq(O_RT_PORT_IN, O_GET_STATUS, 0, 1, 4, "the read: resumed (rdcu 734)");
    wantReq(O_RT_PORT_OUT, O_CLEAR_FEATURE, O_C_PORT_SUSPEND, 1, 0, "C_PORT_SUSPEND cleared (rdcu 756-757)");
    wantSleep(O_RESUME_RECOVERY, "TRSMRCY (rdcu 767-768)");
    wantReq(O_RT_PORT_IN, O_GET_STATUS, 0, 1, 4, "read again before the reset (rdcu 820)");
    wantReq(O_RT_PORT_OUT, O_SET_FEATURE, O_PORT_RESET, 1, 0, "rdcu 832");
    wantSleep(O_RESET_FIRST, "rdcu 835");
    wantReq(O_RT_PORT_IN, O_GET_STATUS, 0, 1, 4, "rdcu 838");
    wantReq(O_RT_PORT_OUT, O_CLEAR_FEATURE, O_C_PORT_RESET, 1, 0, "rdcu 853");
    wantSleep(O_RESET_RECOVERY, "rdcu 859");
    expectLog();
    CHECK(Core.HubResumes == 1, "counted resumed");
    CHECK(WrongHost == 0, "each sleep with the host's handle");

    /* The port stays suspended. Armed at 1,000 ms, the first read in the
     * loop 9 ms late at 1,029, then one every 10 ms: the read at 1,099 is
     * not yet due, the one at 1,109 is (rdcu 727-729, 743-746). */
    resetAll("a resume given up at its deadline, not 1 ms before");
    hub = setHub(0, 4);
    P[1].St = XHCI_HUB_PORT_CONNECTION | XHCI_HUB_PORT_ENABLE |
              XHCI_HUB_PORT_SUSPEND | XHCI_HUB_PORT_POWER;
    ResumeStuck = 1;
    SecondReadCost = 9;
    CHECK(HcdHubPortReset(&Core, hub, 1, &cls) == 0, "not resumed: not reset (rdcu 810-812)");
    wantReq(O_RT_PORT_IN, O_GET_STATUS, 0, 1, 4, "the port read: suspended (rdcu 809, 818)");
    wantReq(O_RT_PORT_OUT, O_CLEAR_FEATURE, O_PORT_SUSPEND, 1, 0, "ClearPortFeature(PORT_SUSPEND) (rdcu 721)");
    wantSleep(O_RESUME_FIRST, "TDRSMDN (rdcu 731)");
    wantReq(O_RT_PORT_IN, O_GET_STATUS, 0, 1, 4, "the read at 1,029: still suspended (rdcu 734)");
    for (i = 0; i < (O_RESUME_WAIT - O_RESUME_FIRST) / O_POLL_STEP; i++) {
        wantSleep(O_POLL_STEP, "10 ms between reads (rdcu 748)");
        wantReq(O_RT_PORT_IN, O_GET_STATUS, 0, 1, 4, "a read, not yet due (rdcu 734, 743)");
    }
    expectLog();
    CHECK(P[1].Reads == 2UL + (O_RESUME_WAIT - O_RESUME_FIRST) / O_POLL_STEP, "ten reads: the deadline due at 1,100 ms and not at 1,099 (rdcu 743-746)");
    CHECK(Now == 1000UL + 9UL + O_RESUME_WAIT, "the clock at the give-up");
    CHECK(Core.HubResumes == 1, "counted resumed once");
    CHECK(WrongHost == 0, "each sleep with the host's handle");
}

static void testWarmReset(void)
{
    PHCD_HUB hub;
    ULONG cls;
    ULONG i;

    resetAll("SuperSpeed warm reset");
    hub = setHub(1, 4);
    P[2].St = XHCI_SSHUB_PORT_CONNECTION | XHCI_SSHUB_PORT_POWER |
              (XHCI_SSHUB_LINK_INACTIVE << XHCI_SSHUB_PORT_LINK_SHIFT);
    ResetReadsGiven = 2;
    CHECK(HcdHubPortReset(&Core, hub, 2, &cls) == 1, "came back in U0");
    CHECK(cls == XHCI_SPEED_SUPER, "SuperSpeed");
    wantReq(O_RT_PORT_IN, O_GET_STATUS, 0, 2, 4, "the port read: SS.Inactive (ss 427)");
    wantReq(O_RT_PORT_OUT, O_SET_FEATURE, O_BH_PORT_RESET, 2, 0, "SetPortFeature(BH_PORT_RESET) (ss 449-452)");
    wantSleep(O_RESET_FIRST, "ss 349");
    for (i = 0; i < 2; i++) {
        wantReq(O_RT_PORT_IN, O_GET_STATUS, 0, 2, 4, "ss 352");
        wantSleep(O_POLL_STEP, "ss 359");
    }
    wantReq(O_RT_PORT_IN, O_GET_STATUS, 0, 2, 4, "the read that sees it end (ss 352)");
    wantReq(O_RT_PORT_OUT, O_CLEAR_FEATURE, O_C_PORT_RESET, 2, 0, "C_PORT_RESET cleared (ss 461-464, 103-110)");
    wantReq(O_RT_PORT_OUT, O_CLEAR_FEATURE, O_C_BH_PORT_RESET, 2, 0, "C_BH_PORT_RESET cleared (ss 461-464, 103-110)");
    wantSleep(O_RESET_RECOVERY, "ss 480");
    expectLog();
    CHECK(Observed == 1, "the recovered connection observed (ss 475)");
    CHECK(Core.Counters.SsHubWarmResets == 1, "one warm reset charged (ss 335-336)");
    CHECK(WrongHost == 0, "each sleep with the host's handle");

    resetAll("SuperSpeed warm reset given up at 1,000 ms");
    hub = setHub(1, 4);
    P[2].St = XHCI_SSHUB_PORT_CONNECTION | XHCI_SSHUB_PORT_POWER |
              (XHCI_SSHUB_LINK_INACTIVE << XHCI_SSHUB_PORT_LINK_SHIFT);
    ResetReadsGiven = FOREVER;
    CHECK(HcdHubPortReset(&Core, hub, 2, &cls) == 0, "given up");
    wantReq(O_RT_PORT_IN, O_GET_STATUS, 0, 2, 4, "ss 427");
    wantReq(O_RT_PORT_OUT, O_SET_FEATURE, O_BH_PORT_RESET, 2, 0, "ss 449-452");
    wantSleep(O_RESET_FIRST, "ss 349");
    for (i = O_RESET_FIRST; i < O_WARM_WAIT; i += O_POLL_STEP) {
        wantReq(O_RT_PORT_IN, O_GET_STATUS, 0, 2, 4, "ss 352");
        wantSleep(O_POLL_STEP, "ss 359");
    }
    wantReq(O_RT_PORT_IN, O_GET_STATUS, 0, 2, 4, "the read at 1,000 ms, then given up (ss 356-357, 458)");
    expectLog();
}

/* Context: serialized work. Consume Changed before looking, as the worker
 * does. Cleared completion latches deliver no further interrupt. */
static ULONG recoveryPass(PHCD_HUB hub)
{
    XHCI_HUB_PORT_DECISION d;
    PHCD_PORT q;

    if ((hub->Changed & (1UL << 2)) == 0) {
        return 0;
    }
    hub->Changed &= ~(1UL << 2);
    q = HcdHubPort(&Core, hub, 2);
    CHECK(HcdHubPortLook(&Core, hub, 2, q->Enum.State, &d), "port read");
    if (q->HubSsRecover) {
        d.Connect = HcdSsHubPortRecover(&Core, hub, 2);
        q->HubSsRecover = 0;
    }
    return d.Connect;
}

static void testFlapRecovery(ULONG trained)
{
    PHCD_HUB hub;
    PHCD_PORT q;
    ULONG inactive;
    ULONG pass;

    resetAll(trained ? "hub trains then drops" : "hub reset fails immediately");
    hub = setHub(1, 4);
    q = HcdHubPort(&Core, hub, 2);
    setHubDev(&HubDev2, 3, 1, XHCI_PSIV_HS, CfgSingle, sizeof(CfgSingle), 1);
    Core.Hubs[1].Used = 1;
    Core.Hubs[1].Device = &HubDev2;
    Core.Hc.PortMap.Companion[4] = 1;
    Core.SsFlapFallback = 1;
    inactive = XHCI_SSHUB_PORT_CONNECTION | XHCI_SSHUB_PORT_POWER |
               (XHCI_SSHUB_LINK_INACTIVE << XHCI_SSHUB_PORT_LINK_SHIFT);
    P[2].St = inactive;
    P[2].Ch = XHCI_SSHUB_C_PORT_LINK_STATE;
    hub->Changed = 1UL << 2;
    if (trained) {
        CHECK(recoveryPass(hub), "first reset trains and offers a connect");
        CHECK(q->Link.WarmResets == 0 && q->Flap.Count == 1,
              "training refills only the consecutive reset budget");
        P[2].St = inactive;
        P[2].Ch = XHCI_SSHUB_C_PORT_LINK_STATE;
        hub->Changed |= 1UL << 2;
    }
    WarmFails = 1;
    CHECK(!recoveryPass(hub), "failed reset offers no connect");
    CHECK(P[2].Ch == 0, "completion latches cleared by the reset wait");
    CHECK(hub->Changed == (1UL << 2), "failed reset owes a fresh look");
    for (pass = 0; pass < 4; pass++) {
        (void)recoveryPass(hub);
    }
    CHECK(countReq(O_RT_PORT_OUT, O_SET_FEATURE, O_BH_PORT_RESET) == 3,
          "exactly three warm reset requests");
    CHECK(q->Flap.Count == 4, "each recovery outcome counted once");
    CHECK(countReq(O_RT_PORT_OUT, O_SET_FEATURE, O_PORT_LINK_STATE) == 1 &&
          XhciSsHubLinkState(P[2].St) == XHCI_SSHUB_LINK_DISABLED,
          "the fourth failure sends SS.Disabled");
    CHECK(hub->Changed == 0 && q->HubSsRearmWait != 0,
          "recovery ends and the existing re-arm owns the port");
}

static void testFlapTrainingTimeout(ULONG complete, ULONG fallback, ULONG reject)
{
    PHCD_HUB hub;
    PHCD_PORT q;

    resetAll(complete ? "hub reset completes after the wait" :
                       "hub reset never completes");
    hub = setHub(1, 4);
    q = HcdHubPort(&Core, hub, 2);
    setHubDev(&HubDev2, 3, 1, XHCI_PSIV_HS, CfgSingle, sizeof(CfgSingle), 1);
    Core.Hubs[1].Used = 1;
    Core.Hubs[1].Device = &HubDev2;
    Core.Hc.PortMap.Companion[4] = 1;
    Core.SsFlapFallback = fallback;
    P[2].St = XHCI_SSHUB_PORT_CONNECTION | XHCI_SSHUB_PORT_POWER |
              (XHCI_SSHUB_LINK_INACTIVE << XHCI_SSHUB_PORT_LINK_SHIFT);
    hub->Changed = 1UL << 2;
    ResetReadsGiven = FOREVER;
    CHECK(!recoveryPass(hub), "training offers no connect");
    CHECK(hub->Changed == (1UL << 2), "timeout owes a fresh look");
    CHECK(!recoveryPass(hub) && hub->Changed == (1UL << 2) && q->Flap.Count == 1,
          "the in-flight reset stays owed without a second charge");
    if (complete) {
        P[2].ResetReads = 0;
        CHECK(recoveryPass(hub), "late U0 offers a connect");
        CHECK(hub->Changed == 0 && q->Link.WarmResets == 0 && q->Flap.Count == 1,
              "late training completion refills the consecutive budget once");
        return;
    }
    CHECK(!recoveryPass(hub) && hub->Changed == (1UL << 2),
          "the second deferred training read stays owed");
    if (reject) {
        refuse(O_RT_PORT_OUT, O_SET_FEATURE, O_PORT_LINK_STATE,
               (XHCI_SSHUB_LINK_DISABLED << 8) | 2, 1, 1);
    }
    CHECK(!recoveryPass(hub) && hub->Changed == 0 &&
          q->HubSsResetChecks == 0 && q->Flap.Count == 1 &&
          countReq(O_RT_PORT_OUT, O_SET_FEATURE, O_BH_PORT_RESET) == 1,
          "the third deferred read retires the reset without sending another");
    if (!fallback) {
        CHECK(q->Flap.Stopped && Core.Counters.SsHubLinksGivenUp == 1 &&
              countReq(O_RT_PORT_OUT, O_SET_FEATURE, O_PORT_LINK_STATE) == 0,
              "training without fallback is given up once");
        return;
    }
    if (reject) {
        CHECK(hub->DisablePorts == (1UL << 2) && q->HubSsDisableTraining,
              "refused disable is owed and still eligible during training");
        Now += O_REARM_TICK;
        HcdHubCollect(&Core, hub);
    }
    CHECK(countReq(O_RT_PORT_OUT, O_SET_FEATURE, O_PORT_LINK_STATE) ==
              (reject ? 2UL : 1UL) &&
          XhciSsHubLinkState(P[2].St) == XHCI_SSHUB_LINK_DISABLED &&
          hub->DisablePorts == 0 && (hub->RearmPorts & (1UL << 2)) != 0,
          "persistent training reaches SS.Disabled and queues the re-arm");
    CHECK(q->HubSsDisableTraining == 0,
          "accepted disable retires training eligibility");
}

static void testFlapUnreadable(ULONG reads)
{
    PHCD_HUB hub;
    PHCD_PORT q;
    XHCI_HUB_PORT_DECISION d;
    ULONG i;

    resetAll("deferred hub reset status fails");
    hub = setHub(1, 4);
    q = HcdHubPort(&Core, hub, 2);
    P[2].St = XHCI_SSHUB_PORT_CONNECTION | XHCI_SSHUB_PORT_POWER |
              (XHCI_SSHUB_LINK_INACTIVE << XHCI_SSHUB_PORT_LINK_SHIFT);
    WarmFails = 1;
    hub->Changed = 1UL << 2;
    CHECK(!recoveryPass(hub) && hub->Changed == (1UL << 2),
          "failed completion owes a look after clearing its change bits");
    refuse(O_RT_PORT_IN, O_GET_STATUS, 0, 2, reads, 1);
    for (i = 0; i < reads; i++) {
        hub->Changed &= ~(1UL << 2);
        CHECK(!HcdHubPortLook(&Core, hub, 2, q->Enum.State, &d),
              "no port status was available");
        CHECK(q->HubSsResetChecks == 2UL - i &&
              hub->Changed == (i < 2 ? (1UL << 2) : 0UL),
              "the deferred continuation keeps its own bounded wakeup");
    }
    if (reads == 1) {
        WarmFails = 0;
        CHECK(recoveryPass(hub) && q->Link.WarmResets == 0 &&
              countReq(O_RT_PORT_OUT, O_SET_FEATURE, O_BH_PORT_RESET) == 2,
              "the next deferred look recovers without a status report");
    } else {
        CHECK(countReq(O_RT_PORT_OUT, O_SET_FEATURE, O_BH_PORT_RESET) == 1 &&
              countReq(O_RT_PORT_OUT, O_SET_FEATURE, O_PORT_LINK_STATE) == 0,
              "unreadable exhaustion takes no link action");
    }
}

static void testResetCancelsFlapLook(void)
{
    PHCD_HUB hub;
    PHCD_PORT q;
    ULONG cls;

    resetAll("a successful enumeration reset supersedes a deferred look");
    hub = setHub(1, 4);
    q = HcdHubPort(&Core, hub, 2);
    P[2].St = XHCI_SSHUB_PORT_CONNECTION | XHCI_SSHUB_PORT_POWER |
              (XHCI_SSHUB_LINK_INACTIVE << XHCI_SSHUB_PORT_LINK_SHIFT);
    WarmFails = 1;
    hub->Changed = 1UL << 2;
    CHECK(!recoveryPass(hub) && q->HubSsResetChecks != 0,
          "failed recovery schedules a deferred look");
    refuse(O_RT_PORT_OUT, O_SET_FEATURE, O_PORT_LINK_STATE,
           (XHCI_SSHUB_LINK_DISABLED << 8) | 2, 1, 1);
    HcdHubFlapSend(&Core, hub, 2, 1);
    CHECK(hub->DisablePorts == (1UL << 2) && q->HubSsDisableTraining,
          "a refused training disable is pending before reset");
    WarmFails = 0;
    CHECK(HcdHubPortReset(&Core, hub, 2, &cls) && cls == XHCI_SPEED_SUPER,
          "the later enumeration reset enables the port");
    CHECK(q->HubSsResetChecks == 0 && q->Link.WarmResets == 0,
          "successful reset cancels the older continuation");
    CHECK(hub->DisablePorts == 0 && q->HubSsDisableTraining == 0,
          "successful reset cancels the pending training disable");
    P[2].St = XHCI_SSHUB_PORT_CONNECTION | XHCI_SSHUB_PORT_POWER |
              (XHCI_SSHUB_LINK_POLLING << XHCI_SSHUB_PORT_LINK_SHIFT);
    Now += O_REARM_TICK;
    HcdHubCollect(&Core, hub);
    CHECK(countReq(O_RT_PORT_OUT, O_SET_FEATURE, O_PORT_LINK_STATE) == 1,
          "later training is not disabled by the cancelled send");
}

static void testFlapWindow(ULONG elapsed)
{
    PHCD_HUB hub;
    PHCD_PORT q;
    ULONG inactive;
    ULONG i;

    resetAll("hub flap window at 60 seconds");
    hub = setHub(1, 4);
    q = HcdHubPort(&Core, hub, 2);
    setHubDev(&HubDev2, 3, 1, XHCI_PSIV_HS, CfgSingle, sizeof(CfgSingle), 1);
    Core.Hubs[1].Used = 1;
    Core.Hubs[1].Device = &HubDev2;
    Core.Hc.PortMap.Companion[4] = 1;
    Core.SsFlapFallback = 1;
    inactive = XHCI_SSHUB_PORT_CONNECTION | XHCI_SSHUB_PORT_POWER |
               (XHCI_SSHUB_LINK_INACTIVE << XHCI_SSHUB_PORT_LINK_SHIFT);
    for (i = 0; i < 3; i++) {
        P[2].St = inactive;
        hub->Changed = 1UL << 2;
        CHECK(recoveryPass(hub) && q->Link.WarmResets == 0,
              "each previous reset trained and refilled the consecutive budget");
    }
    CHECK(q->Flap.Count == 3, "successful resets keep the flap count");
    Now = q->Flap.First * 100UL + elapsed;
    P[2].St = inactive;
    hub->Changed = 1UL << 2;
    if (elapsed < 60000UL) {
        CHECK(!recoveryPass(hub) && q->Flap.Count == 4 &&
              XhciSsHubLinkState(P[2].St) == XHCI_SSHUB_LINK_DISABLED,
              "one tolerance tick before expiry the fourth failure sends");
    } else {
        CHECK(recoveryPass(hub) && q->Flap.Count == 1 &&
              countReq(O_RT_PORT_OUT, O_SET_FEATURE, O_BH_PORT_RESET) == 4 &&
              countReq(O_RT_PORT_OUT, O_SET_FEATURE, O_PORT_LINK_STATE) == 0,
              "at expiry the first failure in the new window gets a reset");
    }
}

/* Context: serialized work. A deferred look uses the new port state. */
static void testFlapCancellation(ULONG link, ULONG connected)
{
    PHCD_HUB hub;
    PHCD_PORT q;

    resetAll(connected ? "hub port becomes disabled" : "hub port becomes empty");
    hub = setHub(1, 4);
    q = HcdHubPort(&Core, hub, 2);
    P[2].St = XHCI_SSHUB_PORT_CONNECTION | XHCI_SSHUB_PORT_POWER |
              (XHCI_SSHUB_LINK_INACTIVE << XHCI_SSHUB_PORT_LINK_SHIFT);
    WarmFails = 1;
    hub->Changed = 1UL << 2;
    CHECK(!recoveryPass(hub) && hub->Changed == (1UL << 2),
          "failed reset schedules a read");
    P[2].St = XHCI_SSHUB_PORT_POWER | (link << XHCI_SSHUB_PORT_LINK_SHIFT);
    if (connected) {
        P[2].St |= XHCI_SSHUB_PORT_CONNECTION;
    }
    CHECK(!recoveryPass(hub) && hub->Changed == 0 &&
          countReq(O_RT_PORT_OUT, O_SET_FEATURE, O_BH_PORT_RESET) == 1,
          "the new state ends recovery without another reset or a connect");
    CHECK(q->Flap.Count == connected, "empty alone resets the flap count");
}

/* Context: serialized work. The second sample can change after the look
 * that chose recovery and before the executor can issue the reset. */
static void testRecoveryPreflight(ULONG training, ULONG powered)
{
    PHCD_HUB hub;
    PHCD_PORT q;
    XHCI_HUB_PORT_DECISION d;
    ULONG up;

    resetAll("link state changes before a recovery reset");
    hub = setHub(1, 4);
    q = HcdHubPort(&Core, hub, 2);
    up = XHCI_SSHUB_PORT_CONNECTION | XHCI_SSHUB_PORT_POWER |
         XHCI_SSHUB_PORT_ENABLE;
    P[2].St = XHCI_SSHUB_PORT_CONNECTION | XHCI_SSHUB_PORT_POWER |
              (XHCI_SSHUB_LINK_INACTIVE << XHCI_SSHUB_PORT_LINK_SHIFT);
    CHECK(HcdHubPortLook(&Core, hub, 2, XHCI_ENUM_EMPTY, &d) &&
          q->HubSsRecover, "initial look calls for recovery");
    q->Link.WarmResets = 2;
    q->Link.GaveUp = 1;
    P[2].St = up;
    if (training) {
        P[2].St &= ~XHCI_SSHUB_PORT_ENABLE;
        P[2].St |= XHCI_SSHUB_LINK_POLLING << XHCI_SSHUB_PORT_LINK_SHIFT;
    }
    if (!powered) {
        P[2].St &= ~XHCI_SSHUB_PORT_POWER;
    }
    CHECK(HcdSsHubPortRecover(&Core, hub, 2) == ((!training && powered) ? 1UL : 0UL) &&
          countReq(O_RT_PORT_OUT, O_SET_FEATURE, O_BH_PORT_RESET) == 0 &&
          q->Flap.Count == 0, "preflight neither sends nor charges a reset");
    if (training && powered) {
        CHECK(q->HubSsResetChecks == 3 && hub->Changed == (1UL << 2),
              "preflight training owes a bounded look");
        CHECK(!recoveryPass(hub) && q->HubSsResetChecks == 2,
              "continued training spends one look");
        P[2].St = up;
        CHECK(recoveryPass(hub) && q->HubSsResetChecks == 0 && hub->Changed == 0,
              "an enabled link is found without another interrupt");
    } else {
        CHECK(q->HubSsResetChecks == 0 && hub->Changed == 0,
              "unpowered and already enabled samples owe no look");
    }
    CHECK(q->Link.WarmResets == (powered ? 0UL : 2UL) &&
          q->Link.GaveUp == (powered ? 0UL : 1UL), "enabled U0 alone refills the budget");
}

/* Context: serialized work. A port look can acknowledge the replacement
 * before the retry tick, so the look must also cancel the pending send. */
static void testTrainingDisableCancel(ULONG powered, ULONG tickFirst)
{
    PHCD_HUB hub;
    PHCD_PORT q;
    XHCI_HUB_PORT_DECISION d;

    resetAll("power loss or fresh connection cancels a training disable");
    hub = setHub(1, 4);
    q = HcdHubPort(&Core, hub, 2);
    refuse(O_RT_PORT_OUT, O_SET_FEATURE, O_PORT_LINK_STATE,
           (XHCI_SSHUB_LINK_DISABLED << 8) | 2, 1, 1);
    HcdHubFlapSend(&Core, hub, 2, 1);
    CHECK(hub->DisablePorts == (1UL << 2) && q->HubSsDisableTraining,
          "training disable is pending before the change");
    P[2].St = XHCI_SSHUB_PORT_CONNECTION |
              (XHCI_SSHUB_LINK_POLLING << XHCI_SSHUB_PORT_LINK_SHIFT);
    if (powered) {
        P[2].St |= XHCI_SSHUB_PORT_POWER;
        P[2].Ch = XHCI_SSHUB_C_PORT_CONNECTION;
    }
    if (!tickFirst) {
        CHECK(HcdHubPortLook(&Core, hub, 2, XHCI_ENUM_EMPTY, &d),
              "the port look consumes the change before the retry tick");
        CHECK(hub->DisablePorts == 0 && q->HubSsDisableTraining == 0,
              "the port look cancels the obsolete training disable");
    }
    Now += O_REARM_TICK;
    HcdHubCollect(&Core, hub);
    CHECK(hub->DisablePorts == 0 && q->HubSsDisableTraining == 0 &&
          countReq(O_RT_PORT_OUT, O_SET_FEATURE, O_PORT_LINK_STATE) == 1,
          "the retry tick leaves the obsolete disable cancelled");
}

static void testTrainingDisableFinish(ULONG link)
{
    PHCD_HUB hub;
    PHCD_PORT q;

    resetAll("training disable completes, ends or exhausts its attempts");
    hub = setHub(1, 4);
    q = HcdHubPort(&Core, hub, 2);
    P[2].St = XHCI_SSHUB_PORT_POWER | XHCI_SSHUB_PORT_CONNECTION |
              (link << XHCI_SSHUB_PORT_LINK_SHIFT);
    refuse(O_RT_PORT_OUT, O_SET_FEATURE, O_PORT_LINK_STATE,
           (XHCI_SSHUB_LINK_DISABLED << 8) | 2, XHCI_LINK_DISABLE_TRIES, 1);
    HcdHubFlapSend(&Core, hub, 2, 1);
    Now += O_REARM_TICK;
    HcdHubCollect(&Core, hub);
    Now += O_REARM_TICK;
    HcdHubCollect(&Core, hub);
    CHECK(hub->DisablePorts == 0 && q->HubSsDisableTraining == 0,
          "a finished send keeps no training eligibility");
    if (link == XHCI_SSHUB_LINK_POLLING) {
        CHECK(q->Flap.Stopped && countReq(O_RT_PORT_OUT, O_SET_FEATURE,
              O_PORT_LINK_STATE) == XHCI_LINK_DISABLE_TRIES,
              "persistent refusal exhausts the send budget");
    }
}

static void testTrainingExpiryHeld(void)
{
    PHCD_HUB hub;
    PHCD_PORT q;

    resetAll("a held location owns the port at training expiry");
    hub = setHub(1, 4);
    q = HcdHubPort(&Core, hub, 2);
    P[2].St = XHCI_SSHUB_PORT_POWER | XHCI_SSHUB_PORT_CONNECTION |
              (XHCI_SSHUB_LINK_POLLING << XHCI_SSHUB_PORT_LINK_SHIFT);
    hub->Changed = 1UL << 2;
    q->HubSsResetChecks = 1;
    HeldUnanswered = 1;
    CHECK(!recoveryPass(hub) && q->HubSsResetChecks == 0 && hub->Changed == 0 &&
          !q->Flap.Stopped && LogN == 1,
          "expiry leaves the location hold in charge with no link write");
}

/* ---- The re-arm ----------------------------------------------------- */

static void testRearm(void)
{
    PHCD_HUB hub;
    PHCD_PORT q;
    static const ULONG waits[] = { 2, 4, 8, 16, 32, 64, 64, 64 };
    static const ULONG rearms[] = { 1, 2, 3, 4, 5, 5, 5, 5 };
    ULONG i;
    ULONG t0;

    resetAll("a given-up SuperSpeed port re-armed two ticks later");
    hub = setHub(1, 4);
    q = HcdHubPort(&Core, hub, 3);
    t0 = Now;
    CHECK(HcdHubPortDisable(&Core, hub, 3) == 1, "disabled");
    wantReq(O_RT_PORT_OUT, O_SET_FEATURE, O_PORT_LINK_STATE, 3UL | (4UL << 8), 0,
            "PORT_LINK_STATE SS.Disabled, the state in wIndex 15:8 (rdcu 1263-1267)");
    expectLog();
    CHECK(q->HubSsRearmWait == 2 && q->HubSsRearms == 1, "its wait the first, 2 ticks (rdcu 1117)");
    CHECK(hub->RearmArmed && hub->RearmTimer.Due == t0 + O_REARM_TICK, "one tick armed on the core's clock (rdcu 1131)");
    Now = t0 + O_REARM_TICK - 1UL;
    LogN = 0;
    hcdHubRearmPorts(&Core, hub);
    CHECK(LogN == 0 && q->HubSsRearmWait == 2, "not due 1 ms before the tick");
    Now = t0 + O_REARM_TICK;
    hcdHubRearmPorts(&Core, hub);
    CHECK(LogN == 0 && q->HubSsRearmWait == 1, "the first tick: its wait counted down, nothing sent (rdcu 1219-1222)");
    CHECK(hub->RearmArmed && hub->RearmTimer.Due == t0 + 2UL * O_REARM_TICK, "the next tick armed (rdcu 1240-1242)");
    Now = t0 + 2UL * O_REARM_TICK;
    hcdHubRearmPorts(&Core, hub);
    WantN = 0;
    wantReq(O_RT_PORT_OUT, O_SET_FEATURE, O_PORT_LINK_STATE, 3UL | (5UL << 8), 0,
            "PORT_LINK_STATE RxDetect at the second tick (rdcu 1223-1227)");
    expectLog();
    CHECK(hub->RearmPorts == 0 && (hub->Changed & (1UL << 3)) != 0, "re-armed and to be looked at (rdcu 1233-1236)");
    CHECK(Core.SsHubPortsRearmed == 1, "counted");
    CHECK(!hub->RearmArmed, "no tick left armed");

    resetAll("the re-arm backoff and its cap");
    hub = setHub(1, 4);
    q = HcdHubPort(&Core, hub, 1);
    for (i = 0; i < sizeof(waits) / sizeof(waits[0]); i++) {
        hcdHubRearmBackoff(q);
        CHECK(q->HubSsRearmWait == waits[i], "2 doubled each time, capped at 64 (rdcu 1117-1122)");
        CHECK(q->HubSsRearms == rearms[i], "the doubling stops at the cap");
    }
}

/* ---- CLEAR_TT_BUFFER ------------------------------------------------- */

/* USB 2.0 Table 11-18 (11.24.2.3, printed page 424): Endpoint Number in
 * bits 3..0, Device Address 10..4, Endpoint Type 12..11, 14..13 reserved
 * and zero, Direction bit 15 (1 IN). Built here field by field. */
static ULONG ttValue(ULONG ep, ULONG address, ULONG type, ULONG in)
{
    return (ep & 0xFUL) | ((address & 0x7FUL) << 4) | ((type & 3UL) << 11) |
           (in ? 0x8000UL : 0UL);
}

static void setTt(PHCD_USB_DEVICE dev, ULONG multi)
{
    (VOID)setHub(0, 4);
    memset(dev, 0, sizeof(*dev));
    dev->SlotId = 7;
    dev->TtSlot = 2;
    dev->TtPort = 3;
    dev->TtMulti = multi;
    SlotCtx[7][3] = 0x25UL;         /* the address the xHC gave           */
}

static void testClearTt(void)
{
    static HCD_USB_DEVICE dev;

    resetAll("CLEAR_TT_BUFFER, a bulk IN endpoint behind a single TT");
    setTt(&dev, 0);
    HcdHubClearTt(&Core, &dev, 0x82, XHCI_HUB_TT_EP_BULK, 0);
    wantReq(O_RT_PORT_OUT, O_CLEAR_TT_BUFFER, ttValue(2, 0x25, 2, 1), 1, 0,
            "00100011B, CLEAR_TT_BUFFER, Table 11-18's wValue, TT_port 1 on a single TT (rdcu 1421-1433)");
    expectLog();
    CHECK(ttValue(2, 0x25, 2, 1) == 0x9252UL, "the field layout itself");
    CHECK(Core.TtBufferClears == 1, "counted");

    resetAll("CLEAR_TT_BUFFER, a bulk OUT endpoint behind a multi-TT hub");
    setTt(&dev, 1);
    HcdHubClearTt(&Core, &dev, 0x01, XHCI_HUB_TT_EP_BULK, 0);
    wantReq(O_RT_PORT_OUT, O_CLEAR_TT_BUFFER, ttValue(1, 0x25, 2, 0), 3, 0,
            "direction 0 for OUT; wIndex the TT port (rdcu 1431-1432)");
    expectLog();

    resetAll("CLEAR_TT_BUFFER, endpoint 0 at address 0");
    setTt(&dev, 0);
    HcdHubClearTt(&Core, &dev, 0x80, XHCI_HUB_TT_EP_CONTROL, 1);
    wantReq(O_RT_PORT_OUT, O_CLEAR_TT_BUFFER, ttValue(0, 0, 0, 0), 1, 0,
            "a control endpoint's direction 0 whatever its address says; address 0 (rdcu 1413-1424)");
    expectLog();

    resetAll("CLEAR_TT_BUFFER, an interrupt endpoint");
    setTt(&dev, 0);
    HcdHubClearTt(&Core, &dev, 0x83, 3, 0);
    CHECK(LogN == 0, "nothing sent for a periodic endpoint (rdcu 1421-1426)");

    resetAll("CLEAR_TT_BUFFER, refused then taken");
    setTt(&dev, 0);
    refuse(O_RT_PORT_OUT, O_CLEAR_TT_BUFFER, FOREVER, FOREVER, 1, 0);
    HcdHubClearTt(&Core, &dev, 0x82, XHCI_HUB_TT_EP_BULK, 0);
    CHECK(countReq(O_RT_PORT_OUT, O_CLEAR_TT_BUFFER, ttValue(2, 0x25, 2, 1)) == 2,
          "sent once more after a refusal short of a STALL (rdcu 1428-1436)");
    CHECK(Core.TtBufferClears == 1 && Core.TtBufferClearFailures == 0, "counted cleared");

    resetAll("CLEAR_TT_BUFFER, stalled");
    setTt(&dev, 0);
    refuse(O_RT_PORT_OUT, O_CLEAR_TT_BUFFER, FOREVER, FOREVER, 2, 1);
    HcdHubClearTt(&Core, &dev, 0x82, XHCI_HUB_TT_EP_BULK, 0);
    CHECK(countReq(O_RT_PORT_OUT, O_CLEAR_TT_BUFFER, ttValue(2, 0x25, 2, 1)) == 1,
          "a STALL is not sent again (rdcu 1434)");
    CHECK(Core.TtBufferClearFailures == 1, "counted failed (rdcu 1439)");
}

/* Two values compared at run time (the codes below are constants). */
static int same(ULONG a, ULONG b)
{
    return a == b;
}

/* The core's packer against Table 11-18, each field at its bounds, and
 * the oracle's codes against the core's. */
static void testTtFields(void)
{
    ULONG v;
    ULONG a;
    ULONG e;
    ULONG t;
    ULONG d;

    Case = "CLEAR_TT_BUFFER's wValue against USB 2.0 Table 11-18";
    for (a = 0; a <= 127; a += 127) {
        for (e = 0; e <= 15; e += 15) {
            for (t = 0; t <= 2; t += 2) {
                for (d = 0; d <= 1; d++) {
                    CHECK(XhciHubClearTtValue(a, e, t, d, &v) == 1, "taken");
                    CHECK((v & 0xFUL) == e, "Endpoint Number in 3..0");
                    CHECK(((v >> 4) & 0x7FUL) == a, "Device Address in 10..4");
                    CHECK(((v >> 11) & 3UL) == t, "Endpoint Type in 12..11");
                    CHECK((v & 0x6000UL) == 0, "14..13 reserved, zero");
                    CHECK(((v >> 15) & 1UL) == d, "Direction in 15, 1 IN");
                    CHECK(v == ttValue(e, a, t, d), "the whole word");
                }
            }
        }
    }
    CHECK(!XhciHubClearTtValue(128, 0, 2, 0, &v), "an address past 7 bits refused");
    CHECK(!XhciHubClearTtValue(1, 16, 2, 0, &v), "an endpoint past 4 bits refused");
    CHECK(!XhciHubClearTtValue(1, 1, 1, 0, &v), "isochronous refused (non-periodic only)");
    CHECK(!XhciHubClearTtValue(1, 1, 3, 0, &v), "interrupt refused (non-periodic only)");
    CHECK(XhciHubClearTtPort(0, 5) == 1 && XhciHubClearTtPort(1, 5) == 5,
          "wIndex: 1 on a single TT, the TT's port on a TT per port");

    Case = "the oracle's codes against the core's and USB 2.0 Tables 11-15 to 11-17";
    CHECK(same(XHCI_HUB_RT_PORT_OUT, O_RT_PORT_OUT) && same(XHCI_HUB_RT_PORT_IN, O_RT_PORT_IN) &&
          same(XHCI_HUB_RT_HUB_IN, O_RT_HUB_IN) && same(XHCI_HUB_RT_HUB_OUT, O_RT_HUB_OUT) &&
          same(XHCI_HUB_RT_INTERFACE, O_RT_IFACE_OUT),
          "request types 00100011B, 10100011B, 10100000B, 00100000B, SET_INTERFACE's");
    CHECK(same(XHCI_HUB_REQ_CLEAR_TT_BUFFER, O_CLEAR_TT_BUFFER) &&
          same(XHCI_HUB_REQ_GET_STATUS, O_GET_STATUS) &&
          same(XHCI_HUB_REQ_CLEAR_FEATURE, O_CLEAR_FEATURE) &&
          same(XHCI_HUB_REQ_SET_FEATURE, O_SET_FEATURE) &&
          same(XHCI_HUB_REQ_GET_DESCRIPTOR, O_GET_DESCRIPTOR) &&
          same(XHCI_HUB_REQ_SET_CONFIG, O_SET_CONFIG) &&
          same(XHCI_HUB_REQ_SET_INTERFACE, O_SET_INTERFACE),
          "request codes 8, 0, 1, 3, 6 (Table 11-16) and the standard 9, 11");
    CHECK(same(XHCI_HUB_FEAT_PORT_ENABLE, O_PORT_ENABLE) &&
          same(XHCI_HUB_FEAT_PORT_SUSPEND, O_PORT_SUSPEND) &&
          same(XHCI_HUB_FEAT_PORT_RESET, O_PORT_RESET) &&
          same(XHCI_HUB_FEAT_PORT_POWER, O_PORT_POWER) &&
          same(XHCI_HUB_FEAT_C_PORT_CONNECTION, O_C_PORT_CONNECTION) &&
          same(XHCI_HUB_FEAT_C_PORT_SUSPEND, O_C_PORT_SUSPEND) &&
          same(XHCI_HUB_FEAT_C_PORT_RESET, O_C_PORT_RESET),
          "port selectors 1, 2, 4, 8, 16, 18, 20 (Table 11-17)");
    CHECK(same(XHCI_SSHUB_REQ_SET_HUB_DEPTH, O_SET_HUB_DEPTH) &&
          same(XHCI_SSHUB_FEAT_BH_PORT_RESET, O_BH_PORT_RESET) &&
          same(XHCI_SSHUB_FEAT_C_BH_PORT_RESET, O_C_BH_PORT_RESET) &&
          same(XHCI_SSHUB_FEAT_PORT_LINK_STATE, O_PORT_LINK_STATE),
          "the SuperSpeed codes the oracle uses (not read against USB 3.2 here)");
}

/* ---- The status-change transfer retired ----------------------------- */

static void testRetired(void)
{
    resetAll("the status-change transfer retired");
    memset(&HubDev, 0, sizeof(HubDev));
    HubDev.HubXferArmed = 1;
    HcdHubXferRetired(&Core, &HubDev);
    CHECK(HubDev.HubXferArmed == 0 && HubDev.HubXferDone == 1, "marked retired (rdcu 1458-1459)");
    want(EV_WAKE, 0, 0, 0, 0, 0, "the thread woken (rdcu 1460)");
    expectLog();
    CHECK(WrongHost == 0, "RdcuSvcWakeWork with the host's handle");
}

/* ---- The fake endpoint itself ---------------------------------------- */

static void testFake(void)
{
    ULONG bytes;
    ULONG stalled;
    char what[400];

    resetAll("the fake endpoint 0");
    P[1].St = 0x0103UL;
    P[1].Ch = 0x0011UL;
    CHECK(HcdThreadControlEx(&Core, &HubDev, 0xA3, 0, 0, 1, 4, &bytes, &stalled) == 1 &&
          bytes == 4, "GET_STATUS answered, 4 bytes");
    CHECK(Scratch[0] == 0x03 && Scratch[1] == 0x01 && Scratch[2] == 0x11 && Scratch[3] == 0,
          "wPortStatus then wPortChange, little-endian, in the scratch");
    CHECK(HcdThreadControl(&Core, &HubDev, 0x23, 1, 16, 1, 0, &bytes) == 1 &&
          P[1].Ch == 0x0010UL, "ClearPortFeature(C_PORT_CONNECTION) taken by the model");
    refuse(0x23, 3, 8, 2, 1, 1);
    CHECK(!HcdThreadControlEx(&Core, &HubDev, 0x23, 3, 8, 2, 0, &bytes, &stalled) && stalled,
          "a scripted refusal, stalled");
    CHECK(HcdThreadControlEx(&Core, &HubDev, 0x23, 3, 8, 2, 0, &bytes, &stalled) && !stalled,
          "taken once the refusal is spent");
    CHECK(LogN == 4 && Log[0].A == 0xA3 && Log[0].D == 1 && Log[0].E == 4 &&
          Log[1].C == 16 && Log[3].B == 3, "each request recorded with its five fields");
    (VOID)RdcuSvcSleep((RDCU_HOST *)HOST, 7);
    CHECK(Now == 1007UL && LogN == 5 && Log[4].Kind == EV_SLEEP && Log[4].A == 7,
          "a sleep recorded and the clock moved by it");
    CHECK(WrongHost == 0, "the host's handle taken");
    (VOID)RdcuSvcSleep(NULL, 1);
    CHECK(WrongHost == 1, "a sleep with another handle seen");
    WrongHost = 0;
    WantN = 0;
    LogN = 1;
    Log[0].Kind = EV_SLEEP;
    Log[0].A = 7;
    Log[0].B = Log[0].C = Log[0].D = Log[0].E = 0;
    wantSleep(7, "the comparer's own row");
    CHECK(!diffLog(what), "a log equal to its oracle agrees");
    WantN = 0;
    wantSleep(8, "the comparer's own row");
    CHECK(diffLog(what), "a row that differs is found");
    WantN = 0;
    wantSleep(7, "the comparer's own row");
    wantSleep(7, "a row more");
    CHECK(diffLog(what), "a row missing is found");
}

/* Context: host test work, no lock held. */
static void testFrozenClock(void)
{
    PHCD_HUB hub;
    ULONG cls;

    resetAll("frozen hub debounce");
    hub = setHub(0, 4);
    Frozen = 1;
    ClockReadsLeft = 2000;
    FlapForever = 1;
    CHECK(HcdHubPortDebounce(&Core, hub, 2) == 0 && P[2].Reads == 622UL,
          "bouncing port times out after the 25 ms poll cap");

    resetAll("frozen hub resume");
    hub = setHub(0, 4);
    Frozen = 1;
    ClockReadsLeft = 1000;
    P[1].St = XHCI_HUB_PORT_CONNECTION | XHCI_HUB_PORT_ENABLE |
              XHCI_HUB_PORT_SUSPEND | XHCI_HUB_PORT_POWER;
    ResumeStuck = 1;
    CHECK(HcdHubPortReset(&Core, hub, 1, &cls) == 0 && P[1].Reads == 424UL,
          "a suspended port whose resume times out is not reset");
    Frozen = 0;
}

/* Context: host test thread, serialized hub work with the lock released. */
static void testHubSlotReuse(void)
{
    PHCD_HUB hub;
    PHCD_PORT port;
    ULONG n;

    resetAll("0114: hub slot reuse clears withdrawal waits");
    hub = setHub(0, 4);
    HcdHubForget(&Core, hub);
    /* Seed every backing port, including those beyond the old hub's count. */
    for (n = 1; n <= HCD_HUB_MAX_PORTS; n++) {
        port = HcdHubPort(&Core, hub, n);
        port->AwaitSerial = n;
        port->AwaitHub = &Core.Hubs[1];
    }
    HcdHubFree(&Core, hub);
    CHECK(!hub->Used, "the freed hub slot is available");
    for (n = 1; n <= HCD_HUB_MAX_PORTS; n++) {
        port = HcdHubPort(&Core, hub, n);
        CHECK(!port->AwaitSerial && !port->AwaitHub,
              "free clears both waits on every backing port");
    }

    setHubDev(&HubDev2, 3, 1, XHCI_PSIV_HS, CfgSingle, sizeof(CfgSingle), 1);
    setHubDesc(4, 50);
    CHECK(HcdHubStart(&Core, &Core.Ports[0], &HubDev2) == 1 && HubDev2.Hub == hub,
          "the next hub starts in the freed slot");
}

int main(void)
{
    testFake();
    testTtFields();
    testBringUp2();
    testBringUpSs();
    testDebounce();
    testFrozenClock();
    testReset2();
    testResume();
    testWarmReset();
    testFlapRecovery(0);
    testFlapRecovery(1);
    testFlapTrainingTimeout(1, 1, 0);
    testFlapTrainingTimeout(0, 1, 0);
    testFlapTrainingTimeout(0, 1, 1);
    testFlapTrainingTimeout(0, 0, 0);
    testFlapUnreadable(1);
    testFlapUnreadable(3);
    testResetCancelsFlapLook();
    testRecoveryPreflight(1, 1);
    testRecoveryPreflight(1, 0);
    testRecoveryPreflight(0, 1);
    testTrainingDisableCancel(0, 0);
    testTrainingDisableCancel(1, 0);
    testTrainingDisableCancel(0, 1);
    testTrainingDisableCancel(1, 1);
    testTrainingDisableFinish(XHCI_SSHUB_LINK_DISABLED);
    testTrainingDisableFinish(XHCI_SSHUB_LINK_U0);
    testTrainingDisableFinish(XHCI_SSHUB_LINK_POLLING);
    testTrainingExpiryHeld();
    testFlapWindow(59900UL);
    testFlapWindow(60000UL);
    testFlapCancellation(XHCI_SSHUB_LINK_RX_DETECT, 0);
    testFlapCancellation(XHCI_SSHUB_LINK_DISABLED, 1);
    testRearm();
    testClearTt();
    testRetired();
    testHubSlotReuse();
    CHECK(WrongHost == 0, "every host call of the case with the host's handle");
    Case = "the calls no case reaches";
    CHECK(Stray == 0, "no stray call of what the moved files call beyond the cases");
    if (Fails != 0) {
        printf("test_xhci_hubctl: %d failure(s)\n", Fails);
        return 1;
    }
    printf("test_xhci_hubctl: all passed\n");
    return 0;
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

/* Context: any. The fixture's clock advances on its scripted waits. */
void RdcuSvcStall(RDCU_U32 us)
{
    (void)us;
}

#include "wait_log_fake.h"
