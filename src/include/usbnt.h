/*
 * usbnt.h - USB core definitions shared by host controller, core and
 * class driver code.
 *
 * Changed on arrival in rdc-usb-core: WINUSB 1.4 (its NT line, as it stood at 1.3), src/usbnt.h in the NT-line 1.3 snapshot, without the declarations of
 * the parts that did not come and without the version header (design
 * record 0008, section 3).
 *
 * On the host contract alone since the interim seam's end (design record
 * 0056, step 11): the seam's lifecycle entries, its table of controllers
 * and devices and its upper half's entries that nothing defines any more
 * went with it, and the members and statements once marked "the contract
 * build alone" are the only form. A statement below that still names one
 * of the seam's entries (UsbPollAll, UsbShutdown, UsbXferRetained,
 * UsbTransfer, OsLock and the like) gives the behaviour as the seam's
 * build had it; the contract's entry of each is in record 0056, section
 * 13.2.
 */

#ifndef USBNT_H
#define USBNT_H

#include "usbhsvc.h"
/* the frame axis kept in USB_HC (design record 0063, step 2) */
#include "rdcuiso.h"


/* ------------------------------------------------------------------ */
/* Utilities (usbutil.c)                                                */
/* ------------------------------------------------------------------ */

void    UsbMemCpy(void *Dst, const void *Src, ULONG Len);
void    UsbMemSet(void *Dst, int Val, ULONG Len);
int     UsbMemCmp(const void *A, const void *B, ULONG Len);
int     UsbVFormat(char *Buf, int Size, const char *Fmt, va_list Ap);
int     UsbFormat(char *Buf, int Size, const char *Fmt, ...);
void    UsbLog(ULONG Level, const char *Fmt, ...);
void    UsbHexDump(ULONG Level, const char *Title, const void *Data, ULONG Len);

#define LOG_ERR     1
#define LOG_INFO    2
#define LOG_DBG     3
#define LOG_TRACE   4

#define GET16(p)    ((USHORT)(((const UCHAR *)(p))[0] | (((const UCHAR *)(p))[1] << 8)))
#define GET32(p)    ((ULONG)GET16(p) | ((ULONG)GET16((const UCHAR *)(p) + 2) << 16))
#define GETBE16(p)  ((USHORT)((((const UCHAR *)(p))[0] << 8) | ((const UCHAR *)(p))[1]))
#define GETBE32(p)  (((ULONG)GETBE16(p) << 16) | GETBE16((const UCHAR *)(p) + 2))
void    PUT16(void *P, USHORT V);
void    PUT32(void *P, ULONG V);
void    PUTBE16(void *P, USHORT V);
void    PUTBE32(void *P, ULONG V);

/* The frame counter's watch (design record 0074, section 3): a core's
   poll gives it, each pass, whether its controller's frame counter
   should be counting (running, not suspended, not halted), the counter's
   reading and OsTimeMs. TRUE once the counter has read the same over
   USB_FRAME_STALL_MS seen by the passes. Each pass adds the time since
   the one before, at most HS_SEEN_STEP_MS (design record 0125), so that
   five more passes after the first are the least, however long the
   machine stood still between two. A gap over USB_FRAME_GAP_MS adds
   nothing and keeps what was seen; a pass on which the counter should not
   count or a new reading starts the watch afresh. Zeroed with USB_HC and at each start (not synced).
   Any context; the caller serializes (the poll, the lock held). */
typedef struct _USB_FRAME_WATCH {
    ULONG   Frame;      /* the reading the watch holds */
    ULONG   Seen;       /* ms the passes saw it stand */
    ULONG   Proved;     /* passes that then saw it stand over their own stalls */
    ULONG   Last;       /* OsTimeMs of the latest pass */
    UCHAR   Synced;     /* Frame, Since and Last hold a reading */
} USB_FRAME_WATCH;
#define USB_FRAME_STALL_MS  250UL
#define USB_FRAME_GAP_MS    500UL
/* After UsbFrameWatch's TRUE the core reads the counter over 20 stalls of
   100 us, in which a frame passes whatever the clock did before, and
   says whether it moved. TRUE on the third such pass in a row on which it
   did not. Context as UsbFrameWatch's. */
#define USB_FRAME_PROOFS    3UL
#define USB_FRAME_STALLS    20
BOOLEAN UsbFrameProved(USB_FRAME_WATCH *W, BOOLEAN Moved);
BOOLEAN UsbFrameWatch(USB_FRAME_WATCH *W, BOOLEAN Counts, ULONG Frame, ULONG Now);

/* ------------------------------------------------------------------ */
/* USB protocol constants                                               */
/* ------------------------------------------------------------------ */

#define USB_SPEED_FULL      0
#define USB_SPEED_LOW       1
#define USB_SPEED_HIGH      2
#define USB_SPEED_SUPER     3

#define USB_EP_CONTROL      0
#define USB_EP_ISOCH        1
#define USB_EP_BULK         2
#define USB_EP_INTERRUPT    3

#define USB_DT_DEVICE       1
#define USB_DT_CONFIG       2
#define USB_DT_STRING       3
#define USB_DT_INTERFACE    4
#define USB_DT_ENDPOINT     5
#define USB_DT_HID          0x21
#define USB_DT_REPORT       0x22
#define USB_DT_HUB          0x29
#define USB_DT_SS_HUB       0x2A
#define USB_DT_SS_EP_COMP   0x30

#define USB_REQ_GET_STATUS          0
#define USB_REQ_CLEAR_FEATURE       1
#define USB_REQ_SET_FEATURE         3
#define USB_REQ_SET_ADDRESS         5
#define USB_REQ_GET_DESCRIPTOR      6
#define USB_REQ_GET_CONFIGURATION   8
#define USB_REQ_SET_CONFIGURATION   9
#define USB_REQ_SET_INTERFACE       11

#define USB_RT_IN           0x80
#define USB_RT_OUT          0x00
#define USB_RT_STD          0x00
#define USB_RT_CLASS        0x20
#define USB_RT_VENDOR       0x40
#define USB_RT_DEVICE       0x00
#define USB_RT_INTERFACE    0x01
#define USB_RT_ENDPOINT     0x02
#define USB_RT_OTHER        0x03

#define USB_FEATURE_ENDPOINT_HALT   0

#define USB_CLASS_AUDIO     0x01
#define USB_CLASS_HID       0x03
#define USB_CLASS_MSC       0x08
#define USB_CLASS_HUB       0x09

/* Transfer status */
#define USB_OK              0
#define USB_ERR_STALL       (-1)
#define USB_ERR_IO          (-2)
#define USB_ERR_TIMEOUT     (-3)
#define USB_ERR_ABORTED     (-4)
#define USB_ERR_NODEV       (-5)
#define USB_ERR_NOMEM       (-6)
#define USB_ERR_PARAM       (-7)
#define USB_ERR_BABBLE      (-8)
#define USB_ERR_BUSY        (-9)
/* the controller's halt was not proven at its stop: it may still read and
   write the memory it was given, which the host must keep (UsbShutdown;
   record 0015) */
#define USB_ERR_DMAKEPT     (-10)
/* a periodic endpoint refused at its pipe's open: its bus time fits in no
   placement within the frame's, the microframe's or the transaction
   translator's periodic budget (record 0022) */
#define USB_ERR_NOBW        (-11)
/* the controller lost its state in a sleep: answered by a core's Resume to
   the shared layer, and by UsbResumeController to its host once the
   controller is stopped, not released; the host then disconnects and
   drains its interrupt, releases and starts it (design record 0042,
   section 3.3) */
#define USB_ERR_LOST        (-12)
/* a frame outside what an isochronous pipe takes (design record 0063,
   sections 4.3 and 4.4): a submit refused for its start frame, nothing
   queued; or a packet not sent because its frame had passed when it was
   submitted. The contract's RDCU_E_FRAME */
#define USB_ERR_FRAME       (-13)
#define USB_ERR_IRQ_ENABLE  (-14)  /* Command Interrupt Disable could not be cleared */

/* ------------------------------------------------------------------ */
/* Core objects                                                         */
/* ------------------------------------------------------------------ */

#define USB_MAX_HC          16
#define USB_MAX_DEVICES     64
#define USB_MAX_PORTS       32
#define USB_MAX_DEPTH       5

#define USB_PAGE_SIZE       4096
#define USB_DEV_DATA_OFF    64          /* control data offset in device page */
#define USB_DEV_DATA_MAX    2048        /* control data area size */
#define USB_DEV_SCRATCH_OFF 2112        /* free area for class drivers */
#define USB_DEV_SCRATCH_MAX (USB_PAGE_SIZE - USB_DEV_SCRATCH_OFF)

typedef struct _USB_HC   USB_HC;
typedef struct _USB_DEV  USB_DEV;
typedef struct _USB_PIPE USB_PIPE;
typedef struct _USB_XFER USB_XFER;

typedef void (*USB_XFER_DONE)(USB_XFER *Xfer);

/*
 * Isochronous packet. Packet i of a transfer goes in the i-th service
 * interval (frame or microframe slot) after the transfer's start; the
 * host controller fills in Actual and Status on completion.
 */
typedef struct _USB_ISO_PACKET {
    ULONG           Offset;         /* byte offset in the transfer buffer */
    USHORT          Length;         /* OUT: bytes to send, IN: room */
    USHORT          Actual;         /* bytes transferred */
    LONG            Status;         /* USB_OK or USB_ERR_* (missed slot: USB_ERR_IO) */
} USB_ISO_PACKET;

