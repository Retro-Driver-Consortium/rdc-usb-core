/*
 * test_ehci_ctchip.c - the EHCI core's chip fixes, its take-over from the
 * firmware, the mode in which another driver serves its companion
 * controllers, and its hand-back to the firmware, on the fake host of the
 * contract (src/ehci/hcehci.c built with RDCU_ON_CONTRACT, through its
 * table RdcuCoreEhci and the front). These are the cases of the interim
 * seam's suites test_ehci_chip.c, test_ehci_handoff.c, test_ehci_mode.c
 * and test_bios_ehci.c (its EHCI firmware model) that test_ehci_ct.c does
 * not cover (design record 0056, section 13.4; release 2's task 2.3-2),
 * each written against the contract's entries: RdcuCtlStart for the chip
 * fixes' place and the take-over, RdcuCtlWork for the port poll,
 * RdcuCtlStop, RdcuCtlRelease and RdcuCtlBiosReturn; the chip fixes'
 * matrix calls EhciChipFixes on a created controller, as test_ehci_ct.c's
 * CasePciWriteResults does. docs/testing/seam-cases-ehcia.md lists the old
 * cases and where each is now.
 *
 * As test_x98_ehci.c does, it includes test_ehci_ct.c for its register
 * model (EHCI 1.0, sections 2.2 and 2.3), its fake host's configuration
 * space of the EHCI's own function, its runner and its helpers, and runs
 * only the cases below. Its own models:
 *
 * - Other functions' configuration space, read through the host's read of
 *   another function (RdcuSvcPciReadAt, led through this suite's own
 *   function before test_ehci_ct.c is included, which calls the fake's
 *   for its checks and then answers from the model): functions by bus,
 *   device and function, 256 bytes each, a function not there reading all
 *   ones. A function the host keeps from the core answers its identity as
 *   vendor FFFFh, device 0001h (the interim seam's OS_PCI_ID_HIDDEN, which
 *   the contract does not name: any identity that is not the SMBus
 *   function's), its header type truly, the rest all ones. Every read is
 *   counted, by function and by kind.
 * - The USB Legacy Support capability at 68h (EHCI 1.0, sections 2.1.7,
 *   2.1.8 and 5.1) in the fake's configuration space, kept by a write hook:
 *   USBLEGSUP with HC BIOS Owned (bit 16) and HC OS Owned (bit 24) written
 *   as bytes, USBLEGCTLSTS with its R/W enables (15:13, 5:0), its R/WC
 *   status (31:29; SMI on OS Ownership Change set by a change of OS Owned)
 *   and its RO shadow bits (21:16). A firmware that releases the controller
 *   when OS Owned is set, or never; that takes it back, on the SMI of OS
 *   Owned cleared with bit 13 set, and turns its decoding and bus mastering
 *   on. A capability of another ID may come before it. Every write of
 *   configuration space and of a register is kept in order.
 * - Three ports with N_CC 2 for the companion mode: Port Owner set by a
 *   write of one (the port then the companion's, writes to it ignored, no
 *   connection shown to the EHCI, a connect change set; section 4.2.2),
 *   Port Reset held while written set and ended when written clear, a full
 *   speed device's port not enabled after the reset, the port returned to
 *   the EHCI when its device leaves; CONFIGFLAG written 0 to 1 routing every
 *   port to the EHCI (section 4.2.1).
 *
 * Built with RDCU_ON_CONTRACT (scripts/test-usb.ps1).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#if !defined(_WIN32)
#define _XOPEN_SOURCE 600
#endif
#include "fakehost.h"

static RDCU_STATUS CcReadAt(RDCU_HOST *HostArg, RDCU_U32 Bus, RDCU_U32 Device, RDCU_U32 Function,
                            RDCU_U32 Offset, void *Buffer, RDCU_U32 Length, RDCU_U32 *Moved);

/* the core's reads of other functions come to the model */
#define RdcuSvcPciReadAt CcReadAt

#undef main
#define main ehci_ctchip_unused_main
#include "test_ehci_ct.c"
#undef main
#undef RdcuSvcPciReadAt
#ifdef RDCU_TEST_WRAPPED
#define main RdcuTestMain
#endif

/* this suite's checks name their case in brackets, so that an altered
   copy's judge reads the whole case name (tests/test-ehcia-seam-mutations.py);
   test_ehci_ct.c's own helpers keep their form */
#undef CHECK
#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL [%s] %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

/* ---- The log, as the core writes it ------------------------------------ */

static char CcLog[16384];
static size_t CcLogLen;

/* Any context, as UsbLog's tap */
static void CcTap(const char *Line)
{
    size_t n = strlen(Line);

    if (CcLogLen + n + 1 < sizeof(CcLog)) {
        memcpy(CcLog + CcLogLen, Line, n + 1);
        CcLogLen += n;
    }
}

static void CcLogOn(void)
{
    CcLog[0] = 0;
    CcLogLen = 0;
    UsbLogTap = CcTap;
    UsbDebugLevel = LOG_INFO;
    Settings[RDCU_SET_DEBUG_LEVEL].Value = LOG_INFO;
}

static ULONG CcCount(const char *Text)
{
    ULONG n = 0;
    const char *p = CcLog;

    while ((p = strstr(p, Text)) != NULL) {
        n++;
        p += strlen(Text);
    }
    return n;
}

/* ---- Other functions' configuration space --------------------------- */

#define CC_KEPT_ID      0x0001FFFFUL

typedef struct {
    RDCU_U32    Bus, Dev, Fn;
    int         Kept;
    RDCU_U8     Cfg[256];
    unsigned    Reads;
} CC_FN;

static CC_FN CcFn[16];
static int CcFns;
static unsigned CcReadAts;      /* every read of another function */
static unsigned CcIdReads;      /* of them, the four bytes at 0 */

static CC_FN *CcFind(RDCU_U32 Bus, RDCU_U32 Dev, RDCU_U32 Fn)
{
    int i;

    for (i = 0; i < CcFns; i++) {
        if (CcFn[i].Bus == Bus && CcFn[i].Dev == Dev && CcFn[i].Fn == Fn) {
            return &CcFn[i];
        }
    }
    return NULL;
}

static CC_FN *CcAdd(RDCU_U32 Bus, RDCU_U32 Dev, RDCU_U32 Fn, RDCU_U32 Id, RDCU_U32 Class, RDCU_U8 Rev,
                    RDCU_U8 Header)
{
    CC_FN *f = &CcFn[CcFns++];

    memset(f, 0, sizeof(*f));
    f->Bus = Bus;
    f->Dev = Dev;
    f->Fn = Fn;
    f->Cfg[0] = (RDCU_U8)Id;
    f->Cfg[1] = (RDCU_U8)(Id >> 8);
    f->Cfg[2] = (RDCU_U8)(Id >> 16);
    f->Cfg[3] = (RDCU_U8)(Id >> 24);
    f->Cfg[8] = Rev;
    f->Cfg[9] = (RDCU_U8)Class;
    f->Cfg[10] = (RDCU_U8)(Class >> 8);
    f->Cfg[11] = (RDCU_U8)(Class >> 16);
    f->Cfg[0x0E] = Header;
    return f;
}

/* Work context, as the service: the fake's own call for its checks, then
   the model's bytes */
static RDCU_STATUS CcReadAt(RDCU_HOST *HostArg, RDCU_U32 Bus, RDCU_U32 Device, RDCU_U32 Function,
                            RDCU_U32 Offset, void *Buffer, RDCU_U32 Length, RDCU_U32 *Moved)
{
    RDCU_STATUS r = RdcuSvcPciReadAt(HostArg, Bus, Device, Function, Offset, Buffer, Length, Moved);
    CC_FN *f = CcFind(Bus, Device, Function);
    RDCU_U8 *b = (RDCU_U8 *)Buffer;
    RDCU_U32 i;

    CcReadAts++;
    if (Offset == 0 && Length == 4) {
        CcIdReads++;
    }
    if (r != RDCU_OK || f == NULL) {
        return r;
    }
    f->Reads++;
    for (i = 0; i < Length; i++) {
        RDCU_U32 at = (Offset + i) & 0xFF;
        if (!f->Kept) {
            b[i] = f->Cfg[at];
        } else if (at < 4) {
            b[i] = (RDCU_U8)(CC_KEPT_ID >> (8 * at));
        } else if (at == 0x0E) {
            b[i] = f->Cfg[0x0E];
        } else {
            b[i] = 0xFF;
        }
    }
    return r;
}

/* ---- The write log, configuration space and registers ----------------- */

typedef struct {
    char        What;           /* 'C' configuration space, 'M' a register */
    RDCU_U32    Off;            /* the offset in the space, the register's in the window */
    RDCU_U32    Len;
    RDCU_U32    Val;            /* the bytes written */
    unsigned    Reads;          /* the fake's configuration reads by then */
} CC_EV;

