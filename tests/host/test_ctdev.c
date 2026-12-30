/*
 * test_ctdev.c - the device layer of src/common's contract build on the
 * fake host of the contract (design record 0056, step 7; section 9's row
 * of step 7; record 0045, section 8, "The contract"): src/common/rdcudev.c
 * over the shared layer (rdcuctl.c, usbxfer.c, usbenum.c, usbhub.c,
 * usbclass.c, usbutil.c, dmapool.c, rdcukept.c), built with
 * RDCU_ON_CONTRACT, driven through a model core whose table of operations
 * records what it is given and answers from its poll.
 *
 * The cases: a client's transfer submitted and called back, its statuses;
 * the refusals; the work form of the cancel, its marks on a request the
 * core has, on one ended and waiting for its callback, on one held; a
 * submit made during the hardware part held and given after it; a
 * callback that submits again not keeping the cancel running; RDCU_OK only
 * after the last marked callback has returned; the request form, its
 * count and its hardware part made by the work entry; two cancels with
 * their own bounds; the wait ended by the cancel word, its record taken
 * off; a Clear TT Buffer's hold beside the gate; the default pipe's turns
 * between a client's control transfer and the core's own; the spare
 * request; kept transfers (a hold during a cancel, the unproven halt);
 * the presentation, RdcuDevInfo, the absence and its ticket; a pipe's
 * open, close and reset; the pipes left open and a close the cancel word
 * ended; the synchronous control transfer; isochronous packets and a page
 * list; the one-transfer form (record 0065): the one the core has marked
 * alone behind the gate, one held ended alone, the storage given again
 * from its own callback, and an isochronous transfer given beside another
 * not marked; RdcuDevInfo's HubMtt and TtPort (contract 0.19, record
 * 0066): copied from USB_DEV, and a high-speed hub of protocol 2 selected,
 * stalled and left at RdcUsbHubMultiTt 0 by the hub class, read through
 * its child's Parent as test_xhci_mtt.c reads the same three on the
 * interim seam.
 *
 * The runner is the fake's wait hook, which makes the controller's
 * deferred run at each virtual millisecond of a wait, as a host with a
 * periodic tick would; its context and lock checks stay on (NoViolation).
 *
 * Built with RDCU_ON_CONTRACT (scripts/test-usb.ps1).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "usbnt.h"
#include "fakehost.h"
#include "../../src/common/usblogx.h"
#include "../../src/xhci/xhci_func.h"

static int Fails;
static int Checks;
static const char *Case = "";

#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

/* ---- The model core ------------------------------------------------- */

#define FLIGHT_MAX  16

typedef void (*HOOK)(USB_PIPE *p);

static struct Model {
    int         QueueLimit;
    int         Submits, Cancels, PipeOpens, PipeCloses, PipeResets, Polls;
    int         Plugged, Change;
    int         Hold;               /* bulk and isochronous left in flight */
    long        Actual;             /* a bulk transfer's answer; -1 its Length */
    int         Stall;              /* a bulk transfer answered with a STALL */
    int         HaltUnseen;         /* the stop marks the controller kept */
    int         Sg, Iso;            /* the core takes page lists, isochronous */
    int         ControlHold;        /* a control transfer of the core's own left in flight */
    int         ClientHold;         /* a client's control transfer left in flight */
    int         Hub;                /* the device on root port 1 is a hub */
    int         ClearHalts;
    int         ResetUnderClient;   /* a pipe reset while a client's request of it is given */
    UCHAR       LastSetup[8];       /* the setup of the last control transfer given */
    ULONG       LastSetupPhys;
    USB_XFER   *Flight[FLIGHT_MAX];
    int         FlightCount;
    HOOK        CancelHook;         /* run inside the core's cancel, work context */
    HOOK        ResetHook;          /* run inside the core's reset of an endpoint, work context */
    ULONG       PhysAt[4];          /* UsbXferPhys of the last page list given */
    ULONG       RunAt[4];
    /* step 7's rest: a select's and a reset's requests and the budget */
    int         PortResets, SetIfaces, SetConfigs;
    int         SetIfaceStall;      /* SET_INTERFACE answered with a STALL */
    UCHAR       NoBwEp;             /* the endpoint address whose open the budget refuses */
    int         OpensAtSetIf;       /* PipeOpens when the last SET_INTERFACE was given */
    int         ClosesAtPortReset;  /* PipeCloses at the last root port reset */
    int         ResetsAtSetConfig;  /* PortResets + HubResets when the last SET_CONFIGURATION was given */
    UCHAR       LastSetIf[2];       /* its alternate and interface */
    int         ResetFail;          /* a root port reset fails */
    /* record 0071, section 10: a configuration's selection */
    int         SetConfigStall;     /* SET_CONFIGURATION answered with a STALL */
    UCHAR       LastSetConfig;      /* the value of the last SET_CONFIGURATION given */
    int         OpensAtSetConfig;   /* PipeOpens when the last SET_CONFIGURATION was given */
    /* a hub's port 1 with a device on it (Hub set too) */
    int         HubChild, HubConn, HubEnable, HubChange, HubResets;
    int         WordAtOpen, WordAtClose;    /* the cancel word set by the core's next pipe open or close */
    /* record 0063, step 2: a core with the frame counter's member (Frame),
       its MaxPackets, the counter it reads and what its submit does */
    int         Frame;              /* HCD_OPS.FrameRead set */
    ULONG       IsoMax;             /* USB_HC.IsoMaxPackets at its start */
    int         CounterStopped;     /* FrameRead answers FALSE */
    ULONG       Raw, Mask, Uf;      /* what FrameRead reads */
    int         FrameReads;
    int         ReadsUnlocked;      /* FrameRead called without the controller lock */
    ULONG       AsapFrame;          /* IsoFrame written for an ASAP transfer */
    int         RefuseFrame;        /* the submit answers USB_ERR_FRAME */
    ULONG       Late;               /* leading packets answered USB_ERR_FRAME at the submit */
    ULONG       LastPolicy, LastStart;
} M;

static struct RdcuHost Host;
static USB_DEV *Dev;
static RDCU_DEV *RDev;
static USB_HC *Hc;
static RDCU_CORE DummyCore;

/* Record 0066: with M.Hub set, the hub on root port 1 at high speed, of
   device protocol 2 with a multiple-TT setting (HsHub); SET_INTERFACE to
   it answered with a STALL (HsHubStall); the start's RdcUsbHubMultiTt
   (HubMultiTt). Kept across Fresh, as M.Hub's caller keeps it. */
static int HsHub, HsHubStall;
static RDCU_U32 HubMultiTt;

static int MStart(USB_HC *hc)
{
    hc->Running = 1;
    hc->NumPorts = 2;
    hc->MaxXfer = 65536;
    hc->SgMax = M.Sg ? 65536 : 0;
    hc->IsoOk = (UCHAR)(M.Iso ? 1 : 0);
    hc->IsoMaxPackets = M.Frame ? M.IsoMax : 0;
    return USB_OK;
}

/* lock held (record 0063, step 2) */
static BOOLEAN MFrameRead(USB_HC *hc, ULONG *raw, ULONG *mask, ULONG *uf)
{
    (void)hc;
    M.FrameReads++;
    if (!FhCtlHeld()) {
        M.ReadsUnlocked++;
    }
    if (M.CounterStopped) {
        return FALSE;
    }
    *raw = M.Raw;
    *mask = M.Mask;
    *uf = M.Uf;
    return TRUE;
}

static void MStop(USB_HC *hc)
{
    OS_IRQL t = HsLock(hc);

    hc->Running = 0;
    if (M.HaltUnseen) {
        hc->DmaKept = 1;
    }
    HsUnlock(hc, t);
}

static ULONG MPortStatus(USB_HC *hc, int port)
{
    (void)hc;
    if (port != 1 || !M.Plugged) {
        return M.Change && port == 1 ? PS_CHANGE : 0;
    }
    return PS_CONNECT | PS_ENABLE | (M.Change ? PS_CHANGE : 0);
}

static void MPortClearChange(USB_HC *hc, int port)
{
    (void)hc;
    (void)port;
    M.Change = 0;
}

static int MPortReset(USB_HC *hc, int port, UCHAR *speed)
{
    (void)hc;
    (void)port;
    M.PortResets++;
    M.ClosesAtPortReset = M.PipeCloses;
    *speed = (M.Hub && HsHub) ? USB_SPEED_HIGH : USB_SPEED_FULL;
    return M.ResetFail ? USB_ERR_IO : USB_OK;
}

static void MPortDisable(USB_HC *hc, int port)
{
    (void)hc;
    (void)port;
}

static int MDevInit(USB_DEV *d)
{
    (void)d;
    return USB_OK;
}

static void MDevFree(USB_DEV *d)
{
    (void)d;
}

static int MPipeOpen(USB_PIPE *p)
{
    ULONG phys = 0;

    if (M.NoBwEp != 0 && (UCHAR)(p->Endpoint | (p->DirIn ? 0x80 : 0)) == M.NoBwEp) {
        return USB_ERR_NOBW;
    }
    M.PipeOpens++;
    if (M.WordAtOpen) {
        M.WordAtOpen = 0;
        Host.Cancel = RDCU_CANCEL_STOPPING;
    }
    p->HcPriv = HsDmaAlloc(p->Dev->Hc, 64, &phys);
    return p->HcPriv != NULL ? USB_OK : USB_ERR_NOMEM;
}

static void MPipeClose(USB_PIPE *p)
{
    M.PipeCloses++;
    if (M.WordAtClose) {
        M.WordAtClose = 0;
        Host.Cancel = RDCU_CANCEL_STOPPING;
    }
    HsDmaFree(p->Dev->Hc, p->HcPriv, 64);
    p->HcPriv = NULL;
}

/* lock held */
static int MSubmit(USB_XFER *x)
{
    int i;

    M.Submits++;
    if (M.QueueLimit && M.FlightCount >= M.QueueLimit) {
        return USB_ERR_BUSY;
    }
    /* a core with the frame axis (record 0063, step 2): what it is asked,
       its own refusal, its late packets and the frame it writes */
    if (x->Pipe->Type == USB_EP_ISOCH && M.Frame) {
        ULONG k;

        M.LastPolicy = x->IsoPolicy;
        M.LastStart = x->IsoStart;
        if (M.RefuseFrame) {
            return USB_ERR_FRAME;
        }
        for (k = 0; k < M.Late && k < x->IsoCount; k++) {
            x->Iso[k].Actual = 0;
            x->Iso[k].Status = USB_ERR_FRAME;
        }
        x->IsoFrame = x->IsoPolicy == USB_ISO_AT_FRAME ? x->IsoStart : M.AsapFrame;
    }
    if (x->Pipe->Type == USB_EP_CONTROL) {
        const UCHAR *s = x->Setup != NULL ? x->Setup : x->Pipe->Dev->Page;
        memcpy(M.LastSetup, s, 8);
        M.LastSetupPhys = x->SetupPhys;
        if (s[0] == 0x01 && s[1] == USB_REQ_SET_INTERFACE) {
            M.SetIfaces++;
            M.OpensAtSetIf = M.PipeOpens;
            M.LastSetIf[0] = s[2];
            M.LastSetIf[1] = s[4];
        }
        if (s[0] == 0x00 && s[1] == USB_REQ_SET_CONFIGURATION && x->Pipe->Dev->Ready) {
            M.SetConfigs++;
            M.ResetsAtSetConfig = M.PortResets + M.HubResets;
            M.LastSetConfig = s[2];
            M.OpensAtSetConfig = M.PipeOpens;
        }
    }
    if (x->Pfn != NULL) {
        ULONG off = 0;
        for (i = 0; i < 4 && off < x->Length; i++) {
            M.PhysAt[i] = UsbXferPhys(x, off, &M.RunAt[i]);
            off += M.RunAt[i];
        }
    }
    if (M.FlightCount < FLIGHT_MAX) {
        M.Flight[M.FlightCount++] = x;
    }
    return USB_OK;
}

static void Drop(USB_PIPE *p)
{
    int i, j = 0;

    for (i = 0; i < M.FlightCount; i++) {
        if (p == NULL || M.Flight[i]->Pipe != p) {
            M.Flight[j++] = M.Flight[i];
        }
    }
    M.FlightCount = j;
}

/* work context, no lock held */
static void MCancel(USB_PIPE *p)
{
    M.Cancels++;
    if (M.CancelHook != NULL) {
        HOOK h = M.CancelHook;
        M.CancelHook = NULL;
        h(p);
    }
    Drop(p);
}

static int MPipeReset(USB_PIPE *p)
{
    int i;

    for (i = 0; i < M.FlightCount; i++) {
        if (M.Flight[i]->Pipe == p && M.Flight[i]->Req != NULL) {
            M.ResetUnderClient++;
        }
    }
    M.PipeResets++;
    if (M.ResetHook != NULL) {
        HOOK h = M.ResetHook;
        M.ResetHook = NULL;
        h(p);
    }
    p->Toggle = 0;
    return USB_OK;
}

static const UCHAR DevDesc[18] = {
    18, 1, 0x00, 0x02, 0, 0, 0, 64, 0x34, 0x12, 0x78, 0x56, 0, 1, 0, 0, 3, 1
};
static const UCHAR HubDevDesc[18] = {
    18, 1, 0x00, 0x02, 9, 0, 0, 64, 0x34, 0x12, 0x79, 0x56, 0, 1, 0, 0, 0, 1
};
/* interface 0: bulk IN 81h, bulk OUT 02h, interrupt IN 83h; interface 1,
   alternate 0: isochronous IN 84h; alternate 1: bulk IN 85h; interface 2:
   control 06h; interface 3, alternate 0: none; alternate 1: interrupt IN
   87h, isochronous OUT 08h, bulk OUT 09h; interface 40: none */
static const UCHAR CfgDesc[135] = {
    9, 2, 135, 0, 5, 1, 0, 0x80, 50,
    9, 4, 0, 0, 3, 0xFF, 0, 0, 0,
    7, 5, 0x81, 2, 64, 0, 0,
    7, 5, 0x02, 2, 64, 0, 0,
    7, 5, 0x83, 3, 8, 0, 10,
    9, 4, 1, 0, 1, 0xFF, 0, 0, 0,
    7, 5, 0x84, 1, 64, 0, 1,
    9, 4, 1, 1, 1, 0xFF, 0, 0, 0,
    7, 5, 0x85, 2, 64, 0, 0,
    9, 4, 2, 0, 1, 0xFF, 0, 0, 0,
    7, 5, 0x06, 0, 64, 0, 0,
    9, 4, 3, 0, 0, 0xFF, 0, 0, 0,
    9, 4, 3, 1, 3, 0xFF, 0, 0, 0,
    7, 5, 0x87, 3, 8, 0, 4,
    7, 5, 0x08, 1, 64, 0, 1,
    7, 5, 0x09, 2, 64, 0, 0,
    9, 4, 40, 0, 0, 0xFF, 0, 0, 0
};
static const UCHAR HubCfgDesc[25] = {
    9, 2, 25, 0, 1, 1, 0, 0xE0, 50,
    9, 4, 0, 0, 1, 9, 0, 0, 0,
    7, 5, 0x81, 3, 1, 0, 255
};
static const UCHAR HubDesc[9] = { 9, 0x29, 1, 0, 0, 50, 0, 0, 0xFF };
/* HsHub's (record 0066; USB 2.0, section 11.23.1): device protocol 2;
   interface 0, alternate 0 of protocol 1 with interrupt IN 81h, alternate
   1 of protocol 2 with interrupt IN 82h */
static const UCHAR HubDevDescMtt[18] = {
    18, 1, 0x00, 0x02, 9, 0, 2, 64, 0x34, 0x12, 0x7A, 0x56, 0, 1, 0, 0, 0, 1
};
static const UCHAR HubCfgMtt[41] = {
    9, 2, 41, 0, 1, 1, 0, 0xE0, 50,
    9, 4, 0, 0, 1, 9, 0, 1, 0,
    7, 5, 0x81, 3, 1, 0, 12,
    9, 4, 0, 1, 1, 9, 0, 2, 0,
    7, 5, 0x82, 3, 1, 0, 12
};
static const UCHAR Langs[4] = { 4, 3, 0x09, 0x04 };
static const UCHAR SerialStr[10] = { 10, 3, 'A', 0, 'B', 0, '1', 0, '2', 0 };

#define EP_IN       (Dev->Config + 18)
#define EP_OUT      (Dev->Config + 25)
#define EP_INT      (Dev->Config + 32)
#define EP_ISO      (Dev->Config + 48)
#define EP_ALT1     (Dev->Config + 64)
#define EP_CTL      (Dev->Config + 80)
#define EP3_INT     (Dev->Config + 105)
#define EP3_ISO     (Dev->Config + 112)
#define EP3_BULK    (Dev->Config + 119)

/* Configuration bytes offered by the model when a case supplies them. */
static UCHAR ConfigReply[65535];
static ULONG ConfigBytes;
static ULONG ConfigRequests[2];
static unsigned ConfigCalls;
static int ConfigMemRefused, ConfigDmaRefused;
static int ConfigReadMemLive, ConfigReadDmaLive;
static int ConfigShortLogged;
static int AlternateConfig, AlternateRefused, AlternateSetValue;
static int AlternateError, AlternateSetMemLive, AlternateReadError;
static USB_UPTR OriginalConfig;

static void AlternateLog(const char *line)
{
    if (strstr(line, "configuration descriptor too short (expected 8192, got 2453)") != NULL) {
        ConfigShortLogged = 1;
    }
    if (strstr(line, "config descriptor failed (-4)") != NULL) {
        AlternateReadError = USB_ERR_ABORTED;
    } else if (strstr(line, "config descriptor failed (-5)") != NULL) {
        AlternateReadError = USB_ERR_NODEV;
    }
}
static UCHAR AlternateDev[18];
static const UCHAR NetworkConfig[] = {
    9, 2, 18, 0, 1, 1, 0, 128, 50,
    9, 4, 0, 0, 0, 2, 6, 0, 0
};

/* A control transfer's answer from its setup */
static void Answer(USB_XFER *x)
{
    const UCHAR *s = x->Setup != NULL ? x->Setup : x->Pipe->Dev->Page;
    ULONG len = (ULONG)(s[6] | (s[7] << 8));
    const UCHAR *data = NULL;
    ULONG n = 0;
    UCHAR port[4];
    int hub = M.Hub && x->Pipe->Dev->Parent == NULL;

    if (hub && s[1] == USB_REQ_GET_DESCRIPTOR && s[3] == USB_DT_HUB) {
        data = HubDesc;
        n = sizeof(HubDesc);
    } else if (hub && (s[0] & 0x60) == USB_RT_CLASS && s[1] == USB_REQ_GET_STATUS) {
        memset(port, 0, sizeof(port));
        if (M.HubChild && s[0] == 0xA3 && s[4] == 1) {
            /* port 1: connection, enable, power; its changes */
            port[0] = (UCHAR)((M.HubConn ? 0x01 : 0) | (M.HubEnable ? 0x02 : 0));
            port[1] = 0x01;
            port[2] = (UCHAR)M.HubChange;
        }
        data = port;
        n = sizeof(port);
    } else if (hub && (s[0] & 0x60) == USB_RT_CLASS) {
        /* a port's features: its reset ends at once, enabling it */
        if (M.HubChild && s[0] == 0x23 && s[1] == USB_REQ_SET_FEATURE && s[2] == 4) {
            M.HubEnable = M.HubConn;
            M.HubChange |= 0x10;
            M.HubResets++;
        } else if (M.HubChild && s[0] == 0x23 && s[1] == USB_REQ_CLEAR_FEATURE) {
            if (s[2] == 16) {
                M.HubChange &= ~0x01;
            } else if (s[2] == 17) {
                M.HubChange &= ~0x02;
            } else if (s[2] == 20) {
                M.HubChange &= ~0x10;
            } else if (s[2] == 1) {
                M.HubEnable = 0;
            }
        }
        n = 0;
    } else if (s[1] == USB_REQ_GET_DESCRIPTOR && s[3] == USB_DT_DEVICE) {
        data = hub ? (HsHub ? HubDevDescMtt : HubDevDesc) :
               (AlternateConfig ? AlternateDev : DevDesc);
        n = sizeof(DevDesc);
    } else if (s[1] == USB_REQ_GET_DESCRIPTOR && s[3] == USB_DT_CONFIG && hub && HsHub) {
        data = HubCfgMtt;
        n = sizeof(HubCfgMtt);
    } else if (s[1] == USB_REQ_GET_DESCRIPTOR && s[3] == USB_DT_CONFIG) {
        data = hub ? HubCfgDesc : CfgDesc;
        n = hub ? sizeof(HubCfgDesc) : sizeof(CfgDesc);
        if (AlternateConfig && !hub && s[2] == 0) {
            data = NetworkConfig;
            n = sizeof(NetworkConfig);
        } else if (ConfigBytes != 0 && !hub) {
            data = ConfigReply;
            n = ConfigBytes;
            if (ConfigCalls < 2) {
                ConfigRequests[ConfigCalls] = len;
            }
            if (++ConfigCalls == 1) {
                if (AlternateConfig) {
                    OriginalConfig = (USB_UPTR)x->Pipe->Dev->Config;
                }
                ConfigReadMemLive = FhMemLive;
                ConfigReadDmaLive = FhDmaLive;
                FhMemFailAt = ConfigMemRefused;
                FhDmaFailAt = ConfigDmaRefused;
            }
            if (AlternateConfig && ConfigCalls == 2 && AlternateError != USB_OK) {
                UsbXferDone(x, AlternateError, 0);
                return;
            }
            if (len > USB_DEV_DATA_MAX) {
                CHECK(x->Buf != x->Pipe->Dev->Page + USB_DEV_DATA_OFF &&
                      (x->Phys & (USB_PAGE_SIZE - 1)) == 0 &&
                      x->Phys <= 0xFFFFFFFFUL - (len - 1), "large DMA span below 4 GB");
            }
        }
    } else if (s[1] == USB_REQ_GET_DESCRIPTOR && s[3] == USB_DT_STRING && s[2] == 0) {
        data = Langs;
        n = sizeof(Langs);
    } else if (s[1] == USB_REQ_GET_DESCRIPTOR && s[3] == USB_DT_STRING && s[2] == 3) {
        data = SerialStr;
        n = sizeof(SerialStr);
    } else if (s[1] == USB_REQ_CLEAR_FEATURE && (s[0] & 0x1F) == USB_RT_ENDPOINT) {
        M.ClearHalts++;
    } else if (s[1] == USB_REQ_GET_STATUS) {
        UsbXferDone(x, USB_ERR_STALL, 0);
        return;
    } else if (s[1] == USB_REQ_SET_CONFIGURATION && AlternateConfig) {
        AlternateSetValue = s[2];
        AlternateSetMemLive = FhMemLive;
        AlternateRefused = strstr(FhLogLast, "no memory for configuration index 1, keeping index 0") != NULL;
    } else if (s[1] == USB_REQ_SET_CONFIGURATION && ConfigBytes != 0 &&
               strstr(FhLogLast, "configuration descriptor too short (expected 8192, got 2453)") != NULL) {
        ConfigShortLogged = 1;
    } else if (s[1] == USB_REQ_SET_CONFIGURATION && M.SetConfigStall && x->Pipe->Dev->Ready) {
        UsbXferDone(x, USB_ERR_STALL, 0);
        return;
    } else if (s[1] == USB_REQ_SET_INTERFACE && (M.SetIfaceStall || (hub && HsHubStall))) {
        UsbXferDone(x, USB_ERR_STALL, 0);
        return;
    } else if (s[1] != USB_REQ_SET_ADDRESS && s[1] != USB_REQ_SET_CONFIGURATION && s[1] != USB_REQ_SET_INTERFACE) {
        UsbXferDone(x, USB_ERR_STALL, 0);
        return;
    }
    if (n > len) {
        n = len;
    }
    if (data != NULL && x->Buf != NULL) {
        memcpy(x->Buf, data, n);
    }
    UsbXferDone(x, USB_OK, n);
}

/* lock held, deferred context */
static void MPoll(USB_HC *hc)
{
    int i, j = 0;
    ULONG k;

    (void)hc;
    M.Polls++;
    for (i = 0; i < M.FlightCount; i++) {
        USB_XFER *x = M.Flight[i];
        if (x->Pipe->Type == USB_EP_CONTROL) {
            if ((M.ControlHold && x->Req == NULL && x->Pipe->Dev->Ready) || (M.ClientHold && x->Req != NULL)) {
                M.Flight[j++] = x;
            } else {
                Answer(x);
            }
        } else if (x->Pipe->Type == USB_EP_INTERRUPT || M.Hold) {
            M.Flight[j++] = x;
        } else if (x->Pipe->Type == USB_EP_ISOCH) {
            for (k = 0; k < x->IsoCount; k++) {
                /* a packet answered late at the submit stays so */
                if (x->Iso[k].Status == USB_ERR_FRAME) {
                    continue;
                }
                x->Iso[k].Actual = x->Iso[k].Length;
                x->Iso[k].Status = USB_OK;
            }
            UsbXferDone(x, USB_OK, x->Length);
        } else if (M.Stall) {
            UsbXferDone(x, USB_ERR_STALL, 0);
        } else {
            UsbXferDone(x, USB_OK, M.Actual < 0 ? x->Length : (ULONG)M.Actual);
        }
    }
    M.FlightCount = j;
}

static int MRelease(USB_HC *hc)
{
    (void)hc;
    return USB_OK;
}

static void MRetire(USB_HC *hc, BOOLEAN proven)
{
    (void)hc;
    (void)proven;
    Drop(NULL);
}

/* FrameRead set by Fresh where M.Frame asks it (record 0063, step 2) */
static HCD_OPS ModelOps = {
    "model", MStart, MStop, MPortStatus, MPortClearChange, MPortReset, MPortDisable,
    MDevInit, NULL, NULL, MDevFree, MPipeOpen, MPipeClose, MSubmit, MCancel,
    MPipeReset, MPoll, NULL, NULL, MRelease, NULL, NULL, NULL, NULL, NULL, NULL,
    MRetire, NULL, NULL
};

/* ---- The runner and the set-up -------------------------------------- */