struct _USB_XFER {
    USB_PIPE       *Pipe;
    UCHAR          *Buf;            /* virtual address of data */
    /* the buffer, in one of two forms. Only a transfer on client pages
       (Pfn) is ever retained by a core; one on a contiguous buffer (Phys)
       is ended as aborted or failed even where a controller whose unlink
       or halt was not proven may still reach that buffer (UsbXferRetained;
       design record 0045, section 5) */
    ULONG           Phys;           /* physical address, contiguous */
    ULONG          *Pfn;            /* or page frame list (Hc->SgMax != 0) */
    ULONG           PageOff;        /* offset of the data in the first page */
    ULONG           Length;
    ULONG           SetupPhys;      /* control transfers only */
    const UCHAR    *Setup;          /* control: the setup packet (virtual), NULL = the device page */
    UCHAR           DirIn;          /* direction of data stage */
    /* the seam's mark that the transfer's end is not yet taken: set to 1
       by UsbSubmit under the lock (and back to 0 in the same hold when the
       submit is refused), set to 0 by UsbXferDone under the lock when it
       takes the end, before the callback, which runs later outside the
       lock (UsbPollAll). Read under the lock. 0 means ended, not called
       back: the callback may still be waiting or running. A transfer a core
       retains keeps 1 (UsbXferRetained; design record 0036) */
    UCHAR           Busy;
    /* 1: one zero-length packet after the data, in the same submission,
       where UsbXferZlp answers TRUE; no effect elsewhere. Set by the
       submitter before UsbSubmit, on the last segment of a split transfer
       only; read by the core, never written (design record 0045, section
       2.1) */
    UCHAR           ZeroPacket;
    UCHAR           Pad[1];
    LONG            Status;
    ULONG           Actual;
    USB_XFER_DONE   Complete;
    void           *Context;
    ULONG           Hc[8];          /* host controller private */
    USB_XFER       *DoneNext;
    USB_XFER       *QNext;          /* next transfer queued on the pipe */
    USB_ISO_PACKET *Iso;            /* isochronous: packet list (Buf/Phys contiguous) */
    ULONG           IsoCount;
    ULONG           IsoFrame;       /* frame (ms) the first packet was scheduled for */
    /* the controller whose done list the transfer's end goes to, while
       Busy: set by UsbSubmit, cleared when the end is taken, both under the
       lock; NULL otherwise. Not Pipe->Dev->Hc: a retained transfer outlives
       its device's slot. Appended (design record 0056, section 5.1) */
    USB_HC         *Owner;
    /* the contract build alone (design record 0056, sections 5.2 and 6.5,
       step 7), under the lock. Req: the owner's transfer of RdcuXferSubmit
       this request carries, NULL for the core's own. OutNext: the next on
       its pipe's outstanding list (USB_PIPE.OutHead), or on its free list.
       Seq: the number its pipe gave it at its acceptance. Marked: a cancel
       marked it. Gated: held, accepted but not given to the core (a
       cancel's gate, a Clear TT Buffer's hold, the default pipe's turn),
       on its pipe's held list (USB_PIPE.HeldHead) by QNext, never on the
       queue the core reads; set by UsbSubmit, cleared when it is given or
       ended. IsoMem, IsoCap: the request's own packet list and its room,
       kept with the request */
    RDCU_XFER      *Req;
    USB_XFER       *OutNext;
    ULONG           Seq;
    UCHAR           Marked;
    UCHAR           Gated;
    UCHAR           Pad6[2];
    USB_ISO_PACKET *IsoMem;
    ULONG           IsoCap;
    /* an isochronous transfer's start (design record 0063, section 4.4,
       step 2): IsoPolicy, USB_ISO_ASAP or USB_ISO_AT_FRAME; IsoStart, the
       frame on the controller's frame axis (USB_HC.IsoAxis) packet 0 is
       asked for under USB_ISO_AT_FRAME. Set by the submitter before
       UsbSubmit (a submitter that does not zero its USB_XFER sets both),
       read by a core whose table has FrameRead, never written by a core;
       a core without FrameRead reads neither, and the device layer gives
       it no USB_ISO_AT_FRAME. IsoFrame, above, is the core's answer:
       written by a core with FrameRead when it places the transfer, packet
       0's frame on the axis as scheduled; the device layer sets it to the
       start asked before the submit, so that a transfer ended before a core
       placed it gives that back. Appended, so that no member moves */
    ULONG           IsoPolicy;
    ULONG           IsoStart;
    UCHAR           HwOff;          /* CancelMarked detached this transfer, under HsLock */
};

/* USB_XFER.IsoPolicy (design record 0063, section 4.4): the values of the
   contract's RDCU_ISO_ASAP and RDCU_ISO_AT_FRAME and of src/include/rdcuiso.h's
   RDCU_ISOP_ASAP and RDCU_ISOP_AT_FRAME */
#define USB_ISO_ASAP        0UL
#define USB_ISO_AT_FRAME    1UL

struct _USB_PIPE {
    /* the contract build alone: the pipe's head, its controller's
       RDCU_CTL, set where the pipe is opened (record 0057, question 555;
       design record 0056, step 5b) */
    RDCU_OBJ_HEAD   Head;
    USB_DEV        *Dev;
    UCHAR           Endpoint;       /* 0..15 */
    UCHAR           DirIn;
    UCHAR           Type;           /* USB_EP_* */
    UCHAR           Interval;       /* raw bInterval */
    UCHAR           Toggle;
    UCHAR           MaxBurst;
    UCHAR           Opened;
    UCHAR           Halted;
    USHORT          MaxPacket;
    UCHAR           TtHold;         /* USB_TT_*: a Clear TT Buffer pending (record 0023) */
    UCHAR           Pad;
    USB_XFER       *Cur;            /* oldest queued transfer */
    USB_XFER       *Tail;
    void           *HcPriv;
    USHORT          Stream;         /* stream id, 0 = none */
    USHORT          NumStreams;     /* streams opened on this endpoint */
    USB_PIPE       *Parent;         /* stream pipes: the endpoint pipe */
    UCHAR           Mult;           /* high speed periodic: transactions per microframe */
    UCHAR           IsoLate;        /* isochronous: the schedule ran dry at least once */
    UCHAR           IsoUsage;       /* bmAttributes usage bits */
    UCHAR           IsoFlags;       /* RDCU_ISOF_* for the shared pipe path */
    ULONG           IsoNext;        /* isochronous: next free slot, host controller units */
    ULONG           IsoSlots;       /* isochronous: slots per packet in microframes */
    /* the contract build alone: the next pipe UsbOpenPipe opened on the
       device (USB_DEV.Pipes), linked at the open and unlinked at the
       close, in work context, which the host serializes; the default pipe
       is on no list (design record 0056, section 5.5, step 5b) */
    USB_PIPE       *DevNext;
    /* step 7 (design record 0056, sections 5.2 and 6.5), under the lock.
       OutHead, OutTail: the requests of RdcuXferSubmit accepted and neither
       called back nor held kept, in the order of their numbers. HeldHead,
       HeldTail: the requests accepted and held (USB_XFER.Gated), linked by
       QNext, in the order accepted, apart from Cur, which the core reads,
       so that no core meets one before it is given. Free: requests
       to reuse, one spare beyond those accepted. Cancels: the work form's
       records waiting. AskNext: on USB_HC.AskHead while a request form's
       hardware part is owed (Asked of them). FeedNext: on USB_HC.FeedHead
       while a request of the pipe is held (Fed). SpentNext: on
       USB_HC.Spent once closed by the core. Seq: the last number given.
       Gate: the cancels whose hardware part has not ended; the gate is
       closed while it is not 0. Client: opened by RdcuPipeOpen, its
       storage the device layer's. Kept: a request of it was held kept.
       Late: a close the cancel word ended, its storage kept to the
       release. Closing: set as a close or the detach begins, and through
       a reset, during which a submit is refused. Entering: the submits between that refusal's
       test and their last touch of the pipe. Closer: the record of the
       close waiting for Entering to come to 0. Step 7's rest (design
       record 0056, questions 1234 to 1241): Reserve, a periodic endpoint
       of an alternate RdcuDevSelectAlt selected, opened by the device
       layer to hold its bandwidth until RdcuPipeOpen takes it (then
       Client); Iface, the interface number of the pipe's endpoint, written
       at the open in work context. Record 0071, section 10: Reserve also
       every endpoint of an RdcuDevSelectConfig pair, bulk among them; Alt,
       the alternate of the interface descriptor the pipe's endpoint
       descriptor follows, written with Iface */
    USB_XFER       *OutHead;
    USB_XFER       *OutTail;
    USB_XFER       *HeldHead;
    USB_XFER       *HeldTail;
    USB_XFER       *Free;
    struct _USB_CANCEL *Cancels;
    struct _USB_CANCEL *Closer;
    USB_PIPE       *AskNext;
    USB_PIPE       *FeedNext;
    USB_PIPE       *SpentNext;
    ULONG           Seq;
    ULONG           Gate;
    ULONG           Asked;
    ULONG           Entering;
    UCHAR           Fed;
    UCHAR           Client;
    UCHAR           Kept;
    UCHAR           Late;
    UCHAR           Closing;
    UCHAR           Reserve;
    UCHAR           Iface;
    UCHAR           Alt;
    ULONG           IsoMaxPackets;  /* granted pipe count, 0 uses USB_HC.IsoMaxPackets */
};

/* Whether transfer X takes one zero-length packet after its data (design
   record 0045, section 2.1): ZeroPacket set, a bulk or interrupt pipe of
   direction OUT, a Length not 0 and a whole number of the pipe's
   MaxPacket. FALSE on an IN, control or isochronous pipe, for a length of
   0 (which already sends one packet of no data) or one whose last packet
   is short, and for a MaxPacket of 0. Each core asks it, in its Submit
   and where it queues a later part, and none computes the rule itself; a
   zero-length packet that fails fails the transfer with Actual its
   Length. Any context; reads only X and its pipe; no lock beyond what the
   caller holds. */
#define UsbXferZlp(X) \
    ((BOOLEAN)((X)->ZeroPacket != 0 && \
               ((X)->Pipe->Type == USB_EP_BULK || (X)->Pipe->Type == USB_EP_INTERRUPT) && \
               !(X)->Pipe->DirIn && (X)->Length != 0 && (X)->Pipe->MaxPacket != 0 && \
               (X)->Length % (X)->Pipe->MaxPacket == 0))

struct _USB_DEV {
    /* the contract build alone: the device's head, its controller's
       RDCU_CTL, set when its slot is taken (record 0057, question 555;
       design record 0056, step 5b) */
    RDCU_OBJ_HEAD   Head;
    UCHAR           InUse;
    UCHAR           Gone;
    UCHAR           Index;
    UCHAR           Speed;
    UCHAR           Address;
    UCHAR           Port;           /* port on parent hub or root hub, 1 based */
    UCHAR           RootPort;       /* root port the tree hangs off, 1 based */
    UCHAR           Depth;          /* 0 = on root port */
    UCHAR           TtPort;         /* port on TtHub */
    UCHAR           IsHub;
    UCHAR           HubPorts;
    UCHAR           HubTtt;         /* think time, 0..3 */
    UCHAR           HubMtt;         /* 1 when the hub's multiple-TT setting is selected (record 0046) */
    UCHAR           ConfigValue;
    UCHAR           Function;       /* USB_FUNC_* bits of the bound class drivers */
    UCHAR           LinkGbps;       /* SuperSpeed link rate, Gbit/s */
    ULONG           Route;          /* xHCI route string */
    USB_HC         *Hc;
    USB_DEV        *Parent;
    USB_DEV        *TtHub;          /* nearest high speed hub for LS/FS devices */
    USB_PIPE        Ep0;
    USB_XFER        CtlXfer;
    OS_EVENT        CtlEvent;
    UCHAR          *Page;           /* one DMA page per device */
    ULONG           PagePhys;
    UCHAR           DevDesc[18];
    USHORT          ConfigLen;
    /* A large synchronous control read's DMA kept until controller
       release if its slot cannot prove retirement (record 0089). */
    UCHAR           *CtlBounce;
    ULONG           CtlBounceLen;
    UCHAR          *Config;
    void           *HcPriv;
    void           *Hub;
    void           *Msc;
    void           *Hid[4];
    void           *Audio;
    char            Mfg[32];        /* string descriptors, ASCII */
    char            Product[48];
    char            Serial[32];
    ULONG           NativeIf;       /* interfaces WINUSB 1.4's own class drivers serve (bit = number) */
    UCHAR           Ready;          /* enumerated and bound */
    UCHAR           Sleeping;      /* controller sleep retains this device and its owners */
    /* Sleeping: 1 for each device of a controller suspended with its
       devices kept, written under the lock by UsbSuspendController and
       UsbResumeController only. A class driver's service starts no
       transfer it waits for on a device so marked: a control, bulk or
       interrupt transfer submitted to it is queued and runs at the resume,
       an isochronous one is refused (design record 0042, section 4) */
    UCHAR           SleepConfig;
    UCHAR           ConfigIndex;    /* descriptor index of Config (ChooseConfig) */
    ULONG           Gen;            /* differs for every attach of a device in this slot */
    /* the contract build alone (design record 0056, sections 5.3 and 5.5,
       step 5b). Pipes: the pipes UsbOpenPipe opened on the device, the
       default pipe aside, for retirement. SyncEnd: the synchronous control
       transfer's end word, set under the lock by its callback, in the
       device and not on a stack, so that a callback made after its waiter
       left touches only the device. SyncLeft: a waiter left before that
       callback, its wait ended by the cancel word: the transfer stays
       accepted, and no control transfer of the device is sent again;
       written and read in work context */
    USB_PIPE       *Pipes;
    UCHAR           SyncEnd;
    UCHAR           SyncLeft;
    UCHAR           Pad5[2];
    /* step 7 (design record 0056, section 6.3). Presented:
       RdcuSvcDevPresent answered RDCU_OK, so RdcuSvcDevAbsent is owed.
       Absent: the absence notice begun, RdcuDevInfo answering RDCU_E_GONE;
       written under the lock, read in any context. Ticket: the notice's
       ticket, the slot not taken again until RdcuSvcDevAbsentDone answers
       done. SerialDesc, SerialLen: the serial number's string descriptor
       as read at enumeration. SyncTurn: the core's synchronous control
       transfer has the default pipe's turn, from its submit until
       UsbControl returns, under the lock */
    UCHAR           Presented;
    UCHAR           Absent;
    UCHAR           SerialLen;
    UCHAR           SyncTurn;
    RDCU_U32        Ticket;
    UCHAR           SerialDesc[128];
    /* step 7's rest (design record 0056, questions 1234 to 1241).
       ResetStep: RdcuDevReset's gate, USB_DL_RESET_* (0: open), written
       under the lock, read in any context. Resetting: a reset admitted and
       not yet ended, its End and a drop after it included, written under
       the lock. KeptAny, KeptIfs: a client's request of the device held
       kept, and the interfaces (numbered below USB_DL_ALT_MAX) of the
       pipes it was on, set under the lock by UsbXferHold and kept for the
       slot's use, since a transfer told kept is final. AltSel: the
       alternate each interface numbered below USB_DL_ALT_MAX has selected
       (0 at the slot's taking and at each reset), written in work
       context. Unsettled (record 0071, section 10): an RdcuDevSelectConfig
       of the device failed after it changed something, so that no
       RdcuPipeOpen or RdcuDevSelectAlt of it succeeds until a selection or
       a port reset does; 0 at the slot's taking, written and read in work
       context, taken from the padding so that no other field moves */
    UCHAR           ResetStep;
    UCHAR           Resetting;
    UCHAR           KeptAny;
    UCHAR           Unsettled;
    ULONG           KeptIfs;
    UCHAR           AltSel[32];
};