static CC_EV CcEv[512];
static int CcNEv;

static void CcEvAdd(char What, RDCU_U32 Off, RDCU_U32 Len, RDCU_U32 Val)
{
    if (CcNEv < (int)(sizeof(CcEv) / sizeof(CcEv[0]))) {
        CcEv[CcNEv].What = What;
        CcEv[CcNEv].Off = Off;
        CcEv[CcNEv].Len = Len;
        CcEv[CcNEv].Val = Val;
        CcEv[CcNEv].Reads = Host.PciReads;
        CcNEv++;
    }
}

/* the first event from From of What at Off, Val as given unless Any; -1 none */
static int CcFindEv(int From, char What, RDCU_U32 Off, RDCU_U32 Val, int Any)
{
    int i;

    for (i = From; i < CcNEv; i++) {
        if (CcEv[i].What == What && CcEv[i].Off == Off && (Any || CcEv[i].Val == Val)) {
            return i;
        }
    }
    return -1;
}

/* writes of configuration space from From that touch [Lo, Hi] */
static int CcCfgWritesIn(int From, RDCU_U32 Lo, RDCU_U32 Hi)
{
    int i, n = 0;

    for (i = From; i < CcNEv; i++) {
        if (CcEv[i].What == 'C' && CcEv[i].Off <= Hi && CcEv[i].Off + CcEv[i].Len > Lo) {
            n++;
        }
    }
    return n;
}

/* ---- The legacy support capability and its firmware ------------------ */

#define CC_LEG          0x68
#define CC_OTHER        0x60

static int CcFwReleases;        /* the firmware releases the controller when OS Owned is set */
static int CcFwTakes;           /* and takes it back on the SMI of OS Owned cleared */
static int CcSmis;
static int CcOfferAt;           /* the event that cleared OS Owned; -1 none */
static RDCU_U8 CcLegBios, CcLegOs, CcLegNext;
static RDCU_U32 CcLegEn;        /* USBLEGCTLSTS 15:13, 5:0 */
static RDCU_U32 CcLegSts;       /* its 31:29 */
static int CcLegGoneAtOs;       /* USBLEGSUP reads all ones while OS Owned is set */
static int CcCtlDead;           /* USBLEGCTLSTS reads all ones */
static int CcCmdDead;           /* the Command register reads all ones */
static int CcOther;             /* a capability of another ID at 60h, before the legacy one */
static int CcCtlWrites;         /* writes of USBLEGCTLSTS */
static int CcCtlBeforeRelease;  /* BIOS Owned still set at a write of USBLEGCTLSTS */

static void CcLegSync(RDCU_HOST *H)
{
    if (CcOther) {
        H->Pci[CC_OTHER] = 0x0A;
        H->Pci[CC_OTHER + 1] = CC_LEG;
        H->Pci[CC_OTHER + 2] = 0;
        H->Pci[CC_OTHER + 3] = 0;
    }
    H->Pci[CC_LEG] = 0x01;
    H->Pci[CC_LEG + 1] = CcLegNext;
    H->Pci[CC_LEG + 2] = CcLegBios;
    H->Pci[CC_LEG + 3] = CcLegOs;
    if (CcLegGoneAtOs && CcLegOs) {
        memset(H->Pci + CC_LEG, 0xFF, 4);
    }
    H->Pci[CC_LEG + 4] = (RDCU_U8)CcLegEn;
    H->Pci[CC_LEG + 5] = (RDCU_U8)(CcLegEn >> 8);
    H->Pci[CC_LEG + 6] = 0x05;
    H->Pci[CC_LEG + 7] = (RDCU_U8)(CcLegSts >> 24);
    if (CcCtlDead) {
        memset(H->Pci + CC_LEG + 4, 0xFF, 4);
    }
    if (CcCmdDead) {
        H->Pci[4] = 0xFF;
        H->Pci[5] = 0xFF;
    }
}

/* Work context, in the fake's PCI write, after the bytes were stored */
static void CcPciSeen(RDCU_HOST *H, RDCU_U32 Off, RDCU_U32 Len)
{
    RDCU_U32 v = 0;
    RDCU_U32 i;

    for (i = 0; i < Len && i < 4; i++) {
        v |= (RDCU_U32)H->Pci[Off + i] << (8 * i);
    }
    CcEvAdd('C', Off, Len, v);
    if (Off <= CC_LEG + 2 && Off + Len > CC_LEG + 2) {
        CcLegBios = (RDCU_U8)(H->Pci[CC_LEG + 2] & 1);
    }
    if (Off <= CC_LEG + 3 && Off + Len > CC_LEG + 3) {
        RDCU_U8 os = (RDCU_U8)(H->Pci[CC_LEG + 3] & 1);

        if (os != CcLegOs) {
            CcLegSts |= 1UL << 29;
            if (!os) {
                CcOfferAt = CcNEv - 1;
                if ((CcLegEn & 0x2000) && CcFwTakes) {
                    /* the firmware's SMI: it takes the controller back */
                    CcSmis++;
                    CcLegBios = 1;
                    H->Pci[4] = (RDCU_U8)(H->Pci[4] | 0x06);
                }
            }
            CcLegOs = os;
        }
        if (os && CcLegBios && CcFwReleases) {
            CcLegBios = 0;
        }
    }
    if (Off == CC_LEG + 4) {
        CcCtlWrites++;
        if (CcLegBios) {
            CcCtlBeforeRelease = 1;
        }
        if (Len == 4) {
            CcLegEn = v & 0x0000E03FUL;
            CcLegSts &= ~(v & 0xE0000000UL);
        }
    }
    CcLegSync(H);
}

/* the firmware's state as at boot: Owned the BIOS owning the controller,
   Enables its USBLEGCTLSTS enables, Cap the capability there */
static void CcLegInit(int Owned, RDCU_U32 Enables, int Cap)
{
    CcFwReleases = 1;
    CcFwTakes = 1;
    CcSmis = 0;
    CcOfferAt = -1;
    CcLegBios = (RDCU_U8)(Owned ? 1 : 0);
    CcLegOs = 0;
    CcLegNext = 0;
    CcLegEn = Enables;
    CcLegSts = 0;
    CcLegGoneAtOs = CcCtlDead = CcCmdDead = CcOther = 0;
    CcCtlWrites = CcCtlBeforeRelease = 0;
    Hccp = Cap ? (RDCU_U32)CC_LEG << 8 : 0;
    if (Cap) {
        CcLegSync(&Host);
    }
    FhPciWriteHook = CcPciSeen;
}

/* ---- Registers: the write log, the hand-back's faults, three ports ----- */

#define CC_NPORTS       3
#define CC_LOW          1
#define CC_FULL         2

typedef struct {
    int     Kind;               /* 0 none, CC_LOW, CC_FULL */
    int     Owner;
    int     Reset;
    int     Enabled;
    int     Csc;
    int     Writes;
    char    Events[8];          /* 'R' reset set, 'E' reset ended, 'O' owner set */
} CC_PORT;

static int CcMode;              /* the three-port model with N_CC 2 */
static CC_PORT CcPort[CC_NPORTS + 1];
static char CcHandOrder[8];
static RDCU_U32 CcCfgLast;
static int CcCfgAfterHalt;
static int CcSlowReset;         /* HCRESET reads set until the tenth read of USBCMD */
static int CcResetReads;
static int CcResetWritten;
static int CcHaltedAtReset;     /* HCHalted as the HCRESET write found it; -1 none */
static int CcDeadOp;            /* USBCMD and USBSTS read all ones */
static int CcCapLenDead;        /* CAPLENGTH alone reads all ones */
static int CcGoneAtReset;       /* USBCMD reads all ones once HCRESET is written */
static unsigned CcRegReads;

static RDCU_U32 CcPortRead(int N)
{
    CC_PORT *p = &CcPort[N];
    RDCU_U32 v = PORT_PP;

    /* a port the companion owns shows the EHCI no device (EHCI 1.0, section
       4.2.2) */
    if (p->Kind != 0 && !p->Owner) {
        v |= PORT_CCS;
        v |= (p->Kind == CC_LOW) ? PORT_LS_K : 0x00000800UL;
    }
    if (p->Owner) v |= PORT_OWNER;
    if (p->Csc) v |= PORT_CSC;
    if (p->Reset) v |= PORT_PR;
    if (p->Enabled) v |= PORT_PED;
    return v;
}