static int CancelArm;
static RDCU_PIPE *WaitPipe;
static RDCU_XFER *WaitXfer;
static RDCU_STATUS WaitAnswer;
/* a submit still in its pipe, which the test stands in for: its count
   lowered at the LeaveArm-th millisecond of a wait, the core's closes made
   by then noted */
static int LeaveArm;
static USB_PIPE *LeavePipe;
static int ClosesAtLeave;

static void Hook(RDCU_HOST *h, void *c)
{
    (void)c;
    if (CancelArm > 0 && --CancelArm == 0) {
        h->Cancel = RDCU_CANCEL_STOPPING;
    }
    if (LeaveArm > 0 && --LeaveArm == 0) {
        OS_IRQL t = HsLock(Hc);
        LeavePipe->Entering--;
        HsUnlock(Hc, t);
        ClosesAtLeave = M.PipeCloses;
    }
    if (WaitXfer != RDCU_NULL) {
        RDCU_XFER *x = WaitXfer;
        WaitXfer = RDCU_NULL;
        WaitAnswer = UsbDlXferSubmit(WaitPipe, x);
    }
    UsbCtlDeferred(Hc);
}

static RDCU_SETTING Settings[RDCU_SET_COUNT];
static RDCU_START Start;

static void FillStart(void)
{
    RDCU_U32 i;

    memset(&Start, 0, sizeof(Start));
    memset(Settings, 0, sizeof(Settings));
    for (i = 0; i < RDCU_SET_COUNT; i++) {
        Settings[i].Id = i;
        Settings[i].State = RDCU_SET_FOUND;
    }
    Settings[RDCU_SET_XHCI_EXTENDED_TBC].State = RDCU_SET_ABSENT;
    Settings[RDCU_SET_ISO_QUEUE_MS].State = RDCU_SET_ABSENT;
    Settings[RDCU_SET_XHCI_PACKET_ALIGN].State = RDCU_SET_ABSENT;
    Settings[RDCU_SET_XHCI_PACKET_ALIGN].Value = RDCU_SET_XHCI_PACKET_ALIGN_DEFAULT;
    Settings[RDCU_SET_XHCI_DOORBELL_READBACK].State = RDCU_SET_ABSENT;
    Settings[RDCU_SET_XHCI_DOORBELL_READBACK].Value = RDCU_SET_XHCI_DOORBELL_READBACK_DEFAULT;
    Settings[RDCU_SET_XHCI_COMMAND_TIMEOUT_MS].Value = 5000;
    Settings[RDCU_SET_DEBUG_LEVEL].Value = ConfigBytes != 0 ? LOG_ERR : 0;
    Settings[RDCU_SET_USB3_HUBS].Value = 1;
    Settings[RDCU_SET_VENDOR_CONFIG].Value = AlternateConfig;
    Settings[RDCU_SET_HUB_MULTI_TT].Value = HubMultiTt;
    Settings[RDCU_SET_AMD_SMBUS_REV].Value = 0xFFFFFFFFUL;
    Settings[RDCU_SET_MAX_PCI_BUS].Value = 255;
    Start.Version = RDCU_CONTRACT_VERSION;
    Start.Size = sizeof(RDCU_START);
    Start.Settings = Settings;
    Start.SettingCount = RDCU_SET_COUNT;
    Start.SettingsVersion = RDCU_SET_TABLE_VERSION;
}

static void NoViolation(void)
{
    int svc = 0, why = 0;

    if (FhViolationAt(0, &svc, &why)) {
        printf("     %s: %s\n", FhServiceName(svc), FhWhyName(why));
    }
    CHECK(FhViolations() == 0, "no call the contract forbids");
}


/* A fresh fake, model and controller, started, a device on root port 1
   enumerated and presented; work context. */
static int Fresh(const char *name)
{
    RDCU_PCI_ID id;
    RDCU_U32 nb = 0;
    HOOK h = M.CancelHook;
    int sg = M.Sg, iso = M.Iso, hub = M.Hub, child = M.HubChild, frame = M.Frame;
    ULONG isomax = M.IsoMax;

    (void)h;
    Case = name;
    FhReset();
    memset(&M, 0, sizeof(M));
    M.Sg = sg;
    M.Iso = iso;
    M.Frame = frame;
    M.IsoMax = isomax;
    ModelOps.FrameRead = frame ? MFrameRead : NULL;
    M.Hub = hub;
    M.HubChild = child;
    M.HubConn = child;
    M.HubChange = child ? 0x01 : 0;
    M.Actual = -1;
    Host.DevHook = NULL;
    CancelArm = 0;
    LeaveArm = 0;
    FhHostInit(&Host);
    Host.WaitHook = Hook;
    FillStart();
    FhSetContext(FH_CTX_WORK);
    memset(&id, 0, sizeof(id));
    id.Class = RDCU_PCI_CLASS_OHCI;
    Hc = NULL;
    Dev = NULL;
    RDev = NULL;
    if (UsbCtlNew(&Host, &id, &DummyCore, &ModelOps, HC_OHCI, &Hc) != USB_OK) {
        CHECK(0, "created");
        return 0;
    }
    CHECK(UsbCtlStart(Hc, &Start) == USB_OK, "started");
    M.Plugged = 1;
    M.Change = 1;
    UsbCtlWork(Hc, &nb);
    Dev = Hc->RootDev[1];
    if (AlternateError == USB_OK &&
        (AlternateConfig || (!ConfigMemRefused && !ConfigDmaRefused))) {
        CHECK(Dev != NULL && Dev->Ready, "the device enumerated");
    }
    RDev = (RDCU_DEV *)(void *)Dev;
    return Dev != NULL;
}

/* The stop order's rest: stop, close, release, destroy. */
static void Finish(void)
{
    FhSetContext(FH_CTX_WORK);
    if (Hc->Running) {
        (void)UsbCtlStop(Hc, FALSE);
    }
    UsbCtlClose(Hc);
    UsbCtlRelease(Hc);
    UsbCtlFree(Hc);
}

/* One deferred run, as the host's tick */
static void Tick(void)
{
    int ctx = FhContext();

    FhSetContext(FH_CTX_DEFERRED);
    UsbCtlDeferred(Hc);
    FhSetContext(ctx);
}

/* ---- The owner's transfers ------------------------------------------ */

#define OWN_MAX     8

static struct Own {
    RDCU_XFER   X;
    UCHAR       Buf[256];
    int         Calls;
    RDCU_STATUS Status;
    RDCU_SIZE   Actual;
    RDCU_U32    StartFrame;     /* the callback's StartFrame (record 0063) */
    int         Ctx;
    int         Order;
    int         ResubmitTo;     /* 1 + the index of a transfer submitted from the callback */
    RDCU_STATUS ResubmitAnswer;
    int         CancelInside;   /* the request form made from inside the callback */
    RDCU_U32    CancelCount;
    ULONG       OutAtCall;      /* its pipe's outstanding requests while its callback runs */
    int         ResetsAtCall;   /* the root port resets made before its callback */
    int         CancelOneAfter; /* the one-transfer form made on the storage given again from the callback */
    RDCU_BOOL   CancelOneAnswer;
} Own[OWN_MAX];
static int Order;

static ULONG OutCount(USB_PIPE *p);

static void OwnDone(RDCU_XFER *x)
{
    struct Own *o = (struct Own *)x->Context;

    o->OutAtCall = OutCount((USB_PIPE *)(void *)x->Pipe);
    o->ResetsAtCall = M.PortResets;
    o->Calls++;
    o->Status = x->Status;
    o->Actual = x->Actual;
    o->StartFrame = x->StartFrame;
    o->Ctx = FhContext();
    o->Order = ++Order;
    if (o->CancelInside) {
        o->CancelInside = 0;
        o->CancelCount = UsbDlXferCancelRequest(x->Pipe);
    }
    if (o->ResubmitTo != 0) {
        struct Own *n = &Own[o->ResubmitTo - 1];
        o->ResubmitTo = 0;
        n->ResubmitAnswer = UsbDlXferSubmit(n->X.Pipe, &n->X);
        if (o->CancelOneAfter) {
            o->CancelOneAfter = 0;
            o->CancelOneAnswer = UsbDlXferCancelOne(n->X.Pipe, &n->X);
        }
    }
}

static RDCU_XFER *Make(int i, RDCU_PIPE *pipe, RDCU_U32 dir, RDCU_SIZE len)
{
    struct Own *o = &Own[i];

    memset(o, 0, sizeof(*o));
    o->X.Pipe = pipe;
    o->X.Buffer = o->Buf;
    o->X.DevAddr = 0x00100000UL + (RDCU_U32)i * 0x1000;
    o->X.Length = len;
    o->X.Direction = dir;
    o->X.Complete = OwnDone;
    o->X.Context = o;
    return &o->X;
}

static RDCU_PIPE *Open(const UCHAR *ep)
{
    RDCU_PIPE *p = RDCU_NULL;

    CHECK(UsbDlPipeOpen(RDev, ep, &p) == RDCU_OK && p != RDCU_NULL, "the pipe opened");
    return p;
}

static ULONG OutCount(USB_PIPE *p)
{
    USB_XFER *x;
    ULONG n = 0;

    for (x = p->OutHead; x != NULL; x = x->OutNext) {
        n++;
    }
    return n;
}

static ULONG FreeCount(USB_PIPE *p)
{
    USB_XFER *x;
    ULONG n = 0;

    for (x = p->Free; x != NULL; x = x->OutNext) {
        n++;
    }
    return n;
}

/* ---- Cases ------------------------------------------------------------ */

static void TestSubmit(void)
{
    RDCU_PIPE *in;
    USB_PIPE *p;

    if (!Fresh("a transfer submitted and called back")) {
        return;
    }
    in = Open(EP_IN);
    p = (USB_PIPE *)(void *)in;
    CHECK(p != NULL && p->Client && FreeCount(p) == 1, "one spare taken at the open");
    CHECK(UsbDlXferSubmit(in, Make(0, in, RDCU_DIR_IN, 64)) == RDCU_OK, "accepted");
    CHECK(M.FlightCount == 1 && OutCount(p) == 1 && FreeCount(p) == 1, "given to the core, outstanding, the spare renewed");
    CHECK(Own[0].Calls == 0, "no callback before a deferred run");
    Tick();
    CHECK(Own[0].Calls == 1 && Own[0].Status == RDCU_OK && Own[0].Actual == 64 && Own[0].Ctx == FH_CTX_DEFERRED,
          "called back once, in deferred context, its status and length");
    CHECK(Own[0].OutAtCall == 1, "still outstanding while its callback runs");
    CHECK(OutCount(p) == 0 && FreeCount(p) == 2, "off the outstanding list, back on the free list");

    Case = "a short IN";
    M.Actual = 10;
    CHECK(UsbDlXferSubmit(in, Make(1, in, RDCU_DIR_IN, 64)) == RDCU_OK, "accepted");
    Tick();
    CHECK(Own[1].Status == RDCU_E_SHORT && Own[1].Actual == 10, "RDCU_E_SHORT without the flag");
    Make(2, in, RDCU_DIR_IN, 64)->Flags = RDCU_XFER_SHORT_OK;
    CHECK(UsbDlXferSubmit(in, &Own[2].X) == RDCU_OK, "accepted");
    Tick();
    CHECK(Own[2].Status == RDCU_OK && Own[2].Actual == 10, "success with the flag");
    CHECK(FreeCount(p) == 2, "no request more than one in use and its spare");

    Case = "a stall";
    M.Actual = -1;
    M.Stall = 1;
    CHECK(UsbDlXferSubmit(in, Make(3, in, RDCU_DIR_IN, 64)) == RDCU_OK, "accepted");
    Tick();
    CHECK(Own[3].Status == RDCU_E_STALL && p->Halted, "RDCU_E_STALL, the pipe halted");
    M.Stall = 0;

    Case = "the refusals";
    CHECK(UsbDlXferSubmit(in, Make(4, RDCU_NULL, RDCU_DIR_IN, 64)) == RDCU_E_PARAM, "another pipe named");
    Make(4, in, RDCU_DIR_IN, 64)->Complete = RDCU_NULL;
    CHECK(UsbDlXferSubmit(in, &Own[4].X) == RDCU_E_PARAM, "no callback");
    Make(4, in, RDCU_DIR_IN, 65537);
    CHECK(UsbDlXferSubmit(in, &Own[4].X) == RDCU_E_PARAM, "longer than MaxTransfer");
    Make(4, in, RDCU_DIR_IN, 64)->StreamId = 1;
    CHECK(UsbDlXferSubmit(in, &Own[4].X) == RDCU_E_NOT_SUPPLIED, "a stream");
    {
        static const RDCU_DEVADDR pages[1] = { 0x00200000UL };
        Make(4, in, RDCU_DIR_IN, 64)->Pages = pages;
        Own[4].X.PageCount = 1;
        CHECK(UsbDlXferSubmit(in, &Own[4].X) == RDCU_E_PARAM, "a page list where SgMax is 0");
    }
    M.Hold = 1;
    CHECK(UsbDlXferSubmit(in, Make(5, in, RDCU_DIR_IN, 64)) == RDCU_OK, "one in flight");
    CHECK(UsbDlXferSubmit(in, Make(6, in, RDCU_DIR_IN, 64)) == RDCU_E_BUSY, "a second on a pipe of one: busy");
    CHECK(OutCount(p) == 1, "the refused one not outstanding");
    M.Hold = 0;
    Tick();
    CHECK(Own[5].Calls == 1 && Own[6].Calls == 0, "the first called back, the refused never");
    FhMemFailAt = 1;
    CHECK(UsbDlXferSubmit(in, Make(6, in, RDCU_DIR_IN, 64)) == RDCU_OK, "a free request taken, no allocation");
    FhMemFailAt = 0;
    Tick();
    {
        int live = FhMemLive;
        FhMemFailAt = 1;
        /* two free: the submit takes one and leaves the other spare */
        CHECK(UsbDlXferSubmit(in, Make(7, in, RDCU_DIR_IN, 64)) == RDCU_OK, "with a spare left, no allocation");
        FhMemFailAt = 0;
        Tick();
        CHECK(FhMemLive == live, "no memory taken");
    }

    /* the counters (design record 0072, section 3): the host's requests
       alone, not the core's own at enumeration */
    Case = "the counters";
    CHECK(Hc->Counts[RDCU_CTLC_XFERS_ACCEPTED] == 7, "seven accepted, the busy one not");
    CHECK(Hc->Counts[RDCU_CTLC_XFERS_OK] == 5 && Hc->Counts[RDCU_CTLC_XFERS_SHORT] == 1 &&
              Hc->Counts[RDCU_CTLC_XFERS_STALLED] == 1 && Hc->Counts[RDCU_CTLC_XFERS_CANCELLED] == 0 &&
              Hc->Counts[RDCU_CTLC_XFERS_FAILED] == 0,
          "each end by its status");
    CHECK(Hc->Counts[RDCU_CTLC_PIPES_OPENED] == 1 && Hc->Counts[RDCU_CTLC_PIPES_CLOSED] == 0 &&
              Hc->Counts[RDCU_CTLC_DEVS_PRESENTED] == 1 && Hc->Counts[RDCU_CTLC_DEVS_ABSENT] == 0,
          "one pipe opened, one device presented");

    Case = "admission closed";
    FhSetContext(FH_CTX_WORK);
    (void)UsbCtlStop(Hc, FALSE);
    {
        /* the default pipe, the slot's, still a valid handle to submit on */
        static const RDCU_U8 getdev[8] = { 0x80, 6, 0, 1, 0, 0, 18, 0 };
        RDCU_PIPE *p0 = UsbDlDevPipe0(RDev);
        memcpy(Make(0, p0, RDCU_DIR_IN, 18)->Setup, getdev, 8);
        CHECK(UsbDlXferSubmit(p0, &Own[0].X) == RDCU_E_REFUSED, "RDCU_E_REFUSED after the stop");
    }
    Finish();
    CHECK(FhMemLive == 0, "every pipe and request freed at the release and destroy");
    CHECK(Host.KeptCount == 0 && Host.KeptDoneCount == 1, "the start's end told once, with nothing kept");
    NoViolation();
}

static void TestSpareRenewFails(void)
{
    RDCU_PIPE *in;
    int submits;

    if (!Fresh("the spare not renewed")) {
        return;
    }
    in = Open(EP_IN);
    submits = M.Submits;
    FhMemFailAt = 1;
    CHECK(UsbDlXferSubmit(in, Make(0, in, RDCU_DIR_IN, 64)) == RDCU_E_NOMEM, "refused when the spare cannot be renewed");
    FhMemFailAt = 0;
    CHECK(M.Submits == submits && FreeCount((USB_PIPE *)(void *)in) == 1, "nothing given, the spare kept");
    Finish();
    CHECK(FhMemLive == 0, "freed");
    NoViolation();
}

static RDCU_PIPE *HookPipe;
static RDCU_STATUS HookAnswer;

/* a submit made during the cancel's hardware part, as from another
   context (work, no lock held inside the core's cancel) */
static void SubmitDuring(USB_PIPE *p)
{
    (void)p;
    HookAnswer = UsbDlXferSubmit(HookPipe, Make(2, HookPipe, RDCU_DIR_IN, 64));
}

static void TestCancelWork(void)
{
    RDCU_PIPE *in;
    USB_PIPE *p;
    int submits;
    RDCU_U32 t0;

    if (!Fresh("the work form: one the core has")) {
        return;
    }
    in = Open(EP_IN);
    p = (USB_PIPE *)(void *)in;
    M.Hold = 1;
    CHECK(UsbDlXferSubmit(in, Make(0, in, RDCU_DIR_IN, 64)) == RDCU_OK, "in flight");
    HookPipe = in;
    M.CancelHook = SubmitDuring;
    submits = M.Submits;
    t0 = RdcuSvcClockMs();
    CHECK(UsbDlXferCancel(in) == RDCU_OK, "RDCU_OK");
    CHECK(RdcuSvcClockMs() - t0 < 10, "returned at the event the last callback set, not at the wait's slice");
    CHECK(M.Cancels == 1, "the core's cancel made");
    CHECK(Own[0].Calls == 1 && Own[0].Status == RDCU_E_CANCELLED, "the marked one called back cancelled before the return");
    CHECK(HookAnswer == RDCU_OK, "a submit during the hardware part accepted");
    CHECK(Own[2].Calls == 0, "not marked, not ended");
    CHECK(M.Submits == submits + 1 && M.FlightCount == 1 && M.Flight[0]->Req == &Own[2].X,
          "held during the hardware part, given after it");
    CHECK(p->Gate == 0 && p->Cancels == NULL && p->HeldHead == NULL, "the gate open, the record off");
    M.Hold = 0;
    Tick();
    CHECK(Own[2].Calls == 1 && Own[2].Status == RDCU_OK, "it runs to its end");

    Case = "the work form: one ended, its callback still to come";
    M.Hold = 0;
    CHECK(UsbDlXferSubmit(in, Make(3, in, RDCU_DIR_IN, 64)) == RDCU_OK, "accepted");
    /* the poll ends it; its callback is the deferred run's, which the
       cancel's wait makes */
    FhSetContext(FH_CTX_DEFERRED);
    {
        OS_IRQL t = HsLock(Hc);
        MPoll(Hc);
        HsUnlock(Hc, t);
    }
    FhSetContext(FH_CTX_WORK);
    CHECK(Own[3].Calls == 0 && OutCount(p) == 1 && p->Cur == NULL, "ended, outstanding, on the done list");
    submits = M.Cancels;
    CHECK(UsbDlXferCancel(in) == RDCU_OK, "RDCU_OK");
    CHECK(M.Cancels == submits, "no core cancel: nothing of the pipe given to it");
    CHECK(Own[3].Calls == 1 && Own[3].Status == RDCU_OK, "waited for; it keeps the status it ended with");

    Case = "the work form: nothing outstanding";
    CHECK(UsbDlXferCancel(in) == RDCU_OK && p->Gate == 0, "RDCU_OK at once, no gate");
    Finish();
    CHECK(FhMemLive == 0, "freed");
    NoViolation();
}

static void TestResubmit(void)
{
    RDCU_PIPE *in;
    USB_PIPE *p;

    if (!Fresh("a callback that submits again")) {
        return;
    }
    in = Open(EP_IN);
    p = (USB_PIPE *)(void *)in;
    M.Hold = 1;
    CHECK(UsbDlXferSubmit(in, Make(0, in, RDCU_DIR_IN, 64)) == RDCU_OK, "in flight");
    Make(1, in, RDCU_DIR_IN, 64);
    Own[0].ResubmitTo = 2;
    CHECK(UsbDlXferCancel(in) == RDCU_OK, "the cancel returns");
    CHECK(Own[0].Calls == 1 && Own[0].Status == RDCU_E_CANCELLED, "the marked one cancelled");
    CHECK(Own[1].ResubmitAnswer == RDCU_OK && Own[1].Calls == 0, "its callback's submit accepted, a request found");
    CHECK(OutCount(p) == 1 && !p->OutHead->Marked, "the new one outstanding, not marked: the cancel did not wait for it");
    M.Hold = 0;
    Tick();
    CHECK(Own[1].Calls == 1 && Own[1].Status == RDCU_OK, "it completes");
    Finish();
    CHECK(FhMemLive == 0, "freed");
    NoViolation();
}

static void TestCancelRequest(void)
{
    RDCU_PIPE *in;
    USB_PIPE *p;
    RDCU_U32 nb = 0;
    int wakes;

    if (!Fresh("the request form")) {
        return;
    }
    in = Open(EP_IN);
    p = (USB_PIPE *)(void *)in;
    M.Hold = 1;
    CHECK(UsbDlXferSubmit(in, Make(0, in, RDCU_DIR_IN, 64)) == RDCU_OK, "in flight");
    wakes = Host.Wakes;
    FhSetContext(FH_CTX_DEFERRED);
    CHECK(UsbDlXferCancelRequest(in) == 1, "one marked");
    FhSetContext(FH_CTX_WORK);
    CHECK(Host.Wakes == wakes + 1, "the work entry asked");
    CHECK(p->Gate == 1 && Hc->AskHead == p && M.Cancels == 0, "the gate closed, the hardware part owed, not made");
    CHECK(UsbDlXferSubmit(in, Make(1, in, RDCU_DIR_IN, 64)) == RDCU_OK, "a submit while the gate is closed accepted");
    CHECK(p->HeldHead == p->OutTail && M.FlightCount == 1, "held, not given");

    Case = "two cancels with their own bounds";
    CHECK(UsbDlXferCancel(in) == RDCU_OK, "the work form marks both and drains both");
    CHECK(Own[0].Status == RDCU_E_CANCELLED && Own[1].Status == RDCU_E_CANCELLED && Own[1].Calls == 1,
          "the one the core had and the one held, each cancelled once");
    CHECK(M.Cancels == 1 && p->Gate == 1, "one hardware part made, the request form's still owed");
    UsbCtlWork(Hc, &nb);
    CHECK(p->Gate == 0 && Hc->AskHead == NULL, "the work entry made the owed part; the gate open");
    CHECK(Own[0].Calls == 1 && Own[1].Calls == 1, "nothing called back twice");

    Case = "a cancel begun while a callback runs";
    {
        RDCU_PIPE *out = Open(EP_OUT);
        USB_PIPE *po = (USB_PIPE *)(void *)out;
        M.Hold = 0;
        CHECK(UsbDlXferSubmit(out, Make(4, out, RDCU_DIR_OUT, 64)) == RDCU_OK, "accepted");
        Own[4].CancelInside = 1;
        Tick();
        CHECK(Own[4].Calls == 1 && Own[4].CancelCount == 1, "the request whose callback runs is outstanding, marked");
        CHECK(OutCount(po) == 0 && po->Gate == 1, "off the list once its callback returned; the gate closed");
        UsbCtlWork(Hc, &nb);
        CHECK(po->Gate == 0 && Own[4].Calls == 1, "the hardware part ends nothing more; the gate open");
        M.Hold = 1;
    }
    M.Hold = 0;
    Finish();
    CHECK(FhMemLive == 0, "freed");
    NoViolation();
}

static void TestCancelWord(void)
{
    RDCU_PIPE *in;
    USB_PIPE *p;

    if (!Fresh("the cancel word ends the wait")) {
        return;
    }
    in = Open(EP_IN);
    p = (USB_PIPE *)(void *)in;
    M.Hold = 1;
    CHECK(UsbDlXferSubmit(in, Make(0, in, RDCU_DIR_IN, 64)) == RDCU_OK, "in flight");
    /* the host's stop begun: nothing is written, the wait ends at once */
    Host.Cancel = RDCU_CANCEL_STOPPING;
    CHECK(UsbDlXferCancel(in) == RDCU_E_CANCELLED, "RDCU_E_CANCELLED");
    CHECK(p->Cancels == NULL, "its record taken off before it returned");
    CHECK(M.Cancels == 0 && M.FlightCount == 1 && Own[0].Calls == 0,
          "no hardware part: the marked request still the core's, no drain promised");
    CHECK(UsbDlXferSubmit(in, Make(1, in, RDCU_DIR_IN, 64)) != RDCU_OK, "nothing more admitted with the word set");
    FhSetContext(FH_CTX_WORK);
    CHECK(UsbCtlStop(Hc, FALSE), "the stop");
    UsbCtlClose(Hc);
    UsbCtlRelease(Hc);
    CHECK(Own[0].Calls == 1 && Own[0].Status == RDCU_E_CANCELLED, "ended by the stop's retirement, called back at the release");
    UsbCtlFree(Hc);
    M.Hold = 0;
    CHECK(FhMemLive == 0, "freed");
    NoViolation();

    if (!Fresh("the cancel word during the wait")) {
        return;
    }
    in = Open(EP_IN);
    p = (USB_PIPE *)(void *)in;
    M.Hold = 1;
    CHECK(UsbDlXferSubmit(in, Make(0, in, RDCU_DIR_IN, 64)) == RDCU_OK, "in flight");
    /* the request ended by the hardware part waits for its callback; the
       word is set before the first deferred run of the wait makes it */
    CancelArm = 1;
    CHECK(UsbDlXferCancel(in) == RDCU_E_CANCELLED, "RDCU_E_CANCELLED");
    CHECK(p->Cancels == NULL && M.Cancels == 1, "the hardware part made, the record off");
    Finish();
    CHECK(Own[0].Calls == 1 && Own[0].Status == RDCU_E_CANCELLED, "called back once, by the release");
    M.Hold = 0;
    CHECK(FhMemLive == 0, "freed");
    NoViolation();
}