#define USB_FUNC_HUB        0x01
#define USB_FUNC_KEYBOARD   0x02
#define USB_FUNC_MOUSE      0x04
#define USB_FUNC_TABLET     0x08
#define USB_FUNC_STORAGE    0x10
#define USB_FUNC_AUDIO      0x20
#define USB_FUNC_MIDI       0x40
#define USB_FUNC_VIDEO      0x80

/* USB_PIPE.TtHold, set and cleared under the lock by the shared layer only
   (record 0023): while a Clear TT Buffer for the endpoint is pending, a
   transfer submitted to the pipe is queued but not given to the core */
#define USB_TT_HELD         0x01    /* the request not yet answered */
#define USB_TT_DEFERRED     0x02    /* the pipe's queue was submitted while held */

/* Normalized root port status */
#define PS_CONNECT          0x0001
#define PS_ENABLE           0x0002
#define PS_CHANGE           0x0004
#define PS_OTHER_OWNER      0x0008
#define PS_OVERCURRENT      0x0010
#define PS_POWER            0x0020
#define PS_SS_PORT          0x0040
#define PS_SPEED_SHIFT      8
#define PS_SPEED(s)         (((s) >> PS_SPEED_SHIFT) & 0xF)

/* PortReset result besides USB_OK / errors */
#define USB_PORT_HANDOFF    1

typedef struct _HCD_OPS {
    const char *Name;
    int     (*Start)(USB_HC *Hc);
    void    (*Stop)(USB_HC *Hc);
    ULONG   (*PortStatus)(USB_HC *Hc, int Port);
    void    (*PortClearChange)(USB_HC *Hc, int Port);
    int     (*PortReset)(USB_HC *Hc, int Port, UCHAR *Speed);
    void    (*PortDisable)(USB_HC *Hc, int Port);
    int     (*DevInit)(USB_DEV *Dev);
    int     (*DevSetAddress)(USB_DEV *Dev);
    int     (*DevUpdate)(USB_DEV *Dev);
    void    (*DevFree)(USB_DEV *Dev);
    int     (*PipeOpen)(USB_PIPE *Pipe);
    void    (*PipeClose)(USB_PIPE *Pipe);
    int     (*Submit)(USB_XFER *Xfer);
    void    (*Cancel)(USB_PIPE *Pipe);
    int     (*PipeReset)(USB_PIPE *Pipe);
    void    (*Poll)(USB_HC *Hc);
    BOOLEAN (*Interrupt)(USB_HC *Hc);
    int     (*StreamsOpen)(USB_PIPE *Pipe, USB_PIPE *Child, int Count);
    int     (*Release)(USB_HC *Hc); /* work, no lock held, after detach; keeps DMA on refusal */
    /* halts the controller now, from any thread, with no lock taken (record
       0018, section 7); appended, so a table without it reads NULL */
    int     (*Halt)(USB_HC *Hc);
    /* TRUE when the core holds X off its pipe, its callback deferred to a
       halt that may never come (UsbXferRetained; design record 0036); lock
       held, never waits; appended, so a table without it reads NULL, which
       answers FALSE */
    BOOLEAN (*Retained)(USB_HC *Hc, USB_XFER *X);
    /* the controller suspended with its devices kept, and resumed (design
       record 0042, section 5); work context, no lock held, called by
       UsbSuspendController and UsbResumeController only; may wait.
       Appended, so a table without them reads NULL, answered by the stop
       at the suspend and USB_ERR_LOST at the resume (section 3.4) */
    int     (*Suspend)(USB_HC *Hc);
    int     (*Resume)(USB_HC *Hc);
    /* the controller given back to its firmware (design record 0043,
       section 5): called by UsbBiosReturn only, the controller stopped and
       released and the refusals of section 6 made, and, when it is owed,
       the preflight of its PCI device (section 7); with Hc->Bios.Owed clear
       it writes nothing and answers why. It writes Hc->Bios.Outcome, and
       Owed, Offered and Returned as section 4.1 states, and answers by the
       outcome. Work context, no lock held; it stalls, bounded, and never
       sleeps. Appended, so a table without it reads NULL, which
       UsbBiosReturn answers USB_ERR_NODEV with USB_BIOS_NOT_ACQUIRED */
    int     (*BiosReturn)(USB_HC *Hc);
    /* the controller's interrupt mode switched, and what it has pending
       read (design record 0052, section 4.1; record 0049, section 5.2):
       one step of USB_IRQ_*, each in the context its code states. Called
       only by the delivery switch, the watchdog and the common stop.
       NULL means the core has no shared interrupt source to quiesce. */
    int     (*IrqStep)(USB_HC *Hc, int Step);
    /* the contract build alone: retirement's part of the core (design
       record 0056, section 5.5, step 5b), called by the stop after the
       halt or the fence and before any transfer is ended or any device
       detached. Proven: the core takes its schedule's queues back with no
       wait and no register access, the shared layer then ending every
       transfer still on a pipe. Not proven: the core moves each pipe's
       state and each device's to its kept list and clears their HcPriv,
       asking nothing of the controller. Work context, no lock held; never
       waits. NULL: nothing of the core's to take back */
    void    (*Retire)(USB_HC *Hc, BOOLEAN Proven);
    /* the controller's frame counter read for its frame axis (design record
       0063, sections 4.1 and 7, step 2), in both builds: after Retire in
       the contract build's table, after IrqStep in the seam's. Called by
       UsbIsoFrameNow alone, the lock held, and only while the controller
       runs (Running, and not Sleeping, Failed, Removed or Retired); never
       waits, reads registers and nothing else. TRUE with *Raw the
       counter's frame bits (bits above them may be set; they are masked),
       *Mask their mask (0x7FF for an 11-bit frame number, UHCI's FRNUM and
       EHCI's FRINDEX >> 3; 0xFFFF for OHCI's FMNUMBER) and *Uf the
       microframe of the same reading, 0 to 7, or USB_NO_UFRAME where the
       controller counts none; FALSE when the counter does not run (a
       controller that reads all ones, or asleep by the core's own mark),
       nothing written. Appended, so a table without it reads NULL: the
       core keeps no axis, UsbFrame and UsbIsoInfo answer USB_ERR_PARAM and
       the device layer answers its two entries and an explicit start frame
       RDCU_E_NOT_SUPPLIED */
    BOOLEAN (*FrameRead)(USB_HC *Hc, ULONG *Raw, ULONG *Mask, ULONG *Uf);
    /* Work context, no lock on entry. The shared layer can call this on
       any pipe type when QueueOk is set, including control and isochronous.
       Stop the pipe and harvest completed transfers before detaching the
       marked ones. For every marked transfer detached for the shared layer
       to end, check Marked and set HwOff in the same lock hold that removes
       its descriptors. Leave surviving transfers in order, stopped if the
       pipe was Stopped. Optional (record 0117). */
    void (*CancelMarked)(USB_PIPE *Pipe);
} HCD_OPS;

/* HCD_OPS.FrameRead's microframe where the controller counts none, and
   UsbIsoFrameNow's while the counter does not run: the contract's
   RDCU_NO_MICROFRAME (design record 0063, section 4.1) */
#define USB_NO_UFRAME       0xFFFFFFFFUL

/* HCD_OPS.IrqStep's steps (design record 0052, section 4.1). The steps run
   inside HsIrqSync take no lock, never wait and call no service but
   register access. */
/* Work context, no lock held on entry. USB_ERR_PARAM if interrupts
   were not built. UHCI publishes the claim window inside HsIrqSync with
   the controller lock held, then sets and verifies PIRQ without the lock. The shared switch
   verifies Command Interrupt Disable clear for LINE before register ON. */
#define USB_IRQ_PCI_ON      1
/* inside HsIrqSync, the lock held: USB_ERR_NODEV, nothing written,
   for a controller whose status reads all ones; else its own enables set,
   then its live mode. USB_OK */
#define USB_IRQ_ON          2
/* Inside HsIrqSync, lock held. Masks and reads back the enables without
   acknowledging pending causes. A live source remains serviceable when
   the mask is unproven. USB_ERR_NODEV for an all-ones status before the
   write, USB_ERR_IO for an unproven read-back. No register access before
   start. */
#define USB_IRQ_OFF         3
/* Work context, no lock held. UHCI clears and verifies PIRQ in LEGSUP.
   Either UHCI PCI step returns USB_ERR_IO for a failed counted write,
   wrong bit or all-ones read-back. An uncounted write can be verified. */
#define USB_IRQ_PCI_OFF     4
/* inside HsIrqSync, the lock held; writes no register: 1 when a
   cause the controller has enabled is set, or its poll has itself
   acknowledged an enabled cause since this step last ran; else 0; 0 for a
   controller reading all ones */
#define USB_IRQ_PENDING     5
/* Work context, no lock held, after the excluded register OFF attempt.
   UHCI closes its fatal claim gate under exclusion with the controller
   lock held after PCI OFF is proven. */
