/*
 * xhci_cfgctl.h - configuration inside the bus (xhci_cfgctl.c; record 0050,
 * section 5, pair 5): the functions the host and the rest of the core call,
 * the records both halves of a selection read, and, in a section of its
 * own, the calls the moved code makes to the host. A host function takes
 * the host's own controller structure, an incomplete type here, which the
 * core passes as its handle (XHCI_CORE.Host). Written new for the move, but
 * the lines the map places here from the bus driver's header and hcd_cfg.c.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#ifndef XHCI_CFGCTL_H
#define XHCI_CFGCTL_H

#include "xhci.h"
#include "xhci_core.h"
#include "xhci_pipe.h"
#include "xhci_own.h"
#include "rdcu_streams.h"

/* HcdCfgResumeReplay's `unique` asking for the pipes left paused. */
#define HCD_REPLAY_HOLD             2UL
VOID HcdCfgReleaseFunction(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                           ULONG interfaceMask);
/* A departing device's fallback cycle of its location, charged to the
 * location's budget (beside hcdCfgFault; a late thread transfer's too). The
 * caller has checked dev->Location and the PDO. Thread only. */
VOID HcdCfgCycle(PXHCI_CORE hc, PHCD_USB_DEVICE dev);
/* A device failed alone cycled once (AloneCycled), as HcdCfgCycle charges and
 * queues it. Thread only. */
VOID HcdCfgCycleAlone(PXHCI_CORE hc, PHCD_USB_DEVICE dev);
/* A device whose left or aborted command no caller has failed yet, failed by
 * the thread's pass as hcdCfgFault fails it. Returns 1 when a reset was
 * requested. Thread only, powered. */
ULONG HcdCfgFaultMarked(PXHCI_CORE hc, PHCD_USB_DEVICE dev);
/* A device whose SuperSpeed link failed, restored in place by RESET_PORT's
 * sequence with what its pipes held failed; 1 restored, 0 failed and its cycle
 * asked (HcdCfgCycle). Thread only, powered. */
ULONG HcdCfgLinkKeep(PXHCI_CORE hc, PHCD_USB_DEVICE dev);
/* A device kept across a resume's re-initialization, quieted with its slot
 * gone and replayed on its new one (hcd_cfg.c). Thread only. */
VOID HcdCfgResumeQuiet(PXHCI_CORE hc, PHCD_USB_DEVICE dev);
VOID HcdCfgResumeSettle(PXHCI_CORE hc, PHCD_USB_DEVICE dev);
ULONG HcdCfgResumeReplay(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                         ULONG unique);
VOID XhciCfgService(PXHCI_CORE hc);
/* The host's hold of a device around each release XhciCfgService runs
 * itself (hcdCfgReleases; record 0065, section 14), which may free the
 * device's pipes: from Enter to Leave the host's request path makes no
 * call of the core that names one of the device's pipes (a submit or a
 * cancel), holding or owing what comes meanwhile, and Enter returns once
 * the calls already running have returned. Services of the part's list
 * (a) (rdcuxhc.h): a host of the part defines them; xhci_adapt_off.c's do
 * nothing, a host without having no request path of its own. Each Enter is
 * followed by one Leave for the same device in the same pass. Thread only,
 * powered; no lock held; Enter may wait for the calls to return. */
struct _HCD_CONTROLLER;
VOID HcdCfgReleaseEnter(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev);
VOID HcdCfgReleaseLeave(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev);
VOID HcdCfgCancelService(PXHCI_CORE hc);
VOID HcdCfgRetryService(PXHCI_CORE hc);
ULONG HcdCfgQemuStreamResync(PXHCI_CORE hc, ULONG slotId, ULONG dci);
VOID HcdCfgDeviceGone(PXHCI_CORE hc, PHCD_USB_DEVICE dev);
/* Work, no lock held. Event ring discarded or controller stopped if stopped. */
VOID HcdCfgIsoReap(PXHCI_CORE hc, ULONG stopped);
PHCD_PIPE HcdCfgPipe(PHCD_USB_DEVICE dev, PVOID handle);
ULONG HcdCfgParentConfigure(PXHCI_CORE hc, PHCD_USB_DEVICE dev);
struct _HCD_PIPE *HcdCfgHubOpen(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                                const XHCI_PIPE_EP *ep, ULONG iface);
ULONG HcdCfgRewind(PXHCI_CORE hc, PHCD_USB_DEVICE dev, PHCD_PIPE pipe);



