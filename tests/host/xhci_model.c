/*
 * xhci_model.c - the controller and device model of xhci_model.h. Section
 * numbers are xHCI 1.2's; the descriptors are USB 3.2's, chapter 9.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <string.h>

#include "fakehost.h"
#include "xhci_model.h"

/* Register offsets (5.3 to 5.5). */
#define CAPLEN          0x20UL
#define OP_USBCMD       (CAPLEN + 0x00UL)
#define OP_USBSTS       (CAPLEN + 0x04UL)
#define OP_PAGESIZE     (CAPLEN + 0x08UL)
#define OP_CRCR         (CAPLEN + 0x18UL)
#define OP_DCBAAP       (CAPLEN + 0x30UL)
#define OP_CONFIG       (CAPLEN + 0x38UL)
#define OP_PORTSC       (CAPLEN + 0x400UL)
#define EXTCAP          0x500UL
#define DBOFF           0x800UL
#define RTSOFF          0x1000UL
#define IR0             (RTSOFF + 0x20UL)
#define PORTS           2
#define SS_PORT         2               /* port 1 is the USB 2.0 one */

#define CMD_RS          0x1UL
#define CMD_HCRST       0x2UL
#define CMD_INTE        0x4UL
#define STS_HCH         0x1UL
#define STS_EINT        0x8UL
#define STS_PCD         0x10UL

#define PSC_CCS         0x00000001UL
#define PSC_PED         0x00000002UL
#define PSC_PR          0x00000010UL
#define PSC_PLS         0x000001E0UL
#define PSC_PP          0x00000200UL
#define PSC_CSC         0x00020000UL
#define PSC_PRC         0x00200000UL
#define PSC_CHANGES     0x00FE0000UL
#define PSC_WPR         0x80000000UL

#define TRB_NORMAL      1
#define TRB_SETUP       2
#define TRB_DATA        3
#define TRB_STATUS      4
#define TRB_LINK        6
#define EV_TRANSFER     32
#define EV_COMMAND      33
#define EV_PORT         34

#define EPS_DISABLED    0
#define EPS_RUNNING     1
#define EPS_HALTED      2
#define EPS_STOPPED     3
#define SLOT_DEFAULT    1
#define SLOT_ADDRESSED  2
#define SLOT_CONFIGURED 3

#define CC_SHORT        13
#define CC_STALL        6
#define CC_NOT_ENABLED  12
#define CC_CONTEXT      19
#define CC_RING_STOPPED 24
#define CC_ABORTED      25

typedef struct {
    RDCU_U32 Deq;
    RDCU_U32 Dcs;
    RDCU_U32 Armed;
    RDCU_U32 Doorbells;
} MSTREAM;

typedef struct {
    int Enabled;
    int Rung;                   /* a doorbell owed to a ring of its own */
    RDCU_U32 Streams;           /* entries in the stream array, 0 none */
    RDCU_DEVADDR Array;
    RDCU_U32 Deq;
    RDCU_U32 Dcs;
    MSTREAM S[MODEL_STREAMS];
} MEP;

MODEL_COMMAND ModelLog[MODEL_LOG];
int ModelLogCount;
int ModelFaults;
char ModelFaultText[128];
int ModelResets;
int ModelAborts;
RDCU_U32 ModelHangType;
int ModelHangCount;
RDCU_U32 ModelHungPointer;
int ModelAbortDead;
RDCU_U32 ModelRefuseType;
RDCU_U32 ModelRefuseCode;
int ModelStallClear;
int ModelClears;
RDCU_U32 ModelMaxPsa;
RDCU_U8 ModelMaxStreams;
RDCU_U32 ModelActiveStream;
RDCU_U32 ModelLateCode;
RDCU_U32 ModelLatePointer;
MODEL_COMMAND_HOOK ModelCommandHook;
void (*ModelResetHook)(void);

static RDCU_U32 UsbCmd, UsbSts, Config, Iman, Erstsz, DnCtrl;
static RDCU_U32 CrPtr, CrCycle, Dcbaap, Erstba, Erdp;
static int CrRunning, CrHung, CmdOwed;
static RDCU_U32 Portsc[PORTS + 1];
static int Connected;
static RDCU_U32 EvIndex, EvCycle;
static int SlotOn;                      /* one device: slot 1 */
static MEP Ep[MODEL_EPS];
static RDCU_U8 Setup[8];
static const RDCU_U8 *CtlData;
static RDCU_U32 CtlLeft;