#define USB_IRQ_PCI_OFF_MASKED 6
#define USB_IRQ_SLEEP_OFF      7
/* Inside HsIrqSync, lock held. Reconcile D0 source eligibility and mask. */
#define USB_IRQ_RESUME_OFF     8
/* Work context after RESUME_OFF. Same closure as PCI_OFF_MASKED. */
#define USB_IRQ_RESUME_PCI_OFF 9
/* USB_IRQ_STATE.Fallback, and UsbIrqWatch's answer for a move (design
   record 0052, section 7) */
#define USB_IRQ_UNROUTED    1       /* a cause pending at three looks, no claim */
#define USB_IRQ_STORM       2       /* more than 200 claims a millisecond */

/* The interrupt switch's state (USB_HC.Irq; design record 0052, section
   6.1). Written in work context by UsbControllerInterrupts,
   UsbControllerPolled, UsbIrqQuiesce and UsbIrqWatch, which the host
   serializes. Live, Fallback and the mask state are written under the lock.
   The stop preserves the mask state for the pre-disconnect retry. */
typedef struct _USB_IRQ_STATE {
    UCHAR   Live;           /* switched on, as the shared layer set it; the host may read it */
    UCHAR   Fallback;       /* 0, USB_IRQ_UNROUTED or USB_IRQ_STORM: the watchdog's move since the start */
    UCHAR   Stale;          /* looks in a row that found a cause pending and no claim */
    UCHAR   Looked;         /* the first look since the switch on, or since the counts were cleared, taken */
    ULONG   Claims;         /* the core's count of claims at the last look */
    ULONG   LookMs;         /* OsTimeMs at the last look */
    ULONG   StaleMs;        /* OsTimeMs at the first stale look of the run */
    UCHAR   Armed;          /* a register or LEGSUP proof is owed (record 0109) */
    UCHAR   MaskReported;   /* the current obligation has been logged */
} USB_IRQ_STATE;

/* Command's PCI state, kept across stop for release and hand-back.
   An outstanding restore keeps its saved value across start.
   Work sequence only, no controller lock required. */
typedef struct _USB_IRQ_COMMAND {
    UCHAR Owned;          /* the host granted ownership of bit 10 */
    UCHAR StartedLine;    /* a LINE or MESSAGE start can leave a source */
    UCHAR Valid;          /* a pre-write Command sample is available */
    UCHAR Initial;        /* bit 10 in the pre-write sample or given record */
    UCHAR Changed;        /* a write may have changed bit 10 */
    UCHAR Implemented;    /* an accepted set write read back set this start */
    UCHAR Pending;        /* a timed-out high-byte write might still complete */
    UCHAR Masked;         /* Command has read back set since the last enable */
    UCHAR PowerMaskOwed;  /* a power transition owes Command proof */
} USB_IRQ_COMMAND;

/* PCI Local Bus 2.3, section 6.2.2. Work context, no lock held. */
#define USB_PCI_INTX_DISABLE 0x0400UL
ULONG   UsbIrqReadCommand(USB_HC *Hc);
const char *UsbIrqCommandOff(USB_HC *Hc);
void    UsbIrqReleaseCommand(USB_HC *Hc);
int     UsbIrqBiosCommand(USB_HC *Hc, ULONG Keep, BOOLEAN RestoreDecode,
                         BOOLEAN SourceMasked);

/* USB_HC.Sleeping (design record 0042, section 4) */
#define USB_SLEEP_KEPT      1       /* suspended with its devices kept */
#define USB_SLEEP_STOPPED   2       /* stopped in place of a suspend (a table without the pair) */

/* What the firmware had, and what is owed to it (USB_HC.Bios; design record
   0043, section 3). Saved and Legsup are written once, by the first start's
   take-over (Noted then set), and never again while the USB_HC exists.
   Owed is set by any take-over that took the controller from the firmware
   (Acquired then set) and cleared only when the controller is relinquished.
   Each start clears Acquired, Returned and Outcome; Offered is cleared only
   by an OHCI take-over that has made the controller the core's again.
   PciCmd and CmdValid are written by discovery before its own write of the
   Command register. Written in work context by the starts, discovery and
   the hand-back, which the host serializes. Given (design record 0073,
   section 4): set by the start that took a firmware record
   (RDCU_START.Firmware), before its take-over, with Owed, Offered and
   Legsup from the record, Noted set (so that no take-over writes Saved and
   Legsup after it) and, where the record's CmdValid, its PciCmd and
   CmdValid; never cleared while the USB_HC exists, and with it set no
   start copies RDCU_START.PciCommand again, nor takes a second record. */
typedef struct _USB_BIOS_STATE {
    UCHAR   Saved;          /* the firmware owned it when first found */
    UCHAR   Owed;           /* taken from the firmware and not yet relinquished */
    UCHAR   Acquired;       /* the latest start's take-over took it (report only) */
    UCHAR   Offered;        /* OHCI: OwnershipChangeRequest written, no answer seen */
    UCHAR   Returned;       /* relinquished since the core's last start */
    UCHAR   Outcome;        /* USB_BIOS_* of the last hand-back, 0 none since the start */
    UCHAR   CmdValid;       /* PciCmd captured before discovery's write */
    UCHAR   Noted;          /* the first start's take-over made: Saved and Legsup written */
    USHORT  PciCmd;         /* PCI Command as discovery first read it */
    USHORT  Legsup;         /* UHCI: LEGSUP as first found */
    UCHAR   Given;          /* a firmware record taken (record 0073, section 4) */
    UCHAR   GivenCmd;       /* that record supplied a valid Command value */
} USB_BIOS_STATE;

/* USB_BIOS_STATE.Outcome (design record 0043, section 4.1) */
#define USB_BIOS_NOTIFIED       1   /* EHCI, xHCI: OS Owned cleared, the firmware's SMI on it enabled */
#define USB_BIOS_SILENT         2   /* EHCI, xHCI: OS Owned cleared, no SMI asked for */
#define USB_BIOS_TAKEN          3   /* OHCI: InterruptRouting set by the firmware */
#define USB_BIOS_NO_PROTOCOL    4   /* UHCI: reset and halted, the firmware not told */
#define USB_BIOS_NO_ANSWER      5   /* OHCI: no answer in the bound, the request left issued */
#define USB_BIOS_RESET_FAILED   6   /* the reset did not complete, nothing offered */
#define USB_BIOS_NOT_ACQUIRED   7   /* nothing owed to the firmware */
#define USB_BIOS_NO_CAPABILITY  8   /* EHCI, xHCI: no USB Legacy Support capability */
#define USB_BIOS_REFUSED        9   /* a refusal of section 6 or 7 */

#define HC_UHCI     0
#define HC_OHCI     1
#define HC_EHCI     2
#define HC_XHCI     3

struct _HUB;

struct _USB_HC {
    /* the contract build alone: the controller's head, its core's table,
       set at the create; the RDCU_CTL a core gives out is its address
       (record 0057, question 555; design record 0056, step 5b) */
    RDCU_CTL_HEAD   Head;
    const HCD_OPS  *Ops;
    UCHAR           Type;
    UCHAR           Index;
    UCHAR           Bus;
    UCHAR           Dev;
    UCHAR           Fn;
    UCHAR           IrqLine;
    UCHAR           NumPorts;
    UCHAR           Running;
    ULONG           IoBase;
    UCHAR          *Mmio;
    ULONG           MmioPhys;
    ULONG           MmioLen;
    ULONG           MaxXfer;        /* largest single transfer segment */
    ULONG           SgMax;          /* largest page list transfer, 0 = none */
    UCHAR           QueueOk;        /* bulk and interrupt pipes accept ordered queues */
    UCHAR           MaxStreams;     /* bulk streams supported, 0 = none */
    UCHAR           IsoOk;          /* isochronous transfers implemented */
    UCHAR           Hot;            /* found after the start (PCIe hot plug: Thunderbolt / USB4 dock) */
    UCHAR           Removed;        /* the PCI function went away */
    UCHAR           IrqWindowClosed; /* published under HsIrqSync */
    UCHAR           SleepStopMaskOwed; /* stopped with the window closed */
    UCHAR           HaltMaskDeferred; /* power stop could not drain a halt */
    volatile RDCU_U32 HaltAdmission; /* 0 open, 1 admitted, -1 closed and drained */
    UCHAR           Sleeping;      /* retained children; suppress root/companion polling */
    /* Sleeping: 0 awake, USB_SLEEP_KEPT or USB_SLEEP_STOPPED; written under
       the lock by UsbSuspendController and UsbResumeController only, and
       cleared by a stop and UsbShutdown. The controller stays Running while
       it sleeps; the poll, the interrupt entries, the port poll and the hub
       service pass it over (design record 0042, section 4) */
    UCHAR           DmaKept;        /* halt not proven: its DMA memory kept for the run (record 0015) */
    UCHAR           Failed;         /* fatal error: halted, transfers ended, no recovery (record 0018) */
    USHORT          VendorId;
    USHORT          DeviceId;
    USB_HC         *Ehci;           /* EHCI owning this companion */
    USB_DEV        *RootDev[USB_MAX_PORTS + 1];
    UCHAR           PortGbps[USB_MAX_PORTS + 1];    /* SuperSpeed link rate after reset */
    ULONG           PortRetry[USB_MAX_PORTS + 1];
    UCHAR           AddrMap[16];
    void           *Priv;
    /* removed with its halt not proven: kept in its slot for the run, so
       that UsbXferRetained still asks it; no longer holds its function and
       is never linked as a companion. Set under the lock by
       UsbRemoveController, never cleared; appended, so that no member
       moves (design record 0041, section 6.2) */
    UCHAR           Retired;
    /* the firmware's state and the obligation to it (design record 0043,
       section 3); appended, so that no member moves */
    USB_BIOS_STATE  Bios;
    /* the interrupt switch and the watchdog (design record 0052, section
       6.1); appended, so that no member moves */
    USB_IRQ_STATE   Irq;
    USB_IRQ_COMMAND IrqCommand;
    /* its done list and its runs of callbacks by epoch (usbxfer.c), read and
       written under the lock; DoneGone: removed, freed by its last run
       (UsbXferRemoved); appended (design record 0056, section 5.1) */
    USB_XFER       *DoneHead;
    USB_XFER       *DoneTail;
    ULONG           DoneRuns[2];
    UCHAR           DoneEpoch;
    UCHAR           DoneGone;
    /* its blocks of DMA memory (dmapool.c), made at the first; appended
       (design record 0056, section 5.1) */
    void           *Pool;
    /* its hubs by their device's index, the order of their reports of
       translator buffers and the wake asked for them (usbhub.c); appended
       (design record 0056, section 5.1) */
    struct _HUB    *Hubs[USB_MAX_DEVICES];
    ULONG           TtSeq;
    UCHAR           TtWake;
    /* the contract build alone: the host's handle, given at the create and
       kept across every start, the first argument of every service
       (usbhsvc.h; design record 0056, section 3) */
    RDCU_HOST      *Host;
    /* its device slots, USB_MAX_DEVICES of them, and the last generation
       given to a device of it (HsDev; section 5.1) */
    USB_DEV        *Devs;
    ULONG           DevGen;
    /* step 5b (design record 0056, sections 2, 5.5, 5.6 and 6.2). Set: the
       settings, latched at each start from RDCU_START.Settings. Closed:
       RdcuCtlClose's word, written by RdcuSvcAtomicXchg, after which the
       deferred run returns at once and nothing is kicked. Shut: admission
       closed by the stop, under the lock, before the halt; UsbSubmit then
       refuses. Told: the notices made since the start (USB_TOLD_*), under
       the lock. KeptHead, KeptTail: the transfers on client pages the
       retirement after an unproven halt held, Busy left 1, linked by
       QNext, under the lock; their notice as kept is the device layer's
       (step 7) */
    ULONG           Set[RDCU_SET_COUNT];
    volatile RDCU_U32 Closed;
    UCHAR           Shut;
    UCHAR           Told;
    UCHAR           Pad5[2];
    USB_XFER       *KeptHead;
    USB_XFER       *KeptTail;
    /* the hubs detached whose status transfer's callback is still to come
       (usbhub.c, UsbHubReap), under the lock */
    struct _HUB    *HubsSpent;
    /* step 5c: RDCU_START.IrqMode, latched at each start with the windows
       (Mmio, IoBase from Windows[0]); the cores' RdcUsbUseInterrupts */
    RDCU_U32        IrqMode;
    /* Stall allowance per register poll, valid only in Ops->Start. */
    RDCU_U32        StartPollStallUs;
    /* step 5c: RdcuSvcDmaKeep made, by RdcuSvcAtomicXchg, by UsbCtlTell or
       by a core's halt entry, which takes no lock; never cleared, since a
       controller kept stays kept for the run and no start is accepted */
    volatile RDCU_U32 KeptTold;
    /* step 7 (design record 0056, sections 5.2 and 6.3). Kept: the
       transfers held, told kept (src/common/rdcukept.h), its storage after
       USB_HC's own in the block the create takes. AskHead: the pipes whose
       request form's hardware part the work entry owes; FeedHead: the
       pipes with a request held; both under the lock. Spent: the pipes the
       core closed, freed once nothing of them is outstanding, under the
       lock. KeptStart: a stop ran in this start, so RdcuSvcKeptDone is
       owed at the release (a failed start makes neither call) */
    struct RdcuKept *Kept;
    USB_PIPE       *AskHead;
    USB_PIPE       *FeedHead;
    USB_PIPE       *Spent;
    UCHAR           KeptStart;
    UCHAR           Pad8[3];
    /* the identity the create was given, kept whole by UsbCtlNew and
       never changed, which the log's identity section serves (design
       record 0060, section 4, step 2a); appended, so that no member
       moves */
    RDCU_PCI_ID     Id;
    /* the counters (rdcuhost.h, RDCU_CTLC_*; design record 0072, section
       3), each written under the lock where it is counted (USB_COUNT),
       never cleared: zeroed with the state at the create. PortSeen: each
       root port's status as last logged by the root port poll (PS_* bits
       of USB_PORT_SEEN; section 6), under the lock, cleared by each
       start. Appended to the contract build's members */
    RDCU_U32        Counts[RDCU_CTLC_WORDS];
    ULONG           PortSeen[USB_MAX_PORTS + 1];
    volatile RDCU_U32 IrqClaims;  /* ISR claims since create, modulo 2^32 */
    /* the isochronous slice (design record 0063, sections 4.1, 5 and 7,
       step 2), in both builds. IsoAxis: the controller's frame axis,
       zeroed with the state where it is made (OsAlloc zeroes; UsbCtlNew
       clears its block), which is RdcuIsoAxisInit's state (frame 0, not
       running), and never set back; read and moved under the lock by
       UsbIsoFrameNow (src/common/usbiso.c) alone, which a core's own
       submit calls (rdcuiso.h); meaningful only for a core whose table has
       FrameRead. IsoMaxPackets: the default grant for a pipe, set at the
       core's start, or 0 without FrameRead. The grant bounds one transfer
       and is the least held across the pipe's transfers (record 0063,
       section 5). USB_PIPE.IsoMaxPackets can override the default. Appended, so that no member moves */
    RDCU_ISO_AXIS   IsoAxis;
    ULONG           IsoMaxPackets;
    /* design record 0074: FrameWatch, the core's poll's watch of its
       frame counter (sections 3 and 4), under the lock, cleared by each
       start; PortStand, each root port's count of root port polls in a
       row that read it connected, not enabled and its change bit set, the
       change cleared on each (section 5), work context, cleared by each
       start. Appended, so that no member moves */
    USB_FRAME_WATCH FrameWatch;
    UCHAR           PortStand[USB_MAX_PORTS + 1];
};