/* A pipe's record bytes with `n` transfer records, before the host's parts
 * (the host's HCD_PIPE_RECORD_BYTES). */
#define XhciPipeRecordBytes(n)                                               \
    (XHCI_FIELD_OFFSET(HCD_PIPE, Xfers) + (ULONG)((n) * sizeof(HCD_XFER)))
/* The host's page, the size the isochronous page's TRBs are bounded by
 * (the kit's PAGE_SIZE on x86 and amd64). */
#define XHCI_HOST_PAGE_BYTES 4096UL

/*
 * XHCI_CFG_SELECT (record 0050; question 346): a selection as the host decoded
 * it from its URB, and the core's answer. The host puts in the configuration
 * descriptor (NULL for the unconfigure), for a function's selection its
 * interface mask and first interface, the composite record's descriptor bytes
 * and length (NULL and 0 for none), held by the host's reference until the
 * call returns, and one entry per interface entry of the URB in its order, as
 * found and not judged, the decoding stopped after the first malformed one;
 * the pipe answers live in Pipes, PipeFirst naming each entry's first. The
 * core judges each entry where the bus driver's walk judged it and answers,
 * per entry, whether its interface outputs were answered, how many of its
 * pipes were, how many of its pipes' handles are cleared, and the endpoint
 * count a short entry needs; the host writes exactly that back into the URB,
 * on failure as on success, and the configuration handle as Handle says.
 * Thread only.
 */
typedef struct _XHCI_CFG_PIPE {
    ULONG MaxPacketSize;
    ULONG Address;
    ULONG Interval;
    ULONG Type;                 /* XHCI_PIPE_XFER_*                       */
    PHCD_PIPE Handle;           /* the pipe the client's handle names     */
} XHCI_CFG_PIPE, *PXHCI_CFG_PIPE;

typedef struct _XHCI_CFG_ENTRY {
    /* in: as the URB gives it */
    ULONG Length;               /* the entry's own Length                 */
    ULONG Number;               /* InterfaceNumber, read when in bounds   */
    ULONG Alternate;            /* AlternateSetting, the same             */
    ULONG Capacity;             /* pipe entries its Length holds          */
    ULONG Malformed;            /* Length short of the fixed part, or the
                                 * entry past the list's end              */
    ULONG Offset;               /* the host's, from the first entry       */
    ULONG PipeFirst;            /* its first answer in Pipes              */
    /* out */
    ULONG Answered;             /* the interface's outputs below          */
    ULONG Class;
    ULONG SubClass;
    ULONG Protocol;
    ULONG NumberOfPipes;
    ULONG PipesAnswered;        /* its first n pipes answered             */
    ULONG Cleared;              /* its first n pipes' handles cleared     */
    ULONG Needed;               /* not 0: too short, the endpoints needed */
} XHCI_CFG_ENTRY, *PXHCI_CFG_ENTRY;

/* XHCI_CFG_SELECT.Handle: the URB's configuration handle left, written
 * NULL, or written as the selection's handle. */
#define XHCI_CFG_HANDLE_NONE    0UL
#define XHCI_CFG_HANDLE_NULL    1UL
#define XHCI_CFG_HANDLE_SET     2UL