static void Hold(USB_PIPE *p)
{
    OS_IRQL t = HsLock(p->Dev->Hc);
    USB_XFER *x = p->Cur;

    p->Cur = x->QNext;
    if (p->Tail == x) {
        p->Tail = NULL;
    }
    x->QNext = NULL;
    CHECK(UsbXferHold(p->Dev->Hc, x), "a client's request held");
    HsUnlock(p->Dev->Hc, t);
}

static void TestKeptCancel(void)
{
    RDCU_PIPE *in;
    USB_PIPE *p;

    if (!Fresh("a hold during a cancel leaves its mark")) {
        return;
    }
    in = Open(EP_IN);
    p = (USB_PIPE *)(void *)in;
    M.Hold = 1;
    CHECK(UsbDlXferSubmit(in, Make(0, in, RDCU_DIR_IN, 64)) == RDCU_OK, "in flight");
    M.CancelHook = Hold;
    CHECK(UsbDlXferCancel(in) == RDCU_OK, "RDCU_OK once held");
    CHECK(Own[0].Calls == 0, "never called back");
    CHECK(OutCount(p) == 0 && p->Kept, "off the outstanding list; the pipe has a transfer kept");
    CHECK(Host.KeptCount == 0, "not yet told");
    Tick();
    CHECK(Host.KeptCount == 1 && Host.KeptXfer[0] == &Own[0].X && Host.KeptStatus[0] == RDCU_E_KEPT &&
          Host.KeptActual[0] == 0 && Host.KeptContext[0] == &Own[0], "told kept once by the deferred run");
    FhSetContext(FH_CTX_WORK);
    CHECK(UsbDlPipeClose(in) == RDCU_E_KEPT, "the close answers kept");
    CHECK(Hc->Spent == p, "its storage kept: the core's kept state may name it");
    M.Hold = 0;
    Finish();
    CHECK(Host.KeptCount == 1 && Host.KeptDoneCount == 1 && Host.KeptDoneAt == 1, "the start's end told once, after it");
    CHECK(Hc->Counts[RDCU_CTLC_XFERS_KEPT] == 1, "the held request counted (record 0072)");
    NoViolation();
}

static void TestKeptHalt(void)
{
    static const RDCU_DEVADDR pages[2] = { 0x00300000UL, 0x00301000UL };
    RDCU_PIPE *in;
    RDCU_PIPE *out;

    M.Sg = 1;
    if (!Fresh("the unproven halt holds a page list, ends a contiguous buffer")) {
        M.Sg = 0;
        return;
    }
    M.Sg = 0;
    in = Open(EP_IN);
    out = Open(EP_OUT);
    M.Hold = 1;
    Make(0, in, RDCU_DIR_IN, 6000)->Pages = pages;
    Own[0].X.PageCount = 2;
    Own[0].X.PageOffset = 100;
    CHECK(UsbDlXferSubmit(in, &Own[0].X) == RDCU_OK, "a page list accepted");
    CHECK(M.PhysAt[0] == 0x00300000UL + 100 && M.RunAt[0] == 6000, "UsbXferPhys reads the device addresses, one run");
    CHECK(UsbDlXferSubmit(out, Make(1, out, RDCU_DIR_OUT, 64)) == RDCU_OK, "a contiguous buffer accepted");
    M.HaltUnseen = 1;
    FhSetContext(FH_CTX_WORK);
    CHECK(!UsbCtlStop(Hc, FALSE), "the halt not proven");
    CHECK(Host.Absents == 1, "the device told absent at the stop's detach");
    UsbCtlClose(Hc);
    UsbCtlRelease(Hc);
    CHECK(Own[0].Calls == 0 && Host.KeptCount == 1 && Host.KeptXfer[0] == &Own[0].X, "the page list held, told kept");
    CHECK(Own[1].Calls == 1 && Own[1].Status == RDCU_E_CANCELLED, "the contiguous buffer ended");
    CHECK(Host.KeptDoneCount == 1 && Host.KeptDoneAt == 1, "the start's end after the notice");
    UsbCtlFree(Hc);
    M.Hold = 0;
    NoViolation();
}

static void TestPresent(void)
{
    RDCU_DEV_INFO info;
    RDCU_U32 nb = 0;
    int idx;

    if (!Fresh("the presentation and the device's information")) {
        return;
    }
    CHECK(Host.Presents == 1 && Dev->Presented, "presented once at the end of enumeration");
    CHECK(UsbDlDevInfo(RDev, &info) == RDCU_OK, "RDCU_OK");
    CHECK(info.Speed == RDCU_SPEED_FULL && memcmp(info.Device, DevDesc, 18) == 0, "speed and device descriptor");
    CHECK(info.Config == Dev->Config && info.ConfigLength == sizeof(CfgDesc), "the configuration");
    CHECK(info.Port == 1 && info.Parent == RDCU_NULL && info.Route == 0, "its place");
    CHECK(info.SerialLength == sizeof(SerialStr) && info.Serial != RDCU_NULL &&
          memcmp(info.Serial, SerialStr, sizeof(SerialStr)) == 0, "the serial number's descriptor as read");
    CHECK(info.Generation == Dev->Gen && info.MaxTransfer == 65536 && info.SgMax == 0 && !info.IsoOk &&
          !info.QueueOk && info.MaxControl == 65535, "the generation and the limits");
    CHECK(UsbDlDevPipe0(RDev) == (RDCU_PIPE *)(void *)&Dev->Ep0, "the default pipe");
    CHECK(info.HubMtt == RDCU_FALSE && info.TtPort == 0, "no hub and no TT: HubMtt and TtPort 0 (0.19)");
    CHECK(Dev->Address != 0 && info.Address == Dev->Address, "its address on the bus (0.51)");
    Case = "the transaction translators (0.19, record 0066)";
    Dev->HubMtt = 1;
    memset(&info, 0xAA, sizeof(info));
    CHECK(UsbDlDevInfo(RDev, &info) == RDCU_OK && info.HubMtt == RDCU_TRUE && info.TtPort == 0,
          "a hub whose TTs the hub class runs apart: HubMtt, no TT of its own");
    Dev->HubMtt = 0;
    CHECK(UsbDlDevInfo(RDev, &info) == RDCU_OK && info.HubMtt == RDCU_FALSE, "a hub left single-TT: not HubMtt");
    Dev->TtHub = Dev;
    Dev->TtPort = 3;
    CHECK(UsbDlDevInfo(RDev, &info) == RDCU_OK && info.TtPort == 3 && info.HubMtt == RDCU_FALSE,
          "behind a high-speed hub: its TT port");
    Dev->TtHub = NULL;
    CHECK(UsbDlDevInfo(RDev, &info) == RDCU_OK && info.TtPort == 0, "no TT hub: TtPort 0 whatever the field holds");
    Dev->TtPort = 0;
    Case = "the presentation and the device's information";
    Hc->Type = HC_UHCI;
    CHECK(UsbDlDevInfo(RDev, &info) == RDCU_OK && info.MaxControl == 65535, "UHCI: no packet count of its own (record 0055, section 11)");
    Hc->MaxXfer = 4096;
    CHECK(UsbDlDevInfo(RDev, &info) == RDCU_OK && info.MaxControl == 4096 && info.MaxTransfer == 4096,
          "never above the core's largest transfer, which a submit's check takes");
    Hc->MaxXfer = 65536;
    Hc->Type = HC_OHCI;

    Case = "the absence and its ticket";
    idx = Dev->Index;
    Host.AbsentTicket = 7;
    Host.AbsentDoneAnswer = RDCU_FALSE;
    M.Plugged = 0;
    M.Change = 1;
    UsbCtlWork(Hc, &nb);
    CHECK(Host.Absents == 1 && Dev->Absent && Dev->Ticket == 7, "told absent, the ticket kept");
    CHECK(Hc->Counts[RDCU_CTLC_DEVS_ABSENT] == 1, "the absence counted (record 0072)");
    CHECK(UsbDlDevInfo(RDev, &info) == RDCU_E_GONE, "RdcuDevInfo answers gone");
    M.Plugged = 1;
    M.Change = 1;
    UsbCtlWork(Hc, &nb);
    CHECK(Hc->RootDev[1] != NULL && Hc->RootDev[1]->Index != idx, "the slot passed over while its ticket is not done");
    CHECK(Host.Presents == 2, "the new device presented");
    M.Plugged = 0;
    M.Change = 1;
    UsbCtlWork(Hc, &nb);
    Host.AbsentDoneAnswer = RDCU_TRUE;
    Host.AbsentTicket = 0;
    M.Plugged = 1;
    M.Change = 1;
    UsbCtlWork(Hc, &nb);
    CHECK(Hc->RootDev[1] != NULL && Hc->RootDev[1]->Index == idx, "taken again once done");
    Finish();
    CHECK(FhMemLive == 0, "freed");
    NoViolation();

    M.Hub = 1;
    if (Fresh("a hub is not presented")) {
        CHECK(Dev->IsHub && Host.Presents == 0, "the hub is the core's own");
        CHECK(UsbDlDevInfo(RDev, &info) == RDCU_OK && info.HubMtt == RDCU_FALSE && info.TtPort == 0,
              "its information answered all the same, a full-speed hub not HubMtt (0.19)");
        Finish();
        CHECK(Host.Absents == 0, "nor told absent");
        NoViolation();
    }
    M.Hub = 0;

    Host.PresentAnswer = 0;
    if (Fresh("a presentation refused")) {
        /* the device enumerated with the default answer; a refusal is
           modelled for the next one */
        Host.PresentAnswer = RDCU_E_FAILED;
        M.Plugged = 0;
        M.Change = 1;
        UsbCtlWork(Hc, &nb);
        M.Plugged = 1;
        M.Change = 1;
        UsbCtlWork(Hc, &nb);
        CHECK(Hc->RootDev[1] != NULL && !Hc->RootDev[1]->Presented, "not presented");
        CHECK(Host.Absents == 1, "the first told absent");
        Finish();
        CHECK(Host.Absents == 1, "the refused one never told absent");
        NoViolation();
    }
}

static void TestPipes(void)
{
    RDCU_PIPE *p1 = RDCU_NULL;
    RDCU_PIPE *in;
    UCHAR fake[7];
    int live;

    if (!Fresh("a pipe's open")) {
        return;
    }
    memcpy(fake, EP_IN, 7);
    CHECK(UsbDlPipeOpen(RDev, fake, &p1) == RDCU_E_PARAM && p1 == RDCU_NULL, "an endpoint not inside Config");
    CHECK(UsbDlPipeOpen(RDev, Dev->Config + 9, &p1) == RDCU_E_PARAM, "an interface descriptor");
    CHECK(UsbDlPipeOpen(RDev, EP_ALT1, &p1) == RDCU_E_PARAM, "an endpoint of an alternate not selected");
    CHECK(UsbDlPipeOpen(RDev, EP_ISO, &p1) == RDCU_E_NOT_SUPPLIED, "isochronous where IsoOk is 0");
    CHECK(UsbDlPipeOpen(RDev, EP_CTL, &p1) == RDCU_E_NOT_SUPPLIED && p1 == RDCU_NULL,
          "a control endpoint but the default pipe not supplied");
    live = FhMemLive;
    in = Open(EP_IN);
    CHECK(UsbDlPipeOpen(RDev, EP_IN, &p1) == RDCU_E_PARAM, "an endpoint already open");
    CHECK(UsbDlPipeClose(UsbDlDevPipe0(RDev)) == RDCU_E_PARAM, "the default pipe's close refused");
    CHECK(UsbDlPipeReset(UsbDlDevPipe0(RDev)) == RDCU_E_PARAM, "the default pipe's reset refused");

    Case = "a pipe's reset";
    M.Stall = 1;
    CHECK(UsbDlXferSubmit(in, Make(0, in, RDCU_DIR_IN, 64)) == RDCU_OK, "accepted");
    Tick();
    CHECK(Own[0].Status == RDCU_E_STALL, "stalled");
    M.Stall = 0;
    CHECK(UsbDlPipeReset(in) == RDCU_OK, "RDCU_OK");
    CHECK(M.ClearHalts == 1 && M.PipeResets == 1 && !((USB_PIPE *)(void *)in)->Halted, "CLEAR_FEATURE sent, the core's toggle reset");

    Case = "a pipe's close";
    CHECK(UsbDlPipeClose(in) == RDCU_OK, "RDCU_OK");
    CHECK(Dev->Pipes == NULL && FhMemLive == live, "off the device, its storage and requests freed");
    in = Open(EP_IN);
    M.Hold = 1;
    CHECK(UsbDlXferSubmit(in, Make(1, in, RDCU_DIR_IN, 64)) == RDCU_OK, "in flight");
    CHECK(UsbDlPipeClose(in) == RDCU_OK && Own[1].Calls == 1 && Own[1].Status == RDCU_E_CANCELLED,
          "the close drains first");
    CHECK(FhMemLive == live, "freed");
    CHECK(Hc->Counts[RDCU_CTLC_PIPES_OPENED] == 2 && Hc->Counts[RDCU_CTLC_PIPES_CLOSED] == 2 &&
              Hc->Counts[RDCU_CTLC_XFERS_CANCELLED] == 1 && Hc->Counts[RDCU_CTLC_XFERS_STALLED] == 1,
          "two opened and closed, one cancelled, one stalled (record 0072)");
    M.Hold = 0;
    Finish();
    CHECK(FhMemLive == 0, "freed");
    NoViolation();
}

static void TestLeftOpen(void)
{
    RDCU_PIPE *in;
    RDCU_PIPE *out;
    RDCU_U32 nb = 0;
    USB_PIPE *pi;

    if (!Fresh("pipes the host left open at the absence")) {
        return;
    }
    in = Open(EP_IN);
    out = Open(EP_OUT);
    pi = (USB_PIPE *)(void *)in;
    M.Hold = 1;
    CHECK(UsbDlXferSubmit(in, Make(0, in, RDCU_DIR_IN, 64)) == RDCU_OK, "in flight");
    M.Plugged = 0;
    M.Change = 1;
    UsbCtlWork(Hc, &nb);
    CHECK(Host.Absents == 1 && Dev->Pipes == NULL, "told absent; both closed by the core");
    CHECK(M.PipeCloses >= 2, "the core's close of each");
    CHECK(Hc->Spent == pi && pi->OutHead != NULL, "the one with a request outstanding kept until its callback");
    Tick();
    CHECK(Own[0].Calls == 1 && Own[0].Status == RDCU_E_CANCELLED, "called back, cancelled");
    CHECK(Hc->Spent == NULL, "freed by the deferred run");
    (void)out;

    Case = "a request held at the absence";
    M.Plugged = 1;
    M.Change = 1;
    UsbCtlWork(Hc, &nb);
    Dev = Hc->RootDev[1];
    RDev = (RDCU_DEV *)(void *)Dev;
    CHECK(Dev != NULL, "a device again");
    if (Dev != NULL) {
        in = Open(EP_IN);
        {
            /* held by a Clear TT Buffer's hold, which the absence's close
               forgets without giving it */
            USB_PIPE *q = (USB_PIPE *)(void *)in;
            OS_IRQL k = HsLock(Hc);
            q->TtHold |= USB_TT_HELD;
            HsUnlock(Hc, k);
        }
        CHECK(UsbDlXferSubmit(in, Make(2, in, RDCU_DIR_IN, 64)) == RDCU_OK, "one held behind the hold");
        M.Plugged = 0;
        M.Change = 1;
        UsbCtlWork(Hc, &nb);
        Tick();
        CHECK(Own[2].Calls == 1 && Own[2].Status == RDCU_E_CANCELLED, "the held one ended by the close at the absence");
        CHECK(Hc->Spent == NULL, "the pipe freed");
    }
    M.Hold = 0;
    Finish();
    CHECK(FhMemLive == 0, "freed");
    NoViolation();

    if (!Fresh("a close the cancel word ended")) {
        return;
    }
    in = Open(EP_IN);
    pi = (USB_PIPE *)(void *)in;
    M.Hold = 1;
    CHECK(UsbDlXferSubmit(in, Make(0, in, RDCU_DIR_IN, 64)) == RDCU_OK, "in flight");
    M.CancelHook = Hold;    /* replaced below: the core never answers */
    M.CancelHook = NULL;
    Host.Cancel = RDCU_CANCEL_STOPPING;
    CHECK(UsbDlPipeClose(in) == RDCU_E_CANCELLED, "RDCU_E_CANCELLED");
    CHECK(pi->Late && Dev->Pipes == pi && pi->Cancels == NULL, "still the device's, its record off");
    FhSetContext(FH_CTX_WORK);
    (void)UsbCtlStop(Hc, FALSE);
    CHECK(Dev->Pipes == NULL || !Dev->InUse, "closed by the stop");
    Tick();
    CHECK(Own[0].Calls == 1 && Hc->Spent == pi, "called back by a deferred run; its storage kept to the release");
    UsbCtlClose(Hc);
    UsbCtlRelease(Hc);
    CHECK(Own[0].Calls == 1 && Hc->Spent == NULL, "freed at the release");
    UsbCtlFree(Hc);
    M.Hold = 0;
    CHECK(FhMemLive == 0, "freed");
    NoViolation();
}

static RDCU_PIPE *ClosePipe;
static RDCU_STATUS CloseAnswer;
static int ClosesInside;

/* the client's close, made from another context while a submit is
   between its request and its spare (TakeReq's allocation) */
static void CloseInside(void *c)
{
    (void)c;
    CloseAnswer = UsbDlPipeClose(ClosePipe);
    ClosesInside = M.PipeCloses;
}

static void TestCloseEntry(void)
{
    RDCU_PIPE *in;
    USB_PIPE *p;
    RDCU_STATUS s;
    RDCU_U32 nb = 0;
    RDCU_U32 t0;
    int live;
    int closes;

    if (!Fresh("a submit during the close refused")) {
        return;
    }
    live = FhMemLive;
    in = Open(EP_IN);
    M.Hold = 1;
    CHECK(UsbDlXferSubmit(in, Make(0, in, RDCU_DIR_IN, 64)) == RDCU_OK, "in flight");
    Make(1, in, RDCU_DIR_IN, 64);
    Own[0].ResubmitTo = 2;
    HookPipe = in;
    HookAnswer = RDCU_OK;
    M.CancelHook = SubmitDuring;
    CHECK(UsbDlPipeClose(in) == RDCU_OK, "RDCU_OK");
    CHECK(HookAnswer == RDCU_E_REFUSED && Own[2].Calls == 0, "a submit during the core's cancel refused");
    CHECK(Own[0].Calls == 1 && Own[0].Status == RDCU_E_CANCELLED, "the one in flight cancelled");
    CHECK(Own[1].ResubmitAnswer == RDCU_E_REFUSED && Own[1].Calls == 0, "its callback's submit refused");
    CHECK(FhMemLive == live, "the pipe and its requests freed");
    M.Hold = 0;
    Finish();
    CHECK(FhMemLive == 0, "freed");
    NoViolation();

    if (!Fresh("the close waits for a submit still in the pipe")) {
        return;
    }
    live = FhMemLive;
    in = Open(EP_IN);
    p = (USB_PIPE *)(void *)in;
    p->Entering = 1;
    LeavePipe = p;
    LeaveArm = 3;
    closes = M.PipeCloses;
    ClosesAtLeave = -1;
    t0 = RdcuSvcClockMs();
    CHECK(UsbDlPipeClose(in) == RDCU_OK, "RDCU_OK");
    CHECK(RdcuSvcClockMs() - t0 >= 3, "it waited");
    CHECK(ClosesAtLeave == closes, "the core's close not made while the submit was in the pipe");
    CHECK(M.PipeCloses == closes + 1 && FhMemLive == live, "then closed and freed");
    Finish();
    CHECK(FhMemLive == 0, "freed");
    NoViolation();

    if (!Fresh("a close while a submit is between its request and its spare")) {
        return;
    }
    in = Open(EP_IN);
    p = (USB_PIPE *)(void *)in;
    ClosePipe = in;
    CloseAnswer = RDCU_OK;
    closes = M.PipeCloses;
    ClosesInside = -1;
    /* the close waits for the submit, which cannot go on meanwhile on one
       thread: the stop's word ends the wait */
    CancelArm = 5;
    FhMemHook = CloseInside;
    s = UsbDlXferSubmit(in, Make(0, in, RDCU_DIR_IN, 64));
    CHECK(CloseAnswer == RDCU_E_CANCELLED && ClosesInside == closes, "the close ended by the word, nothing closed under the submit");
    CHECK(p->Late && p->Closing && p->Entering == 0, "the pipe kept to the release, the submit gone from it");
    CHECK(s != RDCU_OK && Own[0].Calls == 0, "the submit refused, no callback");
    FhSetContext(FH_CTX_WORK);
    Finish();
    CHECK(FhMemLive == 0, "freed at the release");
    NoViolation();

    if (!Fresh("the detach waits for a submit still in the pipe")) {
        return;
    }
    in = Open(EP_IN);
    p = (USB_PIPE *)(void *)in;
    p->Entering = 1;
    LeavePipe = p;
    LeaveArm = 3;
    closes = M.PipeCloses;
    ClosesAtLeave = -1;
    M.Plugged = 0;
    M.Change = 1;
    UsbCtlWork(Hc, &nb);
    CHECK(Host.Absents == 1 && Dev->Pipes == NULL, "told absent, the pipe closed");
    CHECK(ClosesAtLeave == closes, "the core's close not made while the submit was in the pipe");
    CHECK(Hc->Spent == NULL, "freed once the submit left");
    Finish();
    CHECK(FhMemLive == 0, "freed");
    NoViolation();

    if (!Fresh("a submit during a pipe's reset refused, then accepted")) {
        return;
    }
    in = Open(EP_IN);
    p = (USB_PIPE *)(void *)in;
    M.Hold = 1;
    CHECK(UsbDlXferSubmit(in, Make(0, in, RDCU_DIR_IN, 64)) == RDCU_OK, "in flight");
    Make(1, in, RDCU_DIR_IN, 64);
    Own[0].ResubmitTo = 2;
    HookPipe = in;
    HookAnswer = RDCU_OK;
    M.ResetHook = SubmitDuring;
    closes = M.Submits;
    CHECK(UsbDlPipeReset(in) == RDCU_OK, "RDCU_OK");
    CHECK(Own[0].Calls == 1 && Own[0].Status == RDCU_E_CANCELLED, "the one in flight cancelled");
    CHECK(Own[1].ResubmitAnswer == RDCU_E_REFUSED && Own[1].Calls == 0, "its callback's submit refused");
    CHECK(M.PipeResets == 1 && HookAnswer == RDCU_E_REFUSED && Own[2].Calls == 0,
          "a submit during the core's reset of the endpoint refused");
    CHECK(OutCount(p) == 0 && M.Submits == closes + 1, "nothing given but the CLEAR_FEATURE during the reset");
    CHECK(!p->Closing && p->Entering == 0, "open again");
    M.Hold = 0;
    CHECK(UsbDlXferSubmit(in, Make(3, in, RDCU_DIR_IN, 64)) == RDCU_OK, "a submit after the reset accepted");
    Tick();
    CHECK(Own[3].Calls == 1 && Own[3].Status == RDCU_OK, "and completed");
    CHECK(UsbDlPipeClose(in) == RDCU_OK, "closed");
    Finish();
    CHECK(FhMemLive == 0, "freed");
    NoViolation();

    if (!Fresh("the stop's detach with a submit still in the pipe")) {
        return;
    }
    in = Open(EP_IN);
    p = (USB_PIPE *)(void *)in;
    p->Entering = 1;
    Host.Cancel = RDCU_CANCEL_STOPPING;
    FhSetContext(FH_CTX_WORK);
    (void)UsbCtlStop(Hc, FALSE);
    CHECK(Dev->Pipes == NULL && Hc->Spent == p, "closed by the stop, its storage kept while the submit is in it");
    p->Entering = 0;
    UsbCtlClose(Hc);
    UsbCtlRelease(Hc);
    CHECK(Hc->Spent == NULL, "freed at the release once it left");
    UsbCtlFree(Hc);
    CHECK(FhMemLive == 0, "freed");
    NoViolation();
}