/* USB_HC.Told: a notice of section 2 made once each, by the entry that
   set its mark, after it let the lock go (design record 0056, section 2) */
#define USB_TOLD_KEPT       0x01    /* RdcuSvcDmaKeep for DmaKept */
#define USB_TOLD_FAILED     0x02    /* RdcuSvcReportFailed for Failed */
#define USB_TOLD_GONE       0x04    /* RdcuSvcWaitCancel(RDCU_CANCEL_GONE) for Removed */
/* RdcuSvcReportFailed's reason for a failure of these cores (record 0018,
   a fatal controller error); the published list of reasons is still open
   (rdcuhost.h; question 1125) */
#define USB_FAIL_FATAL      1UL

/* ------------------------------------------------------------------ */
/* Core API (usbcore.c)                                                 */
/* ------------------------------------------------------------------ */

/* TRUE when the interrupt was this controller's: its core's handler, when
   it runs. For a host with one interrupt per controller; reads no other
   slot. Interrupt context; takes no lock, never waits (record 0041,
   section 3.6). */
BOOLEAN UsbInterruptController(USB_HC *Hc);
/*
 * The interrupt mode of one controller (design record 0052, section 6.2;
 * record 0049, section 5.3).
 *
 * A controller starts with its interrupts masked, whatever its mode: none
 * of its causes reaches its line, UHCI's PIRQ enable is off, and its poll
 * acknowledges, until the host, having connected its handler for the
 * controller, calls UsbControllerInterrupts. From that call until it
 * disconnects the handler or calls UsbControllerPolled, the host calls the
 * controller's interrupt entry for every interrupt on its line, and its
 * interrupt synchronization (HsIrqSync) excludes that handler. A
 * controller the host does not switch on is served by its polls, as a
 * polled controller is. The switch
 * lasts until the controller's next stop.
 *
 * A host may call a controller's interrupt entry (UsbInterruptController,
 * reached through RdcuCtlInterrupt) from its poll path when that
 * controller's line is not being delivered, immediately before the
 * deferred entry (RdcuCtlDeferred) and in that order, provided no other entry of the same controller runs
 * at the same time; on a host where the cores run with interrupts enabled,
 * or on a second processor, the call is made under the same exclusion as
 * the interrupt handler itself. The cores' polls do not depend on whether
 * the interrupt entry was called from the handler or from the poll path.
 *
 * Each of the entries below is work context, no lock held,
 * serialized with the controller's other work entries. UsbControllerInterrupts
 * requests a deferred run after successfully enabling interrupts;
 * UsbControllerPolled and UsbIrqWatch request one when IrqToPolled
 * completes successfully. These entries run no deferred pass inline.
 */
/* Switches the controller's interrupts on, once the host's handler for it
   is connected: UHCI's PIRQ enable first, with no lock held; then, under
   the lock and after the controller is tested again, its enables and its
   live mode inside the host's interrupt synchronization; then the
   deferred run asked for (a kick). USB_OK, or
   already live; USB_ERR_PARAM (a table without IrqStep, or a controller
   started with RdcUsbUseInterrupts 0, nothing written); USB_ERR_NODEV
   (marked removed or retired); USB_ERR_BUSY (not running, failed or
   sleeping when called; not running or sleeping when tested again);
   USB_ERR_IO (failed by its poll during the entry, a legacy PCI enable
   failure or an all-ones status on a present controller), and
   USB_ERR_IRQ_ENABLE if the Command gate cannot safely be opened. The raw USB_IRQ_ON
   step returns USB_ERR_NODEV for that all-ones status. A failed enable
   unwinds both halves while present. A failed unwind
   leaves Armed set for a later mask attempt. Accepted
   too for a controller moved to polling, by the host or the watchdog
   (section 8). */
int     UsbControllerInterrupts(USB_HC *Hc);
/* Moves a present controller to polling (record 0109), even after
   failure or stop. The PCI masks precede the excluded register mask.
   Success requires all applicable source masks. Command bit 10 adds
   a mask under the ownership grant. A kept suspend with
   a mask owed answers USB_ERR_BUSY. After close, including after
   release, a present controller answers USB_ERR_BUSY and preserves
   the mask obligation. An unproven source mask on a present controller
   answers USB_ERR_IO. Owed source masks are retried on the next call
   or stop. A running present controller is
   kicked for its poll. */
int     UsbControllerPolled(USB_HC *Hc);
/* Masks a present controller's interrupt source before halt. Work
   context, no lock held, serialized with the other controller work
   entries. Never from step 4 of the stop order on. */
int     UsbIrqQuiesce(USB_HC *Hc);
int     UsbIrqQuiesceSleep(USB_HC *Hc);
int     UsbIrqQuiesceResume(USB_HC *Hc);
int     UsbIrqQuiescePowerStop(USB_HC *Hc);
void    UsbIrqCloseWindow(USB_HC *Hc);
/* UsbCtlWork calls the watchdog of a live controller with the core's
   sampled claim count (records 0052 and 0109). Looks are at least 100 ms
   apart. A storm requires strictly more than 200 claims per elapsed
   ms. Three unclaimed pending looks over at least 200 ms indicate an
   unrouted line. The excluded OFF vetoes only a silent-line move when
   the sample is outdated.
   Returns USB_IRQ_STORM or USB_IRQ_UNROUTED on success, a negative
   status on failure, or zero when it has no move to report. */
int     UsbIrqWatch(USB_HC *Hc, RDCU_U32 Claims);

void    UsbXferDone(USB_XFER *Xfer, LONG Status, ULONG Actual);

/* A control transfer (design record 0055, section 5): Length is the length
   of its data stage, 0 to 65,535, which is the wLength of the packet at
   SetupPhys (no core reads wLength or compares the two; 0 is no data stage,
   DirIn then not read); Phys is physically contiguous, and a page list
   (Pfn) is not taken. A Length above 65,535 or a page list is refused with
   USB_ERR_PARAM before any core sees it. EHCI, OHCI and the interim xHCI
   take every stage to 65,535 bytes. UHCI builds a stage of up to 512
   packets, which its control pipe's TDs hold (every client stage, 4,096
   bytes at most), as one chain sized for it, and a longer one, which only
   the shared enumerator's configuration read submits, in batches of those
   TDs within the one transfer (design records 0055, section 11, and
   0089). Nothing is queued or sent when a submit is refused. */
int     UsbSubmit(USB_XFER *Xfer);
ULONG   UsbXferPhys(USB_XFER *X, ULONG Off, ULONG *Run);
int     UsbControl(USB_DEV *Dev, UCHAR ReqType, UCHAR Req, USHORT Value, USHORT Index,
                   USHORT Len, void *Data, ULONG TimeoutMs, ULONG *Actual);
int     UsbGetDescriptor(USB_DEV *Dev, UCHAR Type, UCHAR Index, USHORT LangId, void *Buf, USHORT Len, ULONG *Actual);
int     UsbOpenPipe(USB_DEV *Dev, USB_PIPE *Pipe, const UCHAR *EpDesc);
/* Closes an open pipe: UsbCancelPipe first, with its statement below, then
   the core's PipeClose. Work context, no lock held; may wait. When it
   returns, a callback of the pipe that another processor's poll collected
   may still be running, and a transfer the core retains is still held
   (design record 0045, section 3.1). */