static void CcPortWrite(int N, RDCU_U32 Val)
{
    CC_PORT *p = &CcPort[N];
    size_t l = strlen(p->Events);

    p->Writes++;
    if (p->Owner) {
        return;
    }
    if (Val & PORT_CSC) {
        p->Csc = 0;
    }
    if ((Val & PORT_PR) && !p->Reset) {
        p->Reset = 1;
        p->Enabled = 0;
        p->Events[l] = 'R';
    } else if (!(Val & PORT_PR) && p->Reset) {
        p->Reset = 0;
        p->Enabled = 0;
        p->Events[l] = 'E';
    }
    l = strlen(p->Events);
    if (Val & PORT_OWNER) {
        p->Owner = 1;
        p->Csc = 1;
        p->Events[l] = 'O';
        CcHandOrder[strlen(CcHandOrder)] = (char)('0' + N);
    }
}

static int CcPortWrites(void)
{
    int i, n = 0;

    for (i = 1; i <= CC_NPORTS; i++) {
        n += CcPort[i].Writes;
    }
    return n;
}

/* Register model, any context */
static RDCU_U32 CcRead(volatile void *Base, RDCU_U32 Offset, int Width)
{
    RDCU_U32 off = (RDCU_U32)((volatile RDCU_U8 *)Base + Offset - Win);
    RDCU_U32 v;

    CcRegReads++;
    if (CcCapLenDead && off == 0 && Width == 1 && !Gone) {
        (void)ModelRead(Base, Offset, Width);
        return 0xFF;
    }
    if ((CcDeadOp && (off == OPB + EOP_USBCMD || off == OPB + EOP_USBSTS)) ||
        (CcGoneAtReset && CcResetWritten && off == OPB + EOP_USBCMD)) {
        return 0xFFFFFFFFUL;
    }
    if (CcMode && !Gone) {
        if (off == 4) {
            (void)ModelRead(Base, Offset, Width);
            return 0x00002003UL;                /* N_CC 2, three ports, no port power control */
        }
        if (off >= OPB + 0x44 && off < OPB + 0x44 + 4 * CC_NPORTS) {
            (void)ModelRead(Base, Offset, Width);
            return CcPortRead((int)((off - OPB - 0x44) / 4) + 1);
        }
    }
    v = ModelRead(Base, Offset, Width);
    if (off == OPB + EOP_USBCMD && CcResetReads > 0 && !Gone) {
        if (--CcResetReads > 0) {
            v |= CMD_HCRESET;
        }
    }
    return v;
}

/* Register model, any context */
static void CcWrite(volatile void *Base, RDCU_U32 Offset, int Width, RDCU_U32 Value)
{
    RDCU_U32 off = (RDCU_U32)((volatile RDCU_U8 *)Base + Offset - Win);

    CcEvAdd('M', off, (RDCU_U32)Width, Value);
    if (off == OPB + EOP_USBCMD && (Value & CMD_HCRESET)) {
        CcHaltedAtReset = (Sts & STS_HALTED) != 0;
        CcResetWritten = 1;
        if (CcSlowReset) {
            CcResetReads = 10;
        }
    }
    if (CcMode && !Gone) {
        if (off == OPB + EOP_CONFIGFLAG) {
            /* CONFIGFLAG 0 to 1 routes every port to the EHCI (EHCI 1.0,
               section 4.2.1) */
            if ((Value & 1) && !(CfgFlag & 1)) {
                int n;
                for (n = 1; n <= CC_NPORTS; n++) {
                    CcPort[n].Owner = 0;
                }
            }
            CcCfgLast = Value;
            CcCfgAfterHalt = !(Cmd & CMD_RS);
        } else if (off >= OPB + 0x44 && off < OPB + 0x44 + 4 * CC_NPORTS) {
            RegAll++;
            CcPortWrite((int)((off - OPB - 0x44) / 4) + 1, Value);
            return;
        }
    }
    ModelWrite(Base, Offset, Width, Value);
}

/* ---- A case ------------------------------------------------------------ */

/* a fresh fake, model and controller, with this suite's models in place */
static void CcFresh(const char *Name, RDCU_U32 Vendor, RDCU_U32 Device)
{
    Fresh(Name, Vendor, Device);
    FhRegRead = CcRead;
    FhRegWrite = CcWrite;
    FhPciWriteHook = CcPciSeen;
    Host.ReadAtBdf = 0xFFFFFFFFUL;          /* no function of the fake's own */
    CcFns = 0;
    CcReadAts = CcIdReads = 0;
    CcNEv = 0;
    CcRegReads = 0;
    CcMode = 0;
    memset(CcPort, 0, sizeof(CcPort));
    memset(CcHandOrder, 0, sizeof(CcHandOrder));
    CcCfgLast = 0;
    CcCfgAfterHalt = 0;
    CcSlowReset = CcResetReads = CcResetWritten = 0;
    CcHaltedAtReset = -1;
    CcDeadOp = CcCapLenDead = CcGoneAtReset = 0;
    CcLegInit(0, 0, 0);
    CcLogOn();
}

static int CcIsClosed;           /* closed and released since the last start */

/* the start through the table, as StartIt makes it */
static RDCU_STATUS CcStart(void)
{
    CcIsClosed = 0;
    return StartIt();
}

/* the close and the release after a stop, the host's order */
static void CcClosed(void)
{
    RdcuCoreEhci.CtlClose(Ctl);
    RdcuCoreEhci.CtlRelease(Ctl);
    CcIsClosed = 1;
}

/* the case's end: the close and the release where not made, the destroy */
static void CcEnd(void)
{
    UsbLogTap = NULL;
    FhPciWriteHook = NULL;
    if (Ctl != RDCU_NULL && CcIsClosed) {
        RdcuCoreEhci.CtlDestroy(Ctl);
        Ctl = RDCU_NULL;
        Hc = NULL;
        E = NULL;
    } else if (Ctl != RDCU_NULL) {
        EndIt();
    }
    CcIsClosed = 0;
    NoViolation();
}

/* ---- The chip fixes (design record 0020) ------------------------------ */

#define ID_SB600_EHCI   0x43861002UL
#define ID_SB700_EHCI   0x43961002UL
#define ID_SMBUS        0x43851002UL
#define ID_VT6212       0x31041106UL

static unsigned CcReads0, CcWrites0;

/* a created controller of identity Id and revision Rev, its settings as
   latched: the SMBus revision not answered, bus 0 only */
static void CcChip(const char *Name, RDCU_U32 Id, RDCU_U8 Rev)
{
    CcFresh(Name, Id & 0xFFFF, Id >> 16);
    Hc->VendorId = (RDCU_U16)Id;
    Hc->DeviceId = (RDCU_U16)(Id >> 16);
    Host.Pci[8] = Rev;
    Hc->Set[RDCU_SET_AMD_SMBUS_REV] = 0xFFFFFFFFUL;
    Hc->Set[RDCU_SET_MAX_PCI_BUS] = 0;
    CcReads0 = Host.PciReads;
    CcWrites0 = Host.PciWrites;
}

static unsigned CcCfgReads(void)
{
    return Host.PciReads - CcReads0;
}

static unsigned CcCfgWrites(void)
{
    return Host.PciWrites - CcWrites0;
}

/* an SB700's EHCI with the SMBus function at 00:14.0 of revision Rev */
static void CcSb700(const char *Name, RDCU_U8 Rev, int Fixed)
{
    CcChip(Name, ID_SB700_EHCI, 0x00);
    Host.Pci[0x53] = 0x40;
    CcAdd(0, 0x14, 0, ID_SMBUS, 0x0C0500UL, Rev, 0x80);
    EhciChipFixes(Hc);
    if (Fixed) {
        CHECK(Host.Pci[0x53] == 0x48 && CcCfgWrites() == 1, "53h bit 3 set, bit 6 kept, one write");
        CHECK(CcCount("ehci: AMD SB600/SB700 fix, configuration 53h bit 3 set (was 40)\n") == 1, "logged once");
    } else {
        CHECK(Host.Pci[0x53] == 0x40 && CcCfgWrites() == 0, "nothing written");
        CHECK(CcCount("SB600") == 0, "nothing logged");
    }
    CHECK(CcIdReads == 0x14 + 1 && CcFind(0, 0x14, 0)->Reads == 2,
          "the scan stops at the SMBus function, 00:14.0, read at its identity and revision");
    CcEnd();
}

/* a VT6212 of revision Rev with 4Bh as given */
static void CcVia(const char *Name, RDCU_U8 Rev, RDCU_U8 B4b)
{
    CcChip(Name, ID_VT6212, Rev);
    Host.Pci[0x4B] = B4b;
    EhciChipFixes(Hc);
}

static void CcBeside(const char *Name, RDCU_U32 Id)
{
    CcChip(Name, Id, 0x60);
    CcAdd(0, 0x14, 0, ID_SMBUS, 0x0C0500UL, 0x3B, 0x80);
    EhciChipFixes(Hc);
    CHECK(CcCfgReads() == 0 && CcCfgWrites() == 0 && CcReadAts == 0, "no configuration access");
    CHECK(CcLog[0] == 0, "nothing logged");
    CcEnd();
}