static void TestControl(void)
{
    static const RDCU_U8 getdev[8] = { 0x80, 6, 0, 1, 0, 0, 18, 0 };
    static const RDCU_U8 setfeat[8] = { 0x00, 3, 1, 0, 0, 0, 2, 0 };
    static const RDCU_U8 getstat[8] = { 0x80, 0, 0, 0, 0, 0, 2, 0 };
    RDCU_U32 bytes = 0;
    UCHAR buf[32];
    RDCU_PIPE *p0;
    USB_PIPE *e0;

    if (!Fresh("the synchronous control transfer")) {
        return;
    }
    CHECK(UsbDlDevControl(RDev, getdev, 18, RDCU_CTL_POLICY_RECOVER, &bytes) == RDCU_CTL_DONE && bytes == 18, "done");
    CHECK(UsbDlDevControlData(RDev, buf, sizeof(buf)) == 18 && memcmp(buf, DevDesc, 18) == 0, "its data");
    CHECK(UsbDlDevControlData(RDev, buf, 4) == 4, "at most max");
    CHECK(UsbDlDevControl(RDev, setfeat, 2, RDCU_CTL_POLICY_RECOVER, &bytes) == RDCU_CTL_NOT_SENT, "an OUT with data");
    CHECK(UsbDlDevControl(RDev, getdev, 17, RDCU_CTL_POLICY_RECOVER, &bytes) == RDCU_CTL_NOT_SENT, "wLength not length");
    CHECK(UsbDlDevControl(RDev, getstat, 2, RDCU_CTL_POLICY_RECOVER, &bytes) == RDCU_CTL_STALLED, "a stall");
    CHECK(!Dev->SyncTurn, "the default pipe's turn given back");

    Case = "a client's control transfer on the default pipe";
    p0 = UsbDlDevPipe0(RDev);
    e0 = (USB_PIPE *)(void *)p0;
    memcpy(Make(0, p0, RDCU_DIR_IN, 18)->Setup, getdev, 8);
    CHECK(UsbDlXferSubmit(p0, &Own[0].X) == RDCU_OK, "accepted");
    CHECK(memcmp(M.LastSetup, getdev, 8) == 0 && M.LastSetupPhys == Dev->PagePhys + USB_DEV_SETUP_OFF,
          "its setup copied at the give, to bytes 8 to 15 of the device's page");
    Tick();
    CHECK(Own[0].Status == RDCU_OK && Own[0].Actual == 18 && memcmp(Own[0].Buf, DevDesc, 18) == 0, "its data in its buffer");
    memcpy(Make(1, p0, RDCU_DIR_IN, 18)->Setup, getdev, 8);
    Own[1].X.Setup[6] = 17;
    CHECK(UsbDlXferSubmit(p0, &Own[1].X) == RDCU_E_PARAM, "wLength not Length refused");

    Case = "the default pipe's turns";
    M.ControlHold = 1;
    M.Hold = 1;
    memcpy(Make(2, p0, RDCU_DIR_IN, 18)->Setup, getdev, 8);
    CHECK(UsbDlXferSubmit(p0, &Own[2].X) == RDCU_OK, "a client's in flight");
    memcpy(Make(3, p0, RDCU_DIR_IN, 18)->Setup, getdev, 8);
    CHECK(UsbDlXferSubmit(p0, &Own[3].X) == RDCU_E_BUSY, "a client's second refused busy");
    {
        /* the core's own behind it: held, then given when the client's
           has ended; the client's own answered by the poll */
        RDCU_U32 r;
        M.ControlHold = 0;
        r = UsbDlDevControl(RDev, getdev, 18, RDCU_CTL_POLICY_RECOVER, &bytes);
        CHECK(r == RDCU_CTL_DONE, "the core's own done after the client's");
        CHECK(Own[2].Calls == 1 && Own[2].Status == RDCU_OK, "the client's ended first, its own status");
    }
    CHECK(e0->HeldHead == NULL && e0->Cur == NULL, "nothing left on the default pipe");
    M.Hold = 0;
    Finish();
    CHECK(FhMemLive == 0, "freed");
    NoViolation();
}

static void TestSlotBusy(void)
{
    static const RDCU_U8 getdev[8] = { 0x80, 6, 0, 1, 0, 0, 18, 0 };
    RDCU_U32 nb = 0;
    RDCU_PIPE *p0;
    int idx;

    if (!Fresh("a slot whose default pipe has a request outstanding")) {
        return;
    }
    p0 = UsbDlDevPipe0(RDev);
    idx = Dev->Index;
    M.ControlHold = 0;
    M.Hold = 1;
    memcpy(Make(0, p0, RDCU_DIR_IN, 18)->Setup, getdev, 8);
    CHECK(UsbDlXferSubmit(p0, &Own[0].X) == RDCU_OK, "a client's on the default pipe");
    /* unplugged: the request ended by the detach, its callback still to
       come */
    M.Plugged = 0;
    M.Change = 1;
    UsbCtlWork(Hc, &nb);
    CHECK(!Hc->Devs[idx].InUse && Own[0].Calls == 0, "detached, the callback not yet made");
    CHECK(!UsbDlSlotFree(Hc, &Hc->Devs[idx]), "the slot not to be taken again");
    Tick();
    CHECK(Own[0].Calls == 1 && Own[0].Status == RDCU_E_CANCELLED, "called back, cancelled");
    CHECK(UsbDlSlotFree(Hc, &Hc->Devs[idx]), "then free");
    Hc->Devs[idx].Ep0.Entering = 1;
    CHECK(!UsbDlSlotFree(Hc, &Hc->Devs[idx]), "a submit still in its default pipe keeps the slot");
    Hc->Devs[idx].Ep0.Entering = 0;
    M.Hold = 0;
    Finish();
    CHECK(FhMemLive == 0, "freed");
    NoViolation();
}

static void TestTtHold(void)
{
    RDCU_PIPE *in;
    USB_PIPE *p;
    OS_IRQL t;
    BOOLEAN ended;

    if (!Fresh("a Clear TT Buffer's hold beside the gate")) {
        return;
    }
    in = Open(EP_IN);
    p = (USB_PIPE *)(void *)in;
    M.Hold = 1;
    CHECK(UsbDlXferSubmit(in, Make(0, in, RDCU_DIR_IN, 64)) == RDCU_OK, "in flight");
    t = HsLock(Hc);
    p->TtHold |= USB_TT_HELD;
    HsUnlock(Hc, t);
    FhSetContext(FH_CTX_DEFERRED);
    CHECK(UsbDlXferCancelRequest(in) == 1, "marked");
    FhSetContext(FH_CTX_WORK);
    CHECK(UsbDlXferSubmit(in, Make(1, in, RDCU_DIR_IN, 64)) == RDCU_OK, "a submit while both hold accepted");
    CHECK(p->HeldHead == p->OutTail, "held");
    {
        RDCU_U32 nb = 0;
        UsbCtlWork(Hc, &nb);
    }
    CHECK(p->Gate == 0 && p->HeldHead != NULL && M.FlightCount == 0, "the gate open, the hold left: nothing given");
    Tick();
    CHECK(p->HeldHead != NULL, "a deferred run gives nothing while the hold lasts");
    t = HsLock(Hc);
    p->TtHold = 0;
    ended = UsbDlFeed(p);
    HsUnlock(Hc, t);
    CHECK(!ended && p->HeldHead == NULL && M.FlightCount == 1 && M.Flight[0]->Req == &Own[1].X,
          "the hold's end gives it");
    M.Hold = 0;
    Tick();
    CHECK(Own[0].Status == RDCU_E_CANCELLED && Own[1].Status == RDCU_OK, "each once, its own status");
    Finish();
    CHECK(FhMemLive == 0, "freed");
    NoViolation();
}

static void TestHeldTurns(void)
{
    RDCU_PIPE *in;
    USB_PIPE *p;
    RDCU_U32 nb = 0;

    if (!Fresh("held requests given one at a time")) {
        return;
    }
    in = Open(EP_IN);
    p = (USB_PIPE *)(void *)in;
    M.Hold = 1;
    CHECK(UsbDlXferSubmit(in, Make(0, in, RDCU_DIR_IN, 64)) == RDCU_OK, "in flight");
    FhSetContext(FH_CTX_DEFERRED);
    CHECK(UsbDlXferCancelRequest(in) == 1, "marked");
    FhSetContext(FH_CTX_WORK);
    CHECK(UsbDlXferSubmit(in, Make(1, in, RDCU_DIR_IN, 64)) == RDCU_OK &&
          UsbDlXferSubmit(in, Make(2, in, RDCU_DIR_IN, 64)) == RDCU_OK, "two accepted behind the gate");
    UsbCtlWork(Hc, &nb);
    CHECK(M.FlightCount == 1 && M.Flight[0]->Req == &Own[1].X && p->HeldHead != NULL,
          "the first held given, the second still held: the core has one at a time");
    M.Hold = 0;
    Tick();
    CHECK(Own[1].Status == RDCU_OK && M.FlightCount == 1 && M.Flight[0]->Req == &Own[2].X,
          "the second given by the deferred run after the first ended");
    Tick();
    CHECK(Own[0].Status == RDCU_E_CANCELLED && Own[2].Status == RDCU_OK && p->HeldHead == NULL, "each once, in order");

    Case = "a request held at the stop";
    M.Hold = 1;
    CHECK(UsbDlXferSubmit(in, Make(3, in, RDCU_DIR_IN, 64)) == RDCU_OK, "in flight");
    FhSetContext(FH_CTX_DEFERRED);
    CHECK(UsbDlXferCancelRequest(in) == 1, "marked");
    FhSetContext(FH_CTX_WORK);
    CHECK(UsbDlXferSubmit(in, Make(4, in, RDCU_DIR_IN, 64)) == RDCU_OK && p->HeldHead != NULL, "held");
    Finish();
    CHECK(Own[4].Calls == 1 && Own[4].Status == RDCU_E_CANCELLED, "ended by the stop's retirement, never given");
    CHECK(Own[3].Calls == 1 && Own[3].Status == RDCU_E_CANCELLED, "the one the core had ended too");
    M.Hold = 0;
    CHECK(FhMemLive == 0, "freed");
    NoViolation();
}

static void TestTurnRecovery(void)
{
    static const RDCU_U8 getdev[8] = { 0x80, 6, 0, 1, 0, 0, 18, 0 };
    static const RDCU_U8 getstat[8] = { 0x80, 0, 0, 0, 0, 0, 2, 0 };
    RDCU_U32 bytes = 0;
    RDCU_PIPE *p0;

    if (!Fresh("the core's turn kept through its recovery")) {
        return;
    }
    p0 = UsbDlDevPipe0(RDev);
    memcpy(Make(0, p0, RDCU_DIR_IN, 18)->Setup, getdev, 8);
    WaitPipe = p0;
    WaitXfer = &Own[0].X;
    CHECK(UsbDlDevControl(RDev, getstat, 2, RDCU_CTL_POLICY_RECOVER, &bytes) == RDCU_CTL_STALLED, "the core's own stalled");
    CHECK(WaitAnswer == RDCU_OK, "a client's submitted during its wait accepted");
    CHECK(M.PipeResets == 1 && M.ResetUnderClient == 0, "its recovery reset the pipe with no client's request given");
    Tick();
    CHECK(Own[0].Calls == 1 && Own[0].Status == RDCU_OK, "the client's given after the turn, done");

    Case = "the core's own timed out: that request alone ended";
    M.ControlHold = 1;
    memcpy(Make(1, p0, RDCU_DIR_IN, 18)->Setup, getdev, 8);
    WaitXfer = &Own[1].X;
    CHECK(UsbDlDevControl(RDev, getdev, 18, RDCU_CTL_POLICY_WITHDRAW, &bytes) == RDCU_CTL_NOT_SENT,
          "past its deadline, withdrawn: not sent");
    CHECK(WaitAnswer == RDCU_OK && Own[1].Calls == 0, "the client's held behind it, not ended");
    M.ControlHold = 0;
    Tick();
    CHECK(Own[1].Calls == 1 && Own[1].Status == RDCU_OK, "given after the turn, done");

    Case = "the core's own timed out while held behind a client's";
    M.ClientHold = 1;
    memcpy(Make(2, p0, RDCU_DIR_IN, 18)->Setup, getdev, 8);
    CHECK(UsbDlXferSubmit(p0, &Own[2].X) == RDCU_OK, "a client's in flight");
    {
        int resets = M.PipeResets;
        int cancels = M.Cancels;
        CHECK(UsbDlDevControl(RDev, getdev, 18, RDCU_CTL_POLICY_RECOVER, &bytes) == RDCU_CTL_NOT_SENT,
              "never given: not sent, whatever the policy");
        CHECK(M.PipeResets == resets && M.Cancels == cancels && M.ResetUnderClient == 0,
              "no cancel and no reset of the pipe the client's is on");
    }
    M.ClientHold = 0;
    Tick();
    CHECK(Own[2].Calls == 1 && Own[2].Status == RDCU_OK, "the client's completes normally");
    Finish();
    CHECK(FhMemLive == 0, "freed");
    NoViolation();
}

static void TestIso(void)
{
    RDCU_ISO_PACKET pk[3];
    RDCU_PIPE *iso;
    int i;

    M.Iso = 1;
    if (!Fresh("isochronous packets")) {
        M.Iso = 0;
        return;
    }
    M.Iso = 0;
    iso = Open(EP_ISO);
    memset(pk, 0, sizeof(pk));
    for (i = 0; i < 3; i++) {
        pk[i].Offset = (RDCU_U32)i * 64;
        pk[i].Length = 64;
    }
    Make(0, iso, RDCU_DIR_IN, 192)->Packets = pk;
    Own[0].X.PacketCount = 3;
    Own[0].X.StartPolicy = RDCU_ISO_AT_FRAME;
    CHECK(UsbDlXferSubmit(iso, &Own[0].X) == RDCU_E_NOT_SUPPLIED, "a start frame not supplied");
    Own[0].X.StartPolicy = RDCU_ISO_ASAP;
    pk[2].Length = 70000;
    CHECK(UsbDlXferSubmit(iso, &Own[0].X) == RDCU_E_PARAM, "a packet above 65,535 bytes");
    pk[2].Length = 64;
    {
        static RDCU_DEVADDR pg[1] = { 0x00100000UL };
        int submits = M.Submits;

        Own[0].X.Pages = pg;
        Own[0].X.PageCount = 1;
        CHECK(UsbDlXferSubmit(iso, &Own[0].X) == RDCU_E_NOT_SUPPLIED && M.Submits == submits,
              "a page list on an isochronous pipe not supplied, nothing given");
        Own[0].X.Pages = RDCU_NULL;
        Own[0].X.PageCount = 0;
    }
    CHECK(UsbDlXferSubmit(iso, &Own[0].X) == RDCU_OK, "accepted");
    CHECK(M.Flight[0]->IsoCount == 3 && M.Flight[0]->Iso[1].Offset == 64 && M.Flight[0]->Iso[1].Length == 64,
          "the packets copied to the request's list");
    Tick();
    CHECK(Own[0].Status == RDCU_OK && pk[0].Actual == 64 && pk[2].Actual == 64 && pk[1].Status == RDCU_OK,
          "the results back in the owner's list");
    Finish();
    CHECK(FhMemLive == 0, "freed");
    NoViolation();

    M.Iso = 1;
    if (!Fresh("isochronous packets of a cancelled transfer")) {
        M.Iso = 0;
        return;
    }
    M.Iso = 0;
    iso = Open(EP_ISO);
    {
        static RDCU_ISO_PACKET pa[2];
        static RDCU_ISO_PACKET pb[2];
        RDCU_U32 nb = 0;

        memset(pa, 0, sizeof(pa));
        memset(pb, 0, sizeof(pb));
        for (i = 0; i < 2; i++) {
            pa[i].Offset = pb[i].Offset = (RDCU_U32)i * 64;
            pa[i].Length = pb[i].Length = 64;
            pa[i].Status = pb[i].Status = RDCU_OK;
        }
        M.Hold = 1;
        Make(0, iso, RDCU_DIR_IN, 128)->Packets = pa;
        Own[0].X.PacketCount = 2;
        CHECK(UsbDlXferSubmit(iso, &Own[0].X) == RDCU_OK, "one in flight");
        CHECK(UsbDlXferCancelRequest(iso) == 1, "marked, the gate closed");
        Make(1, iso, RDCU_DIR_IN, 128)->Packets = pb;
        Own[1].X.PacketCount = 2;
        CHECK(UsbDlXferSubmit(iso, &Own[1].X) == RDCU_OK && ((USB_PIPE *)(void *)iso)->HeldHead != NULL,
              "one held behind the gate");
        CHECK(UsbDlXferCancelRequest(iso) == 2, "both marked");
        UsbCtlWork(Hc, &nb);
        Tick();
        CHECK(Own[0].Calls == 1 && Own[0].Status == RDCU_E_CANCELLED &&
              pa[0].Status == RDCU_E_CANCELLED && pa[1].Status == RDCU_E_CANCELLED && pa[0].Actual == 0,
              "the one the core had: its unfinished packets cancelled");
        CHECK(Own[1].Calls == 1 && Own[1].Status == RDCU_E_CANCELLED &&
              pb[0].Status == RDCU_E_CANCELLED && pb[1].Status == RDCU_E_CANCELLED && pb[1].Actual == 0,
              "the one never given: its packets cancelled, not answered done");
        M.Hold = 0;
    }
    Finish();
    CHECK(FhMemLive == 0, "freed");
    NoViolation();
}

/* ---- The one-transfer form (record 0065, question 1358) ------------- */

/* A second one-transfer cancel of the request the core has, made inside
   the core's cancel of the first one's hardware part, as from another
   context */
static RDCU_XFER *AgainXfer;
static RDCU_BOOL AgainAnswer;

static void CancelOneDuring(USB_PIPE *p)
{
    AgainAnswer = UsbDlXferCancelOne((RDCU_PIPE *)(void *)p, AgainXfer);
}

static void TestCancelOneEdges(void)
{
    RDCU_PIPE *in;
    USB_PIPE *p;
    RDCU_U32 nb = 0;
    int wakes;
    int kicks;
    ULONG gate;

    M.CancelHook = NULL;
    if (!Fresh("the one-transfer form: the port reset's gate")) {
        return;
    }
    in = Open(EP_IN);
    p = (USB_PIPE *)(void *)in;
    M.Hold = 1;
    CHECK(UsbDlXferSubmit(in, Make(0, in, RDCU_DIR_IN, 64)) == RDCU_OK, "in flight");
    wakes = Host.Wakes;
    kicks = Host.Kicks;
    Dev->ResetStep = USB_DL_RESET_RUN;
    CHECK(UsbDlXferCancelOne(in, &Own[0].X) == RDCU_FALSE, "the reset running: refused");
    Dev->ResetStep = USB_DL_RESET_RESTORE;
    CHECK(UsbDlXferCancelOne(in, &Own[0].X) == RDCU_FALSE, "the restore's step: refused");
    CHECK(p->Gate == 0 && Hc->AskHead == NULL && !p->OutHead->Marked && Host.Wakes == wakes &&
          Host.Kicks == kicks, "nothing marked, owed, woken or asked");
    Dev->ResetStep = USB_DL_RESET_BEGIN;
    CHECK(UsbDlXferCancelOne(in, &Own[0].X) == RDCU_TRUE && p->Gate == 1 && p->OutHead->Marked,
          "inside Begin: passed, marked");
    Dev->ResetStep = 0;
    UsbCtlWork(Hc, &nb);
    Tick();
    CHECK(Own[0].Calls == 1 && Own[0].Status == RDCU_E_CANCELLED && p->Gate == 0, "cancelled");

    Case = "the one-transfer form: a request held kept";
    CHECK(UsbDlXferSubmit(in, Make(1, in, RDCU_DIR_IN, 64)) == RDCU_OK, "in flight");
    Hold(p);
    wakes = Host.Wakes;
    CHECK(UsbDlXferCancelOne(in, &Own[1].X) == RDCU_FALSE && p->Gate == 0 && Hc->AskHead == NULL &&
          Host.Wakes == wakes, "told kept instead: not marked, nothing owed");
    Tick();
    CHECK(Own[1].Calls == 0 && Host.KeptCount == 1 && Host.KeptXfer[0] == &Own[1].X, "told kept, never called back");
    M.Hold = 0;
    Finish();
    NoViolation();

    if (!Fresh("the one-transfer form: a second during the hardware part")) {
        return;
    }
    in = Open(EP_IN);
    p = (USB_PIPE *)(void *)in;
    M.Hold = 1;
    CHECK(UsbDlXferSubmit(in, Make(0, in, RDCU_DIR_IN, 64)) == RDCU_OK, "in flight");
    CHECK(UsbDlXferCancelOne(in, &Own[0].X) == RDCU_TRUE, "marked");
    CHECK(UsbDlXferSubmit(in, Make(1, in, RDCU_DIR_IN, 64)) == RDCU_OK && p->HeldHead != NULL &&
          p->HeldHead->Req == &Own[1].X, "another held behind the gate");
    AgainXfer = &Own[0].X;
    AgainAnswer = RDCU_FALSE;
    M.CancelHook = CancelOneDuring;
    UsbCtlWork(Hc, &nb);
    gate = p->Gate;
    CHECK(AgainAnswer == RDCU_TRUE, "the second, inside the core's cancel, still marks it (its callback not begun)");
    CHECK(gate == 0 && Hc->AskHead == NULL && M.Cancels == 1,
          "the work entry's pass made the second's part after the first's, no second core cancel: the counts balanced");
    Tick();
    CHECK(Own[0].Calls == 1 && Own[0].Status == RDCU_E_CANCELLED, "the marked one called back once");
    CHECK(Own[1].Calls == 0 && M.FlightCount == 1 && M.Flight[0]->Req == &Own[1].X,
          "the held one given after, not ended");
    M.Hold = 0;
    Tick();
    CHECK(Own[1].Calls == 1 && Own[1].Status == RDCU_OK, "it runs to its end");
    Finish();
    CHECK(FhMemLive == 0, "freed");
    NoViolation();
}

static void TestCancelOne(void)
{
    static RDCU_ISO_PACKET pa[2];
    static RDCU_ISO_PACKET pb[2];
    RDCU_PIPE *in;
    RDCU_PIPE *iso;
    USB_PIPE *p;
    RDCU_U32 nb = 0;
    int wakes;
    int kicks;
    int i;

    if (!Fresh("the one-transfer form: the one the core has")) {
        return;
    }
    in = Open(EP_IN);
    p = (USB_PIPE *)(void *)in;
    M.Hold = 1;
    CHECK(UsbDlXferSubmit(in, Make(0, in, RDCU_DIR_IN, 64)) == RDCU_OK, "in flight");
    wakes = Host.Wakes;
    FhSetContext(FH_CTX_DEFERRED);
    CHECK(UsbDlXferCancelOne(in, &Own[0].X) == RDCU_TRUE, "marked");
    FhSetContext(FH_CTX_WORK);
    CHECK(Host.Wakes == wakes + 1, "the work entry asked");
    CHECK(p->Gate == 1 && Hc->AskHead == p && M.Cancels == 0 && p->OutHead->Marked,
          "the gate closed, the hardware part owed, not made, the one marked");
    CHECK(UsbDlXferSubmit(in, Make(1, in, RDCU_DIR_IN, 64)) == RDCU_OK &&
          UsbDlXferSubmit(in, Make(2, in, RDCU_DIR_IN, 64)) == RDCU_OK, "two submits while the gate is closed accepted");
    CHECK(p->HeldHead != NULL && p->HeldHead->Req == &Own[1].X && !p->HeldHead->Marked &&
          p->HeldTail->Req == &Own[2].X && !p->HeldTail->Marked, "held, neither marked");
    CHECK(UsbDlXferCancelOne(in, &Own[0].X) == RDCU_TRUE && p->Gate == 2 && Hc->AskHead == p &&
          !p->HeldHead->Marked && !p->HeldTail->Marked, "the one the core has again: marked alone, the held ones not");

    Case = "the one-transfer form: one held";
    kicks = Host.Kicks;
    wakes = Host.Wakes;
    CHECK(UsbDlXferCancelOne(in, &Own[2].X) == RDCU_TRUE, "marked");
    CHECK(Host.Kicks == kicks + 1 && Host.Wakes == wakes && p->Gate == 2,
          "a deferred run asked for its callback, no hardware part owed");
    CHECK(Own[2].Calls == 0, "no callback inside the call");
    Tick();
    CHECK(Own[2].Calls == 1 && Own[2].Status == RDCU_E_CANCELLED && Own[2].Ctx == FH_CTX_DEFERRED,
          "ended alone, cancelled, in deferred context");
    CHECK(Own[0].Calls == 0 && Own[1].Calls == 0 && p->HeldHead != NULL && p->HeldHead->Req == &Own[1].X,
          "the one the core has and the other held untouched");

    Case = "the one-transfer form: the hardware part";
    UsbCtlWork(Hc, &nb);
    Tick();
    CHECK(M.Cancels == 1 && Own[0].Calls == 1 && Own[0].Status == RDCU_E_CANCELLED,
          "the core's cancel made, the marked one cancelled");
    CHECK(p->Gate == 0 && Hc->AskHead == NULL && M.FlightCount == 1 && M.Flight[0]->Req == &Own[1].X &&
          Own[1].Calls == 0, "the gate open, the held one given after it, not ended");

    Case = "the one-transfer form: nothing to mark";
    wakes = Host.Wakes;
    kicks = Host.Kicks;
    CHECK(UsbDlXferCancelOne(in, &Own[0].X) == RDCU_FALSE, "its callback done: not marked");
    CHECK(UsbDlXferCancelOne(in, Make(5, in, RDCU_DIR_IN, 64)) == RDCU_FALSE, "never submitted: not marked");
    CHECK(UsbDlXferCancelOne(RDCU_NULL, &Own[1].X) == RDCU_FALSE && UsbDlXferCancelOne(in, RDCU_NULL) == RDCU_FALSE,
          "no pipe, no transfer: not marked");
    CHECK(Host.Wakes == wakes && Host.Kicks == kicks && p->Gate == 0, "nothing asked, no gate");
    M.Hold = 0;
    Tick();
    CHECK(Own[1].Calls == 1 && Own[1].Status == RDCU_OK, "the other runs to its end");

    Case = "the one-transfer form: the same storage given again from its callback";
    {
        RDCU_PIPE *out = Open(EP_OUT);
        USB_PIPE *po = (USB_PIPE *)(void *)out;

        CHECK(UsbDlXferSubmit(out, Make(3, out, RDCU_DIR_OUT, 64)) == RDCU_OK, "accepted");
        Own[3].ResubmitTo = 4;
        Own[3].CancelOneAfter = 1;
        Tick();
        CHECK(Own[3].Calls == 1 && Own[3].ResubmitAnswer == RDCU_OK && OutCount(po) == 1,
              "completed; its callback gave the same storage again, outstanding");
        CHECK(Own[3].CancelOneAnswer == RDCU_TRUE && po->Gate == 1,
              "from inside the callback, the old request still listed: the new submission marked");
        M.Hold = 1;
        UsbCtlWork(Hc, &nb);
        Tick();
        CHECK(Own[3].Calls == 2 && Own[3].Status == RDCU_E_CANCELLED && po->Gate == 0, "cancelled once");
        M.Hold = 0;
    }
    Finish();
    CHECK(FhMemLive == 0, "freed");
    NoViolation();

    M.Iso = 1;
    if (!Fresh("the one-transfer form: isochronous")) {
        M.Iso = 0;
        return;
    }
    M.Iso = 0;
    iso = Open(EP_ISO);
    p = (USB_PIPE *)(void *)iso;
    memset(pa, 0, sizeof(pa));
    memset(pb, 0, sizeof(pb));
    for (i = 0; i < 2; i++) {
        pa[i].Offset = pb[i].Offset = (RDCU_U32)i * 64;
        pa[i].Length = pb[i].Length = 64;
    }
    M.Hold = 1;
    Make(0, iso, RDCU_DIR_IN, 128)->Packets = pa;
    Own[0].X.PacketCount = 2;
    Make(1, iso, RDCU_DIR_IN, 128)->Packets = pb;
    Own[1].X.PacketCount = 2;
    CHECK(UsbDlXferSubmit(iso, &Own[0].X) == RDCU_OK && UsbDlXferSubmit(iso, &Own[1].X) == RDCU_OK &&
          M.FlightCount == 2, "two given to the core");
    wakes = Host.Wakes;
    CHECK(UsbDlXferCancelOne(iso, &Own[1].X) == RDCU_FALSE, "beside another given: not marked");
    CHECK(p->Gate == 0 && Hc->AskHead == NULL && Host.Wakes == wakes && !p->OutHead->Marked &&
          !p->OutTail->Marked, "nothing marked, nothing owed");
    M.Hold = 0;
    Tick();
    CHECK(Own[0].Calls == 1 && Own[0].Status == RDCU_OK && Own[1].Calls == 1 && Own[1].Status == RDCU_OK,
          "both end by their frames");
    M.Hold = 1;
    CHECK(UsbDlXferSubmit(iso, &Own[0].X) == RDCU_OK && M.FlightCount == 1, "one given alone");
    CHECK(UsbDlXferCancelOne(iso, &Own[0].X) == RDCU_TRUE && p->Gate == 1, "alone: marked");
    UsbCtlWork(Hc, &nb);
    Tick();
    CHECK(Own[0].Calls == 2 && Own[0].Status == RDCU_E_CANCELLED && pa[0].Status == RDCU_E_CANCELLED &&
          p->Gate == 0, "cancelled, its packets with it");
    M.Hold = 0;
    Finish();
    CHECK(FhMemLive == 0, "freed");
    NoViolation();
}