void    UsbClosePipe(USB_PIPE *Pipe);
/* Ends the transfers queued on the pipe. What follows states what it does,
   with no change of behaviour (design record 0045, section 3.1). Work
   context, no lock held; may wait (each core's cancel sleeps: the UHCI and
   OHCI cores 2 ms, the EHCI core for the doorbell's answer, the interim
   xHCI core for its commands).
   - When the pipe's queue (Cur) reads empty at its first test, made
     without the lock, it returns at once and calls nothing. A transfer of
     the pipe whose end a core has already taken (Busy 0, UsbXferDone) may
     then still have its callback waiting in a poll's detached list or
     running on another processor: UsbPollAll takes the done list under the
     lock and runs it after letting the lock go.
   - A queue deferred by a Clear TT Buffer's hold (USB_TT_DEFERRED; design
     record 0023): every transfer on it ended as aborted in the same hold
     of the lock as the test, the core not called, then one UsbPollAll.
   - Otherwise: the core's Cancel, when the controller runs and the pipe has
     the core's state; then every transfer still on the queue ended as
     aborted (USB_ERR_ABORTED, Actual 0) under the lock; then one
     UsbPollAll. When it returns, every transfer that was on the queue when
     that loop ran has had its end taken, and the callbacks its own poll
     collected have returned; a callback that another processor's poll
     collected before may still be running. Only those transfers are
     promised ended as aborted.
   - A transfer submitted while it runs is promised nothing. Submitted
     during the core's cancel, it may be completed by the core, with
     success or not, or still be queued when the loop runs and be ended as
     aborted; submitted from a callback of the final UsbPollAll, after the
     loop, it stays queued and runs as any transfer.
   - A transfer a core retains (UsbXferRetained; design record 0036) is
     taken off the queue by the core's cancel and held, Busy left 1, its
     callback deferred to a halt that may never come: the cancel does not
     end it.
   So its return proves nothing about callbacks still running: a caller
   that frees what a callback touches counts its own transfers and polls
   until each callback has returned, as the synchronous transfers do. */
void    UsbCancelPipe(USB_PIPE *Pipe);
/* CLEAR_FEATURE(ENDPOINT_HALT) sent to the endpoint, synchronously; only
   when the device accepted it, UsbResetPipeToggle, which cancels through
   UsbCancelPipe and carries its statement (design record 0045, section
   3.1). Work context, no lock held; waits. */
int     UsbClearHalt(USB_PIPE *Pipe);
/* When the pipe's queue reads non-empty, UsbCancelPipe, whose statement it
   carries (design record 0045, section 3.1); then the core's PipeReset,
   where it has one, and, when that succeeds, the toggle back to DATA0 and
   the halt cleared. Work context, no lock held; may wait. */
int     UsbResetPipeToggle(USB_PIPE *Pipe);
/*
 * A stream that ran dry restarts this many frames ahead. Real controllers
 * would manage with two, but emulated ones advance their frame counter in
 * bursts, and a short lead then means the first packets are missed.
 */
#define USB_ISO_RESTART_FRAMES  8

int     UsbSetInterface(USB_DEV *Dev, UCHAR Interface, UCHAR Alt);
/* Worker only, all non-control pipes closed and clients quiesced. Not
   for a hub: a reset returns a hub to its default setting, single TT,
   with HubMtt left as its attach set it (design record 0046, section 8). */
int     UsbResetDevice(USB_DEV *Dev);
int     HubResetChild(USB_DEV *Dev, UCHAR *Speed);
ULONG   UsbIsoSlotUframes(USB_PIPE *Pipe);

/* The isochronous slice on the seam (design record 0063, sections 4.1,
   4.2 and 5, step 2; questions 1331, 1332 and 1335; src/common/usbiso.c,
   which calls src/common/rdcuiso.c: a build that links usbiso.c also
   links rdcuiso.c), for a core whose table has FrameRead (the UHCI, OHCI and EHCI
   cores from their steps 3u, 3o and 3e; not the interim xHCI core). The three cores' figures, in frames
   (section 5): a packet before now + USB_ISO_LEAD_FRAMES is late; a
   start frame is taken from now - USB_ISO_BEHIND_FRAMES to now +
   USB_ISO_AHEAD_FRAMES; no packet after now + USB_ISO_SPAN_FRAMES; the
   restart lead is USB_ISO_RESTART_FRAMES, above. */
#define USB_ISO_LEAD_FRAMES     2
#define USB_ISO_AHEAD_FRAMES    900
#define USB_ISO_BEHIND_FRAMES   1024
#define USB_ISO_SPAN_FRAMES     900

/* A pipe's limits with the frame (the seam's form of the contract's
   RDCU_ISO_INFO, its members the same, in the same order) */
typedef struct _USB_ISO_INFO {
    ULONG   Frame;
    ULONG   Microframe;     /* 0 to 7, or USB_NO_UFRAME */
    ULONG   IntervalUframes;
    ULONG   MaxPackets;
    ULONG   MaxPacketBytes;
    ULONG   Lead;
    ULONG   Ahead;
    ULONG   Behind;
    ULONG   Span;
    ULONG   Flags;          /* 0: these cores move no start */
} USB_ISO_INFO;

/* The frame axis now (section 4.1), the lock held: while the controller
   runs (Running, and not Sleeping, Failed, Removed or Retired) and its
   FrameRead answers TRUE, the reading taken onto USB_HC.IsoAxis with the
   clock OsTimeMs (the seam's clock, which the contract build maps to
   RdcuSvcClockMs) by RdcuIsoAxisRead, *Uf the microframe read; otherwise
   one more than the last answer (RdcuIsoAxisIdle), *Uf USB_NO_UFRAME. A
   table without FrameRead: the same idle answer. Never waits; reads the
   counter and nothing else. Called by UsbFrame, UsbIsoInfo and a core's
   own submit. */
ULONG   UsbIsoFrameNow(USB_HC *Hc, ULONG *Uf);
/* The controller's frame now (the seam's form of RdcuCtlFrame; question
   1331): USB_OK with *Frame and *Uf (USB_NO_UFRAME where the controller
   counts no microframes or its counter does not run); USB_ERR_PARAM,
   nothing written, for a table without FrameRead or a Frame or Uf of
   NULL. Deferred or work context, no lock held: takes the lock. Never
   waits. */
int     UsbFrame(USB_HC *Hc, ULONG *Frame, ULONG *Uf);
/* An isochronous pipe's limits with the frame read in the same hold (the
   seam's form of RdcuPipeIsoInfo; question 1331): USB_OK with *Info;
   USB_ERR_PARAM, nothing written, for an Info of NULL, a pipe not open or
   not isochronous, or a table without FrameRead; USB_ERR_NODEV, nothing
   written, for a device gone (Gone; in the contract build, once its
   absence notice has begun, Absent, as RdcuPipeIsoInfo states it).
   MaxPackets is the pipe's granted figure, using USB_HC.IsoMaxPackets
   when USB_PIPE.IsoMaxPackets is 0. A narrow xHCI ring uses one TRB per
   packet, and a packet needing two TRBs counts twice against ring capacity.
   The grant is based on one TRB per packet. A deeper ring given by
   RdcUsbIsoQueueMs has room for two TRBs per packet when a packet may
   split in contiguous or page-listed DMA. Only
   Frame and Microframe change between two calls on one pipe. Deferred or
   work context, no lock held: takes the lock. Never waits. */
int     UsbIsoInfo(USB_PIPE *Pipe, USB_ISO_INFO *Info);
/* The periodic schedule's tree and an interrupt endpoint's place on it
   (usbsched.c; design record 0021): 63 heads, node P - 1 + k for period P
   frames (1 to 32) and phase k, reached in the frames f with f mod P = k */
#define USB_SCHED_FRAMES        32
#define USB_SCHED_NODES         63
ULONG   UsbSchedPeriod(UCHAR Speed, UCHAR Interval);
ULONG   UsbSchedParent(ULONG Node);
ULONG   UsbSchedLeaf(ULONG Frame);
int     UsbSchedPlace(ULONG *Load, ULONG Uframes, ULONG Period, ULONG Allowed, ULONG Weight, ULONG Limit,
                      UCHAR *Node, UCHAR *Smask);
void    UsbSchedFree(ULONG *Load, ULONG Uframes, ULONG Node, ULONG Smask, ULONG Weight);
/* The periodic budget (usbsched.c; design record 0022), in nanoseconds of
   bus time: 90% of a frame at full and low speed, 80% of a microframe at
   high speed (USB 2.0, section 5.7.4); no limit, for a hub's status
   endpoint; Hub_LS_Setup, four full-speed bit times (section 5.11.3) */
#define USB_SCHED_FS_LIMIT      900000UL
#define USB_SCHED_HS_LIMIT      100000UL
#define USB_SCHED_NO_LIMIT      0xFFFFFFFFUL
#define USB_SCHED_HUB_LS_SETUP  335UL
/* A split endpoint's charges and its place (UsbSchedPlaceSplit) */
typedef struct _USB_SPLIT {
    ULONG           SsTime;         /* high speed ns of each start-split */
    ULONG           CsTime;         /* high speed ns of each complete-split */
    ULONG           FsTime;         /* ns on the translator's bus, worst case */
    ULONG           FsBytes;        /* best-case full speed bytes (USB 2.0, 11.18.1) */
    UCHAR           Smask;          /* its start-splits' microframes */
    UCHAR           Cmask;          /* its complete-splits' microframes */
    UCHAR           Node;           /* its node of the tree */
    UCHAR           Start;          /* the bus microframe its budget starts in */
    UCHAR           Avoid;          /* microframes its first start-split keeps out of (record 0126) */
    UCHAR           Share;          /* microframes a long isochronous one may start in after others (record 0126) */
    USHORT          First;          /* its bytes in the first of its microframes, 0: 188 or all */
    UCHAR           Timed;          /* ordered by its times where Avoid would have kept it out (record 0129) */
    UCHAR           Before;         /* an isochronous IN sent before an interrupt endpoint of its microframe (record 0129) */
    UCHAR           Low;            /* a low-speed endpoint */
    UCHAR           Pad;
    /* NULL, or asked for each place before it is taken, with the place in S;
       FALSE keeps S out of it (record 0129). The placing caller's lock is
       held. */
    BOOLEAN       (*Clear)(const struct _USB_SPLIT *S, void *Context);
    void           *ClearContext;
} USB_SPLIT;
ULONG   UsbSchedBusTime(UCHAR Speed, BOOLEAN Iso, BOOLEAN DirIn, ULONG Bytes, ULONG HostDelay, BOOLEAN Stuff);
ULONG   UsbSchedSplitTime(BOOLEAN Iso, ULONG Bytes, ULONG HostDelay);
int     UsbSchedPlaceSplit(ULONG *Load, ULONG *TtTime, USHORT *TtBytes, ULONG Period, BOOLEAN Force,
                           USB_SPLIT *S);
void    UsbSchedFreeSplit(ULONG *Load, ULONG *TtTime, USHORT *TtBytes, const USB_SPLIT *S);
void    UsbSchedLogNoBw(const USB_PIPE *Pipe, BOOLEAN Forced);

USB_DEV *UsbDevAttach(USB_HC *Hc, USB_DEV *Parent, int Port, UCHAR Speed);
void    UsbDevDetach(USB_DEV *Dev);

const UCHAR *UsbFindDesc(const UCHAR *Start, const UCHAR *End, UCHAR Type);
const UCHAR *UsbNextDesc(const UCHAR *Cur, const UCHAR *End);

/* DMA pool (dmapool.c): Size <= 4096, aligned to its size class. Each
   controller's blocks are its own pool's (design record 0056, section 5.1):
   the cores call them, with the controller, in work context, no lock held.
   The interim seam's pool of no controller, for a class core's own
   buffers, went with the seam (design record 0056, step 11, question
   1480). */