static void CaseChipMatrix(void)
{
    CcChip("SB600 1002:4386", ID_SB600_EHCI, 0x00);
    Host.Pci[0x53] = 0x41;
    EhciChipFixes(Hc);
    CHECK(Host.Pci[0x53] == 0x49, "53h bit 3 set, bits 0 and 6 kept");
    CHECK(CcCfgReads() == 1 && CcCfgWrites() == 1 && CcFindEv(0, 'C', 0x53, 0x49, 0) == 0 && CcNEv == 1,
          "one read and one write of the byte");
    CHECK(CcReadAts == 0, "no SMBus function looked for");
    CHECK(CcCount("ehci: AMD SB600/SB700 fix, configuration 53h bit 3 set (was 41)\n") == 1, "logged once");
    CcEnd();

    CcChip("SB600 1002:4386, bit 3 already set", ID_SB600_EHCI, 0x00);
    Host.Pci[0x53] = 0x08;
    EhciChipFixes(Hc);
    CHECK(Host.Pci[0x53] == 0x08 && CcCfgWrites() == 1 && CcFindEv(0, 'C', 0x53, 0x08, 0) == 0,
          "written again, unchanged, as WINUSB writes it");
    CHECK(CcCount("53h bit 3 set (was 08)") == 1, "logged");
    CcEnd();

    CcSb700("SB700 1002:4396, SMBus revision 3Bh", 0x3B, 1);
    /* WINUSB's 3Bh joined with Linux's 10h-1Fh and 3Ah-3Bh (record 0020,
       question 1): each edge inside and outside */
    CcSb700("SB700 1002:4396, SMBus revision 3Ah", 0x3A, 1);
    CcSb700("SB700 1002:4396, SMBus revision 10h", 0x10, 1);
    CcSb700("SB700 1002:4396, SMBus revision 1Fh", 0x1F, 1);
    CcSb700("SB700 1002:4396, SMBus revision 39h", 0x39, 0);
    CcSb700("SB700 1002:4396, SMBus revision 3Ch", 0x3C, 0);
    CcSb700("SB700 1002:4396, SMBus revision 0Fh", 0x0F, 0);
    CcSb700("SB700 1002:4396, SMBus revision 20h", 0x20, 0);
    CcSb700("SB700 1002:4396, SMBus revision 30h", 0x30, 0);
    CcSb700("SB700 1002:4396, SMBus revision 40h", 0x40, 0);
    CcSb700("SB700 1002:4396, SMBus revision 00h", 0x00, 0);

    CcChip("SB700 1002:4396, no SMBus function, RdcUsbMaxPciBus at its default", ID_SB700_EHCI, 0x00);
    Hc->Set[RDCU_SET_MAX_PCI_BUS] = RDCU_SET_MAX_PCI_BUS_DEFAULT;
    EhciChipFixes(Hc);
    CHECK(CcCfgWrites() == 0 && Host.Pci[0x53] == 0, "nothing written");
    /* 256 buses of 32 devices, each ended by its function 0 */
    CHECK(CcIdReads == 8192U && CcReadAts == 8192U, "every bus scanned: 8,192 identity reads, nothing else");
    CHECK(CcCount("SB600") == 0, "nothing logged");
    CcEnd();

    /* the revision given by the host (design record 0040, section 3): no
       scan, the SMBus function never read, even where the scan would find
       another revision or none */
    CcChip("SB700 1002:4396, SMBus revision 3Bh given by the host", ID_SB700_EHCI, 0x00);
    Hc->Set[RDCU_SET_AMD_SMBUS_REV] = 0x3B;
    CcAdd(0, 0x14, 0, ID_SMBUS, 0x0C0500UL, 0x40, 0x80);
    EhciChipFixes(Hc);
    CHECK(Host.Pci[0x53] == 0x08 && CcCfgWrites() == 1, "53h bit 3 set by the given revision");
    CHECK(CcReadAts == 0 && CcFind(0, 0x14, 0)->Reads == 0, "no scan, the SMBus function not read");
    CHECK(CcCount("ehci: SMBus revision 3b given by the host\n") == 1, "logged once");
    CcEnd();

    CcChip("SB700 1002:4396, SMBus revision 40h given by the host", ID_SB700_EHCI, 0x00);
    Hc->Set[RDCU_SET_AMD_SMBUS_REV] = 0x40;
    CcAdd(0, 0x14, 0, ID_SMBUS, 0x0C0500UL, 0x3B, 0x80);
    EhciChipFixes(Hc);
    CHECK(Host.Pci[0x53] == 0 && CcCfgWrites() == 0, "not fixed: the host's answer stands over the scan's");
    CHECK(CcReadAts == 0, "no scan");
    CcEnd();

    CcChip("SB700 1002:4396, no SMBus function, as the host says", ID_SB700_EHCI, 0x00);
    Hc->Set[RDCU_SET_AMD_SMBUS_REV] = 0;
    Hc->Set[RDCU_SET_MAX_PCI_BUS] = RDCU_SET_MAX_PCI_BUS_DEFAULT;
    EhciChipFixes(Hc);
    CHECK(Host.Pci[0x53] == 0 && CcCfgWrites() == 0, "not fixed");
    CHECK(CcReadAts == 0 && CcCfgReads() == 0, "no scan: none of the 8,192 identity reads");
    CcEnd();

    CcChip("SB700 1002:4396, revision 10h given, the SMBus function kept by the host", ID_SB700_EHCI, 0x00);
    Hc->Set[RDCU_SET_AMD_SMBUS_REV] = 0x10;
    CcAdd(0, 0x14, 0, ID_SMBUS, 0x0C0500UL, 0x10, 0x80)->Kept = 1;
    EhciChipFixes(Hc);
    CHECK(Host.Pci[0x53] == 0x08, "fixed although the scan could not see the function");
    CcEnd();

    CcChip("SB700 1002:4396, an answer above FFh", ID_SB700_EHCI, 0x00);
    Hc->Set[RDCU_SET_AMD_SMBUS_REV] = 0x100;
    CcAdd(0, 0x14, 0, ID_SMBUS, 0x0C0500UL, 0x3B, 0x80);
    EhciChipFixes(Hc);
    CHECK(Host.Pci[0x53] == 0x08 && CcIdReads == 0x14 + 1, "not an answer: the scan made, the function found");
    CHECK(CcCount("given by the host") == 0, "nothing logged of it");
    CcEnd();

    /* the given revision is the SB700's alone: a 1002:4386 and a VT6212
       read no other function and log nothing of it */
    CcChip("SB600 1002:4386 and VT6212: the given revision not used", ID_SB600_EHCI, 0x00);
    Hc->Set[RDCU_SET_AMD_SMBUS_REV] = 0x3B;
    EhciChipFixes(Hc);
    CHECK(Host.Pci[0x53] == 0x08 && CcReadAts == 0 && CcCount("given by the host") == 0,
          "1002:4386 fixed with no SMBus revision used");
    CcEnd();
    CcChip("VT6212 revision 60h, the given revision not used", ID_VT6212, 0x60);
    Hc->Set[RDCU_SET_AMD_SMBUS_REV] = 0x3B;
    EhciChipFixes(Hc);
    CHECK(CcReadAts == 0 && CcCount("given by the host") == 0, "not used");
    CcEnd();

    CcChip("SB700 1002:4396, SMBus on bus 3", ID_SB700_EHCI, 0x00);
    Hc->Set[RDCU_SET_MAX_PCI_BUS] = 3;
    CcAdd(3, 0, 0, ID_SMBUS, 0x0C0500UL, 0x3B, 0x00);
    EhciChipFixes(Hc);
    CHECK(Host.Pci[0x53] == 0x08, "found on bus 3, 53h bit 3 set");
    CcEnd();

    CcChip("SB700 1002:4396, SMBus on bus 3, RdcUsbMaxPciBus 2", ID_SB700_EHCI, 0x00);
    Hc->Set[RDCU_SET_MAX_PCI_BUS] = 2;
    CcAdd(3, 0, 0, ID_SMBUS, 0x0C0500UL, 0x3B, 0x00);
    EhciChipFixes(Hc);
    CHECK(Host.Pci[0x53] == 0 && CcCfgWrites() == 0 && CcFind(3, 0, 0)->Reads == 0, "bus 3 not read, nothing written");
    CcEnd();

    CcChip("SB700 1002:4396, SMBus function kept by the host", ID_SB700_EHCI, 0x00);
    CcAdd(0, 0x14, 0, ID_SMBUS, 0x0C0500UL, 0x3B, 0x80)->Kept = 1;
    CcAdd(0, 0x14, 1, 0x43901002UL, 0x010180UL, 0x00, 0x80);
    EhciChipFixes(Hc);
    CHECK(Host.Pci[0x53] == 0 && CcCfgWrites() == 0, "passed over, nothing written");
    CHECK(CcFind(0, 0x14, 0)->Reads == 2, "read at its identity and header type only");
    CHECK(CcFind(0, 0x14, 1)->Reads == 1, "its device's function 1 still visited");
    CcEnd();

    CcChip("SB700 1002:4396, SMBus at function 3 beside a kept function 0", ID_SB700_EHCI, 0x00);
    CcAdd(0, 0x14, 0, 0x43841002UL, 0x060400UL, 0x00, 0x80)->Kept = 1;
    CcAdd(0, 0x14, 3, ID_SMBUS, 0x0C0500UL, 0x3B, 0x80);
    EhciChipFixes(Hc);
    CHECK(Host.Pci[0x53] == 0x08, "found at function 3, 53h bit 3 set");
    CcEnd();

    CcChip("SB700 1002:4396, an alias at function 3 of a single-function device", ID_SB700_EHCI, 0x00);
    CcAdd(0, 0x14, 0, 0x43841002UL, 0x060400UL, 0x00, 0x00);
    CcAdd(0, 0x14, 3, ID_SMBUS, 0x0C0500UL, 0x3B, 0x00);
    EhciChipFixes(Hc);
    CHECK(Host.Pci[0x53] == 0 && CcFind(0, 0x14, 3)->Reads == 0, "functions 1 to 7 of a single-function device not read");
    CcEnd();

    CcVia("VT6212 revision 60h", 0x60, 0x01);
    CHECK(Host.Pci[0x4B] == 0x21 && CcFindEv(0, 'C', 0x4B, 0x21, 0) == 0 && CcNEv == 1, "4Bh bit 5 set, bit 0 kept");
    CHECK(CcCfgReads() == 2 && CcCfgWrites() == 1, "the revision and 4Bh read, 4Bh written");
    CHECK(CcCount("ehci: VIA VT6212 fix, configuration 4Bh bit 5 set (was 01)\n") == 1, "logged once");
    CcEnd();
    CcVia("VT6212 revision 65h", 0x65, 0xC0);
    CHECK(Host.Pci[0x4B] == 0xE0 && CcCfgWrites() == 1, "4Bh bit 5 set, bits 6 and 7 kept");
    CcEnd();
    CcVia("VT6212 revision 6Fh", 0x6F, 0x00);
    CHECK(Host.Pci[0x4B] == 0x20 && CcCfgWrites() == 1, "4Bh bit 5 set");
    CcEnd();
    CcVia("VT6212, bit 5 already set", 0x62, 0x24);
    CHECK(Host.Pci[0x4B] == 0x24 && CcCfgWrites() == 0, "nothing written");
    CHECK(CcCount("ehci: VIA VT6212 fix, configuration 4Bh bit 5 already set (24)\n") == 1, "logged so");
    CcEnd();
    CcVia("VT6212 revision 5Fh", 0x5F, 0x00);
    CHECK(Host.Pci[0x4B] == 0 && CcCfgReads() == 1 && CcCfgWrites() == 0 && CcLog[0] == 0, "only the revision read");
    CcEnd();
    CcVia("VT6212 revision 70h", 0x70, 0x00);
    CHECK(Host.Pci[0x4B] == 0 && CcCfgReads() == 1 && CcCfgWrites() == 0 && CcLog[0] == 0, "only the revision read");
    CcEnd();
    CcVia("VT6212 revision 00h", 0x00, 0x00);
    CHECK(Host.Pci[0x4B] == 0 && CcCfgReads() == 1 && CcCfgWrites() == 0 && CcLog[0] == 0, "only the revision read");
    CcEnd();

    CcBeside("1002:4387", 0x43871002UL);
    CcBeside("1106:3038", 0x30381106UL);
    CcBeside("8086:293A", 0x293A8086UL);
    /* 1022:7463, the AMD-8111's EHCI, is refused at the create (test_ehci_ct.c,
       CaseCreate), so no fix is reached for it */
    CcBeside("1106:4386", 0x43861106UL);
}