static const RDCU_U8 DevDesc[18] = {
    18, 1, 0x00, 0x03, 0, 0, 0, 9, 0x34, 0x12, 0x78, 0x56, 0x00, 0x01, 0, 0, 0, 1
};
static RDCU_U8 ConfigDesc[44] = {
    9, 2, 44, 0, 1, 1, 0, 0x80, 50,
    9, 4, 0, 0, 2, 8, 6, 0x62, 0,
    7, 5, 0x81, 2, 0x00, 0x04, 0,
    6, 0x30, 0, 2, 0, 0,                /* companion: 4 streams */
    7, 5, 0x02, 2, 0x00, 0x04, 0,
    6, 0x30, 0, 2, 0, 0
};
static const RDCU_U8 BosDesc[22] = {
    5, 15, 22, 0, 2,
    7, 16, 2, 0x02, 0, 0, 0,
    10, 16, 3, 0, 0x0E, 0, 1, 10, 0xFF, 0x07
};

static void fault(const char *what, RDCU_U32 value)
{
    if (ModelFaults == 0) {
        sprintf(ModelFaultText, "%s 0x%08lX", what, (unsigned long)value);
    }
    ModelFaults++;
}

static volatile RDCU_U32 *mem(RDCU_U32 addr, RDCU_U32 bytes)
{
    static RDCU_U32 sink[64];
    void *p = FhDmaCpu((RDCU_DEVADDR)addr, bytes);

    if (p == RDCU_NULL) {
        fault("access to memory not held", addr);
        memset(sink, 0, sizeof(sink));
        return sink;
    }
    return (volatile RDCU_U32 *)p;
}

/* ---- Events (4.9.4) ------------------------------------------------- */

static void postEvent(RDCU_U32 d0, RDCU_U32 d2, RDCU_U32 control)
{
    volatile RDCU_U32 *seg;
    volatile RDCU_U32 *trb;
    RDCU_U32 base, size;

    if ((UsbCmd & CMD_RS) == 0 || Erstba == 0 || Erstsz == 0) {
        return;
    }
    seg = mem(Erstba, 16);
    base = seg[0];
    size = seg[2] & 0xFFFFUL;
    if (size == 0) {
        return;
    }
    if (EvIndex >= size) {
        EvIndex = 0;
        EvCycle ^= 1;
    }
    trb = mem(base + EvIndex * 16, 16);
    trb[0] = d0;
    trb[1] = 0;
    trb[2] = d2;
    trb[3] = control | EvCycle;
    EvIndex++;
    Iman |= 1;
    UsbSts |= STS_EINT;
}

static void portEvent(int port)
{
    UsbSts |= STS_PCD;
    postEvent((RDCU_U32)port << 24, (RDCU_U32)MODEL_CC_SUCCESS << 24,
              (RDCU_U32)EV_PORT << 10);
}

void ModelPostTransfer(RDCU_U32 pointer, RDCU_U32 code, RDCU_U32 residual,
                       RDCU_U32 dci)
{
    postEvent(pointer, (code << 24) | (residual & 0xFFFFFFUL),
              ((RDCU_U32)EV_TRANSFER << 10) | (dci << 16) | (1UL << 24));
}

/* ---- Contexts (6.2, 32-byte) ---------------------------------------- */

static RDCU_U32 outputContext(void)
{
    if (Dcbaap == 0) {
        fault("no device context base array", 0);
        return 0;
    }
    return mem(Dcbaap + 8, 8)[0] & ~0x3FUL;
}

static volatile RDCU_U32 *epContext(RDCU_U32 dci)
{
    return mem(outputContext() + dci * 32, 32);
}

static void setState(RDCU_U32 dci, RDCU_U32 state)
{
    volatile RDCU_U32 *c = epContext(dci);

    c[0] = (c[0] & ~7UL) | state;
}

static void setSlotState(RDCU_U32 state)
{
    volatile RDCU_U32 *c = mem(outputContext(), 32);

    c[3] = (c[3] & 0x07FFFFFFUL) | (state << 27);
}

RDCU_U32 ModelEndpointState(RDCU_U32 dci)
{
    return SlotOn ? (epContext(dci)[0] & 7UL) : 0;
}

static void copyContext(RDCU_U32 to, RDCU_U32 from)
{
    volatile RDCU_U32 *d = mem(to, 32);
    volatile RDCU_U32 *s = mem(from, 32);
    int i;

    for (i = 0; i < 8; i++) {
        d[i] = s[i];
    }
}