/* ---- Step 7's rest: an alternate's selection (P3) ------------------- */

static USB_PIPE *FindPipe(UCHAR Ep)
{
    USB_PIPE *q;

    for (q = Dev->Pipes; q != NULL; q = q->DevNext) {
        if ((UCHAR)(q->Endpoint | (q->DirIn ? 0x80 : 0)) == Ep) {
            return q;
        }
    }
    return NULL;
}

static void TestSelectAlt(void)
{
    RDCU_PIPE *in;
    RDCU_PIPE *p1 = RDCU_NULL;
    RDCU_PIPE *bulk;
    USB_PIPE *r87;
    USB_PIPE *r08;
    int live, opens, closes, ifs;

    M.Iso = 1;
    if (!Fresh("an alternate selected, its periodic endpoints reserved first")) {
        M.Iso = 0;
        return;
    }
    M.Iso = 0;
    live = FhMemLive;
    CHECK(UsbDlDevSelectAlt(RDCU_NULL, 3, 1) == RDCU_E_PARAM, "no device");
    CHECK(UsbDlDevSelectAlt(RDev, 5, 0) == RDCU_E_PARAM, "an interface not in the configuration");
    CHECK(UsbDlDevSelectAlt(RDev, 3, 2) == RDCU_E_PARAM, "an alternate not in the configuration");
    CHECK(UsbDlDevSelectAlt(RDev, 256, 0) == RDCU_E_PARAM, "an interface number above a byte");
    CHECK(UsbDlDevSelectAlt(RDev, 40, 0) == RDCU_E_NOT_SUPPLIED && M.SetIfaces == 0,
          "an interface numbered 32 or more not supplied, nothing sent");
    CHECK(UsbDlPipeOpen(RDev, EP3_INT, &p1) == RDCU_E_PARAM, "an endpoint of an alternate not yet selected");
    in = Open(EP_IN);
    opens = M.PipeOpens;
    CHECK(UsbDlDevSelectAlt(RDev, 3, 1) == RDCU_OK, "RDCU_OK");
    CHECK(M.SetIfaces == 1 && M.LastSetIf[0] == 1 && M.LastSetIf[1] == 3, "SET_INTERFACE sent once, alternate 1 of interface 3");
    r87 = FindPipe(0x87);
    r08 = FindPipe(0x08);
    CHECK(r87 != NULL && r87->Reserve && !r87->Client && r87->Iface == 3, "the interrupt endpoint reserved");
    CHECK(r08 != NULL && r08->Reserve && !r08->Client && r08->Iface == 3, "the isochronous endpoint reserved");
    CHECK(FindPipe(0x09) == NULL, "the bulk endpoint not reserved");
    CHECK(M.OpensAtSetIf == opens + 2 && M.PipeOpens == opens + 2, "both reserved in the core's budget before SET_INTERFACE");
    CHECK(Dev->AltSel[3] == 1 && Dev->AltSel[0] == 0, "the alternate recorded for its interface alone");
    CHECK(((USB_PIPE *)(void *)in)->Opened && ((USB_PIPE *)(void *)in)->Client, "another interface's pipe untouched");

    Case = "a reserved endpoint opened takes its reservation";
    CHECK(UsbDlPipeOpen(RDev, EP3_INT, &p1) == RDCU_OK && p1 == (RDCU_PIPE *)(void *)r87, "the reservation's pipe");
    CHECK(M.PipeOpens == opens + 2 && r87->Client && !r87->Reserve && FreeCount(r87) == 1,
          "no second open in the core, its spare taken");
    CHECK(UsbDlPipeOpen(RDev, EP3_INT, &p1) == RDCU_E_PARAM, "then open already");
    bulk = Open(EP3_BULK);
    CHECK(M.PipeOpens == opens + 3 && ((USB_PIPE *)(void *)bulk)->Iface == 3, "a bulk endpoint of it opened as any");
    CHECK(UsbDlPipeOpen(RDev, EP_ALT1, &p1) == RDCU_E_PARAM, "interface 1's alternate 1 still not selected");

    Case = "a select drains and closes its interface's pipes first";
    M.Hold = 1;
    p1 = (RDCU_PIPE *)(void *)r87;
    CHECK(UsbDlXferSubmit(p1, Make(0, p1, RDCU_DIR_IN, 8)) == RDCU_OK, "one in flight on the interrupt pipe");
    closes = M.PipeCloses;
    ifs = M.SetIfaces;
    CHECK(UsbDlDevSelectAlt(RDev, 3, 0) == RDCU_OK, "RDCU_OK");
    CHECK(Own[0].Calls == 1 && Own[0].Status == RDCU_E_CANCELLED, "its transfer cancelled and called back");
    CHECK(M.PipeCloses == closes + 3, "the two clients' pipes and the reservation closed");
    CHECK(FindPipe(0x87) == NULL && FindPipe(0x08) == NULL && FindPipe(0x09) == NULL && FindPipe(0x81) != NULL,
          "interface 3 has no pipe left, interface 0's stays");
    CHECK(M.SetIfaces == ifs + 1 && M.LastSetIf[0] == 0 && Dev->AltSel[3] == 0, "alternate 0 set");
    M.Hold = 0;

    Case = "an alternate that does not fit";
    M.NoBwEp = 0x08;
    closes = M.PipeCloses;
    ifs = M.SetIfaces;
    CHECK(UsbDlDevSelectAlt(RDev, 3, 1) == RDCU_E_NOBW, "RDCU_E_NOBW");
    CHECK(M.SetIfaces == ifs && Dev->AltSel[3] == 0, "nothing sent, the interface at the alternate it had");
    CHECK(FindPipe(0x87) == NULL && M.PipeCloses == closes + 1, "the reservation made before it given back");
    M.NoBwEp = 0;

    Case = "SET_INTERFACE stalled";
    M.SetIfaceStall = 1;
    CHECK(UsbDlDevSelectAlt(RDev, 3, 1) == RDCU_E_STALL, "the stall answered");
    CHECK(Dev->AltSel[3] == 0 && FindPipe(0x87) == NULL && FindPipe(0x08) == NULL, "the alternate it had, its reservations given back");
    CHECK(UsbDlDevSelectAlt(RDev, 0, 0) == RDCU_OK, "an interface of one setting: its default selected despite the stall");
    CHECK(FindPipe(0x81) == NULL, "its pipe drained and closed");
    M.SetIfaceStall = 0;
    CHECK(UsbDlDevSelectAlt(RDev, 3, 1) == RDCU_OK && Dev->AltSel[3] == 1, "then selected");

    Case = "a select of an interface whose transfer is kept";
    p1 = Open(EP3_INT);
    M.Hold = 1;
    CHECK(UsbDlXferSubmit(p1, Make(1, p1, RDCU_DIR_IN, 8)) == RDCU_OK, "one in flight");
    M.CancelHook = Hold;
    ifs = M.SetIfaces;
    CHECK(UsbDlDevSelectAlt(RDev, 3, 0) == RDCU_E_KEPT, "RDCU_E_KEPT");
    CHECK(M.SetIfaces == ifs && Dev->AltSel[3] == 1, "nothing sent, the alternate it had");
    CHECK(FindPipe(0x87) == NULL && FindPipe(0x08) == NULL, "its pipes closed");
    CHECK(Own[1].Calls == 0, "the kept one never called back");
    M.Hold = 0;
    Finish();
    CHECK(Host.KeptCount == 1, "told kept");
    NoViolation();
    (void)live;

    M.Iso = 1;
    if (!Fresh("a select's drain the cancel word ended")) {
        M.Iso = 0;
        return;
    }
    M.Iso = 0;
    CHECK(UsbDlDevSelectAlt(RDev, 3, 1) == RDCU_OK, "selected");
    p1 = Open(EP3_INT);
    M.Hold = 1;
    CHECK(UsbDlXferSubmit(p1, Make(0, p1, RDCU_DIR_IN, 8)) == RDCU_OK, "one in flight");
    /* the word set during the drain's wait, at its first millisecond */
    CancelArm = 1;
    ifs = M.SetIfaces;
    CHECK(UsbDlDevSelectAlt(RDev, 3, 0) == RDCU_E_CANCELLED, "RDCU_E_CANCELLED");
    CHECK(M.SetIfaces == ifs && p1 != RDCU_NULL && ((USB_PIPE *)(void *)p1)->Late, "nothing sent, the pipe left to the stop");
    FhSetContext(FH_CTX_WORK);
    (void)UsbCtlStop(Hc, FALSE);
    UsbCtlClose(Hc);
    UsbCtlRelease(Hc);
    CHECK(Own[0].Calls == 1, "called back once by the stop's end");
    UsbCtlFree(Hc);
    M.Hold = 0;
    CHECK(FhMemLive == 0, "freed");
    NoViolation();

    if (!Fresh("a select refused for a device gone or a controller stopped")) {
        return;
    }
    Hc->Shut = 1;
    CHECK(UsbDlDevSelectAlt(RDev, 3, 1) == RDCU_E_REFUSED, "admission closed");
    Hc->Shut = 0;
    Dev->Absent = 1;
    CHECK(UsbDlDevSelectAlt(RDev, 3, 1) == RDCU_E_GONE && M.SetIfaces == 0, "its absence begun");
    Dev->Absent = 0;
    Finish();
    CHECK(FhMemLive == 0, "freed");
    NoViolation();
}

/* ---- Step 7's rest: a port reset (P5) ------------------------------- */

static struct ResetSeen {
    RDCU_PIPE  *Pipe;           /* a client's pipe of the device */
    RDCU_PIPE  *Other;          /* a second, which Begin closes */
    RDCU_PIPE  *Opened;         /* opened inside Restore */
    RDCU_STATUS Submit[4];      /* by step: a submit's answer */
    RDCU_STATUS Open[4], Select[4], Reset[4], Close[4], Cancel[4], PipeReset[4], Info[4];
    RDCU_U32    Control[4], Asked[4];
    UCHAR       AltAtRestore;
    UCHAR       StepAtEnd;          /* the gate at End */
    int         PipesAtRestore;     /* pipes on the device at the restore */
    int         ClosesAtBegin, ResetsAtBegin, AbsentsAtEnd;
    int         Calls[5];
    int         Depth;              /* inside the hook: a reset admitted wrongly stops here */
    RDCU_STATUS EndReset[2];        /* a port reset and a cycle asked inside End */
    int         BeginHold;          /* Begin's close meets its transfer held kept */
    RDCU_STATUS AbsentSubmit;       /* a client's control transfer asked inside the absence */
    int         CancelInBegin;      /* the cancel word set inside Begin */
} RS;

static const RDCU_U8 GetDev[8] = { 0x80, 6, 0, 1, 0, 0, 18, 0 };

static void ResetHookBody(RDCU_DEV *dev, USB_DEV *d, int step);

/* the host's part inside the upcalls: what passes and what the gate
   refuses at each step */
static void ResetHook(RDCU_HOST *h, RDCU_DEV *dev, int step)
{
    USB_DEV *d = (USB_DEV *)(void *)dev;

    (void)h;
    RS.Calls[step]++;
    if (RS.Depth != 0) {
        return;
    }
    RS.Depth++;
    ResetHookBody(dev, d, step);
    RS.Depth--;
}

static void ResetHookBody(RDCU_DEV *dev, USB_DEV *d, int step)
{
    RDCU_DEV_INFO info;
    RDCU_U32 bytes = 0;

    if (step == FH_DEV_ABSENT) {
        RDCU_PIPE *p0 = UsbDlDevPipe0(dev);
        memcpy(Make(5, p0, RDCU_DIR_IN, 18)->Setup, GetDev, 8);
        RS.AbsentSubmit = UsbDlXferSubmit(p0, &Own[5].X);
        RS.Reset[0] = UsbDlDevReset(dev, RDCU_RESET_CYCLE);
        return;
    }
    if (step == FH_DEV_END) {
        RS.AbsentsAtEnd = Host.Absents;
        RS.StepAtEnd = d->ResetStep;
        RS.EndReset[0] = UsbDlDevReset(dev, RDCU_RESET_PORT);
        RS.EndReset[1] = UsbDlDevReset(dev, RDCU_RESET_CYCLE);
        return;
    }
    RS.Info[step] = UsbDlDevInfo(dev, &info);
    if (step == FH_DEV_BEGIN && RS.CancelInBegin) {
        RS.ClosesAtBegin = M.PipeCloses;
        Host.Cancel = RDCU_CANCEL_STOPPING;
        return;
    }
    if (step == FH_DEV_BEGIN) {
        RS.Submit[step] = UsbDlXferSubmit(RS.Pipe, Make(6, RS.Pipe, RDCU_DIR_IN, 64));
        RS.PipeReset[step] = UsbDlPipeReset(RS.Pipe);
        RS.ClosesAtBegin = M.PipeCloses;
        RS.ResetsAtBegin = M.PortResets;
        RS.Open[step] = UsbDlPipeOpen(dev, EP_OUT, &RS.Opened);
        RS.Select[step] = UsbDlDevSelectAlt(dev, 3, 1);
        RS.Control[step] = UsbDlDevControl(dev, GetDev, 18, RDCU_CTL_POLICY_RECOVER, &bytes);
        RS.Asked[step] = UsbDlXferCancelRequest(RS.Pipe);
        RS.Cancel[step] = UsbDlXferCancel(RS.Pipe);
        if (RS.BeginHold) {
            M.CancelHook = Hold;
        }
        RS.Close[step] = UsbDlPipeClose(RS.Other);
        RS.Other = RDCU_NULL;
    } else {
        USB_PIPE *q;
        RS.AltAtRestore = d->AltSel[3];
        RS.PipesAtRestore = 0;
        for (q = d->Pipes; q != NULL; q = q->DevNext) {
            RS.PipesAtRestore++;
        }
        RS.Select[step] = UsbDlDevSelectAlt(dev, 3, 1);
        RS.Open[step] = UsbDlPipeOpen(dev, EP3_INT, &RS.Opened);
        RS.Submit[step] = UsbDlXferSubmit(RS.Opened, Make(7, RS.Opened, RDCU_DIR_IN, 8));
        RS.PipeReset[step] = UsbDlPipeReset(RS.Opened);
        RS.Control[step] = UsbDlDevControl(dev, GetDev, 18, RDCU_CTL_POLICY_RECOVER, &bytes);
        RS.Asked[step] = UsbDlXferCancelRequest(RS.Opened);
        RS.Cancel[step] = UsbDlXferCancel(RS.Opened);
        RS.Close[step] = UsbDlPipeClose(RS.Opened);
    }
    /* last: a reset admitted wrongly here frees what the step used */
    RS.Reset[step] = UsbDlDevReset(dev, RDCU_RESET_PORT);
}