/* the first event of the fix's write (at 53h or 4Bh) and of the
   take-over's (OS Owned, 6Bh), and the first register write */
static void CcFixFirst(RDCU_U32 FixOff)
{
    int fix = CcFindEv(0, 'C', FixOff, 0, 1);
    int own = CcFindEv(0, 'C', CC_LEG + 3, 0, 1);
    int reg = CcFindEv(0, 'M', OPB + EOP_USBINTR, 0, 1);
    int i, first = -1;

    for (i = 0; i < CcNEv; i++) {
        if (CcEv[i].What == 'M') {
            first = i;
            break;
        }
    }
    CHECK(fix >= 0 && own >= 0 && first >= 0 && reg >= 0, "the fix, the hand-off and the start seen");
    CHECK(fix >= 0 && own > fix && CcEv[own].Reads - CcEv[fix].Reads == 1,
          "the fix before the BIOS hand-off: only the hand-off's read of USBLEGSUP between them");
    CHECK(fix >= 0 && first > fix, "the fix before any register write");
}

static void CaseChipStart(void)
{
    unsigned reads, writes;

    CcFresh("EhciStart on an SB600", 0x1002, 0x4386);
    CcLegInit(0, 0, 1);
    Host.Pci[0x53] = 0x00;
    CHECK(CcStart() == RDCU_OK && Hc->Running, "started");
    CHECK(Host.Pci[0x53] == 0x08, "53h bit 3 set");
    CcFixFirst(0x53);
    CHECK(CcCount("SB600/SB700 fix") == 1, "logged once");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stopped");
    CcClosed();
    CHECK(FhDmaLive == 0 && !Hc->DmaKept, "released");
    CcEnd();

    CcFresh("EhciStart on a VT6212, started again", 0x1106, 0x3104);
    CcLegInit(0, 0, 1);
    Host.Pci[8] = 0x61;
    CHECK(CcStart() == RDCU_OK && Host.Pci[0x4B] == 0x20, "started, 4Bh bit 5 set");
    CcFixFirst(0x4B);
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stopped");
    CcClosed();
    CHECK(FhDmaLive == 0, "released");
    CHECK(CcStart() == RDCU_OK && Host.Pci[0x4B] == 0x20, "started again, the bit still set");
    CHECK(CcCount("4Bh bit 5 already set (20)") == 1, "the second start finds it set");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stopped");
    CcClosed();
    CHECK(FhDmaLive == 0, "released");
    CcEnd();

    CcFresh("EhciStart on an SB600 reading all ones", 0x1002, 0x4386);
    CcLegInit(0, 0, 1);
    Host.Pci[0x53] = 0x00;
    Gone = 1;
    reads = Host.PciReads;
    writes = Host.PciWrites;
    CHECK(CcStart() == RDCU_E_GONE, "refused");
    CHECK(Host.PciReads == reads && Host.PciWrites == writes && Host.Pci[0x53] == 0 && CcCount(" fix") == 0,
          "no fix, no configuration access");
    CcEnd();
}

/* ---- The take-over (design record 0017) --------------------------------- */

static void CcTakeOver(const char *Name, RDCU_U32 Enables, int Releases)
{
    CcFresh(Name, 0x8086, 0x293A);
    CcLegInit(1, Enables, 1);
    CcFwReleases = Releases;
}