/* One endpoint added by Address Device, Configure or Evaluate Context. */
static void addEndpoint(RDCU_U32 input, RDCU_U32 dci)
{
    volatile RDCU_U32 *c;
    MEP *e = &Ep[dci];
    RDCU_U32 pstreams;
    RDCU_U32 id;

    copyContext(outputContext() + dci * 32, input + 32 * (dci + 1));
    memset(e, 0, sizeof(*e));
    e->Enabled = 1;
    c = epContext(dci);
    pstreams = (c[0] >> 10) & 0x1FUL;
    if (pstreams != 0) {
        e->Streams = 1UL << (pstreams + 1);
        e->Array = c[2] & ~0xFUL;
        for (id = 1; id < e->Streams && id < MODEL_STREAMS; id++) {
            volatile RDCU_U32 *s = mem((RDCU_U32)e->Array + id * 16, 16);

            if (((s[0] >> 1) & 7UL) != 0) {
                e->S[id].Deq = s[0] & ~0xFUL;
                e->S[id].Dcs = s[0] & 1UL;
            }
        }
    } else {
        e->Deq = c[2] & ~0xFUL;
        e->Dcs = c[2] & 1UL;
    }
    setState(dci, EPS_RUNNING);
}

static void dropEndpoint(RDCU_U32 dci)
{
    memset(&Ep[dci], 0, sizeof(Ep[dci]));
    setState(dci, EPS_DISABLED);
}

/* ---- Transfer rings (4.9.2) ----------------------------------------- */

/* Past any Link TRB at *deq; 1 when the TRB there is the controller's. */
static int ringPeek(RDCU_U32 *deq, RDCU_U32 *dcs)
{
    volatile RDCU_U32 *t;
    int hops;

    for (hops = 0; hops < 4; hops++) {
        if (*deq == 0) {
            return 0;
        }
        t = mem(*deq, 16);
        if ((t[3] & 1UL) != *dcs) {
            return 0;
        }
        if (((t[3] >> 10) & 0x3FUL) != TRB_LINK) {
            return 1;
        }
        if ((t[3] & 2UL) != 0) {
            *dcs ^= 1;
        }
        *deq = t[0] & ~0xFUL;
    }
    return 0;
}

static void writeStreamContext(MEP *e, RDCU_U32 id)
{
    volatile RDCU_U32 *s = mem((RDCU_U32)e->Array + id * 16, 16);

    s[0] = e->S[id].Deq | (1UL << 1) | e->S[id].Dcs;
    s[1] = 0;
}

RDCU_U32 ModelSlot(void)
{
    return SlotOn ? 1 : 0;
}

RDCU_DEVADDR ModelStreamArray(void)
{
    return Ep[3].Enabled ? Ep[3].Array : 0;
}

RDCU_U32 ModelStreamTd(RDCU_U32 stream)
{
    RDCU_U32 deq, dcs;

    if (!Ep[3].Enabled || stream >= MODEL_STREAMS) {
        return 0;
    }
    deq = Ep[3].S[stream].Deq;
    dcs = Ep[3].S[stream].Dcs;
    return ringPeek(&deq, &dcs) ? deq : 0;
}

RDCU_U32 ModelStreamDoorbells(RDCU_U32 stream)
{
    return Ep[3].S[stream].Doorbells;
}

int ModelCompleteStream(RDCU_U32 stream, RDCU_U8 seed)
{
    MEP *e = &Ep[3];
    MSTREAM *s;
    volatile RDCU_U32 *t;
    RDCU_U32 deq, dcs, length, moved, last, chain, i;
    RDCU_U8 *data;

    if (!e->Enabled || stream >= MODEL_STREAMS) {
        return 0;
    }
    s = &e->S[stream];
    if (stream == 0) {
        if (e->Streams != 0) {
            return 0;
        }
        s->Deq = e->Deq;
        s->Dcs = e->Dcs;
    }
    if (!s->Armed || (epContext(3)[0] & 7UL) != EPS_RUNNING) {
        return 0;
    }
    deq = s->Deq;
    dcs = s->Dcs;
    moved = 0;
    for (;;) {
        if (!ringPeek(&deq, &dcs)) {
            return 0;
        }
        t = mem(deq, 16);
        length = t[2] & 0x1FFFFUL;
        chain = t[3] & 0x10UL;
        if (((t[3] >> 10) & 0x3FUL) == TRB_NORMAL && length != 0) {
            data = (RDCU_U8 *)mem(t[0], length);
            if (FhDmaCpu((RDCU_DEVADDR)t[0], length) != RDCU_NULL) {
                for (i = 0; i < length; i++) {
                    data[i] = (RDCU_U8)(seed + moved + i);
                }
            }
            moved += length;
        }
        last = deq;
        deq += 16;
        if (!chain) {
            break;
        }
    }
    s->Deq = deq;
    s->Dcs = dcs;
    if (stream == 0) {
        e->Deq = deq;
        e->Dcs = dcs;
    } else {
        writeStreamContext(e, stream);
    }
    ModelPostTransfer(last, MODEL_CC_SUCCESS, 0, 3);
    return 1;
}