static void TestDevReset(void)
{
    RDCU_PIPE *p0;
    int closes, resets, configs;

    M.Iso = 1;
    if (!Fresh("a port reset's three steps")) {
        M.Iso = 0;
        return;
    }
    M.Iso = 0;
    memset(&RS, 0, sizeof(RS));
    CHECK(UsbDlDevReset(RDCU_NULL, RDCU_RESET_PORT) == RDCU_E_PARAM, "no device");
    CHECK(UsbDlDevReset(RDev, 3) == RDCU_E_PARAM && Host.ResetBegins == 0, "a kind neither, nothing done");
    CHECK(UsbDlDevSelectAlt(RDev, 3, 1) == RDCU_OK, "an alternate selected before");
    RS.Pipe = Open(EP_IN);
    RS.Other = Open(EP_OUT);
    (void)Open(EP3_INT);
    M.Hold = 1;
    M.ClientHold = 1;
    CHECK(UsbDlXferSubmit(RS.Pipe, Make(0, RS.Pipe, RDCU_DIR_IN, 64)) == RDCU_OK, "one in flight on a pipe");
    p0 = UsbDlDevPipe0(RDev);
    memcpy(Make(1, p0, RDCU_DIR_IN, 18)->Setup, GetDev, 8);
    CHECK(UsbDlXferSubmit(p0, &Own[1].X) == RDCU_OK, "a client's control transfer in flight");
    Host.DevHook = ResetHook;
    resets = M.PortResets;
    configs = M.SetConfigs;
    CHECK(UsbDlDevReset(RDev, RDCU_RESET_PORT) == RDCU_OK, "RDCU_OK");
    Host.DevHook = NULL;
    CHECK(Hc->Counts[RDCU_CTLC_DEV_RESETS] == 1, "the reset admitted, counted (record 0072)");
    CHECK(Host.ResetBegins == 1 && Host.ResetRestores == 1 && Host.ResetEnds == 1 && Host.ResetEndStatus == RDCU_OK,
          "Begin, Restore and End once each, End with the answer");
    CHECK(RS.ResetsAtBegin == resets && RS.ClosesAtBegin <= M.ClosesAtPortReset, "Begin before the drain and the port reset");
    CHECK(RS.Info[1] == RDCU_OK && RS.Info[2] == RDCU_OK, "RdcuDevInfo open at both steps");
    CHECK(RS.Submit[1] == RDCU_E_REFUSED && RS.Submit[2] == RDCU_E_REFUSED && Own[6].Calls == 0 && Own[7].Calls == 0,
          "a submit refused at both steps");
    CHECK(RS.Reset[1] == RDCU_E_BUSY && RS.Reset[2] == RDCU_E_BUSY, "a reset asked from inside one: busy");
    CHECK(RS.PipeReset[1] == RDCU_E_BUSY && RS.PipeReset[2] == RDCU_E_BUSY, "a pipe's reset refused at both steps");
    CHECK(RS.Open[1] == RDCU_E_BUSY && RS.Select[1] == RDCU_E_BUSY && RS.Control[1] == RDCU_CTL_NOT_SENT,
          "inside Begin: an open, a select and a synchronous control transfer refused");
    CHECK(RS.Asked[1] == 1 && RS.Cancel[1] == RDCU_OK && RS.Close[1] == RDCU_OK,
          "inside Begin: the host's cancels and close pass");
    CHECK(Own[0].Calls == 1 && Own[0].Status == RDCU_E_CANCELLED, "the transfer in flight cancelled, once");
    CHECK(Own[1].Calls == 1 && Own[1].Status == RDCU_E_CANCELLED && Own[1].ResetsAtCall == resets,
          "the client's control transfer cancelled and called back before the port reset");
    CHECK(M.PortResets == resets + 1 && M.ClosesAtPortReset >= RS.ClosesAtBegin + 2,
          "the port reset once, after every pipe of the device was closed");
    CHECK(M.SetConfigs == configs + 1 && M.ResetsAtSetConfig == M.PortResets, "the configuration set again after the port reset");
    CHECK(RS.AltAtRestore == 0 && RS.PipesAtRestore == 0,
          "every interface at alternate 0 at the restore, no pipe of before, the reservations given back");
    CHECK(RS.StepAtEnd == 0, "the gate lifted before End");
    CHECK(RS.EndReset[0] == RDCU_E_BUSY && RS.EndReset[1] == RDCU_E_BUSY && Host.ResetBegins == 1 && Host.Absents == 0,
          "a port reset and a cycle asked inside End: busy, nothing done");
    CHECK(RS.Select[2] == RDCU_OK && RS.Open[2] == RDCU_OK && RS.Control[2] == RDCU_CTL_DONE,
          "inside Restore: a select, an open and a synchronous control transfer pass");
    CHECK(RS.Asked[2] == 0 && RS.Cancel[2] == RDCU_E_BUSY && RS.Close[2] == RDCU_E_BUSY,
          "inside Restore: a cancel answers 0 or busy, a close busy");
    CHECK(FindPipe(0x81) == NULL && FindPipe(0x02) == NULL, "the pipes of before invalid: closed");
    CHECK(FindPipe(0x87) != NULL && FindPipe(0x87)->Client && Dev->AltSel[3] == 1, "the pipe opened at the restore stays");
    CHECK(Dev->ResetStep == 0 && Hc->RootDev[1] == Dev && Host.Absents == 0, "the gate lifted, the device kept");
    M.Hold = 0;
    M.ClientHold = 0;
    RS.Pipe = Open(EP_IN);
    CHECK(UsbDlXferSubmit(RS.Pipe, Make(2, RS.Pipe, RDCU_DIR_IN, 64)) == RDCU_OK, "a submit after the end accepted");
    Tick();
    CHECK(Own[2].Calls == 1 && Own[2].Status == RDCU_OK, "and done");

    Case = "a restore that fails";
    Host.RestoreAnswer = RDCU_E_FAILED;
    Host.DevHook = ResetHook;
    CHECK(UsbDlDevReset(RDev, RDCU_RESET_PORT) == RDCU_E_FAILED, "its status answered");
    Host.DevHook = NULL;
    CHECK(Host.ResetEnds == 2 && Host.ResetEndStatus == RDCU_E_FAILED, "End with it");
    CHECK(Hc->RootDev[1] == Dev && Dev->InUse && Host.Absents == 0, "the device kept");
    CHECK(FindPipe(0x87) != NULL, "what the host opened left for it to close");
    CHECK(UsbDlPipeClose((RDCU_PIPE *)(void *)FindPipe(0x87)) == RDCU_OK, "closed after the end");
    Host.RestoreAnswer = RDCU_OK;

    Case = "a reset of a device whose transfer is kept";
    RS.Pipe = Open(EP_IN);
    M.Hold = 1;
    CHECK(UsbDlXferSubmit(RS.Pipe, Make(3, RS.Pipe, RDCU_DIR_IN, 64)) == RDCU_OK, "one in flight");
    M.CancelHook = Hold;
    resets = M.PortResets;
    CHECK(UsbDlDevReset(RDev, RDCU_RESET_PORT) == RDCU_E_KEPT, "RDCU_E_KEPT");
    CHECK(M.PortResets == resets && Host.ResetRestores == 2 && Host.ResetEnds == 3 && Host.ResetEndStatus == RDCU_E_KEPT,
          "the port not reset, no restore, End with it");
    CHECK(FindPipe(0x81) == NULL && Own[3].Calls == 0, "the pipe closed, its kept transfer never called back");
    resets = M.PortResets;
    CHECK(UsbDlDevReset(RDev, RDCU_RESET_PORT) == RDCU_E_KEPT && M.PortResets == resets && Host.ResetRestores == 2,
          "a reset after it, the pipe long closed: kept again, no port reset");
    M.Hold = 0;
    /* a new device for the cases after: the kept mark is the slot's use */
    {
        RDCU_U32 nb = 0;
        M.Plugged = 0;
        M.Change = 1;
        UsbCtlWork(Hc, &nb);
        M.Plugged = 1;
        M.Change = 1;
        UsbCtlWork(Hc, &nb);
        Dev = Hc->RootDev[1];
        RDev = (RDCU_DEV *)(void *)Dev;
        CHECK(Dev != NULL && !Dev->KeptAny, "a new device");
        if (Dev == NULL) {
            Finish();
            return;
        }
    }

    Case = "a port reset after which the device is not there";
    M.ResetFail = 1;
    Host.DevHook = ResetHook;
    RS.Pipe = UsbDlDevPipe0(RDev);
    CHECK(UsbDlDevReset(RDev, RDCU_RESET_PORT) == RDCU_E_GONE, "RDCU_E_GONE");
    Host.DevHook = NULL;
    CHECK(Host.ResetEnds == 5 && Host.ResetEndStatus == RDCU_E_GONE && RS.AbsentsAtEnd == 1,
          "End with it before the absence");
    CHECK(Host.Absents == 2 && Hc->RootDev[1] == NULL && !Dev->InUse, "then told absent, the port's device forgotten");
    M.ResetFail = 0;
    {
        RDCU_U32 nb = 0;
        int presents = Host.Presents;
        UsbCtlWork(Hc, &nb);
        CHECK(Hc->RootDev[1] != NULL && Host.Presents == presents + 1, "the work entry finds the port's device again, presented");
    }
    Finish();
    CHECK(Host.KeptCount == 1, "the kept one told");
    NoViolation();

    if (!Fresh("a port reset's drain the cancel word ended")) {
        return;
    }
    RS.Pipe = Open(EP_IN);
    M.Hold = 1;
    CHECK(UsbDlXferSubmit(RS.Pipe, Make(0, RS.Pipe, RDCU_DIR_IN, 64)) == RDCU_OK, "one in flight");
    Host.Cancel = RDCU_CANCEL_STOPPING;
    resets = M.PortResets;
    closes = Host.ResetEnds;
    CHECK(UsbDlDevReset(RDev, RDCU_RESET_PORT) == RDCU_E_CANCELLED, "RDCU_E_CANCELLED");
    CHECK(M.PortResets == resets && Host.ResetRestores == 0 && Host.ResetEnds == closes + 1 &&
          Host.ResetEndStatus == RDCU_E_CANCELLED, "no port reset, no restore, End with it");
    CHECK(Dev->ResetStep == 0, "the gate lifted");
    FhSetContext(FH_CTX_WORK);
    Finish();
    M.Hold = 0;
    CHECK(Own[0].Calls == 1 && FhMemLive == 0, "called back by the stop, freed");
    NoViolation();

    if (!Fresh("a reset refused for a device gone or a controller stopped")) {
        return;
    }
    Hc->Shut = 1;
    CHECK(UsbDlDevReset(RDev, RDCU_RESET_PORT) == RDCU_E_REFUSED, "admission closed");
    Hc->Shut = 0;
    Dev->Absent = 1;
    CHECK(UsbDlDevReset(RDev, RDCU_RESET_CYCLE) == RDCU_E_GONE, "its absence begun");
    Dev->Absent = 0;
    CHECK(Host.ResetBegins == 0 && Host.Absents == 0 && Hc->RootDev[1] == Dev, "nothing done");
    Finish();
    CHECK(FhMemLive == 0, "freed");
    NoViolation();

    if (!Fresh("the gate at the drain's step and at the restore's")) {
        return;
    }
    {
        static const RDCU_U8 getdev[8] = { 0x80, 6, 0, 1, 0, 0, 18, 0 };
        RDCU_PIPE *in = Open(EP_IN);
        USB_PIPE *p = (USB_PIPE *)(void *)in;
        RDCU_U32 bytes = 0;
        int ifs = M.SetIfaces;

        M.Hold = 1;
        CHECK(UsbDlXferSubmit(in, Make(0, in, RDCU_DIR_IN, 64)) == RDCU_OK, "one in flight");
        Dev->ResetStep = USB_DL_RESET_RUN;
        CHECK(UsbDlXferCancelRequest(in) == 0 && p->Gate == 0 && Hc->AskHead == NULL,
              "the drain's step: the request form marks nothing and asks no work");
        CHECK(UsbDlXferCancel(in) == RDCU_E_BUSY, "a cancel busy");
        CHECK(UsbDlDevControl(RDev, getdev, 18, RDCU_CTL_POLICY_RECOVER, &bytes) == RDCU_CTL_NOT_SENT,
              "the synchronous control transfer not sent");
        CHECK(UsbDlDevSelectAlt(RDev, 3, 1) == RDCU_E_BUSY && M.SetIfaces == ifs, "a select busy, nothing sent");
        Dev->ResetStep = USB_DL_RESET_RESTORE;
        CHECK(UsbDlXferCancelRequest(in) == 0 && p->Gate == 0, "the restore's step: the request form marks nothing");
        Dev->ResetStep = 0;
        CHECK(Own[0].Calls == 0 && OutCount(p) == 1, "the request in flight untouched");
        /* last: a close admitted wrongly frees the pipe */
        Dev->ResetStep = USB_DL_RESET_RESTORE;
        CHECK(UsbDlPipeClose(in) == RDCU_E_BUSY, "a close busy");
        Dev->ResetStep = 0;
        M.Hold = 0;
    }
    Finish();
    CHECK(FhMemLive == 0, "freed");
    NoViolation();

    M.Iso = 1;
    if (!Fresh("the cancel word with nothing outstanding")) {
        M.Iso = 0;
        return;
    }
    M.Iso = 0;
    {
        int opens, closes, ifs, absents;

        memset(&RS, 0, sizeof(RS));
        CHECK(UsbDlDevSelectAlt(RDev, 3, 1) == RDCU_OK && FindPipe(0x87) != NULL, "reserved before the word");
        RS.Pipe = Open(EP_IN);
        RS.CancelInBegin = 1;
        Host.DevHook = ResetHook;
        resets = M.PortResets;
        configs = M.SetConfigs;
        CHECK(UsbDlDevReset(RDev, RDCU_RESET_PORT) == RDCU_E_CANCELLED, "a port reset whose Begin meets the word: cancelled");
        Host.DevHook = NULL;
        CHECK(M.PipeCloses == RS.ClosesAtBegin && FindPipe(0x81) != NULL, "nothing closed after Begin");
        CHECK(M.PortResets == resets && M.SetConfigs == configs && Host.ResetRestores == 0 &&
              Host.ResetBegins == 1 && Host.ResetEnds == 1 && Host.ResetEndStatus == RDCU_E_CANCELLED,
              "no port reset, no configuration, no restore; Begin and End paired");
        CHECK(Dev->ResetStep == 0 && !Dev->Resetting && Hc->RootDev[1] == Dev, "the gate lifted, the device left to the stop");
        opens = M.PipeOpens;
        closes = M.PipeCloses;
        ifs = M.SetIfaces;
        CHECK(UsbDlDevSelectAlt(RDev, 3, 1) == RDCU_E_CANCELLED, "a select with the word set: cancelled");
        CHECK(UsbDlDevSelectAlt(RDev, 3, 0) == RDCU_E_CANCELLED && FindPipe(0x87) != NULL,
              "a select of an interface with reservations: cancelled, they are left");
        CHECK(M.PipeOpens == opens && M.PipeCloses == closes && M.SetIfaces == ifs && Dev->AltSel[3] == 1,
              "nothing closed, reserved or sent");
        absents = Host.Absents;
        CHECK(UsbDlDevReset(RDev, RDCU_RESET_CYCLE) == RDCU_E_CANCELLED, "a cycle with the word set: cancelled");
        CHECK(Host.Absents == absents && M.PipeCloses == closes && Hc->RootDev[1] == Dev && Dev->InUse,
              "no absence, nothing closed: the stop's");
    }
    FhSetContext(FH_CTX_WORK);
    Finish();
    CHECK(FhMemLive == 0, "freed");
    NoViolation();

    if (!Fresh("the cancel word set between the drain and the port reset")) {
        return;
    }
    /* the drain reads the word once with nothing to close (its second
       read is the port reset's own check) */
    Host.CancelAtRead = 2;
    resets = M.PortResets;
    CHECK(UsbDlDevReset(RDev, RDCU_RESET_PORT) == RDCU_E_CANCELLED, "cancelled");
    CHECK(Host.CancelAtRead == 0 && M.PortResets == resets && Host.ResetRestores == 0 &&
          Host.ResetEndStatus == RDCU_E_CANCELLED, "the word set after the drain: no port reset, no restore");
    FhSetContext(FH_CTX_WORK);
    Finish();
    CHECK(FhMemLive == 0, "freed");
    NoViolation();

    M.Iso = 1;
    if (!Fresh("the cancel word set inside a select's first close or first reservation")) {
        M.Iso = 0;
        return;
    }
    M.Iso = 0;
    {
        int opens, closes, ifs;

        CHECK(UsbDlDevSelectAlt(RDev, 3, 1) == RDCU_OK, "selected, two reservations");
        (void)Open(EP3_BULK);
        closes = M.PipeCloses;
        ifs = M.SetIfaces;
        M.WordAtClose = 1;
        CHECK(UsbDlDevSelectAlt(RDev, 3, 0) == RDCU_E_CANCELLED, "the word set by the first close: cancelled");
        CHECK(M.PipeCloses == closes + 1 && M.SetIfaces == ifs, "no second close, nothing sent");
        Host.Cancel = RDCU_CANCEL_NONE;
        CHECK(UsbDlDevSelectAlt(RDev, 3, 0) == RDCU_OK && FindPipe(0x87) == NULL && FindPipe(0x08) == NULL &&
              FindPipe(0x09) == NULL, "the word cleared: the rest closed, alternate 0 set");
        opens = M.PipeOpens;
        ifs = M.SetIfaces;
        M.WordAtOpen = 1;
        CHECK(UsbDlDevSelectAlt(RDev, 3, 1) == RDCU_E_CANCELLED, "the word set by the first reservation: cancelled");
        CHECK(M.PipeOpens == opens + 1 && M.SetIfaces == ifs && FindPipe(0x87) == NULL && FindPipe(0x08) == NULL,
              "no second open, nothing sent, the first given back");
        Host.Cancel = RDCU_CANCEL_NONE;
    }
    Finish();
    CHECK(FhMemLive == 0, "freed");
    NoViolation();

    if (!Fresh("Begin's own close meets a transfer held kept")) {
        return;
    }
    memset(&RS, 0, sizeof(RS));
    RS.Pipe = Open(EP_IN);
    RS.Other = Open(EP_OUT);
    M.Hold = 1;
    CHECK(UsbDlXferSubmit(RS.Other, Make(0, RS.Other, RDCU_DIR_OUT, 64)) == RDCU_OK, "one in flight on the pipe Begin closes");
    RS.BeginHold = 1;
    Host.DevHook = ResetHook;
    resets = M.PortResets;
    CHECK(UsbDlDevReset(RDev, RDCU_RESET_PORT) == RDCU_E_KEPT, "RDCU_E_KEPT");
    Host.DevHook = NULL;
    CHECK(RS.Close[1] == RDCU_E_KEPT && M.PortResets == resets && Host.ResetRestores == 0 &&
          Host.ResetEndStatus == RDCU_E_KEPT, "Begin's close answered kept; no port reset, no restore");
    M.Hold = 0;
    Finish();
    NoViolation();

    M.Iso = 1;
    if (!Fresh("a select after a kept close of its interface")) {
        M.Iso = 0;
        return;
    }
    M.Iso = 0;
    {
        RDCU_PIPE *q;
        int ifs;

        CHECK(UsbDlDevSelectAlt(RDev, 3, 1) == RDCU_OK, "selected");
        q = Open(EP3_INT);
        M.Hold = 1;
        CHECK(UsbDlXferSubmit(q, Make(0, q, RDCU_DIR_IN, 8)) == RDCU_OK, "one in flight");
        M.CancelHook = Hold;
        CHECK(UsbDlPipeClose(q) == RDCU_E_KEPT, "closed, kept");
        ifs = M.SetIfaces;
        CHECK(UsbDlDevSelectAlt(RDev, 3, 0) == RDCU_E_KEPT && M.SetIfaces == ifs && Dev->AltSel[3] == 1,
              "a select of its interface after: kept, nothing sent");
        M.Hold = 0;
    }
    Finish();
    NoViolation();

    M.Iso = 1;
    if (!Fresh("a select's reservations at the absence")) {
        M.Iso = 0;
        return;
    }
    M.Iso = 0;
    {
        RDCU_U32 nb = 0;

        CHECK(UsbDlDevSelectAlt(RDev, 3, 1) == RDCU_OK && FindPipe(0x87) != NULL && FindPipe(0x08) != NULL, "reserved");
        M.Plugged = 0;
        M.Change = 1;
        UsbCtlWork(Hc, &nb);
        CHECK(Host.Absents == 1 && Dev->Pipes == NULL, "told absent, the reservations closed by the core");
    }
    Finish();
    CHECK(FhMemLive == 0, "freed");
    NoViolation();
}

/* ---- Step 7's rest: a cycle (P5) ------------------------------------ */

static void TestDevCycle(void)
{
    RDCU_PIPE *in;
    RDCU_U32 nb = 0;
    int resets, presents;
    ULONG gen;

    if (!Fresh("a cycle")) {
        return;
    }
    memset(&RS, 0, sizeof(RS));
    in = Open(EP_IN);
    M.Hold = 1;
    CHECK(UsbDlXferSubmit(in, Make(0, in, RDCU_DIR_IN, 64)) == RDCU_OK, "one in flight");
    Host.DevHook = ResetHook;
    resets = M.PortResets;
    presents = Host.Presents;
    gen = Dev->Gen;
    CHECK(UsbDlDevReset(RDev, RDCU_RESET_CYCLE) == RDCU_OK, "RDCU_OK");
    Host.DevHook = NULL;
    CHECK(Own[0].Calls == 1 && Own[0].Status == RDCU_E_CANCELLED, "drained: its transfer cancelled");
    CHECK(Host.Absents == 1 && RS.Calls[FH_DEV_ABSENT] == 1, "told absent");
    CHECK(RS.Reset[0] == RDCU_E_BUSY, "a reset asked from inside the absence: busy");
    CHECK(RS.AbsentSubmit == RDCU_E_REFUSED && Own[5].Calls == 0, "a submit inside the absence refused by the gate");
    CHECK(Host.ResetBegins == 0 && Host.ResetRestores == 0 && Host.ResetEnds == 0, "none of the three steps");
    CHECK(Hc->RootDev[1] == NULL && !Dev->InUse && Dev->Pipes == NULL, "the device and its pipes gone, the port's forgotten");
    CHECK(M.PortResets == resets, "the port not reset inside the call");
    M.Hold = 0;
    UsbCtlWork(Hc, &nb);
    CHECK(M.PortResets == resets + 1 && Hc->RootDev[1] != NULL && Host.Presents == presents + 1,
          "the work entry resets the port and presents the device it finds as new");
    CHECK(Hc->RootDev[1] != NULL && Hc->RootDev[1]->Gen != gen, "a new generation");
    Dev = Hc->RootDev[1];
    RDev = (RDCU_DEV *)(void *)Dev;

    Case = "a cycle of a device whose transfer is kept";
    in = Open(EP_IN);
    M.Hold = 1;
    CHECK(UsbDlXferSubmit(in, Make(1, in, RDCU_DIR_IN, 64)) == RDCU_OK, "one in flight");
    M.CancelHook = Hold;
    CHECK(UsbDlDevReset(RDev, RDCU_RESET_CYCLE) == RDCU_E_KEPT, "RDCU_E_KEPT");
    CHECK(Host.Absents == 2 && Hc->RootDev[1] == NULL && Own[1].Calls == 0, "the device dropped all the same, the kept one not called back");
    M.Hold = 0;
    UsbCtlWork(Hc, &nb);
    CHECK(Hc->RootDev[1] != NULL, "found again");
    Finish();
    CHECK(Host.KeptCount == 1, "told kept");
    NoViolation();
}

/* ---- Record 0071, section 10: a configuration's selection ----------- */

/* A second configuration, value 2: interface 0, alternate 0: bulk IN 81h,
   bulk OUT 02h; interface 1, alternate 0: none (as a CDC data interface's
   first setting); alternate 1: bulk IN 83h, bulk OUT 04h; alternate 2:
   interrupt IN 85h; alternate 3: interrupt IN 83h */
static const UCHAR CfgB[96] = {
    9, 2, 96, 0, 2, 2, 0, 0x80, 50,
    9, 4, 0, 0, 2, 0xFF, 0, 0, 0,
    7, 5, 0x81, 2, 64, 0, 0,
    7, 5, 0x02, 2, 64, 0, 0,
    9, 4, 1, 0, 0, 0xFF, 0, 0, 0,
    9, 4, 1, 1, 2, 0xFF, 0, 0, 0,
    7, 5, 0x83, 2, 64, 0, 0,
    7, 5, 0x04, 2, 64, 0, 0,
    9, 4, 1, 2, 1, 0xFF, 0, 0, 0,
    7, 5, 0x85, 3, 8, 0, 10,
    9, 4, 1, 3, 1, 0xFF, 0, 0, 0,
    7, 5, 0x83, 3, 8, 0, 4
};
#define B_IN        (Dev->Config + 18)
#define B_A1_IN     (Dev->Config + 50)
#define B_A2_INT    (Dev->Config + 73)
#define B_A3_INT    (Dev->Config + 89)

/* The selection's checks made before anything changes: nothing sent,
   nothing closed, the configuration as it was */
static void SelRefused(RDCU_STATUS want, const RDCU_U8 *cfg, RDCU_U32 len, const RDCU_U8 *sel,
                       RDCU_U32 count, RDCU_PIPE *open, const char *what)
{
    const UCHAR *was = Dev->Config;
    int closes = M.PipeCloses;
    int sets = M.SetConfigs;

    CHECK(UsbDlDevSelectConfig(RDev, cfg, len, sel, count) == want, what);
    CHECK(M.SetConfigs == sets && M.PipeCloses == closes && Dev->Config == was && !Dev->Unsettled &&
          ((USB_PIPE *)(void *)open)->Client && ((USB_PIPE *)(void *)open)->Opened,
          "refused: nothing sent, the pipe left open, the configuration as it was");
}

static void TestSelectConfig(void)
{
    static const UCHAR Pairs[4] = { 0, 0, 1, 1 };
    static const UCHAR Again[4] = { 1, 2, 1, 1 };
    static const UCHAR Twice2[4] = { 0, 0, 0, 0 };
    static const UCHAR High[2] = { 32, 0 };
    static const UCHAR NoAlt[2] = { 1, 4 };
    UCHAR bad[96];
    RDCU_DEV_INFO info;
    RDCU_PIPE *in;
    RDCU_PIPE *p = RDCU_NULL;
    RDCU_PIPE *q = RDCU_NULL;
    USB_PIPE *r;
    const UCHAR *was;
    int opens, closes, ifs;

    if (!Fresh("a configuration's selection refused with nothing changed")) {
        return;
    }
    in = Open(EP_IN);
    CHECK(UsbDlDevSelectConfig(RDCU_NULL, CfgB, sizeof(CfgB), Pairs, 2) == RDCU_E_PARAM, "no device");
    SelRefused(RDCU_E_PARAM, CfgB, 8, Pairs, 2, in, "a descriptor short of its fixed part");
    SelRefused(RDCU_E_PARAM, CfgB, sizeof(CfgB) - 1, Pairs, 2, in, "wTotalLength not the length");
    memcpy(bad, CfgB, sizeof(CfgB));
    bad[1] = 7;
    SelRefused(RDCU_E_PARAM, bad, sizeof(bad), Pairs, 2, in, "not a configuration descriptor");
    SelRefused(RDCU_E_PARAM, CfgB, sizeof(CfgB), High, 1, in, "an interface of 32 or more");
    SelRefused(RDCU_E_PARAM, CfgB, sizeof(CfgB), NoAlt, 1, in, "an alternate the descriptor does not have");
    SelRefused(RDCU_E_PARAM, CfgB, sizeof(CfgB), Twice2, 2, in, "an endpoint two pairs name");
    SelRefused(RDCU_E_PARAM, Dev->Config, Dev->ConfigLen, RDCU_NULL, 0, in,
               "no pairs given, a descriptor with an interface of 32 or more at alternate 0");
    FhMemFailAt = 1;
    SelRefused(RDCU_E_NOMEM, CfgB, sizeof(CfgB), Pairs, 2, in, "no memory for the copy");
    FhMemFailAt = 0;
    Dev->ResetStep = USB_DL_RESET_RESTORE;
    SelRefused(RDCU_E_BUSY, CfgB, sizeof(CfgB), Pairs, 2, in, "a port reset's gate, Restore not passed");
    Dev->ResetStep = 0;
    Dev->IsHub = 1;
    SelRefused(RDCU_E_PARAM, CfgB, sizeof(CfgB), Pairs, 2, in, "a hub, the core's own");
    Dev->IsHub = 0;
    Hc->Shut = 1;
    SelRefused(RDCU_E_REFUSED, CfgB, sizeof(CfgB), Pairs, 2, in, "admission closed");
    Hc->Shut = 0;
    Dev->Absent = 1;
    SelRefused(RDCU_E_GONE, CfgB, sizeof(CfgB), Pairs, 2, in, "the absence begun");
    Dev->Absent = 0;
    Case = "a selection with the cancel word set: failed, unsettled, the handles invalid";
    Host.Cancel = RDCU_CANCEL_STOPPING;
    CHECK(UsbDlDevSelectConfig(RDev, CfgB, sizeof(CfgB), Pairs, 2) == RDCU_E_CANCELLED, "RDCU_E_CANCELLED");
    CHECK(M.SetConfigs == 0 && Dev->Unsettled && !((USB_PIPE *)(void *)in)->Client &&
          ((USB_PIPE *)(void *)in)->Closing, "nothing sent, unsettled, the open pipe no longer the host's, closed to submits");
    CHECK(UsbDlPipeClose(in) == RDCU_E_PARAM, "its handle refused");
    Host.Cancel = RDCU_CANCEL_NONE;
    CHECK(UsbDlXferSubmit(in, Make(0, in, RDCU_DIR_IN, 64)) != RDCU_OK, "a submit on it refused");
    Finish();
    CHECK(FhMemLive == 0, "freed");
    NoViolation();

    if (!Fresh("a configuration selected, its pairs' endpoints reserved before SET_CONFIGURATION")) {
        return;
    }
    in = Open(EP_IN);
    M.Hold = 1;
    CHECK(UsbDlXferSubmit(in, Make(0, in, RDCU_DIR_IN, 64)) == RDCU_OK, "one in flight on the old configuration");
    opens = M.PipeOpens;
    closes = M.PipeCloses;
    memcpy(bad, CfgB, sizeof(CfgB));
    CHECK(UsbDlDevSelectConfig(RDev, bad, sizeof(bad), Pairs, 2) == RDCU_OK, "RDCU_OK");
    M.Hold = 0;
    CHECK(Own[0].Calls == 1 && Own[0].Status == RDCU_E_CANCELLED, "the old pipe's transfer cancelled and called back");
    CHECK(M.PipeCloses == closes + 1 && FindPipe(0x81) != NULL && FindPipe(0x81)->Reserve && !FindPipe(0x81)->Client,
          "the old pipe closed, 81h reserved again for the new configuration");
    CHECK(M.SetConfigs == 1 && M.LastSetConfig == 2, "SET_CONFIGURATION sent once with the descriptor's value");
    CHECK(M.OpensAtSetConfig == opens + 4 && M.PipeOpens == opens + 4,
          "four endpoints reserved, bulk among them, every one before SET_CONFIGURATION");
    CHECK(M.SetIfaces == 1 && M.LastSetIf[0] == 1 && M.LastSetIf[1] == 1, "SET_INTERFACE for interface 1's alternate 1 alone");
    memset(bad, 0, sizeof(bad));
    CHECK(UsbDlDevInfo(RDev, &info) == RDCU_OK && info.Config == Dev->Config && info.Config != CfgB &&
          info.ConfigLength == sizeof(CfgB) && memcmp(info.Config, CfgB, sizeof(CfgB)) == 0,
          "RdcuDevInfo's Config the core's copy, the caller's buffer free to change");
    CHECK(Dev->ConfigValue == 2 && Dev->AltSel[0] == 0 && Dev->AltSel[1] == 1 && !Dev->Unsettled,
          "the configuration's value and the alternates recorded, settled");
    r = FindPipe(0x83);
    CHECK(r != NULL && r->Reserve && !r->Client && r->Iface == 1 && r->Alt == 1 && FindPipe(0x04) != NULL &&
          FindPipe(0x85) == NULL, "interface 1's alternate 1 reserved with its pair, alternate 2 not");
    CHECK(UsbDlPipeOpen(RDev, B_A3_INT, &q) == RDCU_E_PARAM,
          "an endpoint reserved for another alternate of its interface, its descriptor of an alternate no pair named");
    CHECK(UsbDlPipeOpen(RDev, B_A1_IN, &p) == RDCU_OK && p == (RDCU_PIPE *)(void *)r && M.PipeOpens == opens + 4,
          "an open takes the reservation, no second open in the core");
    CHECK(UsbDlPipeOpen(RDev, B_A2_INT, &q) == RDCU_E_PARAM, "an endpoint of an alternate no pair named");
    M.Actual = -1;
    CHECK(UsbDlXferSubmit(p, Make(1, p, RDCU_DIR_IN, 64)) == RDCU_OK, "a transfer on the new pipe");
    Tick();
    CHECK(Own[1].Calls == 1 && Own[1].Status == RDCU_OK, "called back");

    Case = "the device's own Config given, and an interface named again";
    was = Dev->Config;
    opens = M.PipeOpens;
    CHECK(UsbDlDevSelectConfig(RDev, Dev->Config, Dev->ConfigLen, Again, 2) == RDCU_OK, "RDCU_OK");
    CHECK(Dev->Config != RDCU_NULL && memcmp(Dev->Config, CfgB, sizeof(CfgB)) == 0 && M.PipeOpens == opens + 3,
          "copied before the old copy was freed, three endpoints reserved");
    CHECK(M.SetConfigs == 2 && M.SetIfaces == 2 && M.LastSetIf[1] == 1 && M.LastSetIf[0] == 1 && Dev->AltSel[1] == 1,
          "the interface ends at the alternate of its last pair, one SET_INTERFACE");
    r = FindPipe(0x85);
    CHECK(r != NULL && r->Reserve && r->Iface == 1 && r->Alt == 2, "alternate 2's endpoint reserved with its pair");
    CHECK(FindPipe(0x81) == NULL && FindPipe(0x02) == NULL, "interface 0, which no pair named, has nothing reserved");
    CHECK(UsbDlPipeOpen(RDev, B_A2_INT, &p) == RDCU_OK && p == (RDCU_PIPE *)(void *)r,
          "an endpoint the selection reserved opened whatever alternate its interface ended at (0.23)");
    closes = M.PipeCloses;
    CHECK(UsbDlPipeClose(p) == RDCU_OK && M.PipeCloses == closes && r->Reserve && !r->Client && FindPipe(0x85) == r,
          "its close gives it back to the selection's reservation, nothing closed in the core");
    CHECK(UsbDlXferSubmit(p, Make(2, p, RDCU_DIR_IN, 8)) == RDCU_E_REFUSED && r->Closing && OutCount(r) == 0,
          "a submit on the closed handle refused, the reservation closed to submits");
    CHECK(UsbDlPipeOpen(RDev, B_A2_INT, &p) == RDCU_OK && p == (RDCU_PIPE *)(void *)r && FreeCount(r) == 1,
          "then opened again, a new spare");
    CHECK(UsbDlPipeOpen(RDev, B_IN, &p) == RDCU_OK && M.PipeOpens == opens + 4,
          "an endpoint of interface 0, at alternate 0 though no pair named it, opened as any");
    Finish();
    CHECK(FhMemLive == 0, "freed");
    NoViolation();

    if (!Fresh("a configuration's selection with select RDCU_NULL, and the unconfigure")) {
        return;
    }
    CHECK(UsbDlDevSelectConfig(RDev, CfgB, sizeof(CfgB), RDCU_NULL, 0) == RDCU_OK, "RDCU_OK");
    CHECK(M.SetIfaces == 0 && Dev->AltSel[1] == 0 && FindPipe(0x81) != NULL && FindPipe(0x02) != NULL &&
          FindPipe(0x83) == NULL, "every interface at alternate 0, their endpoints reserved");
    CHECK(UsbDlPipeOpen(RDev, B_IN, &p) == RDCU_OK, "opened");
    closes = M.PipeCloses;
    CHECK(UsbDlDevSelectConfig(RDev, RDCU_NULL, 0, RDCU_NULL, 0) == RDCU_OK, "unconfigured");
    CHECK(M.LastSetConfig == 0 && M.SetConfigs == 2 && M.PipeCloses == closes + 2, "SET_CONFIGURATION(0), every pipe closed");
    CHECK(UsbDlDevInfo(RDev, &info) == RDCU_OK && info.Config == RDCU_NULL && info.ConfigLength == 0 &&
          Dev->ConfigValue == 0, "no configuration");
    CHECK(UsbDlDevSelectAlt(RDev, 0, 0) == RDCU_E_PARAM, "no alternate to select");
    CHECK(UsbDlDevSelectConfig(RDev, CfgB, sizeof(CfgB), Pairs, 2) == RDCU_OK && Dev->ConfigValue == 2,
          "configured again");
    Finish();
    CHECK(FhMemLive == 0, "freed");
    NoViolation();

    if (!Fresh("SET_CONFIGURATION refused: the device unsettled until a port reset")) {
        return;
    }
    in = Open(EP_IN);
    was = Dev->Config;
    M.SetConfigStall = 1;
    CHECK(UsbDlDevSelectConfig(RDev, CfgB, sizeof(CfgB), Pairs, 2) == RDCU_E_STALL, "the stall answered");
    M.SetConfigStall = 0;
    CHECK(Dev->Pipes == NULL && Dev->Unsettled, "every pipe closed, the reservations given back, unsettled");
    CHECK(Dev->Config == was && Dev->ConfigValue == 1, "the configuration the device last accepted");
    CHECK(UsbDlPipeOpen(RDev, EP_OUT, &p) == RDCU_E_IO, "an open refused");
    CHECK(UsbDlDevSelectAlt(RDev, 3, 1) == RDCU_E_IO && M.SetIfaces == 0, "a select refused, nothing sent");
    Host.RestoreAnswer = RDCU_E_FAILED;
    CHECK(UsbDlDevReset(RDev, RDCU_RESET_PORT) == RDCU_E_FAILED && Dev->Unsettled,
          "a port reset whose Restore fails leaves it unsettled");
    Host.RestoreAnswer = RDCU_OK;
    CHECK(UsbDlPipeOpen(RDev, EP_OUT, &p) == RDCU_E_IO, "an open still refused");
    CHECK(UsbDlDevReset(RDev, RDCU_RESET_PORT) == RDCU_OK, "a port reset");
    CHECK(!Dev->Unsettled && M.LastSetConfig == 1, "settled, the configuration set again");
    p = Open(EP_OUT);
    Finish();
    CHECK(FhMemLive == 0, "freed");
    NoViolation();

    if (!Fresh("an endpoint that does not fit, and SET_INTERFACE refused")) {
        return;
    }
    M.NoBwEp = 0x85;
    ifs = M.SetConfigs;
    CHECK(UsbDlDevSelectConfig(RDev, CfgB, sizeof(CfgB), Again, 2) == RDCU_E_NOBW, "RDCU_E_NOBW");
    CHECK(M.SetConfigs == ifs && Dev->Pipes == NULL && Dev->Unsettled && Dev->ConfigValue == 1,
          "nothing sent, the reservations given back, unsettled");
    M.NoBwEp = 0;
    CHECK(UsbDlDevSelectConfig(RDev, CfgB, sizeof(CfgB), Pairs, 2) == RDCU_OK && !Dev->Unsettled,
          "a selection that succeeds settles it");
    M.SetIfaceStall = 1;
    CHECK(UsbDlDevSelectConfig(RDev, CfgB, sizeof(CfgB), Pairs, 2) == RDCU_E_STALL, "SET_INTERFACE's stall answered");
    M.SetIfaceStall = 0;
    CHECK(Dev->ConfigValue == 2 && Dev->AltSel[1] == 0 && Dev->Pipes == NULL && Dev->Unsettled,
          "the configuration the device accepted, at alternate 0, every pipe closed, unsettled");
    CHECK(UsbDlPipeOpen(RDev, B_IN, &p) == RDCU_E_IO, "an open refused");
    memcpy(bad, CfgB, sizeof(CfgB));
    bad[54] = 0;
    CHECK(UsbDlDevSelectConfig(RDev, bad, sizeof(bad), Pairs, 2) == RDCU_E_IO,
          "a reservation the core refuses after the pipes were closed: RDCU_E_IO, never RDCU_E_PARAM");
    CHECK(Dev->Pipes == NULL && Dev->Unsettled && Dev->ConfigValue == 2, "every pipe closed, unsettled");
    Finish();
    CHECK(FhMemLive == 0, "freed");
    NoViolation();

    if (!Fresh("a selection whose drain finds a transfer kept")) {
        return;
    }
    in = Open(EP_IN);
    M.Hold = 1;
    CHECK(UsbDlXferSubmit(in, Make(0, in, RDCU_DIR_IN, 64)) == RDCU_OK, "one in flight");
    M.CancelHook = Hold;
    CHECK(UsbDlDevSelectConfig(RDev, CfgB, sizeof(CfgB), Pairs, 2) == RDCU_E_KEPT, "RDCU_E_KEPT");
    CHECK(M.SetConfigs == 0 && Dev->Pipes == NULL && Dev->Unsettled && Own[0].Calls == 0,
          "nothing sent, the pipe closed, unsettled, the kept one never called back");
    M.Hold = 0;
    Finish();
    CHECK(Host.KeptCount == 1, "told kept");
    NoViolation();

    if (!Fresh("a selection's drain the cancel word ended")) {
        return;
    }
    in = Open(EP_IN);
    M.Hold = 1;
    CHECK(UsbDlXferSubmit(in, Make(0, in, RDCU_DIR_IN, 64)) == RDCU_OK, "one in flight");
    CancelArm = 1;
    CHECK(UsbDlDevSelectConfig(RDev, CfgB, sizeof(CfgB), Pairs, 2) == RDCU_E_CANCELLED, "RDCU_E_CANCELLED");
    CHECK(M.SetConfigs == 0 && ((USB_PIPE *)(void *)in)->Late && Dev->Unsettled && !((USB_PIPE *)(void *)in)->Client,
          "nothing sent, the pipe left to the stop, its handle no longer the host's");
    FhSetContext(FH_CTX_WORK);
    (void)UsbCtlStop(Hc, FALSE);
    UsbCtlClose(Hc);
    UsbCtlRelease(Hc);
    CHECK(Own[0].Calls == 1, "called back once by the stop's end");
    UsbCtlFree(Hc);
    M.Hold = 0;
    CHECK(FhMemLive == 0, "freed");
    NoViolation();
    (void)was;
}