static void CaseTakeOver(void)
{
    int own, ctl;

    CcTakeOver("the BIOS's enables with bit 13 set", 0x0000E03FUL, 1);
    CHECK(CcStart() == RDCU_OK, "started");
    CHECK(CcLegOs && !CcLegBios, "the exchange made");
    own = CcFindEv(0, 'C', CC_LEG + 3, 1, 0);
    ctl = CcFindEv(0, 'C', CC_LEG + 4, 0, 1);
    CHECK(CcCtlWrites == 1 && CcCfgWritesIn(0, CC_LEG + 4, CC_LEG + 7) == 1 && ctl >= 0 && CcEv[ctl].Len == 4,
          "one 4-byte write of USBLEGCTLSTS");
    CHECK(own >= 0 && ctl > own && !CcCtlBeforeRelease, "after the exchange");
    CHECK(ctl >= 0 && CcEv[ctl].Val == 0xE0002000UL, "bit 13 and the status bits written one, the rest zero");
    CHECK(CcLegEn == 0x00002000UL, "only the SMI on OS Ownership Enable left");
    CHECK(CcLegSts == 0, "the status bits cleared");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stopped");
    CcEnd();

    CcTakeOver("the BIOS's enables with bit 13 clear", 0x0000C03FUL, 1);
    CHECK(CcStart() == RDCU_OK, "started");
    ctl = CcFindEv(0, 'C', CC_LEG + 4, 0, 1);
    CHECK(CcCtlWrites == 1 && ctl >= 0 && CcEv[ctl].Val == 0xE0000000UL, "bit 13 not set by the core");
    CHECK(CcLegEn == 0 && CcLegSts == 0, "every enable and status bit clear");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stopped");
    CcEnd();

    CcTakeOver("a BIOS that never releases", 0x0000E001UL, 0);
    CHECK(CcStart() == RDCU_OK, "started");
    CHECK(CcCount("BIOS did not release controller") == 1, "forced, logged");
    CHECK(!CcLegBios && CcFindEv(0, 'C', CC_LEG + 2, 0, 0) >= 0, "BIOS Owned cleared by force");
    CHECK(CcCtlWrites == 1 && CcLegEn == 0x00002000UL && CcLegSts == 0, "the same rule");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stopped");
    CcEnd();

    CcTakeOver("a capability of another ID before the legacy one", 0x0000E03FUL, 1);
    CcOther = 1;
    Hccp = (RDCU_U32)CC_OTHER << 8;
    CcLegSync(&Host);
    CHECK(CcStart() == RDCU_OK, "started");
    CHECK(CcCtlWrites == 1 && CcLegEn == 0x00002000UL, "the legacy capability found and written");
    CHECK(CcCfgWritesIn(0, CC_OTHER, CC_OTHER + 3) == 0, "the other capability not written");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stopped");
    CcEnd();

    CcTakeOver("no extended capability", 0x0000E03FUL, 1);
    Hccp = 0;
    PciReadsHigh = 0;
    CHECK(CcStart() == RDCU_OK, "started");
    CHECK(PciReadsHigh == 0 && CcCfgWritesIn(0, 0x40, 0xFF) == 0, "configuration space at 40h or above not touched");
    CHECK(CcLegEn == 0x0000E03FUL && CcLegBios && !CcLegOs, "the BIOS's enables as they were");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stopped");
    CcEnd();
}

/* ---- The companion mode (design record 0040, section 5) ------------------ */

static void CcWork(void)
{
    RDCU_U32 nb = 0;

    FhSetContext(FH_CTX_WORK);
    (void)RdcuCoreEhci.CtlWork(Ctl, &nb);
}

static void CaseMode(void)
{
    unsigned before;
    int i, n;

    CcFresh("an EHCI with companions another driver serves", 0x8086, 0x293C);
    CcMode = 1;
    CcPort[1].Kind = CC_LOW;
    CcPort[2].Kind = CC_FULL;
    CcPort[3].Kind = CC_FULL;
    CcPort[3].Owner = 1;                    /* as a firmware left it: the start's CONFIGFLAG 1 takes it back */
    CHECK(CcStart() == RDCU_OK && Hc->Running, "started, no companion waited for");
    CHECK(Hc->NumPorts == CC_NPORTS && E->HasCompanions, "three ports, companions named");
    CHECK(CfgFlagWrites == 1 && CfgFlag == 1, "CONFIGFLAG written 1 once, at the start");
    CHECK(CcPortWrites() == 0, "no port register written by the start");
    CHECK(CcPort[3].Owner == 0, "CONFIGFLAG 0 to 1 routed port 3 to the EHCI");

    /* the first poll: ports 1, 2 and 3 in that order, each device handed over */
    before = Host.PciReads + Host.PciWrites + CcReadAts;
    CcWork();
    CHECK(strcmp(CcPort[1].Events, "O") == 0 && CcPort[1].Owner == 1, "port 1 (low speed): PORT_OWNER, no reset before it");
    CHECK(strcmp(CcPort[2].Events, "REO") == 0 && CcPort[2].Owner == 1, "port 2 (full speed): reset set, ended, then PORT_OWNER");
    CHECK(strcmp(CcPort[3].Events, "REO") == 0 && CcPort[3].Owner == 1, "port 3 (full speed) handed over as port 2 is");
    CHECK(CcPort[1].Writes == 1 && CcPort[2].Writes == 3 && CcPort[3].Writes == 3, "one write at port 1, three at ports 2 and 3");
    n = 0;
    for (i = 1; i <= CC_NPORTS; i++) {
        if (Hc->RootDev[i] != NULL || Hc->PortRetry[i] != 0) {
            n++;
        }
    }
    CHECK(n == 0, "no device attached by the core, no retry counted");
    CHECK(strcmp(CcHandOrder, "123") == 0, "handed over in order, ports 1, 2 and 3");
    CHECK(Host.PciReads + Host.PciWrites + CcReadAts == before, "the poll made no configuration access");

    /* the ports as the core now reports them, and a second poll */
    CHECK((EhciPortStatus(Hc, 1) & PS_OTHER_OWNER) && (EhciPortStatus(Hc, 2) & PS_OTHER_OWNER) &&
          (EhciPortStatus(Hc, 3) & PS_OTHER_OWNER), "every port reported PS_OTHER_OWNER");
    CHECK(!(EhciPortStatus(Hc, 1) & PS_CONNECT), "no connection shown for a port the companion owns");
    n = CcPortWrites();
    CcWork();
    CHECK(CcPortWrites() == n, "a second poll writes no port register: all three, the companion's now, passed over");
    CHECK(strcmp(CcPort[1].Events, "O") == 0 && strcmp(CcPort[2].Events, "REO") == 0, "no event after the hand-off");

    /* the device on port 1 leaves: the port returns to the EHCI (EHCI 1.0,
       section 4.2.2), the core clears the change and does nothing more; a
       low speed device plugged in after it is handed over again */
    CcPort[1].Kind = 0;
    CcPort[1].Owner = 0;
    CcPort[1].Csc = 1;
    CcWork();
    CHECK(!(EhciPortStatus(Hc, 1) & (PS_OTHER_OWNER | PS_CONNECT | PS_CHANGE)), "port 1 back with the EHCI, empty, its change cleared");
    CHECK(CcPort[1].Writes == 2 && strcmp(CcPort[1].Events, "O") == 0, "only the change cleared, nothing handed over");
    CcPort[1].Kind = CC_LOW;
    CcPort[1].Csc = 1;
    CcWork();
    CHECK(strcmp(CcPort[1].Events, "OO") == 0 && CcPort[1].Owner == 1, "a second low speed device handed over");
    CHECK(strcmp(CcHandOrder, "1231") == 0, "the hand-overs in order");
    CHECK(CcPort[2].Writes == 3 && CcPort[3].Writes == 3, "ports 2 and 3, the companion's, passed over throughout");
    CHECK(Hc->PortRetry[1] == 0 && Hc->RootDev[1] == NULL, "no retry, no device");

    /* no configuration access outside the EHCI's own function, at any time */
    CHECK(Host.PciReads > 0, "the EHCI's own function was used");
    CHECK(CcReadAts == 0, "no configuration access outside the EHCI's own function");

    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE && !Hc->Running, "stopped");
    CHECK(CfgFlagWrites == 2 && CcCfgLast == 0 && CfgFlag == 0, "the stop wrote CONFIGFLAG 0");
    CHECK(CcCfgAfterHalt, "after the halt");
    CcClosed();
    CHECK(FhDmaLive == 0 && CcReadAts == 0, "released, no configuration access outside the EHCI's own function");
    CcEnd();
}

/* an AMD 1002:4396 starts: with the host answering the SMBus revision the
   core reads no other function; without an answer EhciSmbusRev scans for
   the SMBus function (the one exception, made at the start, never by the
   stop or the release) */
static void CcModeSb700(const char *Name, int Answered)
{
    CcFresh(Name, 0x1002, 0x4396);
    CcMode = 1;
    CcAdd(0, 0x14, 0, ID_SMBUS, 0x0C0500UL, 0x3B, 0x80);
    Settings[RDCU_SET_MAX_PCI_BUS].Value = 0;
    Settings[RDCU_SET_AMD_SMBUS_REV].Value = Answered ? 0x3B : 0xFFFFFFFFUL;
    CHECK(CcStart() == RDCU_OK, "started");
    if (Answered) {
        CHECK(CcReadAts == 0, "the host answered: no other function read");
    } else {
        CHECK(CcReadAts > 0, "no answer: the scan read other functions");
    }
    CcReadAts = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stopped");
    CcClosed();
    CHECK(FhDmaLive == 0, "released");
    CHECK(CcReadAts == 0, "no other function at the stop or the release");
    CcEnd();
}

/* ---- The hand-back (design record 0043) ---------------------------------- */

/* the firmware's state as at boot (Owned, Enables, Cap), the PCI Command
   register as the firmware had it (bus mastering off) and as the core's
   run leaves it (on); HCRESET completing at its tenth read */
static void CcFw(const char *Name, int Owned, RDCU_U32 Enables, int Cap)
{
    CcFresh(Name, 0x8086, 0x293A);
    CcLegInit(Owned, Enables, Cap);
    Start.PciCommand = 0x0002;
    Start.PciCommandValid = RDCU_TRUE;
    Host.Pci[4] = 0x06;
    CcSlowReset = 1;
}