typedef struct _XHCI_CFG_SELECT {
    /* in */
    const UCHAR *Config;        /* the configuration descriptor, or NULL  */
    const UCHAR *RecBytes;      /* the composite record's, or NULL        */
    ULONG RecLength;
    ULONG Function;             /* a function PDO's selection             */
    ULONG InterfaceMask;        /* its interfaces                         */
    ULONG FirstInterface;
    ULONG FirstShort;           /* the first entry short of its fixed part */
    ULONG Count;
    PXHCI_CFG_ENTRY Entries;
    PXHCI_CFG_PIPE Pipes;
    /* out */
    ULONG Stopped;              /* the entry the walk stopped at, or Count */
    ULONG Validated;            /* every entry passed the checks          */
    ULONG Handle;               /* XHCI_CFG_HANDLE_*                      */
    ULONG Outcome;              /* XHCI_CFG_OUT_*: hcdCfgSelectOnce's and
                                 * hcdCfgSelectInterface's alone          */
} XHCI_CFG_SELECT, *PXHCI_CFG_SELECT;

/* XHCI_CFG_SELECT.Outcome (design record 0071, section 3.0): what a
 * selection left, beside its USBD answer. Refused before anything was
 * changed; the old selection dismantled and nothing selected; records
 * left paused or of unknown ownership; the old records put back and
 * resumed; done. */
#define XHCI_CFG_OUT_REFUSED    1UL
#define XHCI_CFG_OUT_CLEARED    2UL
#define XHCI_CFG_OUT_UNSETTLED  3UL
#define XHCI_CFG_OUT_ROLLEDBACK 4UL
#define XHCI_CFG_OUT_DONE       5UL

/* The core's functions the host's half of rdc-usb-windows's rdcu_hcd_cfg.c
 * calls (the selections' and the slow queue's plumbing, the held and the
 * contended requests), their static dropped (the interim entries; record
 * 0050). */
PHCD_PIPE HcdCfgPipe(PHCD_USB_DEVICE dev, PVOID handle);
LONG hcdCfgAbort(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                 PHCD_PIPE pipe, LONG usbd);
PHCD_PIPE hcdCfgEndpointOf(PHCD_PIPE pipe);
PHCD_PIPE hcdCfgEndpointPipe(PHCD_USB_DEVICE dev, PVOID handle);
PVOID hcdCfgHeldEndpoint(PHCD_USB_DEVICE dev, PVOID handle);
VOID hcdCfgReleaseAgain(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                        ULONG owed);
ULONG hcdCfgReleaseOne(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                       ULONG mask);
VOID hcdCfgReleaseSettled(PHCD_USB_DEVICE dev, ULONG mask);
LONG hcdCfgReset(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                 PHCD_PIPE pipe, ULONG parts);
LONG hcdCfgResetPort(PXHCI_CORE hc, PHCD_USB_DEVICE dev);
LONG hcdCfgSelectAnswer(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                        LONG usbd);
LONG hcdCfgSelectFunction(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                          PXHCI_CFG_SELECT sel, PULONG held);
LONG hcdCfgSelectInterface(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                           PXHCI_CFG_SELECT sel);
LONG hcdCfgSelectOnce(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                      PXHCI_CFG_SELECT sel);
ULONG hcdCfgStreamsClose(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                         PHCD_PIPE pipe);
/* The streams an open of `pipe` may be asked for, 0 where none. */
ULONG hcdCfgStreamsCount(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                         PHCD_PIPE pipe, ULONG speedClass);
ULONG hcdCfgStreamsOpen(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                        PHCD_PIPE pipe, ULONG speedClass,
                        PRDCU_STREAMS_REQUEST rq, ULONG exact);

/* The calls the moved code makes to the host. */

struct _HCD_CONTROLLER;
struct _HCD_XFER_HOST;

/* A pipe's host parts: the bytes after its records, an isochronous pipe's
 * packet lists included, and their setting up after the pipe is zeroed
 * (record 0050, section 3, host part). Thread only. */
ULONG HcdPipeHostBytes(ULONG records, ULONG iso);
VOID HcdPipeHostInit(PHCD_PIPE pipe, PHCD_USB_DEVICE dev, ULONG records,
                     ULONG iso);
/* The DMA block kept for a later stream (choice 6 moves it). */
VOID HcdDmaStreamKeep(struct _HCD_CONTROLLER *hc, ULONG bytes);

#endif /* XHCI_CFGCTL_H */