void   *HsDmaAlloc(USB_HC *Hc, ULONG Size, ULONG *Phys);
void    HsDmaFree(USB_HC *Hc, void *Ptr, ULONG Size);

/* Host controllers */
extern const HCD_OPS UhciOps;
extern const HCD_OPS OhciOps;
extern const HCD_OPS EhciOps;

/* Class drivers */
int     HubAttach(USB_DEV *Dev, const UCHAR *If, const UCHAR *End);
void    HubDetach(USB_DEV *Dev);
void    HubServiceAll(USB_HC *Hc);
void    HubRemoveChildren(USB_DEV *Dev);

/* The class table (usbclass.c; design record 0008, section 5): the hub
   class, built in, its only entry since the interim seam's registration
   went (design record 0056, task 2.3-2) */
#define USB_MAX_CLASSES         16
#define USB_CLASS_ANY           0xFF    /* any bInterfaceSubClass */
#define USB_CLASS_NONE          0x00    /* a client of every device: no interface class */
#define USB_CLASS_CLAIMS_ALL    0x01    /* takes every interface of its class (audio, video) */

typedef struct _USB_CLASS_DRIVER {
    const char *Name;
    UCHAR   Class;                  /* bInterfaceClass, or USB_CLASS_NONE */
    UCHAR   SubClass;               /* bInterfaceSubClass, or USB_CLASS_ANY */
    UCHAR   Flags;                  /* USB_CLASS_CLAIMS_ALL */
    UCHAR   Pad;
    int     (*Attach)(USB_DEV *Dev, const UCHAR *If, const UCHAR *End);
    void    (*Arrival)(USB_DEV *Dev);   /* every device, after binding */
    void    (*Detach)(USB_DEV *Dev);
    void    (*Service)(void);           /* worker context */
    void    (*Tick)(void);              /* deferred context */
} USB_CLASS_DRIVER;

void    BindInterfaces(USB_DEV *Dev);
void    UsbClassArrival(USB_DEV *Dev);
void    UsbClassDetach(USB_DEV *Dev);

/* Clear TT Buffer (usbhub.c; record 0023): the hub class's service for a
   full or low speed control or bulk endpoint behind a high speed hub's
   transaction translator. Hosts call none of these. */
/* A core reports an event after which the translator may still hold a
   buffer for the pipe's endpoint (an error that is not a stall, or a
   cancel with a split in progress): an entry is queued on the translator's
   hub and the pipe held. Anything else (a device with no translator, an
   interrupt or isochronous pipe, a controller marked removed or failed) is
   ignored. Lock held; waits for nothing, calls no host service but the
   log. */
void    UsbTtClearReport(USB_PIPE *Pipe);
/* Sends the controller's queued requests, the oldest first, each answered or failed
   before its pipe is released: Pipe NULL, those queued when the call
   began (the worker, before anything else of its pass); else Pipe's own,
   or waits for a sender already at work on them (a synchronous caller
   that finds its pipe held). Worker context, no lock held; waits. */
void    UsbTtClearSend(USB_HC *Hc, USB_PIPE *Pipe);
/* A pipe closing: its hold ended and its entries no longer name it, still
   to be sent. No lock held. */
void    UsbTtClearForget(USB_PIPE *Pipe);
/* A pipe opened: when a request for its endpoint (the device's address,
   number, type and, for bulk, direction) is still to be answered and names
   no pipe, the pipe starts held by it. No lock held. */
void    UsbTtClearOpen(USB_PIPE *Pipe);
/* A device released: TRUE when an entry for it is queued, its address then
   kept taken in Hc->AddrMap until the entry is sent or dropped. Worker
   context, no lock held. */
BOOLEAN UsbTtClearKeepAddress(USB_DEV *Dev);
/* TRUE once after a report on the controller since the last call, for
   UsbPollAll to wake the worker after it releases the lock. Lock held. */
BOOLEAN UsbTtClearTake(USB_HC *Hc);
/* A hub kept across its controller's sleep reads every port at its next
   service, so that a child plugged or unplugged during the sleep is found
   (design record 0042, section 3.2). Work context, serialized as
   UsbResumeController. */
void    HubResumed(USB_DEV *Dev);

/* UsbXferDrainOpen, at the start of UsbStopController, before it ends any
   transfer (and of a suspend with the devices kept, UsbSuspendController;
   design record 0042); UsbXferDrain, at its end, waits until every run of transfer
   callbacks of that controller taken between the two (by a UsbPollAll on
   any processor) has made its last callback, so that the stop returns with
   no callback of a transfer it ended still to start, and never waits for a run taken
   before the open, the one it may be called from among them (usbxfer.c;
   design record 0041, question 203). Hosts do not call them. Work
   context, no lock held, serialized as UsbStopController; UsbXferDrain
   waits (OsSleepMs) only while such a run is in progress. */
void    UsbXferDrainOpen(USB_HC *Hc);
void    UsbXferDrain(USB_HC *Hc);
/* The end of UsbRemoveController for a controller whose memory is not kept:
   the transfers still on its done list called back; TRUE, the caller frees
   it; FALSE, the last run of its callbacks still going on frees it, and
   the caller does not touch it again. Work context, no lock held (design
   record 0056, section 5.1). Hosts do not call it. */
BOOLEAN UsbXferRemoved(USB_HC *Hc);


void    UsbPortPoll(USB_HC *Hc);

/*
 * The shared layer's part of the host contract's entries, the contract
 * build alone (design record 0056, sections 5.3 to 5.6, step 5b): a core's
 * members of its table (rdcucore.h) call them; hosts do not. Each is
 * context work, no lock held, serialized by the host with the other work
 * entries of the controller, unless said.
 */
/* The state made once, at the create (section 5.6): USB_HC, its device
   slots and its pool's tables, from plain memory; the head's table, the
   host, the table of operations, the type and the identity set; nothing
   read from the hardware. USB_OK with *Out; USB_ERR_NOMEM, *Out NULL and
   nothing left. The core's own state is the core's (USB_HC.Priv). */
int     UsbCtlNew(RDCU_HOST *Host, const RDCU_PCI_ID *Id, const RDCU_CORE *Core, const HCD_OPS *Ops,
                  UCHAR Type, USB_HC **Out);
/* The destroy's part: the device slots, the pool's tables and USB_HC
   freed; nothing of a controller whose halt was not proven (DmaKept),
   which keeps its state for the run (record 0006). */
void    UsbCtlFree(USB_HC *Hc);
/* The log's part of these cores (design record 0060, section 4, question
   1178; record 0072, section 4): three sections, the controller's
   identity (CTL_IDENT, rdcuhost.h), its words read under the controller's
   lock one at a time, its counters (CTL_COUNTERS, USB_HC.Counts) and its
   root ports (CTL_PORTS, the port registers by Core's reader), each of
   the two copied in one hold of that lock and flagged off at debug level
   0; each core's table names its own LogPart calling it, with
   LogEntries USB_LOGX_ENTRIES and UsbCtlLogClear. The context of
   RdcuLogExport: work or deferred, no contract lock held on entry. */
#define USB_LOGX_ENTRIES    3UL
struct _USB_SNAP_CORE;
RDCU_STATUS UsbCtlLogPart(RDCU_CTL *Ctl, RDCU_LOG_PART *Part, const struct _USB_SNAP_CORE *Core);
/* The clear's part (record 0072, section 4): these cores keep no notes;
   the clear counted (RDCU_CTLC_LOG_CLEARS) under the lock, nothing else
   changed. RDCU_OK. The context of RdcuLogClear. */
RDCU_STATUS UsbCtlLogClear(RDCU_CTL *Ctl);
/* A core's part of the snapshot (record 0072, section 2): its register
   words (RegWords), its schedule's heads (SchedWords) and their readers,
   each called with the controller lock held, never waiting. Regs writes
   RegWords words then a word for each root port, 1 to NumPorts, and
   answers TRUE; FALSE, nothing written, when the core has not started the
   controller (its state's started word), or for EHCI when it is asleep.
   Sched writes SchedWords words and answers TRUE; FALSE, nothing
   written, while the core has not started the controller (its started
   word; the release frees the schedule before it clears that word). */
typedef struct _USB_SNAP_CORE {
    ULONG   RegWords;
    ULONG   SchedWords;
    BOOLEAN (*Regs)(USB_HC *Hc, ULONG *Out);
    BOOLEAN (*Sched)(USB_HC *Hc, ULONG *Out);
} USB_SNAP_CORE;
/* The most register and schedule words a core gives, the ports aside. */
#define USB_SNAP_REGS_MAX   20UL
#define USB_SNAP_SCHED_MAX  8UL
/* The snapshot of these cores (rdcuhost.h, RdcuCtlSnapshot; the image's
   body RDCU_SNAP_BODY_USB): the core's CtlSnapshot calls it with its
   part. The registers read (Core->Regs) only while Running and not
   Sleeping, Removed or Retired. The answers and the context of
   RdcuCtlSnapshot; one hold of the controller lock. */
RDCU_STATUS UsbCtlSnapshot(RDCU_CTL *Ctl, const USB_SNAP_CORE *Core, void *Buffer, RDCU_SIZE Max,
                           RDCU_SIZE *Bytes);
/* A counter of USB_HC.Counts (RDCU_CTLC_*) counted; the lock held. */
#define USB_COUNT(Hc, W)    ((Hc)->Counts[(W)]++)
/* The bits of a root port's status the poll's change line compares
   (USB_HC.PortSeen; record 0072, section 6): not PS_POWER, so that an
   empty powered port makes no line; the speed kept only for a port that
   reads connected (usbenum.c, PortSeen) */
#define USB_PORT_SEEN       (PS_CONNECT | PS_ENABLE | PS_OTHER_OWNER | PS_OVERCURRENT | \
                             (0xFUL << PS_SPEED_SHIFT))
/* The start's part: Start's Size and settings checked (USB_ERR_PARAM,
   nothing touched), refused while running (USB_ERR_BUSY), kept
   (USB_ERR_DMAKEPT) or marked removed (USB_ERR_NODEV); the settings
   latched, the PCI Command register as the host first read it noted, the
   fields of section 5.6's inventory that each start resets reset, the
   admission opened, then the core's Start. Its status; a start that
   fails leaves the controller not running. */
int     UsbCtlStart(USB_HC *Hc, const RDCU_START *Start);
/* RdcuCtlBiosRecord for the UHCI, OHCI and EHCI cores, their tables'
   CtlBiosRecord (design record 0073, section 3): *Out filled from Bios, nothing changed. RDCU_E_PARAM for a null Out;
   RDCU_E_REFUSED, nothing written, before any start has reached the
   controller (USB_HC.Counts' starts and failed starts both 0). Work
   context, which the host serializes with the starts. */
RDCU_STATUS UsbCtlBiosRecord(RDCU_CTL *Ctl, RDCU_BIOS_RECORD *Out);
/* The deferred run (RdcuCtlDeferred): nothing after the close; else the
   core's poll when running and awake, the Clear TT Buffer's wake, the
   callbacks of the done list, the hubs detached by them, then the
   notices. Deferred context, the lock not held on entry; never beside
   itself (the host's rule). */
void    UsbCtlDeferred(USB_HC *Hc);
/* UsbCtlDeferred's poll and callbacks (usbxfer.c), and the callbacks
   alone of the done list (the release's), which take the lock */