/* ---- Endpoint 0 (4.11.2.2) ------------------------------------------ */

static void controlRequest(void)
{
    RDCU_U32 value = (RDCU_U32)Setup[2] | ((RDCU_U32)Setup[3] << 8);
    RDCU_U32 want = (RDCU_U32)Setup[6] | ((RDCU_U32)Setup[7] << 8);
    static const RDCU_U8 zero[4] = { 0, 0, 0, 0 };

    CtlData = RDCU_NULL;
    CtlLeft = 0;
    if (Setup[0] == 0x02 && Setup[1] == 1) {
        ModelClears++;
    }
    if ((Setup[0] & 0x80) == 0) {
        return;                         /* SET_* requests: accepted */
    }
    if (Setup[1] == 6 && (value >> 8) == 1) {
        CtlData = DevDesc;
        CtlLeft = sizeof(DevDesc);
    } else if (Setup[1] == 6 && (value >> 8) == 2) {
        ConfigDesc[28] = ModelMaxStreams;
        CtlData = ConfigDesc;
        CtlLeft = sizeof(ConfigDesc);
    } else if (Setup[1] == 6 && (value >> 8) == 15) {
        CtlData = BosDesc;
        CtlLeft = sizeof(BosDesc);
    } else if (Setup[1] == 0) {
        CtlData = zero;
        CtlLeft = 2;
    } else {
        fault("request the model has no answer for",
              ((RDCU_U32)Setup[1] << 16) | value);
    }
    if (CtlLeft > want) {
        CtlLeft = want;
    }
}

static void runEp0(void)
{
    MEP *e = &Ep[1];
    volatile RDCU_U32 *t;
    RDCU_U32 type, length, n, i;
    RDCU_U8 *data;

    if (!e->Enabled || (epContext(1)[0] & 7UL) != EPS_RUNNING) {
        return;
    }
    while (ringPeek(&e->Deq, &e->Dcs)) {
        t = mem(e->Deq, 16);
        type = (t[3] >> 10) & 0x3FUL;
        length = t[2] & 0x1FFFFUL;
        if (type == TRB_SETUP) {
            for (i = 0; i < 4; i++) {
                Setup[i] = (RDCU_U8)(t[0] >> (8 * i));
                Setup[4 + i] = (RDCU_U8)(t[1] >> (8 * i));
            }
            controlRequest();
        } else if (type == TRB_DATA || type == TRB_NORMAL) {
            n = length < CtlLeft ? length : CtlLeft;
            if (n != 0) {
                data = (RDCU_U8 *)mem(t[0], n);
                if (FhDmaCpu((RDCU_DEVADDR)t[0], n) != RDCU_NULL) {
                    memcpy(data, CtlData, n);
                }
                CtlData += n;
                CtlLeft -= n;
            }
            if (n < length && (t[3] & 0x24UL) != 0) {
                ModelPostTransfer(e->Deq, CC_SHORT, length - n, 1);
            } else if ((t[3] & 0x20UL) != 0) {
                ModelPostTransfer(e->Deq, MODEL_CC_SUCCESS, 0, 1);
            }
        } else if (type == TRB_STATUS && ModelStallClear &&
                   Setup[0] == 0x02 && Setup[1] == 1) {
            /* A STALL halts the endpoint on the TD (4.8.3). */
            ModelStallClear = 0;
            setState(1, EPS_HALTED);
            ModelPostTransfer(e->Deq, CC_STALL, 0, 1);
            return;
        } else if ((t[3] & 0x20UL) != 0) {
            ModelPostTransfer(e->Deq, MODEL_CC_SUCCESS, 0, 1);
        }
        e->Deq += 16;
    }
}

/* ---- Commands (4.6) ------------------------------------------------- */

static void stopEndpoint(RDCU_U32 dci)
{
    MEP *e = &Ep[dci];
    RDCU_U32 id, deq, dcs, stream;
    volatile RDCU_U32 *t;

    stream = ModelActiveStream;
    if (e->Streams != 0 && stream != 0 && stream < MODEL_STREAMS) {
        deq = e->S[stream].Deq;
        dcs = e->S[stream].Dcs;
        if (ringPeek(&deq, &dcs)) {
            /* Stopped with nothing moved: the event names the TRB, its
             * whole length outstanding (4.6.9). */
            t = mem(deq, 16);
            e->S[stream].Deq = deq;
            e->S[stream].Dcs = dcs;
            writeStreamContext(e, stream);
            ModelPostTransfer(deq, MODEL_CC_STOPPED, t[2] & 0x1FFFFUL, dci);
        }
    }
    for (id = 0; id < MODEL_STREAMS; id++) {
        e->S[id].Armed = 0;
    }
    setState(dci, EPS_STOPPED);
}