static USB_DEV *HubChildOf(USB_DEV *Hub)
{
    int i;

    for (i = 0; i < USB_MAX_DEVICES; i++) {
        USB_DEV *d = &Hc->Devs[i];
        if (d->InUse && !d->Gone && d->Parent == Hub) {
            return d;
        }
    }
    return NULL;
}

static void TestHubChildReset(void)
{
    USB_DEV *c;
    RDCU_U32 nb = 0;
    int resets, presents, configs;

    M.Hub = 1;
    M.HubChild = 1;
    if (!Fresh("a hub's child reset and cycled")) {
        M.Hub = 0;
        M.HubChild = 0;
        return;
    }
    c = HubChildOf(Dev);
    CHECK(c != NULL && c->Port == 1 && Host.Presents == 1, "the child enumerated and presented");
    if (c != NULL) {
        resets = M.HubResets;
        configs = M.SetConfigs;
        CHECK(UsbDlDevReset((RDCU_DEV *)(void *)c, RDCU_RESET_PORT) == RDCU_OK, "a port reset: RDCU_OK");
        CHECK(M.HubResets == resets + 1 && M.SetConfigs == configs + 1, "its hub port reset, the configuration set again");
        CHECK(Host.ResetBegins == 1 && Host.ResetEnds == 1 && HubChildOf(Dev) == c, "its steps; the same device");
        presents = Host.Presents;
        CHECK(UsbDlDevReset((RDCU_DEV *)(void *)c, RDCU_RESET_CYCLE) == RDCU_OK, "a cycle: RDCU_OK");
        CHECK(Host.Absents == 1 && !c->InUse && HubChildOf(Dev) == NULL, "told absent, forgotten by its hub's port");
        UsbCtlWork(Hc, &nb);
        CHECK(M.HubResets == resets + 2 && HubChildOf(Dev) != NULL && Host.Presents == presents + 1,
              "the hub's next service resets the port and presents a new device");
    }
    Finish();
    M.Hub = 0;
    M.HubChild = 0;
    CHECK(FhMemLive == 0, "freed");
    NoViolation();
}

/* Record 0066: the hub class's multiple-TT selection (record 0046) seen
   through RdcuDevInfo, as test_xhci_mtt.c reads it on the interim seam: a
   high-speed hub of protocol 2 on root port 1 with a full-speed device on
   its port 1. The hub is not presented; the host reaches it as the
   child's Parent. Setting 1 answered: HubMtt; stalled, or the setting 0:
   not. The child's TtPort 1 either way. */
static void TtCase(const char *name, RDCU_U32 setting, int stall, int sets, RDCU_BOOL mtt)
{
    RDCU_DEV_INFO info;
    USB_DEV *c;

    HsHub = 1;
    HsHubStall = stall;
    HubMultiTt = setting;
    M.Hub = 1;
    M.HubChild = 1;
    if (Fresh(name)) {
        c = HubChildOf(Dev);
        CHECK(Dev->IsHub && Dev->Speed == USB_SPEED_HIGH && c != NULL && Host.Presents == 1,
              "a high-speed hub, not presented, its child presented");
        CHECK(M.SetIfaces == sets && (sets == 0 || M.LastSetIf[0] == 1), "SET_INTERFACE to setting 1 as many times as said");
        if (c != NULL) {
            CHECK(UsbDlDevInfo((RDCU_DEV *)(void *)c, &info) == RDCU_OK, "the child's information");
            CHECK(info.Parent == RDev && info.Port == 1 && info.Speed == RDCU_SPEED_FULL,
                  "the child: full speed on port 1, the hub its Parent");
            CHECK(info.TtPort == 1 && info.HubMtt == RDCU_FALSE, "the child: TtPort 1, not HubMtt");
            CHECK(UsbDlDevInfo(info.Parent, &info) == RDCU_OK, "the hub's information through the child's Parent");
            CHECK(info.Speed == RDCU_SPEED_HIGH && info.TtPort == 0 && info.Parent == RDCU_NULL,
                  "the hub: high speed at a root port, no TT above it");
            CHECK(info.HubMtt == mtt && (Dev->HubMtt != 0) == (mtt != RDCU_FALSE),
                  "the hub: HubMtt as the hub class decided");
        }
        Finish();
        CHECK(FhMemLive == 0, "freed");
        NoViolation();
    }
    HsHub = 0;
    HsHubStall = 0;
    HubMultiTt = 0;
    M.Hub = 0;
    M.HubChild = 0;
}

static void TestTtInfo(void)
{
    TtCase("record 0066: setting 1 selected", 1, 0, 1, RDCU_TRUE);
    TtCase("record 0066: setting 1 stalled", 1, 1, 1, RDCU_FALSE);
    TtCase("record 0066: RdcUsbHubMultiTt 0", 0, 0, 0, RDCU_FALSE);
}

/* Record 0063, step 2: the shared layer's wiring of the isochronous slice
   (USB_HC's frame axis, HCD_OPS.FrameRead, USB_XFER's start, USB_ERR_FRAME,
   the two entries, StartFrame), on a model core with and without the
   counter's member. */
static void IsoPackets(RDCU_ISO_PACKET *pk, int n)
{
    int i;

    memset(pk, 0, (size_t)n * sizeof(RDCU_ISO_PACKET));
    for (i = 0; i < n; i++) {
        pk[i].Offset = (RDCU_U32)i * 2;
        pk[i].Length = 2;
    }
}

static void TestIsoWire(void)
{
    static RDCU_ISO_PACKET pk[70];
    RDCU_PIPE *iso;
    RDCU_FRAME now;
    RDCU_ISO_INFO info;
    USB_ISO_INFO sinfo;
    ULONG f;
    ULONG u;
    int submits;

    /* a core without the member: nothing of the slice supplied */
    M.Iso = 1;
    M.Frame = 0;
    if (!Fresh("the isochronous slice on a core without the frame counter")) {
        M.Iso = 0;
        return;
    }
    M.Iso = 0;
    iso = Open(EP_ISO);
    memset(&now, 0x5A, sizeof(now));
    CHECK(UsbDlCtlFrame((RDCU_CTL *)(void *)Hc, &now) == RDCU_E_NOT_SUPPLIED && now.Frame == 0x5A5A5A5AUL,
          "RdcuCtlFrame not supplied, nothing written");
    memset(&info, 0x5A, sizeof(info));
    CHECK(UsbDlPipeIsoInfo(iso, &info) == RDCU_E_NOT_SUPPLIED && info.MaxPackets == 0x5A5A5A5AUL,
          "RdcuPipeIsoInfo not supplied, nothing written");
    CHECK(UsbFrame(Hc, &f, &u) == USB_ERR_PARAM, "the seam's frame refused");
    CHECK(UsbIsoInfo((USB_PIPE *)(void *)iso, &sinfo) == USB_ERR_PARAM, "the seam's limits refused");
    IsoPackets(pk, 3);
    Make(0, iso, RDCU_DIR_IN, 6)->Packets = pk;
    Own[0].X.PacketCount = 3;
    Own[0].X.StartPolicy = RDCU_ISO_AT_FRAME;
    submits = M.Submits;
    CHECK(UsbDlXferSubmit(iso, &Own[0].X) == RDCU_E_NOT_SUPPLIED && M.Submits == submits,
          "an explicit start frame not supplied, nothing given");
    Own[0].X.StartPolicy = RDCU_ISO_ASAP;
    Own[0].X.StartFrame = 0x1234;
    CHECK(UsbDlXferSubmit(iso, &Own[0].X) == RDCU_OK, "ASAP accepted");
    Tick();
    CHECK(Own[0].Calls == 1 && Own[0].Status == RDCU_OK && Own[0].StartFrame == 0x1234,
          "StartFrame: the start asked, no core having placed it");
    Finish();
    CHECK(FhMemLive == 0, "freed");
    NoViolation();

    /* the frame axis through the shared layer */
    M.Iso = 1;
    M.Frame = 1;
    M.IsoMax = 48;
    if (!Fresh("the frame axis through RdcuCtlFrame")) {
        M.Iso = 0;
        M.Frame = 0;
        return;
    }
    M.Iso = 0;
    CHECK(UsbDlCtlFrame((RDCU_CTL *)(void *)Hc, RDCU_NULL) == RDCU_E_PARAM, "a now of RDCU_NULL");
    CHECK(UsbFrame(Hc, NULL, &u) == USB_ERR_PARAM && UsbFrame(Hc, &f, NULL) == USB_ERR_PARAM,
          "the seam's frame given no room");
    M.Raw = 0x7F0;
    M.Mask = 0x7FF;
    M.Uf = 3;
    FhSetClock(1000);
    CHECK(UsbDlCtlFrame((RDCU_CTL *)(void *)Hc, &now) == RDCU_OK && now.Frame == 0x7F0 && now.Microframe == 3,
          "rule 4: the first reading forward to the counter's bits, its microframe");
    M.Raw = 0x005;
    M.Uf = 7;
    FhSetClock(1021);
    CHECK(UsbDlCtlFrame((RDCU_CTL *)(void *)Hc, &now) == RDCU_OK && now.Frame == 0x805 && now.Microframe == 7,
          "rule 2: the counter's wrap carried");
    /* a host whose deferred runs stall for seconds (rdc-usb-dos record
       0035, M6): the clock's time taken */
    M.Raw = (0x805 + 7000) & 0x7FF;
    FhSetClock(1021 + 7000);
    CHECK(UsbDlCtlFrame((RDCU_CTL *)(void *)Hc, &now) == RDCU_OK && now.Frame == 0x805 + 7000,
          "rule 5: seven seconds unread, no lap lost");
    M.Raw = (0x805 + 7000 + 3) & 0x7FF;
    FhSetClock(1021 + 7003);
    CHECK(UsbFrame(Hc, &f, &u) == USB_OK && f == 0x805 + 7003 && u == 7, "the seam's form, the same axis");
    M.CounterStopped = 1;
    CHECK(UsbDlCtlFrame((RDCU_CTL *)(void *)Hc, &now) == RDCU_OK && now.Frame == 0x805 + 7004 &&
          now.Microframe == RDCU_NO_MICROFRAME, "rule 3: the counter stopped, one more");
    CHECK(UsbDlCtlFrame((RDCU_CTL *)(void *)Hc, &now) == RDCU_OK && now.Frame == 0x805 + 7005,
          "rule 3: one more again");
    M.CounterStopped = 0;
    Hc->Sleeping = USB_SLEEP_KEPT;
    f = M.FrameReads;
    CHECK(UsbDlCtlFrame((RDCU_CTL *)(void *)Hc, &now) == RDCU_OK && now.Frame == 0x805 + 7006 &&
          now.Microframe == RDCU_NO_MICROFRAME && M.FrameReads == (int)f,
          "asleep: the counter not read, one more");
    Hc->Sleeping = 0;
    M.Raw = 0x010;
    M.Uf = 0;
    FhSetClock(9000);
    CHECK(UsbDlCtlFrame((RDCU_CTL *)(void *)Hc, &now) == RDCU_OK && (now.Frame & 0x7FF) == 0x010 &&
          (LONG)(now.Frame - (0x805 + 7006)) > 0 && now.Frame - (0x805 + 7006) <= 0x800,
          "rule 4: running again, forward to the counter's bits within a lap");
    CHECK(M.ReadsUnlocked == 0, "the counter read under the controller lock");

    /* the pipe's limits */
    iso = Open(EP_ISO);
    CHECK(UsbDlPipeIsoInfo(iso, RDCU_NULL) == RDCU_E_PARAM, "an info of RDCU_NULL");
    CHECK(UsbDlPipeIsoInfo(UsbDlDevPipe0(RDev), &info) == RDCU_E_PARAM, "the default pipe is not isochronous");
    M.Raw = 0x011;
    M.Uf = 5;
    FhSetClock(9001);
    memset(&info, 0, sizeof(info));
    CHECK(UsbDlPipeIsoInfo(iso, &info) == RDCU_OK && info.Frame == now.Frame + 1 && info.Microframe == 5,
          "the frame read in the same call");
    CHECK(info.IntervalUframes == 8 && info.MaxPackets == 48 && info.MaxPacketBytes == 64,
          "the interval of a full-speed frame, the core's MaxPackets, wMaxPacketSize");
    CHECK(info.Lead == 2 && info.Ahead == 900 && info.Behind == 1024 && info.Span == 900 && info.Flags == 0,
          "the three cores' window, no start moved");
    CHECK(UsbIsoInfo((USB_PIPE *)(void *)iso, &sinfo) == USB_OK && sinfo.MaxPackets == 48 &&
          sinfo.Frame == info.Frame && sinfo.Span == 900, "the seam's form, the same figures");
    CHECK(UsbIsoInfo((USB_PIPE *)(void *)iso, NULL) == USB_ERR_PARAM, "the seam's limits given no room");
    Dev->Absent = 1;
    CHECK(UsbDlPipeIsoInfo(iso, &info) == RDCU_E_GONE &&
          UsbIsoInfo((USB_PIPE *)(void *)iso, &sinfo) == USB_ERR_NODEV, "the absence begun: gone, no device");
    Dev->Absent = 0;
    /* gone, its absence notice not begun: the contract's boundary is the
       notice (rdcuhost.h, RdcuPipeIsoInfo) */
    Dev->Gone = 1;
    CHECK(UsbIsoInfo((USB_PIPE *)(void *)iso, &sinfo) == USB_OK && UsbDlPipeIsoInfo(iso, &info) == RDCU_OK,
          "gone before the notice: the limits still given");
    Dev->Gone = 0;

    /* an explicit start frame and StartFrame written back */
    IsoPackets(pk, 3);
    Make(0, iso, RDCU_DIR_IN, 6)->Packets = pk;
    Own[0].X.PacketCount = 3;
    Own[0].X.StartPolicy = RDCU_ISO_AT_FRAME;
    Own[0].X.StartFrame = info.Frame + 20;
    CHECK(UsbDlXferSubmit(iso, &Own[0].X) == RDCU_OK && M.LastPolicy == USB_ISO_AT_FRAME &&
          M.LastStart == info.Frame + 20, "accepted, the core given the policy and the frame");
    Tick();
    CHECK(Own[0].Calls == 1 && Own[0].Status == RDCU_OK && Own[0].StartFrame == info.Frame + 20 &&
          pk[0].Status == RDCU_OK && pk[2].Actual == 2, "StartFrame the frame the core placed it at");
    M.AsapFrame = 0x12345;
    Make(1, iso, RDCU_DIR_IN, 6)->Packets = pk;
    IsoPackets(pk, 3);
    Own[1].X.PacketCount = 3;
    Own[1].X.StartPolicy = RDCU_ISO_ASAP;
    Own[1].X.StartFrame = 7;
    CHECK(UsbDlXferSubmit(iso, &Own[1].X) == RDCU_OK && M.LastPolicy == USB_ISO_ASAP, "ASAP given as ASAP");
    Tick();
    CHECK(Own[1].Calls == 1 && Own[1].StartFrame == 0x12345, "StartFrame the frame the core chose for ASAP");
    Make(2, iso, RDCU_DIR_IN, 6)->Packets = pk;
    Own[2].X.PacketCount = 3;
    Own[2].X.StartPolicy = 2;
    CHECK(UsbDlXferSubmit(iso, &Own[2].X) == RDCU_E_PARAM, "a policy not listed");

    /* MaxPackets */
    IsoPackets(pk, 49);
    Make(2, iso, RDCU_DIR_IN, 98)->Packets = pk;
    Own[2].X.PacketCount = 49;
    submits = M.Submits;
    CHECK(UsbDlXferSubmit(iso, &Own[2].X) == RDCU_E_PARAM && M.Submits == submits && Own[2].Calls == 0,
          "one packet above MaxPackets refused, nothing given, no callback");
    Own[2].X.PacketCount = 48;
    CHECK(UsbDlXferSubmit(iso, &Own[2].X) == RDCU_OK, "MaxPackets accepted");
    Tick();
    CHECK(Own[2].Calls == 1 && Own[2].Status == RDCU_OK, "and completed");

    /* the core's refusal for the frame, and late packets */
    IsoPackets(pk, 4);
    Make(3, iso, RDCU_DIR_IN, 8)->Packets = pk;
    Own[3].X.PacketCount = 4;
    Own[3].X.StartPolicy = RDCU_ISO_AT_FRAME;
    Own[3].X.StartFrame = info.Frame + 2000;
    M.RefuseFrame = 1;
    CHECK(UsbDlXferSubmit(iso, &Own[3].X) == RDCU_E_FRAME, "the core's USB_ERR_FRAME: RDCU_E_FRAME");
    Tick();
    CHECK(Own[3].Calls == 0, "a refused submit called back never");
    M.RefuseFrame = 0;
    M.Late = 2;
    Own[3].X.StartFrame = info.Frame;
    CHECK(UsbDlXferSubmit(iso, &Own[3].X) == RDCU_OK, "a start with late packets accepted");
    Tick();
    CHECK(Own[3].Calls == 1 && Own[3].Status == RDCU_OK && pk[0].Status == RDCU_E_FRAME && pk[0].Actual == 0 &&
          pk[1].Status == RDCU_E_FRAME && pk[2].Status == RDCU_OK && pk[3].Actual == 2,
          "the late packets RDCU_E_FRAME with Actual 0, the rest moved, the transfer RDCU_OK");
    M.Late = 0;

    /* a transfer held and ended before the core placed it */
    M.Hold = 1;
    IsoPackets(pk, 2);
    Make(4, iso, RDCU_DIR_IN, 4)->Packets = pk;
    Own[4].X.PacketCount = 2;
    CHECK(UsbDlXferSubmit(iso, &Own[4].X) == RDCU_OK, "one in flight");
    CHECK(UsbDlXferCancelRequest(iso) == 1, "marked, the gate closed");
    {
        static RDCU_ISO_PACKET pb[2];
        RDCU_U32 nb = 0;

        IsoPackets(pb, 2);
        Make(5, iso, RDCU_DIR_IN, 4)->Packets = pb;
        Own[5].X.PacketCount = 2;
        Own[5].X.StartPolicy = RDCU_ISO_AT_FRAME;
        Own[5].X.StartFrame = 0xABCDEF;
        CHECK(UsbDlXferSubmit(iso, &Own[5].X) == RDCU_OK && ((USB_PIPE *)(void *)iso)->HeldHead != NULL,
              "one held behind the gate");
        CHECK(UsbDlXferCancelRequest(iso) == 2, "both marked");
        UsbCtlWork(Hc, &nb);
        Tick();
        CHECK(Own[5].Calls == 1 && Own[5].Status == RDCU_E_CANCELLED && Own[5].StartFrame == 0xABCDEF &&
              pb[0].Status == RDCU_E_CANCELLED, "never placed: the start asked given back");
    }
    M.Hold = 0;
    Finish();
    CHECK(FhMemLive == 0, "freed");
    NoViolation();
    M.Frame = 0;
    M.IsoMax = 0;
}

/* Add valid padding so the second IAD starts after the old transfer cap. */
static void PadConfig(ULONG from, ULONG end)
{
    while (from < end) {
        ULONG piece = end - from;
        if (piece > 255) {
            piece = (piece == 256) ? 254 : 255;
        }
        ConfigReply[from] = (UCHAR)piece;
        ConfigReply[from + 1] = 0x24;
        from += piece;
    }
}