/* the take-over as each start makes it, then the stop and the release */
static void CcRun(void)
{
    CHECK(CcStart() == RDCU_OK, "the take-over");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stopped");
    CcClosed();
}

static RDCU_STATUS CcBack(RDCU_U32 *Outcome)
{
    CcResetWritten = 0;
    CcHaltedAtReset = -1;
    return RdcuCoreEhci.CtlBiosReturn(Ctl, Outcome);
}

static void CaseBiosLifecycle(void)
{
    RDCU_U32 outcome = 0;
    RDCU_STATUS r;
    int from, rst, pc, sleeps;

    CcFw("the lifecycle: the take-over", 1, 0x2000, 1);
    CHECK(CcStart() == RDCU_OK, "the take-over");
    CHECK(Hc->Bios.Noted && Hc->Bios.Saved && Hc->Bios.Acquired && Hc->Bios.Owed, "Saved, Acquired and Owed");
    CHECK(!CcLegBios && CcLegOs, "the BIOS released it");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stopped");
    CcClosed();

    Case = "the lifecycle: a restart's take-over";
    CHECK(CcStart() == RDCU_OK, "the take-over");
    CHECK(Hc->Bios.Saved && Hc->Bios.Acquired && Hc->Bios.Owed, "Saved kept, Acquired and Owed set");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stopped");
    CcClosed();

    Case = "the lifecycle: a restart that fails before its take-over";
    Hc->Bios.Returned = 1;
    from = CcNEv;
    Host.Cancel = RDCU_CANCEL_STOPPING;
    CHECK(CcStart() == RDCU_E_CANCELLED, "the start fails before its take-over");
    Host.Cancel = RDCU_CANCEL_NONE;
    CHECK(CcNEv == from && !Hc->Bios.Acquired && !Hc->Bios.Returned && Hc->Bios.Owed,
          "nothing written, Acquired and Returned cleared, Owed kept");
    CcClosed();

    Case = "the lifecycle: the hand-back, bit 13 set";
    from = CcNEv;
    sleeps = Host.Sleeps;
    r = CcBack(&outcome);
    CHECK(r == RDCU_OK && outcome == RDCU_BIOS_NOTIFIED && Hc->Bios.Outcome == USB_BIOS_NOTIFIED,
          "RDCU_OK, notified");
    CHECK(!Hc->Bios.Owed && Hc->Bios.Returned, "Owed cleared, Returned set");
    rst = CcFindEv(from, 'M', OPB + EOP_USBCMD, CMD_HCRESET, 0);
    pc = CcFindEv(from, 'C', 4, 0x0002, 0);
    CHECK(rst == from && CcHaltedAtReset == 1, "HCRESET first, with HCHalted read set");
    CHECK(rst >= 0 && pc == rst + 1, "then the Command register's one write, bus mastering as the firmware had it");
    CHECK(pc >= 0 && CcOfferAt == pc + 1 && CcOfferAt == CcNEv - 1, "then OS Owned written 0, the last write");
    CHECK(CcOfferAt >= 0 && CcEv[CcOfferAt].Off == CC_LEG + 3 && CcEv[CcOfferAt].Val == 0, "the OS Owned byte");
    CHECK(CcSmis == 1 && (Host.Pci[4] & 0x04), "the firmware's SMI; its bus mastering found set");
    CHECK(CfgFlag == 0, "CONFIGFLAG 0 after the reset");
    CHECK(Host.Sleeps == sleeps, "no sleep");

    Case = "the lifecycle: a second hand-back";
    from = CcNEv;
    r = CcBack(&outcome);
    CHECK(r == RDCU_OK && CcNEv == from && outcome == RDCU_BIOS_NOT_ACQUIRED, "RDCU_OK, nothing written, nothing owed");
    /* OS Owned read set by another's write: nothing owed, so not ours to offer */
    Host.Pci[CC_LEG + 3] |= 0x01;
    r = CcBack(&outcome);
    CHECK(r == RDCU_OK && CcNEv == from && outcome == RDCU_BIOS_NOT_ACQUIRED && (Host.Pci[CC_LEG + 3] & 0x01),
          "nothing written with OS Owned set and nothing owed");
    CcEnd();
}

/* the first take-over ended by a read of all ones after Saved and OS Owned
   are written: USBLEGSUP in the wait for the BIOS's release, then
   USBLEGCTLSTS at its read; owed, a hand-back with no take-over between
   relinquishing it, and the next take-over, finding BIOS Owned clear,
   keeping the first Saved (record 0043, section 3; question 361) */
static void CaseBiosInterrupted(void)
{
    RDCU_U32 outcome = 0;

    CcFw("a first take-over ended in the release's wait", 1, 0x2000, 1);
    CcLegGoneAtOs = 1;
    CHECK(CcStart() == RDCU_E_GONE, "the take-over refused at USBLEGSUP");
    CHECK(Hc->Bios.Noted && Hc->Bios.Saved, "Saved written once, Noted set");
    CHECK(Hc->Bios.Owed && E->OsOwnedSeen && CcLegOs && !Hc->Bios.Acquired,
          "OS Owned written: owed and seen, not acquired");
    CcClosed();
    Case = "a first take-over ended in the release's wait: the hand-back";
    CcLegGoneAtOs = 0;
    CcLegSync(&Host);
    CHECK(CcBack(&outcome) == RDCU_OK && outcome == RDCU_BIOS_NOTIFIED && !CcLegOs && !Hc->Bios.Owed,
          "relinquished with no take-over between");
    CcEnd();

    CcFw("a first take-over ended in the release's wait, then a take-over", 1, 0x2000, 1);
    CcLegGoneAtOs = 1;
    CHECK(CcStart() == RDCU_E_GONE, "the take-over refused at USBLEGSUP");
    CcClosed();
    Case = "a first take-over ended in the release's wait: the next";
    CcLegGoneAtOs = 0;
    CcLegSync(&Host);
    CHECK(!CcLegBios, "the BIOS owns it no more");
    CHECK(CcStart() == RDCU_OK, "the take-over");
    CHECK(Hc->Bios.Saved && Hc->Bios.Acquired && Hc->Bios.Owed, "Saved kept, Acquired and Owed set");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stopped");
    CcEnd();

    CcFw("a first take-over ended at USBLEGCTLSTS", 1, 0x2000, 1);
    CcCtlDead = 1;
    CcLegSync(&Host);
    CHECK(CcStart() == RDCU_E_GONE, "the take-over refused at USBLEGCTLSTS");
    CHECK(Hc->Bios.Noted && Hc->Bios.Saved, "Saved written once, Noted set");
    CcClosed();
    Case = "a first take-over ended at USBLEGCTLSTS: the next";
    CcCtlDead = 0;
    CcLegSync(&Host);
    CHECK(!CcLegBios, "the BIOS owns it no more");
    CHECK(CcStart() == RDCU_OK, "the take-over");
    CHECK(Hc->Bios.Saved && Hc->Bios.Acquired && Hc->Bios.Owed, "Saved kept, Acquired and Owed set");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stopped");
    CcEnd();
}

static void CaseBiosSilent(void)
{
    RDCU_U32 outcome = 0;

    CcFw("bit 13 clear", 1, 0x0000, 1);
    CcRun();
    CHECK(CcBack(&outcome) == RDCU_OK && outcome == RDCU_BIOS_SILENT, "silent");
    CHECK(!CcLegOs && CcOfferAt == CcNEv - 1 && CcSmis == 0, "OS Owned cleared all the same, no SMI");
    CcEnd();

    CcFw("not owned by the BIOS when found", 0, 0x2000, 1);
    CHECK(CcStart() == RDCU_OK, "the take-over");
    CHECK(!Hc->Bios.Saved && Hc->Bios.Acquired && Hc->Bios.Owed, "not Saved, but taken: OS Owned written");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stopped");
    CcClosed();
    CHECK(CcBack(&outcome) == RDCU_OK && outcome == RDCU_BIOS_NOTIFIED, "relinquished");
    CcEnd();
}

static void CaseBiosNothing(void)
{
    RDCU_U32 outcome = 0;
    int from;

    CcFw("no capability", 0, 0, 0);
    CHECK(CcStart() == RDCU_OK, "started");
    CHECK(Hc->Bios.Noted && !Hc->Bios.Owed && !Hc->Bios.Acquired, "nothing taken");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stopped");
    CcClosed();
    from = CcNEv;
    CHECK(CcBack(&outcome) == RDCU_OK && outcome == RDCU_BIOS_NO_CAPABILITY && CcNEv == from,
          "no capability, nothing written");
    CcEnd();

    /* the capability there, never taken: a start ended by the cancel word
       before its take-over */
    CcFw("the capability, never taken", 1, 0x2000, 1);
    Host.Cancel = RDCU_CANCEL_STOPPING;
    CHECK(CcStart() == RDCU_E_CANCELLED, "the start ended before its take-over");
    Host.Cancel = RDCU_CANCEL_NONE;
    CcClosed();
    from = CcNEv;
    CHECK(CcBack(&outcome) == RDCU_OK && outcome == RDCU_BIOS_NOT_ACQUIRED && CcNEv == from && CcLegBios,
          "not acquired, nothing written");
    CcEnd();
}