/* Whether a running endpoint owes a TD on any ring of its. */
static int owesTd(RDCU_U32 dci)
{
    MEP *e = &Ep[dci];
    RDCU_U32 id, deq, dcs;

    for (id = 1; id < e->Streams && id < MODEL_STREAMS; id++) {
        deq = e->S[id].Deq;
        dcs = e->S[id].Dcs;
        if (ringPeek(&deq, &dcs)) {
            return 1;
        }
    }
    deq = e->Deq;
    dcs = e->Dcs;
    return e->Streams == 0 && ringPeek(&deq, &dcs);
}

/*
 * What software owes the controller before two commands, looked at as each is
 * taken, whatever it then comes to. Configure Endpoint: an endpoint dropped,
 * a deconfigure's included, is not Running. 4.6.6 also allows a Running one
 * that is idle; the model does not, as the core stops every endpoint it
 * drops. Disable Slot: no endpoint is Running with a TD on a ring of its; a
 * Running one that is idle is allowed (4.6.4).
 */
static void preconditions(const volatile RDCU_U32 *trb, RDCU_U32 type)
{
    RDCU_U32 dci, drop;

    if (!SlotOn) {
        return;
    }
    if (type == MODEL_CMD_CONFIGURE) {
        drop = (trb[3] & (1UL << 9)) != 0
                   ? 0xFFFFFFFCUL : mem(trb[0] & ~0xFUL, 32)[0];
        for (dci = 2; dci < MODEL_EPS; dci++) {
            if ((drop & (1UL << dci)) != 0 && Ep[dci].Enabled &&
                (epContext(dci)[0] & 7UL) == EPS_RUNNING) {
                fault("Configure Endpoint drops a running endpoint", dci);
            }
        }
    } else if (type == MODEL_CMD_DISABLE_SLOT) {
        for (dci = 1; dci < MODEL_EPS; dci++) {
            if (Ep[dci].Enabled &&
                (epContext(dci)[0] & 7UL) == EPS_RUNNING && owesTd(dci)) {
                fault("Disable Slot with work on a running endpoint", dci);
            }
        }
    }
}