static void MakeConfig(ULONG size)
{
    static const UCHAR video[] = {
        9, 2, 0, 0, 4, 1, 0, 0x80, 50,
        8, 11, 0, 2, 14, 3, 0, 0,
        9, 4, 0, 0, 0, 14, 1, 0, 0,
        9, 4, 1, 0, 0, 14, 2, 0, 0
    };
    static const UCHAR audio[] = {
        8, 11, 2, 2, 1, 0, 0, 0,
        9, 4, 2, 0, 0, 1, 1, 0, 0,
        9, 4, 3, 0, 0, 1, 2, 0, 0
    };

    memset(ConfigReply, 0, size);
    memcpy(ConfigReply, video, size == 9 ? 9 : sizeof(video));
    if (size == 9) {
        ConfigReply[4] = 0;
    } else {
        PadConfig(sizeof(video), 2260);
        memcpy(ConfigReply + 2260, audio, sizeof(audio));
        PadConfig(2260 + sizeof(audio), size);
    }
    PUT16(ConfigReply + 2, (USHORT)size);
}

/* The optional capture may be read from scratch without tracking a binary. */
static int ReadBrio(const char *name)
{
    FILE *file = fopen(name, "r");
    unsigned byte;
    ULONG n = 0;
    if (file == NULL) {
        return 0;
    }
    while (n < 2453 && fscanf(file, "%2x", &byte) == 1) {
        ConfigReply[n++] = (UCHAR)byte;
    }
    fclose(file);
    return n == 2453 && GET16(ConfigReply + 2) == n;
}

static void TestFullConfig(ULONG expected, ULONG actual, int refuse, const char *capture)
{
    RDCU_DEV_INFO info;
    XHCI_FUNC_SET split;
    int attached;

    ConfigCalls = 0;
    ConfigShortLogged = 0;
    ConfigMemRefused = refuse == 1;
    ConfigDmaRefused = refuse == 2;
    ConfigBytes = actual;
    MakeConfig(actual);
    if (capture != NULL) {
        CHECK(ReadBrio(capture), "read external Brio configuration");
    }
    PUT16(ConfigReply + 2, (USHORT)expected);
    attached = Fresh("full configuration descriptor");
    CHECK(ConfigRequests[0] == 9, "probe only the nine-byte header");
    if (refuse != 0) {
        CHECK(!attached && Hc->RootDev[1] == NULL && !Hc->Devs[0].InUse &&
              Hc->Devs[0].Config == NULL && Hc->Devs[0].CtlBounce == NULL,
              "no half-built device after allocation refusal");
        CHECK(ConfigCalls == 1, "no full read after refused allocation");
        CHECK(FhMemLive == ConfigReadMemLive && FhDmaLive == ConfigReadDmaLive,
              "allocation refusal releases the configuration copy and leaves no bounce");
        CHECK(strstr(FhLogLast, "config descriptor failed (-6)") != NULL,
              "host trace shows USB_ERR_NOMEM");
    } else if (attached) {
        CHECK(ConfigCalls == (expected == 9 ? 1U : 2U), "read again only when needed");
        CHECK(expected == 9 || ConfigRequests[1] == expected, "full advertised wLength");
        CHECK(UsbDlDevInfo(RDev, &info) == RDCU_OK && info.ConfigLength == actual &&
              memcmp(info.Config, ConfigReply, actual) == 0, "host sees the actual bytes");
        CHECK(Dev->CtlBounce == NULL && FhDmaLive == ConfigReadDmaLive,
              "successful read releases DMA and keeps ordinary memory");
        if (expected != actual) {
            CHECK(ConfigShortLogged, "short reply logs both lengths and still configures");
            CHECK(XhciFuncSplit(Dev->DevDesc, info.Config, info.ConfigLength, &split) ==
                  XHCI_FUNC_MALFORMED, "splitter judges the short reply");
        } else if (actual == 9) {
            CHECK(XhciFuncSplit(Dev->DevDesc, info.Config, info.ConfigLength, &split) ==
                  XHCI_FUNC_NO_SPLIT && split.Count == 0, "empty configuration stays whole");
        } else if (actual == 2453) {
            CHECK(XhciFuncSplit(Dev->DevDesc, info.Config, info.ConfigLength, &split) ==
                  XHCI_FUNC_OK && split.Count == 2, "two IAD functions after full read");
            CHECK(split.Func[0].FirstInterface == 0 && split.Func[0].InterfaceMask == 3 &&
                  split.Func[1].FirstInterface == 2 && split.Func[1].InterfaceMask == 12,
                  "video interfaces 0-1 and audio interfaces 2-3");
        }
    }
    Finish();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "teardown releases all memory");
    NoViolation();
    ConfigBytes = 0;
    ConfigMemRefused = 0;
    ConfigDmaRefused = 0;
}

static void TestAlternateConfig(int refuse, int error, ULONG actual)
{
    int attached;

    AlternateConfig = 1;
    AlternateRefused = AlternateSetValue = AlternateReadError = 0;
    AlternateSetMemLive = ConfigShortLogged = 0;
    OriginalConfig = 0;
    AlternateError = error;
    memcpy(AlternateDev, DevDesc, sizeof(AlternateDev));
    AlternateDev[17] = 2;
    ConfigCalls = 0;
    ConfigBytes = actual;
    ConfigMemRefused = refuse == 1;
    ConfigDmaRefused = refuse == 2;
    MakeConfig(8192);
    ConfigReply[5] = 2;
    ConfigReply[22] = 0xFF; /* first interface after the IAD */
    UsbLogTap = AlternateLog;
    attached = Fresh("optional large vendor configuration");
    UsbLogTap = NULL;
    CHECK(attached == (error == USB_OK), "transport failure prevents presentation");
    if (error != USB_OK) {
        CHECK(AlternateReadError == error && AlternateSetValue == 0,
              "alternate read error is propagated before SET_CONFIGURATION");
    }
    CHECK(ConfigRequests[0] == 9 && ConfigCalls == (refuse ? 1U : 2U),
          "alternate probed, full read only after allocation");
    if (attached) {
        CHECK(Dev->CtlBounce == NULL && FhDmaLive == ConfigReadDmaLive,
              "no bounce left behind");
        if (refuse) {
            CHECK(AlternateRefused && Dev->ConfigIndex == 0 && AlternateSetValue == 1 &&
                  Dev->ConfigLen == sizeof(NetworkConfig) &&
                  memcmp(Dev->Config, NetworkConfig, sizeof(NetworkConfig)) == 0,
                  "allocation refusal logged and configuration index zero used");
        } else {
            CHECK(ConfigRequests[1] == 8192 && Dev->ConfigIndex == 1 &&
                  AlternateSetValue == 2 && Dev->ConfigLen == ConfigBytes &&
                  memcmp(Dev->Config, ConfigReply, ConfigBytes) == 0,
                  "selected the vendor alternate at its actual length");
            CHECK(OriginalConfig != 0 && (USB_UPTR)Dev->Config != OriginalConfig &&
                  AlternateSetMemLive == ConfigReadMemLive,
                  "SET_CONFIGURATION sees the replacement and one live cache");
            CHECK(ConfigShortLogged == (actual < 8192), "alternate short reply trace");
        }
    }
    Finish();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "both configuration allocations accounted for");
    NoViolation();
    AlternateConfig = 0;
    AlternateError = USB_OK;
    ConfigBytes = 0;
    ConfigMemRefused = ConfigDmaRefused = 0;
}

static void TestLargeNullControl(void)
{
    ULONG got = 1;

    if (Fresh("large configuration read without a destination")) {
        FhDmaFailAt = 1;
        CHECK(UsbGetDescriptor(Dev, USB_DT_CONFIG, 0, 0, NULL,
                               USB_DEV_DATA_MAX + 1, &got) == USB_ERR_PARAM &&
              got == 0 && FhDmaFailAt == 1,
              "refused with zero bytes before allocating DMA");
        FhDmaFailAt = 0;
    }
    Finish();
    NoViolation();
}

static void QueueCancelDuringSleep(RDCU_HOST *h, void *context)
{
    RDCU_PIPE *pipe = context;

    h->WaitHook = NULL;
    CHECK(UsbDlXferCancelOne(pipe, &Own[2].X) == RDCU_TRUE, "second cancel from sleep");
}

static int MarkedStops;

static void MCancelMarked(USB_PIPE *p)
{
    OS_IRQL t;
    int i, keep = 0;

    CHECK(FhUnlinkUnlocked(), "unlink is outside host locks");
    MarkedStops++;
    t = HsLock(Hc);
    for (i = 0; i < M.FlightCount; ++i) {
        USB_XFER *x = M.Flight[i];
        if (x->Pipe == p && x->Marked) {
            x->HwOff = 1;
        } else {
            M.Flight[keep++] = x;
        }
    }
    M.FlightCount = keep;
    HsUnlock(Hc, t);
    if (MarkedStops == 1) {
        Host.WaitHook = QueueCancelDuringSleep;
        Host.WaitHookContext = (RDCU_PIPE *)(void *)p;
        HsSleep(Hc, 1);
        Host.WaitHook = Hook;
        Host.WaitHookContext = NULL;
    }
}

static void TestQueueCancel(void)
{
    RDCU_PIPE *in;

    if (!Fresh("cancel one on a queued pipe")) {
        return;
    }
    in = Open(EP_IN);
    Hc->QueueOk = 1;
    ModelOps.CancelMarked = MCancelMarked;
    MarkedStops = 0;
    M.Hold = 1;
    CHECK(UsbDlXferSubmit(in, Make(0, in, RDCU_DIR_IN, 64)) == RDCU_OK &&
          UsbDlXferSubmit(in, Make(1, in, RDCU_DIR_IN, 64)) == RDCU_OK &&
          UsbDlXferSubmit(in, Make(2, in, RDCU_DIR_IN, 64)) == RDCU_OK, "three given");
    CHECK(UsbDlXferCancelOne(in, &Own[1].X) == RDCU_TRUE, "middle transfer marked");
    UsbDlWork(Hc);
    CHECK(MarkedStops == 2 && M.Cancels == 0, "late mark requires a second hardware pass");
    CHECK(M.FlightCount == 1 && M.Flight[0]->Req == &Own[0].X, "oldest transfer survives");
    M.Hold = 0;
    Tick();
    CHECK(Own[0].Calls == 1 && Own[0].Status == RDCU_OK &&
          Own[1].Calls == 1 && Own[1].Status == RDCU_E_CANCELLED &&
          Own[2].Calls == 1 && Own[2].Status == RDCU_E_CANCELLED, "one end per transfer");
    M.Hold = 1;
    CHECK(UsbDlXferSubmit(in, Make(3, in, RDCU_DIR_IN, 64)) == RDCU_OK &&
          UsbDlXferSubmit(in, Make(4, in, RDCU_DIR_IN, 64)) == RDCU_OK, "two given before stop");
    Host.Cancel = RDCU_CANCEL_STOPPING;
    CHECK(UsbDlXferCancel(in) == RDCU_E_CANCELLED && MarkedStops == 2 &&
          M.FlightCount == 2, "stop owns the queue with the cancel word set");
    ModelOps.CancelMarked = NULL;
    Finish();
    CHECK(Own[3].Calls == 1 && Own[3].Status == RDCU_E_CANCELLED &&
          Own[4].Calls == 1 && Own[4].Status == RDCU_E_CANCELLED, "stop ends both once");
    NoViolation();
}

/* The core's cancel finds the transfer ended by the hardware already, as
   CheckQueue does in UHCI's: on the done list, nothing left to abort. */
static void MCancelEnded(USB_PIPE *p)
{
    OS_IRQL t;
    int i, keep = 0;

    MarkedStops++;
    t = HsLock(Hc);
    for (i = 0; i < M.FlightCount; ++i) {
        USB_XFER *x = M.Flight[i];
        if (x->Pipe == p && x->Marked) {
            UsbXferDone(x, USB_ERR_IO, 0);
        } else {
            M.Flight[keep++] = x;
        }
    }
    M.FlightCount = keep;
    HsUnlock(Hc, t);
}

static void TestQueueCancelEnded(void)
{
    RDCU_PIPE *in;
    int kicks;

    if (!Fresh("cancel of a transfer the core finds ended")) {
        return;
    }
    in = Open(EP_IN);
    Hc->QueueOk = 1;
    ModelOps.CancelMarked = MCancelEnded;
    MarkedStops = 0;
    M.Hold = 1;
    CHECK(UsbDlXferSubmit(in, Make(0, in, RDCU_DIR_IN, 64)) == RDCU_OK, "one given");
    CHECK(UsbDlXferCancelOne(in, &Own[0].X) == RDCU_TRUE, "it is marked");
    kicks = Host.Kicks;
    UsbDlWork(Hc);
    CHECK(MarkedStops == 1 && Own[0].Calls == 0 && Host.Kicks > kicks,
          "a deferred run is asked for the transfer the cancel found ended");
    Tick();
    CHECK(Own[0].Calls == 1 && Own[0].Status == RDCU_E_IO, "its own end, once");
    ModelOps.CancelMarked = NULL;
    Finish();
    NoViolation();
}

/* Work context. The hardware has no outstanding ownership of the request. */
static void TestQueueCancelWithoutCore(int stopped)
{
    RDCU_PIPE *in;
    USB_PIPE *p;
    void *priv;

    if (!Fresh(stopped ? "queued cancel after halt" : "queued cancel without pipe state")) {
        return;
    }
    in = Open(EP_IN);
    p = (USB_PIPE *)(void *)in;
    Hc->QueueOk = 1;
    ModelOps.CancelMarked = MCancelMarked;
    MarkedStops = 0;
    M.Hold = 1;
    CHECK(UsbDlXferSubmit(in, Make(0, in, RDCU_DIR_IN, 64)) == RDCU_OK &&
          M.FlightCount == 1 && p->Cur && !p->Cur->HwOff, "request given and unmarked");
    M.FlightCount = 0;
    priv = p->HcPriv;
    if (stopped) {
        Hc->Running = 0;
    } else {
        p->HcPriv = NULL;
    }
    /* A failed drain must return to the assertion instead of hanging. */
    CancelArm = 2;
    CHECK(UsbDlXferCancel(in) == RDCU_OK && Host.Cancel == RDCU_CANCEL_NONE &&
          MarkedStops == 0 && M.Cancels == 0 && p->Cur == NULL &&
          Own[0].Calls == 1 && Own[0].Status == RDCU_E_CANCELLED,
          "queued cancel without hardware ends the marked request");
    CancelArm = 0;
    Host.Cancel = RDCU_CANCEL_NONE;
    Hc->Running = 1;
    p->HcPriv = priv;
    ModelOps.CancelMarked = NULL;
    Finish();
    NoViolation();
}

/* The core's cancel as the three cores make it: what the controller has
   finished by the end of its wait is ended here, in work context, and is
   off the pipe when it returns. */
static void MCancelEnds(USB_PIPE *p)
{
    OS_IRQL irql = HsLock(Hc);

    M.FlightCount = 0;
    while (p->Cur != NULL) {
        UsbXferDone(p->Cur, USB_ERR_IO, 0);
    }
    HsUnlock(Hc, irql);
}

/* Work context. No deferred run comes by itself: one has to be asked for. */
static void TestCancelEndsInCore(int queued)
{
    RDCU_PIPE *in;
    void (*cancel)(USB_PIPE *) = ModelOps.Cancel;
    RDCU_U32 nb = 0;
    int kicks;

    if (!Fresh(queued ? "the core's marked cancel ends the request itself" :
               "the core's cancel ends the request itself")) {
        return;
    }
    in = Open(EP_IN);
    Hc->QueueOk = (BOOLEAN)queued;
    ModelOps.CancelMarked = queued ? MCancelEnds : NULL;
    ModelOps.Cancel = queued ? cancel : MCancelEnds;
    M.Hold = 1;
    CHECK(UsbDlXferSubmit(in, Make(0, in, RDCU_DIR_IN, 64)) == RDCU_OK && M.FlightCount == 1,
          "request given");
    CHECK(UsbDlXferCancelRequest(in) == 1, "request marked");
    kicks = Host.Kicks;
    UsbCtlWork(Hc, &nb);
    CHECK(Host.Kicks == kicks + 1, "a request ended inside the core's cancel asks for its callback");
    CHECK(Own[0].Calls == 0, "no callback inside the work entry");
    Tick();
    CHECK(Own[0].Calls == 1 && Own[0].Status == RDCU_E_IO, "called back once, with the status it ended with");
    ModelOps.CancelMarked = NULL;
    ModelOps.Cancel = cancel;
    M.Hold = 0;
    Finish();
    NoViolation();
}

/* The core's close and reset as its isochronous pipes make them: every
   such pipe polled first, another pipe's finished transfer ended. */
static void EndFlight(void)
{
    OS_IRQL irql = HsLock(Hc);

    while (M.FlightCount > 0) {
        UsbXferDone(M.Flight[--M.FlightCount], USB_OK, 0);
    }
    HsUnlock(Hc, irql);
}

static void MCloseEnds(USB_PIPE *p)
{
    MPipeClose(p);
    EndFlight();
}

static int MResetEnds(USB_PIPE *p)
{
    (void)p;
    EndFlight();
    return USB_OK;
}

static void TestOtherEndsInCore(int reset)
{
    RDCU_PIPE *in, *out;
    int kicks;

    if (!Fresh(reset ? "a pipe's reset ends another pipe's request" : "a pipe's close ends another pipe's request")) {
        return;
    }
    in = Open(EP_IN);
    out = Open(EP_OUT);
    M.Hold = 1;
    CHECK(UsbDlXferSubmit(out, Make(0, out, RDCU_DIR_OUT, 64)) == RDCU_OK && M.FlightCount == 1,
          "the other pipe's request given");
    ModelOps.PipeClose = MCloseEnds;
    ModelOps.PipeReset = MResetEnds;
    kicks = Host.Kicks;
    if (reset) {
        CHECK(UsbResetPipeToggle((USB_PIPE *)(void *)in) == USB_OK, "reset");
    } else {
        CHECK(UsbDlPipeClose(in) == RDCU_OK, "closed");
    }
    ModelOps.PipeClose = MPipeClose;
    ModelOps.PipeReset = MPipeReset;
    CHECK(Host.Kicks == kicks + 1, reset ? "a request another pipe's reset ended asks for its callback" :
          "a request another pipe's close ended asks for its callback");
    CHECK(Own[0].Calls == 0, "no callback inside the call");
    Tick();
    CHECK(Own[0].Calls == 1 && Own[0].Status == RDCU_OK, "called back once");
    M.Hold = 0;
    Finish();
    NoViolation();
}

static void TestQueueFeed(void)
{
    RDCU_PIPE *in;
    USB_PIPE *p;

    if (!Fresh("queued feed and back-pressure")) {
        return;
    }
    in = Open(EP_IN);
    p = (USB_PIPE *)(void *)in;
    Hc->QueueOk = 1;
    M.Hold = 1;
    M.QueueLimit = 2;
    CHECK(UsbDlXferSubmit(in, Make(0, in, RDCU_DIR_IN, 64)) == RDCU_OK, "first given");
    p->TtHold = USB_TT_HELD;
    CHECK(UsbDlXferSubmit(in, Make(1, in, RDCU_DIR_IN, 64)) == RDCU_OK &&
          UsbDlXferSubmit(in, Make(2, in, RDCU_DIR_IN, 64)) == RDCU_OK &&
          UsbDlXferSubmit(in, Make(3, in, RDCU_DIR_IN, 64)) == RDCU_OK, "three held");
    p->TtHold = 0;
    Tick();
    CHECK(M.FlightCount == 2 && M.Flight[1]->Req == &Own[1].X, "held request given beside first");
    CHECK(p->HeldHead && p->HeldHead->Req == &Own[2].X &&
          p->HeldTail->Req == &Own[3].X && p->Fed && Own[2].Calls == 0,
          "BUSY request stays at the head of the held list");
    M.Hold = 0;
    Tick();
    CHECK(M.FlightCount == 2 && M.Flight[0]->Req == &Own[2].X &&
          M.Flight[1]->Req == &Own[3].X, "held requests retried in order");
    Tick();
    CHECK(Own[2].Calls == 1 && Own[2].Status == RDCU_OK &&
          Own[3].Calls == 1 && Own[3].Status == RDCU_OK, "retried requests end once");

    CHECK(UsbDlXferSubmit(in, Make(4, in, RDCU_DIR_IN, 64)) == RDCU_OK &&
          UsbDlXferSubmit(in, Make(5, in, RDCU_DIR_IN, 64)) == RDCU_OK, "pool full");
    CHECK(UsbDlXferSubmit(in, Make(6, in, RDCU_DIR_IN, 64)) == RDCU_E_BUSY &&
          M.FlightCount == 2 && p->HeldHead == NULL && Own[6].Calls == 0, "fresh BUSY owes no end");
    Tick();
    CHECK(UsbDlXferSubmit(in, &Own[6].X) == RDCU_OK, "fresh retry accepted after retire");
    Tick();
    CHECK(Own[6].Calls == 1 && Own[6].Status == RDCU_OK, "fresh retry ends once");
    Finish();
    NoViolation();
}

static void TestQueueRehold(void)
{
    RDCU_PIPE *in;
    USB_PIPE *p;

    if (!Fresh("BUSY with one held request")) {
        return;
    }
    in = Open(EP_IN);
    p = (USB_PIPE *)(void *)in;
    Hc->QueueOk = 1;
    M.Hold = 1;
    M.QueueLimit = 1;
    CHECK(UsbDlXferSubmit(in, Make(0, in, RDCU_DIR_IN, 64)) == RDCU_OK, "pool full");
    p->TtHold = USB_TT_HELD;
    CHECK(UsbDlXferSubmit(in, Make(1, in, RDCU_DIR_IN, 64)) == RDCU_OK, "one held");
    p->TtHold = 0;
    Tick();
    CHECK(UsbDlXferSubmit(in, Make(2, in, RDCU_DIR_IN, 64)) == RDCU_OK, "another held");
    CHECK(p->HeldHead != NULL && p->HeldHead->Req == &Own[1].X &&
          p->HeldHead->QNext == p->HeldTail &&
          p->HeldTail != NULL && p->HeldTail->Req == &Own[2].X,
          "a later hold follows the sole BUSY request");
    CHECK(UsbDlXferCancelOne(in, &Own[1].X) == RDCU_TRUE &&
          p->Gate == 0 && Hc->AskHead == NULL,
          "cancel of a BUSY re-held request needs no hardware pass");
    Tick();
    CHECK(Own[1].Calls == 1 && Own[1].Status == RDCU_E_CANCELLED &&
          M.FlightCount == 1 && M.Flight[0]->Req == &Own[0].X &&
          Own[2].Calls == 0, "only the re-held request ends");
    Finish();
    NoViolation();
}

static void TestSubmitHwOff(void)
{
    USB_XFER x;

    if (!Fresh("submitting a transfer with a stale detach flag")) {
        return;
    }
    UsbMemSet(&x, 0, sizeof(x));
    x.Pipe = (USB_PIPE *)(void *)Open(EP_IN);
    x.HwOff = 1;
    CHECK(UsbSubmit(&x) == USB_OK && M.FlightCount == 1 &&
          M.Flight[0] == &x && !x.HwOff,
          "submit clears the previous hardware detach flag");
    Tick();
    CHECK(!x.Busy && x.Status == USB_OK, "the submitted transfer retires");
    Finish();
    NoViolation();
}

/* Design record 0122: a Restore that had no memory drops the device, which is
   enumerated again, in place of one presented with no pipe open. */
static void TestRestoreNoMemory(void)
{
    if (!Fresh("a restore with no memory")) {
        return;
    }
    Host.RestoreAnswer = RDCU_E_NOMEM;
    CHECK(UsbDlDevReset(RDev, RDCU_RESET_PORT) == RDCU_E_NOMEM, "its status answered");
    CHECK(Host.ResetEnds == 1 && Host.ResetEndStatus == RDCU_E_NOMEM, "End with it");
    CHECK(Host.Absents == 1 && Hc->RootDev[1] != Dev, "the device dropped, told absent");
    Host.RestoreAnswer = RDCU_OK;
    Finish();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "every block given back");
    NoViolation();
}

int main(void)
{
    TestRestoreNoMemory();
    TestAlternateConfig(0, USB_OK, 8192);
    TestAlternateConfig(1, USB_OK, 8192);
    TestAlternateConfig(2, USB_OK, 8192);
    TestAlternateConfig(0, USB_ERR_ABORTED, 8192);
    TestAlternateConfig(0, USB_ERR_NODEV, 8192);
    TestAlternateConfig(0, USB_OK, 2453);
    TestLargeNullControl();
    TestFullConfig(2453, 2453, 0, getenv("RDCU_BRIO_CONFIG_HEX"));
    TestFullConfig(8192, 8192, 0, NULL);
    TestFullConfig(65535, 65535, 0, NULL);
    TestFullConfig(8192, 2453, 0, NULL);
    TestFullConfig(8192, 8192, 1, NULL);
    TestFullConfig(8192, 8192, 2, NULL);
    TestFullConfig(9, 9, 0, NULL);

    setvbuf(stdout, NULL, _IONBF, 0);
    TestSubmit();
    TestSpareRenewFails();
    TestCancelWork();
    TestResubmit();
    TestCancelRequest();
    TestCancelWord();
    TestKeptCancel();
    TestKeptHalt();
    TestPresent();
    TestPipes();
    TestLeftOpen();
    TestCloseEntry();
    TestControl();
    TestSlotBusy();
    TestTtHold();
    TestHeldTurns();
    TestQueueFeed();
    TestQueueRehold();
    TestSubmitHwOff();
    TestQueueCancel();
    TestQueueCancelEnded();
    TestQueueCancelWithoutCore(1);
    TestQueueCancelWithoutCore(0);
    TestCancelEndsInCore(1);
    TestCancelEndsInCore(0);
    TestOtherEndsInCore(0);
    TestOtherEndsInCore(1);
    TestTurnRecovery();
    TestIso();
    TestIsoWire();
    TestCancelOne();
    TestCancelOneEdges();
    TestSelectAlt();
    TestDevReset();
    TestDevCycle();
    TestSelectConfig();
    TestHubChildReset();
    TestTtInfo();
    if (Fails == 0) {
        printf("test_ctdev: all %d checks passed\n", Checks);
        return 0;
    }
    printf("test_ctdev: %d of %d checks failed\n", Fails, Checks);
    return 1;
}