static void CaseBiosResetFails(void)
{
    RDCU_U32 outcome = 0;
    int from;

    CcFw("HCRESET that never clears", 1, 0x2000, 1);
    CcRun();
    StartResetHeld = 1;
    from = CcNEv;
    CHECK(CcBack(&outcome) == RDCU_E_TIMEOUT && outcome == RDCU_BIOS_RESET_FAILED, "reset failed");
    CHECK(CcLegOs && CcOfferAt < 0, "OS Owned still set");
    CHECK(!(Host.Pci[4] & 0x04) && CcFindEv(from, 'C', 4, 0x0002, 0) >= 0, "bus mastering off");
    CHECK(Hc->Bios.Owed && !Hc->Bios.Returned, "Owed kept, Returned clear");
    Case = "HCRESET that never clears: a second call";
    StartResetHeld = 0;
    from = CcNEv;
    CHECK(CcBack(&outcome) == RDCU_OK && outcome == RDCU_BIOS_NOTIFIED, "relinquished");
    CHECK(CcFindEv(from, 'M', OPB + EOP_USBCMD, CMD_HCRESET, 0) == from, "tried again from the reset");
    CHECK(CcFindEv(from, 'C', 4, 0, 1) < 0 && CcOfferAt == from + 1,
          "the Command register already right: only the offer after the reset");
    CcEnd();

    CcFw("running at the hand-back", 1, 0x2000, 1);
    CcRun();
    Sts &= ~STS_HALTED;
    from = CcNEv;
    CHECK(CcBack(&outcome) == RDCU_E_TIMEOUT && outcome == RDCU_BIOS_RESET_FAILED, "reset failed");
    CHECK(CcFindEv(from, 'M', OPB + EOP_USBCMD, CMD_HCRESET, 0) < 0 && CcOfferAt < 0, "no HCRESET, nothing offered");
    CcEnd();

    CcFw("HCRESET that never clears, the Command register all ones", 1, 0x2000, 1);
    CcRun();
    StartResetHeld = 1;
    CcCmdDead = 1;
    CcLegSync(&Host);
    from = CcNEv;
    CHECK(CcBack(&outcome) == RDCU_E_REFUSED && outcome == RDCU_BIOS_REFUSED, "refused, not a reset that failed");
    CHECK(CcNEv == from + 1 && CcEv[from].What == 'M' && CcEv[from].Val == CMD_HCRESET, "nothing written after HCRESET");
    CHECK(Hc->Bios.Owed && CcLegOs, "still owed, OS Owned set");
    CcEnd();

    CcFw("running at the hand-back, the Command register all ones", 1, 0x2000, 1);
    CcRun();
    Sts &= ~STS_HALTED;
    CcCmdDead = 1;
    CcLegSync(&Host);
    from = CcNEv;
    CHECK(CcBack(&outcome) == RDCU_E_REFUSED && outcome == RDCU_BIOS_REFUSED && CcNEv == from, "refused, nothing written");
    CcEnd();

    CcFw("its halt not seen at its stop", 1, 0x2000, 1);
    CHECK(CcStart() == RDCU_OK, "the take-over");
    HaltNever = 1;
    CHECK(StopIt(RDCU_FALSE) == RDCU_FALSE && Hc->DmaKept, "the halt not seen: kept");
    CcClosed();
    from = CcNEv;
    CHECK(CcBack(&outcome) == RDCU_E_FAILED && outcome == RDCU_BIOS_REFUSED && CcNEv == from,
          "refused for the memory kept, nothing written");
    CHECK(Hc->Bios.Owed && CcLegOs, "still owed, OS Owned set");
    CcEnd();
}

static void CaseBiosCommand(void)
{
    RDCU_U32 outcome = 0;
    unsigned reads, writes;
    int from;

    CcFw("the Command register as the firmware had it", 1, 0x2000, 1);
    Start.PciCommand = 0x0006;
    CcRun();
    from = CcNEv;
    CHECK(CcBack(&outcome) == RDCU_OK && CcFindEv(from, 'C', 4, 0, 1) < 0 && CcOfferAt == from + 1, "not written");
    CcEnd();

    CcFw("all ones at the hand-back", 1, 0x2000, 1);
    CcRun();
    Gone = 1;
    Host.PciFail = RDCU_E_IO;
    from = CcNEv;
    writes = Host.PciWrites;
    reads = Host.PciReads;
    CHECK(CcBack(&outcome) == RDCU_E_REFUSED && outcome == RDCU_BIOS_REFUSED && Host.PciWrites == writes &&
          CcNEv == from && Hc->Bios.Owed, "refused, nothing written");
    CHECK(Host.PciReads == reads, "HCCPARAMS all ones not taken for a capability pointer");
    Host.PciFail = RDCU_OK;
    Gone = 0;
    CcEnd();

    CcFw("all ones from the operational registers only", 1, 0x2000, 1);
    CcRun();
    CcDeadOp = 1;
    from = CcNEv;
    CHECK(CcBack(&outcome) == RDCU_E_REFUSED && outcome == RDCU_BIOS_REFUSED && CcNEv == from, "refused at USBSTS, nothing written");
    CcEnd();

    CcFw("all ones from CAPLENGTH alone", 1, 0x2000, 1);
    CcRun();
    CcCapLenDead = 1;
    from = CcNEv;
    CHECK(CcBack(&outcome) == RDCU_E_REFUSED && outcome == RDCU_BIOS_REFUSED && CcNEv == from, "refused at CAPLENGTH, nothing written");
    CHECK(Hc->Bios.Owed && !Hc->Bios.Returned && CcLegOs, "still owed, OS Owned set");
    CcEnd();

    CcFw("all ones from the Command register alone", 1, 0x2000, 1);
    CcRun();
    CcCmdDead = 1;
    CcLegSync(&Host);
    from = CcNEv;
    CHECK(CcBack(&outcome) == RDCU_E_REFUSED && outcome == RDCU_BIOS_REFUSED, "refused");
    CHECK(CcOfferAt < 0 && CcLegOs && CcFindEv(from, 'C', CC_LEG + 3, 0, 1) < 0, "OS Owned not written");
    CHECK(Hc->Bios.Owed && !Hc->Bios.Returned, "still owed, Returned clear");
    CcEnd();

    CcFw("all ones from USBLEGCTLSTS alone at the hand-back", 1, 0x2000, 1);
    CcRun();
    CcCtlDead = 1;
    CcLegSync(&Host);
    from = CcNEv;
    CHECK(CcBack(&outcome) == RDCU_E_REFUSED && outcome == RDCU_BIOS_REFUSED, "refused");
    CHECK(CcOfferAt < 0 && CcLegOs, "OS Owned not written");
    CHECK(CcNEv > from && CcEv[CcNEv - 1].What == 'C' && CcEv[CcNEv - 1].Off == 4,
          "the Command register's write the last, before the read");
    CHECK(Hc->Bios.Owed && !Hc->Bios.Returned && CcSmis == 0, "still owed, no SMI");
    CcEnd();

    CcFw("all ones in the reset's wait", 1, 0x2000, 1);
    CcRun();
    CcGoneAtReset = 1;
    from = CcNEv;
    CHECK(CcBack(&outcome) == RDCU_E_REFUSED && outcome == RDCU_BIOS_REFUSED, "refused, not a reset that failed");
    CHECK(CcNEv == from + 1 && CcEv[from].What == 'M' && CcEv[from].Val == CMD_HCRESET,
          "nothing written after HCRESET: no bus mastering, no OS Owned");
    CHECK(Hc->Bios.Owed && CcLegOs, "still owed, OS Owned set");
    CcEnd();
}

int main(void)
{
    /* each line out at once, so that a run that ends early keeps its readings */
    setvbuf(stdout, NULL, _IONBF, 0);
    CaseChipMatrix();
    CaseChipStart();
    CaseTakeOver();
    CaseMode();
    CcModeSb700("an AMD 1002:4396, the host answering the SMBus revision", 1);
    CcModeSb700("an AMD 1002:4396, no answer from the host", 0);
    CaseBiosLifecycle();
    CaseBiosInterrupted();
    CaseBiosSilent();
    CaseBiosNothing();
    CaseBiosResetFails();
    CaseBiosCommand();
    printf("test_ehci_ctchip: %d checks, %d failure(s)\n", Checks, Fails);
    return Fails != 0 ? 1 : 0;
}