static RDCU_U32 command(const volatile RDCU_U32 *trb, MODEL_COMMAND *c)
{
    RDCU_U32 type = c->Type;
    RDCU_U32 input = trb[0] & ~0xFUL;
    volatile RDCU_U32 *icc;
    RDCU_U32 dci, state;

    if (type == MODEL_CMD_NOOP) {
        return MODEL_CC_SUCCESS;
    }
    if (type == MODEL_CMD_ENABLE_SLOT) {
        if (SlotOn) {
            return 9;                   /* No Slots Available */
        }
        SlotOn = 1;
        memset(Ep, 0, sizeof(Ep));
        c->Slot = 1;
        return MODEL_CC_SUCCESS;
    }
    if (!SlotOn || c->Slot != 1) {
        fault("command on a slot not enabled", type);
        return 11;
    }
    switch (type) {
    case MODEL_CMD_DISABLE_SLOT:
        SlotOn = 0;
        memset(Ep, 0, sizeof(Ep));
        return MODEL_CC_SUCCESS;
    case MODEL_CMD_ADDRESS:
        copyContext(outputContext(), input + 32);
        addEndpoint(input, 1);
        setSlotState((trb[3] & (1UL << 9)) ? SLOT_DEFAULT : SLOT_ADDRESSED);
        return MODEL_CC_SUCCESS;
    case MODEL_CMD_EVALUATE:
        return MODEL_CC_SUCCESS;
    case MODEL_CMD_CONFIGURE:
        if ((trb[3] & (1UL << 9)) != 0) {       /* Deconfigure */
            for (dci = 2; dci < MODEL_EPS; dci++) {
                if (Ep[dci].Enabled) {
                    dropEndpoint(dci);
                }
            }
            setSlotState(SLOT_ADDRESSED);
            return MODEL_CC_SUCCESS;
        }
        icc = mem(input, 32);
        for (dci = 2; dci < MODEL_EPS; dci++) {
            if (icc[0] & (1UL << dci)) {
                dropEndpoint(dci);
            }
            if (icc[1] & (1UL << dci)) {
                addEndpoint(input, dci);
            }
        }
        setSlotState(SLOT_CONFIGURED);
        return MODEL_CC_SUCCESS;
    case MODEL_CMD_RESET_DEVICE:
        for (dci = 2; dci < MODEL_EPS; dci++) {
            if (Ep[dci].Enabled) {
                dropEndpoint(dci);
            }
        }
        setSlotState(SLOT_DEFAULT);
        return MODEL_CC_SUCCESS;
    default:
        break;
    }
    dci = c->Dci;
    if (dci == 0 || !Ep[dci].Enabled) {
        fault("command on an endpoint not enabled", (type << 8) | dci);
        return CC_NOT_ENABLED;
    }
    state = epContext(dci)[0] & 7UL;
    if (type == MODEL_CMD_STOP_EP) {
        if (state != EPS_RUNNING) {
            return CC_CONTEXT;
        }
        stopEndpoint(dci);
        return MODEL_CC_SUCCESS;
    }
    if (type == MODEL_CMD_RESET_EP) {
        if (state != EPS_HALTED) {
            return CC_CONTEXT;
        }
        setState(dci, EPS_STOPPED);
        return MODEL_CC_SUCCESS;
    }
    if (type == MODEL_CMD_SET_DEQ) {
        if (state != EPS_STOPPED) {
            fault("Set TR Dequeue on an endpoint not stopped", state);
            return CC_CONTEXT;
        }
        if (ModelLateCode != 0) {
            ModelPostTransfer(ModelLatePointer, ModelLateCode, 512, dci);
            ModelLateCode = 0;
        }
        if (Ep[dci].Streams != 0) {
            if (c->Stream == 0 || c->Stream >= Ep[dci].Streams ||
                c->Stream >= MODEL_STREAMS) {
                fault("Set TR Dequeue stream", c->Stream);
                return 34;
            }
            Ep[dci].S[c->Stream].Deq = c->Pointer & ~0xFUL;
            Ep[dci].S[c->Stream].Dcs = c->Pointer & 1UL;
            writeStreamContext(&Ep[dci], c->Stream);
        } else {
            Ep[dci].Deq = c->Pointer & ~0xFUL;
            Ep[dci].Dcs = c->Pointer & 1UL;
        }
        return MODEL_CC_SUCCESS;
    }
    fault("command type not modelled", type);
    return 5;                           /* TRB Error */
}

static void commandEvent(RDCU_U32 pointer, RDCU_U32 code, RDCU_U32 slot)
{
    postEvent(pointer, code << 24,
              ((RDCU_U32)EV_COMMAND << 10) | (slot << 24));
}

static void runCommands(void)
{
    volatile RDCU_U32 *t;
    MODEL_COMMAND *c;
    static MODEL_COMMAND spare;
    RDCU_U32 pointer, type, code;

    while (CmdOwed && !CrHung && (UsbCmd & CMD_RS) != 0) {
        if (!ringPeek(&CrPtr, &CrCycle)) {
            CmdOwed = 0;
            break;
        }
        pointer = CrPtr;
        t = mem(pointer, 16);
        type = (t[3] >> 10) & 0x3FUL;
        c = ModelLogCount < MODEL_LOG ? &ModelLog[ModelLogCount++] : &spare;
        memset(c, 0, sizeof(*c));
        c->Type = type;
        c->Slot = t[3] >> 24;
        c->Dci = (t[3] >> 16) & 0x1FUL;
        if (type == MODEL_CMD_CONFIGURE && (t[3] & (1UL << 9)) == 0) {
            RDCU_U32 input = t[0] & ~0xFUL;

            if ((mem(input, 32)[1] & (1UL << 3)) != 0 &&
                ((mem(input + 32 * 4, 32)[0] >> 10) & 0x1FUL) != 0) {
                c->Array = mem(input + 32 * 4, 32)[2] & ~0xFUL;
            }
        }
        if (type == MODEL_CMD_SET_DEQ) {
            c->Stream = t[2] >> 16;
            c->Pointer = t[0];
        }
        if (ModelCommandHook != (MODEL_COMMAND_HOOK)0) {
            ModelCommandHook(c);
        }
        preconditions(t, type);
        if (type == ModelHangType && ModelHangCount > 0 &&
            --ModelHangCount == 0) {
            CrHung = 1;
            ModelHungPointer = pointer;
            break;
        }
        CrPtr += 16;
        if (type == ModelRefuseType) {
            ModelRefuseType = 0;
            code = ModelRefuseCode;
        } else {
            code = command(t, c);
        }
        c->Code = code;
        commandEvent(pointer, code, c->Slot);
    }
}

/* Command Abort (4.6.1.2): the command being executed ends Command Aborted,
 * then the ring reports itself stopped. */