void    UsbPollOne(USB_HC *Hc);
void    UsbXferRunDone(USB_HC *Hc);
/* The work entry's pass (RdcuCtlWork): the Clear TT Buffer requests, the
   root ports, the hubs, the notices; RDCU_WORK_IDLE, *NotBefore unused.
   With the cancel word set each of them sends nothing more (section 4,
   class B). */
RDCU_U32 UsbCtlWork(USB_HC *Hc, RDCU_U32 *NotBefore);
/* The stop (RdcuCtlStop; section 5.5): admission closed, Gone marking the
   controller removed and kept first; the core's Stop when it runs; for a
   controller removed, the fence (RdcuSvcBusMasterOff); RdcuSvcCtlStep at
   RDCU_STEP_HALTED; the retirement, proven when the halt was or the fence
   was made; every root port's device detached; the notices. TRUE when the
   halt was proven. */
BOOLEAN UsbCtlStop(USB_HC *Hc, BOOLEAN Gone);
void UsbCtlSleepMarks(USB_HC *Hc, UCHAR Mark);
void UsbCtlResumeDevices(USB_HC *Hc, ULONG Keep);
void UsbCtlWakeDevices(USB_HC *Hc);
BOOLEAN UsbCtlHaltEnter(USB_HC *Hc);
void UsbCtlHaltLeave(USB_HC *Hc);
RDCU_STATUS UsbCtlSleepFailed(USB_HC *Hc, int Error);
/* The retirement (section 5.5) between the halt and the detach: the
   core's Retire, then every transfer on a pipe of the controller's devices
   ended as aborted, but, Proven FALSE, one on client pages (Pfn) that was
   given to the core, which is held on USB_HC.KeptHead, Busy left 1. Asks
   nothing of the controller and never waits. */
void    UsbCtlRetire(USB_HC *Hc, BOOLEAN Proven);
/* RdcuCtlClose: the closed word by RdcuSvcAtomicXchg. Any context. */
void    UsbCtlClose(USB_HC *Hc);
/* The release's part (RdcuCtlRelease): the completions still queued run
   here, then the core's Release, then, the halt proven, every page of the
   pool and of the device slots back to the host; the state stays. */
void    UsbCtlRelease(USB_HC *Hc);
/* The notices of section 2 for the marks set since the last (DmaKept,
   Failed, Removed), each once, after the lock is let go. Any context but
   interrupt, no lock held. */
int     UsbCtlKeepRelease(USB_HC *Hc, int Status);
void    UsbCtlTell(USB_HC *Hc);
/* A status of the shared layer and the cores as the contract's (section
   6.3): USB_OK to USB_ERR_BUSY as they are, USB_ERR_DMAKEPT
   RDCU_E_FAILED, USB_ERR_NOBW RDCU_E_NOBW, USB_ERR_LOST RDCU_E_LOST,
   USB_ERR_FRAME RDCU_E_FRAME (design record 0063, step 2), any other
   RDCU_E_FAILED. Any context. */
RDCU_STATUS UsbCtlStatus(int R);
/* The pool's tables made at the create, its pages given back at a release
   whose halt was proven, its tables freed at the destroy (dmapool.c;
   section 5.6) */
int     UsbDmaCreate(USB_HC *Hc);
void    UsbDmaRelease(USB_HC *Hc);
ULONG   UsbDmaMark(USB_HC *Hc);
void    UsbDmaTrim(USB_HC *Hc, ULONG Mark);
void    UsbDmaDestroy(USB_HC *Hc);
/* The hubs detached, freed once their status transfer has been called
   back, or All at the release (usbhub.c). Work or deferred context, never
   beside a run of the controller's callbacks; no lock held. */
void    UsbHubReap(USB_HC *Hc, BOOLEAN All);
/* After the stop's retirement and detach: every device still in use, its
   release put off because its control wait was left with its transfer
   accepted (USB_DEV.SyncLeft), released (usbenum.c). Free each slot's kept
   control bounce when the stop allows DMA memory to be released. */
void    UsbDevForgetAll(USB_HC *Hc);

/*
 * The device layer (src/common/rdcudev.c; design record 0056, sections
 * 5.2, 6.3 and 6.5, step 7), the contract build alone.
 */
/* A client's setup packet, in the device's page beside the core's own at
   0 (question 1158) */
#define USB_DEV_SETUP_OFF   8
/* The entries a core's table names for its pipes and devices (rdcucore.h),
   each with the form, context and answers of the rdcuhost.h entry it is
   named after, the prefix UsbDl for Rdcu */
RDCU_STATUS UsbDlXferSubmit(RDCU_PIPE *Pipe, RDCU_XFER *Xfer);
RDCU_U32    UsbDlXferCancelRequest(RDCU_PIPE *Pipe);
RDCU_BOOL   UsbDlXferCancelOne(RDCU_PIPE *Pipe, RDCU_XFER *Xfer);
RDCU_STATUS UsbDlXferCancel(RDCU_PIPE *Pipe);
RDCU_STATUS UsbDlPipeClose(RDCU_PIPE *Pipe);
RDCU_STATUS UsbDlPipeReset(RDCU_PIPE *Pipe);
RDCU_U32    UsbDlDevControl(RDCU_DEV *Dev, const RDCU_U8 *Setup, RDCU_U32 Length, RDCU_U32 Policy,
                            RDCU_U32 *Bytes);
RDCU_U32    UsbDlDevControlData(RDCU_DEV *Dev, void *Buffer, RDCU_U32 Max);
RDCU_STATUS UsbDlDevInfo(RDCU_DEV *Dev, RDCU_DEV_INFO *Info);
RDCU_PIPE  *UsbDlDevPipe0(RDCU_DEV *Dev);
RDCU_STATUS UsbDlPipeOpen(RDCU_DEV *Dev, const RDCU_U8 *Endpoint, RDCU_PIPE **Pipe);
RDCU_STATUS UsbDlDevSelectAlt(RDCU_DEV *Dev, RDCU_U32 Interface, RDCU_U32 Alternate);
RDCU_STATUS UsbDlDevReset(RDCU_DEV *Dev, RDCU_U32 Kind);
/* RdcuDevSelectConfig for the shared layer's cores (design record 0071,
   section 10): the configuration a host selects replaces the one set at
   enumeration */
RDCU_STATUS UsbDlDevSelectConfig(RDCU_DEV *Dev, const RDCU_U8 *Config, RDCU_U32 Length,
                                 const RDCU_U8 *Select, RDCU_U32 Count);
/* The isochronous slice's entries (design record 0063, sections 4.2 and
   4.5, step 2), over UsbFrame and UsbIsoInfo: RDCU_E_NOT_SUPPLIED, nothing
   written, for a core whose HCD_OPS has no FrameRead. A core's table names
   them in its step 3u, 3o or 3e */
RDCU_STATUS UsbDlCtlFrame(RDCU_CTL *Ctl, RDCU_FRAME *Now);
RDCU_STATUS UsbDlPipeIsoInfo(RDCU_PIPE *Pipe, RDCU_ISO_INFO *Info);
/* USB_DEV.ResetStep (step 7's rest, question 1236): the gate closed for
   every entry of the device but those that only read, and passed by the
   host's cancels and closes inside Begin (BEGIN) and by its selects, opens
   and synchronous control transfers inside Restore (RESTORE); RUN passes
   none */
#define USB_DL_RESET_BEGIN      1
#define USB_DL_RESET_RUN        2
#define USB_DL_RESET_RESTORE    3
/* The interfaces whose alternate the device layer selects: those numbered
   below this (question 1237) */
#define USB_DL_ALT_MAX          32
/* A child of a hub detached and forgotten by its hub's port, which the
   hub's next service reads again as a new connection (usbhub.c; step 7's
   rest, question 1239). Work context, no lock held; may wait */
void    HubDropChild(USB_DEV *Dev);
/* UsbSubmit's parts, the lock held. UsbDlAdmit: 0, X to be given to the
   core now; 1, X to be held; USB_ERR_BUSY, a client's second transfer on a
   pipe of one transfer outside a cancel's gate (question 1157). A client's
   request numbered and put on its pipe's outstanding list when accepted
   (UsbDlAccept), taken off when the core refused it in the same hold
   (UsbDlRefused). A request held: on its pipe's held list, the pipe on the
   controller's list of pipes with a request held (UsbDlHold). A request
   given to the core, its client's setup packet copied first (UsbDlGive,
   the core's Submit's answer) */
int     UsbDlAdmit(USB_PIPE *Pipe, USB_XFER *X);
void    UsbDlAccept(USB_XFER *X);
void    UsbDlRefused(USB_XFER *X);
void    UsbDlHold(USB_XFER *X);
int     UsbDlGive(USB_XFER *X);
/* Every request held on Pipe ended as aborted, never the core's (from
   UsbCancelPipe). Work or deferred context, no lock held */
void    UsbDlEndHeld(USB_PIPE *Pipe);
/* The held requests of Pipe given to the core in the order accepted, when
   nothing holds them. A control pipe or a bulk or interrupt pipe without
   QueueOk gives one at a time. A queued bulk or interrupt pipe leaves a
   BUSY request at the head of the held list while a transfer is still in
   the core. Isochronous pipes give each. TRUE when one ended at once (refused
   by the core, or its device or controller gone), its callback then owed
   to a deferred run. The lock held; never waits */
BOOLEAN UsbDlFeed(USB_PIPE *Pipe);
/* A request the core holds instead of ending it (an unproven halt, a
   retention a core states): a client's off its pipe's outstanding list and
   held kept through rdcukept.c, TRUE; the core's own, FALSE, for the
   caller's own list. The lock held; never waits */
BOOLEAN UsbXferHold(USB_HC *Hc, USB_XFER *X);
/* The synchronous control transfer's time-out ends X alone: held, ended at
   once; given, the core's cancel of its pipe, then ended. TRUE when X had
   been given to the core. Work context, no lock held */
BOOLEAN UsbDlCancelOne(USB_XFER *X);
/* UsbControl's end: the default pipe's turn given back (USB_DEV.SyncTurn)
   and a client's request held behind it given to the core. Work context,
   no lock held */
void    UsbDlTurnEnd(USB_DEV *Dev);
/* The work entry's part: the hardware part of each request form's cancel
   owed. Work context, no lock held */
void    UsbDlWork(USB_HC *Hc);
/* The deferred run's part, after the poll: the held requests of each pipe
   listed given in turn, the kept transfers told, the pipes spent freed.
   Deferred context, no lock held */
void    UsbDlDeferred(USB_HC *Hc);
/* The start's part (the kept transfers' counts, the lists empty), the
   stop's (RdcuSvcKeptDone owed). Work context, no lock held. */
void    UsbDlStart(USB_HC *Hc);
/* Release: notices after completions, reaping after backend release proof.
   Work context, delivery drained, no lock held. */
void    UsbDlReleaseNotices(USB_HC *Hc);
void    UsbDlRelease(USB_HC *Hc);
/* The presentation (question 1161): from UsbClassArrival and
   UsbClassDetach. Work context, no lock held; may wait */
void    UsbDlArrival(USB_DEV *Dev);
void    UsbDlDetach(USB_DEV *Dev);
/* Whether a device slot not in use may be taken again (question 1162):
   its absence's ticket done and nothing of its default pipe outstanding,
   its free requests then freed. Work context, no lock held */
BOOLEAN UsbDlSlotFree(USB_HC *Hc, USB_DEV *Dev);

/* Device or slot changes: counter for user mode and an OS notification */
void    UsbNotifyChange(void);


#endif