static void abortRing(void)
{
    ModelAborts++;
    if (ModelAbortDead) {
        return;
    }
    if (CrHung) {
        commandEvent(ModelHungPointer, CC_ABORTED, 0);
        CrPtr = ModelHungPointer + 16;
        CrHung = 0;
    }
    CrRunning = 0;
    CmdOwed = 0;
    commandEvent(CrPtr, CC_RING_STOPPED, 0);
}

/* ---- Ports ---------------------------------------------------------- */

void ModelConnect(void)
{
    Connected = 1;
    /* A SuperSpeed link trains to Enabled by itself (4.19.1.2). */
    Portsc[SS_PORT] = PSC_PP | PSC_CCS | PSC_PED | (4UL << 10) | PSC_CSC;
    portEvent(SS_PORT);
}

void ModelDisconnect(void)
{
    int i, id;

    Connected = 0;
    Portsc[SS_PORT] = PSC_PP | (5UL << 5) | PSC_CSC;
    /* Nothing more moves on a device that is gone. */
    for (i = 0; i < MODEL_EPS; i++) {
        for (id = 0; id < MODEL_STREAMS; id++) {
            Ep[i].S[id].Armed = 0;
        }
    }
    portEvent(SS_PORT);
}

static void portWrite(int port, RDCU_U32 value)
{
    RDCU_U32 p = Portsc[port];

    p &= ~(value & PSC_CHANGES);
    if (value & PSC_PED) {
        p &= ~PSC_PED;
    }
    if ((value & (PSC_PR | PSC_WPR)) != 0 && (p & PSC_CCS) != 0) {
        p = (p & ~PSC_PLS) | PSC_PED | PSC_PRC;
        if (value & PSC_WPR) {
            p |= 0x00080000UL;
        }
        Portsc[port] = p;
        portEvent(port);
        return;
    }
    Portsc[port] = p;
}

/* ---- Registers ------------------------------------------------------ */

static void reset(void)
{
    int i;

    UsbCmd = 0;
    UsbSts = STS_HCH;
    Config = 0;
    DnCtrl = 0;
    Iman = 0;
    Erstsz = 0;
    Erstba = Erdp = 0;
    CrPtr = CrCycle = Dcbaap = 0;
    CrRunning = CrHung = CmdOwed = 0;
    EvIndex = 0;
    EvCycle = 1;
    SlotOn = 0;
    memset(Ep, 0, sizeof(Ep));
    for (i = 1; i <= PORTS; i++) {
        Portsc[i] = PSC_PP | (5UL << 5);
    }
    if (Connected) {
        Portsc[SS_PORT] = PSC_PP | PSC_CCS | PSC_PED | (4UL << 10) | PSC_CSC;
    }
}

void ModelInit(void)
{
    Connected = 0;
    reset();
    ModelLogCount = 0;
    ModelFaults = 0;
    ModelFaultText[0] = 0;
    ModelResets = ModelAborts = 0;
    ModelHangType = 0;
    ModelHangCount = 0;
    ModelHungPointer = 0;
    ModelAbortDead = 0;
    ModelRefuseType = ModelRefuseCode = 0;
    ModelStallClear = ModelClears = 0;
    ModelMaxPsa = 4;
    ModelMaxStreams = 2;
    ConfigDesc[28] = 2;
    ModelActiveStream = 0;
    ModelLateCode = 0;
    ModelCommandHook = (MODEL_COMMAND_HOOK)0;
    ModelResetHook = 0;
}

static RDCU_U32 reg32(RDCU_U32 offset)
{
    static RDCU_U32 mfindex;

    switch (offset) {
    case 0x00: return CAPLEN | (0x0100UL << 16);
    case 0x04: return 8UL | (1UL << 8) | ((RDCU_U32)PORTS << 24);
    case 0x08: return 1UL | (4UL << 4);                 /* IST, ERST Max */
    case 0x10: return (ModelMaxPsa << 12) | ((EXTCAP / 4) << 16);
    case 0x14: return DBOFF;
    case 0x18: return RTSOFF;
    case OP_USBCMD: return UsbCmd;
    case OP_USBSTS: return UsbSts;
    case OP_PAGESIZE: return 1;
    case CAPLEN + 0x14: return DnCtrl;
    case OP_CRCR: return CrRunning ? 8UL : 0;
    case OP_DCBAAP: return Dcbaap;
    case OP_CONFIG: return Config;
    case RTSOFF: return mfindex += 8;
    case IR0: return Iman;
    case IR0 + 0x08: return Erstsz;
    case IR0 + 0x10: return Erstba;
    case IR0 + 0x18: return Erdp;
    /* Supported Protocol capabilities (7.2): port 1 USB 2.0, port 2 3.0. */
    case EXTCAP: return 2UL | (4UL << 8) | (0x00UL << 16) | (0x02UL << 24);
    case EXTCAP + 4: return 0x20425355UL;
    case EXTCAP + 8: return 1UL | (1UL << 8);
    case EXTCAP + 16: return 2UL | (0x00UL << 16) | (0x03UL << 24);
    case EXTCAP + 20: return 0x20425355UL;
    case EXTCAP + 24: return (RDCU_U32)SS_PORT | (1UL << 8);
    default:
        break;
    }
    if (offset >= OP_PORTSC && offset < OP_PORTSC + PORTS * 16 &&
        (offset & 15) == 0) {
        return Portsc[(offset - OP_PORTSC) / 16 + 1];
    }
    return 0;
}

RDCU_U32 ModelRegRead(volatile void *base, RDCU_U32 offset, int width)
{
    RDCU_U32 v;

    (void)base;
    v = reg32(offset & ~3UL) >> (8 * (offset & 3UL));
    return width == 1 ? (v & 0xFF) : width == 2 ? (v & 0xFFFF) : v;
}

void ModelRegWrite(volatile void *base, RDCU_U32 offset, int width, RDCU_U32 value)
{
    (void)base;
    if (width != 4) {
        fault("register write not 32 bits", offset);
        return;
    }
    if (offset == OP_USBCMD) {
        if (value & CMD_HCRST) {
            ModelResets++;
            if (ModelResetHook != 0) {
                ModelResetHook();
            }
            reset();
            return;
        }
        UsbCmd = value;
        if (value & CMD_RS) {
            UsbSts &= ~STS_HCH;
        } else {
            UsbSts |= STS_HCH;
            CrRunning = CrHung = CmdOwed = 0;
        }
    } else if (offset == OP_USBSTS) {
        UsbSts &= ~(value & 0x41CUL);
    } else if (offset == CAPLEN + 0x14) {
        DnCtrl = value;
    } else if (offset == OP_CRCR) {
        if (CrRunning) {
            if (value & 0x6UL) {
                abortRing();
            }
        } else {
            CrPtr = value & ~0x3FUL;
            CrCycle = value & 1UL;
        }
    } else if (offset == OP_DCBAAP) {
        Dcbaap = value & ~0x3FUL;
    } else if (offset == OP_CONFIG) {
        Config = value;
    } else if (offset == IR0) {
        Iman = (value & 2UL) | (Iman & 1UL & ~value);
    } else if (offset == IR0 + 0x08) {
        Erstsz = value;
    } else if (offset == IR0 + 0x10) {
        Erstba = value & ~0x3FUL;
        EvIndex = 0;
        EvCycle = 1;
    } else if (offset == IR0 + 0x18) {
        Erdp = value & ~0xFUL;
    } else if (offset >= OP_PORTSC && offset < OP_PORTSC + PORTS * 16 &&
               (offset & 15) == 0) {
        portWrite((int)((offset - OP_PORTSC) / 16 + 1), value);
    } else if (offset == DBOFF) {
        CmdOwed = 1;
        CrRunning = 1;
    } else if (offset == DBOFF + 4) {
        RDCU_U32 dci = value & 0xFFUL;
        RDCU_U32 stream = value >> 16;

        if (!SlotOn || dci == 0 || dci >= MODEL_EPS || !Ep[dci].Enabled) {
            fault("doorbell for an endpoint not enabled", value);
            return;
        }
        if (Ep[dci].Streams != 0) {
            if (stream == 0 || stream >= MODEL_STREAMS) {
                fault("doorbell stream", value);
                return;
            }
            Ep[dci].S[stream].Armed = Connected ? 1 : 0;
            Ep[dci].S[stream].Doorbells++;
        } else {
            Ep[dci].Rung = 1;
            Ep[dci].S[0].Armed = Connected ? 1 : 0;
        }
        if ((epContext(dci)[0] & 7UL) == EPS_STOPPED) {
            setState(dci, EPS_RUNNING);
        }
    } else if (offset > DBOFF && offset < DBOFF + 0x400) {
        fault("doorbell for a slot not enabled", offset);
    }
}

void ModelStep(void)
{
    runCommands();
    if (SlotOn && Ep[1].Rung && Connected) {
        Ep[1].Rung = 0;
        runEp0();
    }
}

int ModelInterrupt(void)
{
    return (Iman & 3UL) == 3UL && (UsbCmd & CMD_INTE) != 0;
}
