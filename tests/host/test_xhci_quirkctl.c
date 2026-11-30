/*
 * test_xhci_quirkctl.c - host test of the controller quirks' entries
 * (src/xhci/xhci_quirkctl.c; xhci_quirk.c, linked, holds the values, the
 * match and the packed word). The file is included, over a modelled
 * configuration space and register window and the host's verdicts the
 * test scripts, with every access, stall and note recorded:
 *
 * - the start's defaults and the refused message interrupt (counted, the
 *   outcome done, the reason kept);
 * - the counter block's copy of the quirk state: each packed word, the
 *   fifteenth value's appended word, the identity and revision and each
 *   count into its own counter and no other, by the entry that holds the
 *   lock itself and the one the caller's lock covers, and the note of one
 *   quirk's packed word under its own label;
 * - the ASMedia write: a quirk not applying does nothing; a window that does
 *   not decode (or latched unreadable) is skipped; the two halves' accesses
 *   in order and width (command, address, write bit; wait; data, pseudo
 *   data, write bit); the wait's reads and 50 us stalls (clear at once, clear
 *   after some, never clear in 1,000 reads, a read of FFh, a read that
 *   fails); each of the six writes failing in turn (the rest not made); the
 *   second half's wait giving up after the first half's writes; the count,
 *   outcome, note and publication of each end;
 * - the AMD suspend bit: bit 17 of the dword at C12Ch cleared from a read
 *   and the rest kept, only when the host's verdict is clear, the window
 *   decodes and reaches the dword (the bound's two sides) and the read is
 *   not all ones, each other case skipped with its reason and counted;
 * - the shutdown: neither quirk on does nothing and returns 0; the routing
 *   hand-back skipped while the port switchover holds, skipped with the
 *   host's reason, or both registers written 0 and read back in order
 *   (D8h, then D0h), the first failure reported with the second still made,
 *   a read-back other than 0 a failure; the reset only on a ready host,
 *   its answers mapped (none done and counted, refused failed, any other
 *   skipped with its reason); both on, both attempted and published once;
 * - a resume: the stuck-link arming of each USB 3 root port when the
 *   resume restored and the quirk applies (no port above the map's count,
 *   none when nothing restored), the ASMedia write after it in every case;
 * - the link no-op: the quirk, a device and a SuperSpeed or faster class
 *   (the host asked only when the quirk applies and a device is given), and
 *   its count with its outcome beside a submission that padded a block.
 *
 * The file under test is included by XHCI_QUIRKCTL_C_PATH when it is
 * defined, so that an altered copy can be built against the same cases.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <string.h>

#if defined(__WATCOMC__)
#pragma disable_message(201, 202, 300)
#endif

#ifndef XHCI_QUIRKCTL_C_PATH
#define XHCI_QUIRKCTL_C_PATH "../../src/xhci/xhci_quirkctl.c"
#endif
#include XHCI_QUIRKCTL_C_PATH

static ULONG IdentityFails;
static int Fails;
static int Checks;
static const char *Case = "";

#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

/* ---- The fake host -------------------------------------------------- */

static XHCI_CORE Core;
static HCD_USB_DEVICE Dev;
static PXHCI_EXTENSION Ext;

static int LockHeld;
static int LockFaults;
static ULONG LockTakes;

/* the configuration space's accesses, in order */
typedef struct {
    int Read;
    ULONG Offset;
    ULONG Length;
    ULONG Value;
    ULONG Failed;
} ACC;
#define ACC_MAX 3000
static ACC Acc[ACC_MAX];
static ULONG AccCount;
static ULONG WriteCount;
static ULONG FailWriteNo;           /* the nth write fails (1-based), 0 none */
static ULONG FailReadAt;            /* the read at this offset fails, 0 none */
static ULONG AsmBusyLeft;           /* reads of E0h that find the bit set */
static ULONG AsmBusyAfterWrite;     /* set after a write of E0h */
static ULONG AsmReadFF;
static ULONG Dw[256];               /* the routing dwords by offset */
static ULONG StickD8;               /* D8h reads back this when not 0 */
static ULONG StickD0;

static ULONG Stalls;
static ULONG StallUs;

static ULONG Reads32;
static ULONG Writes32;
static ULONG LastReadOffset;
static ULONG LastWriteOffset;
static ULONG LastWriteValue;
static ULONG BarValue;              /* the dword at C12Ch */

static ULONG ShutResetAnswer;
static ULONG ShutResetCalls;

static ULONG SpeedAnswer;
static ULONG SpeedCalls;
static PHCD_USB_DEVICE SpeedDev;

static ULONG Usb3[XHCI_MAX_ROOT_PORTS + 2];

#define NOTE_MAX 32
static const char *NoteLabel[NOTE_MAX];
static ULONG NoteValue[NOTE_MAX];
static ULONG Notes;
static ULONG NotesUnderLock;
static ULONG HookCalls;
static ULONG HookOverride;
static ULONG HookFaults;

/* Exclusive start work, no controller lock, synchronous milestone fake. */
VOID HcdCtlStartStreamHook(struct _HCD_CONTROLLER *host)
{
    (void)host;
    HookCalls++;
    if (LockHeld || Core.StreamSetDeqUntrusted !=
        XhciQuirkOn(&Core.Hc.Quirk, XHCI_QK_DEQ_AVOID) ||
        Core.Counters.StreamDeqUntrusted != Core.StreamSetDeqUntrusted ||
        Notes < XHCI_QK_COUNT + 2) {
        HookFaults++;
    }
#if defined(XHCI_FLAVOUR_QEMU)
    if (Core.TestFault.ResyncOff != 0) {
        HookFaults++;
    }
#endif
    if (HookOverride) {
        Core.StreamSetDeqUntrusted = 1;
#if defined(XHCI_FLAVOUR_QEMU)
        Core.TestFault.ResyncOff = 1;
#endif
        Core.Counters.StreamDeqUntrusted = 1;
    }
}

VOID XhciControllerLockAcquire(PXHCI_EXTENSION ext, XHCI_LOCK_WORD *oldIrql)
{
    (void)ext;
    if (LockHeld) {
        LockFaults++;
    }
    LockHeld = 1;
    LockTakes++;
    *oldIrql = 0;
}

VOID XhciControllerLockRelease(PXHCI_EXTENSION ext, XHCI_LOCK_WORD oldIrql)
{
    (void)ext;
    (void)oldIrql;
    if (!LockHeld) {
        LockFaults++;
    }
    LockHeld = 0;
}

VOID XhciLogNote(PXHCI_EXTENSION ext, const char *label, ULONG value)
{
    (void)ext;
    if (LockHeld) {
        NotesUnderLock++;           /* XhciLogNote takes the lock itself */
    }
    if (Notes < NOTE_MAX) {
        NoteLabel[Notes] = label;
        NoteValue[Notes] = value;
    }
    Notes++;
}

MPSTATUS HcdSvcConfigSpace(PXHCI_EXTENSION ext, BOOLEAN read, PVOID buffer,
                           ULONG offset, ULONG length)
{
    ULONG v;
    ULONG failed;

    (void)ext;
    failed = (read && offset == 0 && IdentityFails) ? 1UL : 0UL;
    if (!read) {
        WriteCount++;
        if (FailWriteNo != 0 && WriteCount == FailWriteNo) {
            failed = 1;
        }
    } else if (FailReadAt != 0 && FailReadAt == offset) {
        failed = 1;
    }
    v = 0;
    if (!failed) {
        if (!read) {
            if (length == 1) {
                v = *(const UCHAR *)buffer;
                if (offset == 0xE0) {
                    AsmBusyLeft = AsmBusyAfterWrite;
                }
            } else {
                v = *(const ULONG *)buffer;
                Dw[offset & 0xFF] = v;
            }
        } else if (length == 1) {
            if (offset == 0x08) {
                v = Dw[0x08];
            } else if (offset == 0xE0) {
                if (AsmReadFF) {
                    v = 0xFF;
                } else if (AsmBusyLeft != 0) {
                    AsmBusyLeft--;
                    v = 0x02;
                } else {
                    v = 0x00;
                }
            }
            *(UCHAR *)buffer = (UCHAR)v;
        } else {
            v = Dw[offset & 0xFF];
            if (offset == 0xD8 && StickD8 != 0) {
                v = StickD8;
            }
            if (offset == 0xD0 && StickD0 != 0) {
                v = StickD0;
            }
            *(ULONG *)buffer = v;
        }
    } else if (read) {
        /* a failed read leaves the buffer as a real service may: not the
         * caller's preset */
        if (length == 1) {
            *(UCHAR *)buffer = 0;
        } else {
            *(ULONG *)buffer = 0;
        }
    }
    if (AccCount < ACC_MAX) {
        Acc[AccCount].Read = read ? 1 : 0;
        Acc[AccCount].Offset = offset;
        Acc[AccCount].Length = length;
        Acc[AccCount].Value = v;
        Acc[AccCount].Failed = failed;
    }
    AccCount++;
    return failed ? 1UL : (MPSTATUS)MP_STATUS_SUCCESS;
}

void RdcuSvcStall(RDCU_U32 us)
{
    Stalls++;
    StallUs += us;
}

ULONG XhciRead32(PXHCI_EXTENSION ext, ULONG barOffset)
{
    (void)ext;
    Reads32++;
    LastReadOffset = barOffset;
    return BarValue;
}

VOID XhciWrite32(PXHCI_EXTENSION ext, ULONG barOffset, ULONG value)
{
    (void)ext;
    Writes32++;
    LastWriteOffset = barOffset;
    LastWriteValue = value;
}

ULONG XhciShutdownReset(PXHCI_EXTENSION ext)
{
    (void)ext;
    ShutResetCalls++;
    return ShutResetAnswer;
}

ULONG HcdDeviceSpeedClass(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    (void)hc;
    SpeedCalls++;
    SpeedDev = dev;
    return SpeedAnswer;
}

ULONG XhciPortIsUsb3(const XHCI_PORT_MAP *map, ULONG port)
{
    (void)map;
    return port <= XHCI_MAX_ROOT_PORTS ? Usb3[port] : 0UL;
}

/* ---- Helpers --------------------------------------------------------- */

static void reset(void)
{
    ULONG i;

    IdentityFails = 0;

    memset(&Core, 0, sizeof(Core));
    memset(&Dev, 0, sizeof(Dev));
    Ext = &Core.Hc;
    XhciQuirkInit(&Ext->Quirk);
    Ext->HcInfoStatus = XHCI_HC_OK;
    Ext->Tol.Unreadable = 0;
    Ext->IoSpaceLength = 0x10000UL;
    Ext->PortMap.PortCount = 4;
    LockHeld = 0;
    LockFaults = 0;
    LockTakes = 0;
    AccCount = 0;
    WriteCount = 0;
    FailWriteNo = 0;
    FailReadAt = 0;
    AsmBusyLeft = 0;
    AsmBusyAfterWrite = 0;
    AsmReadFF = 0;
    memset(Dw, 0, sizeof(Dw));
    Dw[0xD8] = 0x11111111UL;
    Dw[0xD0] = 0x22222222UL;
    StickD8 = 0;
    StickD0 = 0;
    Stalls = 0;
    StallUs = 0;
    Reads32 = Writes32 = 0;
    LastReadOffset = LastWriteOffset = 0xFFFFFFFFUL;
    LastWriteValue = 0;
    BarValue = 0;
    ShutResetAnswer = XHCI_QK_WHY_NONE;
    ShutResetCalls = 0;
    SpeedAnswer = XHCI_SPEED_SUPER;
    SpeedCalls = 0;
    SpeedDev = NULL;
    for (i = 0; i < XHCI_MAX_ROOT_PORTS + 2; i++) {
        Usb3[i] = 0;
    }
    Notes = 0;
    NotesUnderLock = 0;
    HookCalls = HookOverride = HookFaults = 0;
    for (i = 0; i < NOTE_MAX; i++) {
        NoteLabel[i] = "";
        NoteValue[i] = 0;
    }
}

static void on(ULONG quirk)
{
    XhciQuirkSetEffective(&Ext->Quirk, quirk, 1, 1, 0);
}

static int noteIs(ULONG i, ULONG quirk)
{
    return i < Notes && i < NOTE_MAX &&
           strcmp(NoteLabel[i], XhciQuirkLabel(quirk)) == 0 &&
           NoteValue[i] == XhciQuirkPacked(&Ext->Quirk, quirk);
}

static int accIs(ULONG i, int read, ULONG offset, ULONG length, ULONG value)
{
    return i < AccCount && i < ACC_MAX && Acc[i].Read == read &&
           Acc[i].Offset == offset && Acc[i].Length == length &&
           (read || Acc[i].Value == value);
}

static ULONG outcome(ULONG quirk)
{
    return Ext->Quirk.Outcome[quirk];
}

static ULONG why(ULONG quirk)
{
    return Ext->Quirk.Why[quirk];
}

/* ---- The cases ------------------------------------------------------ */

static void caseStart(void)
{
    ULONG i;
    PUCHAR p;

    Case = "the start";
    reset();
    p = (PUCHAR)&Ext->Quirk;
    for (i = 0; i < sizeof(Ext->Quirk); i++) {
        p[i] = 0x5A;
    }
    HcdQuirkStartBegin(Ext);
    CHECK(Ext->Quirk.MsiRefused == 0 && Ext->Quirk.AsmWrites == 0 && Ext->Quirk.Restores == 0,
          "the counts zero");
    CHECK(Ext->Quirk.PciRevision == 0xFFFFFFFFUL, "no revision read");
    for (i = 0; i < XHCI_QK_COUNT; i++) {
        CHECK(Ext->Quirk.Raw[i] == XHCI_QK_RAW_NONE && Ext->Quirk.Mode[i] == XhciQuirkDefault(i) &&
                  Ext->Quirk.On[i] == 0 && Ext->Quirk.Outcome[i] == 0,
              "every quirk at its default and unread");
    }

    Case = "a refused message interrupt";
    reset();
    Ext->Quirk.Why[XHCI_QK_MSI_AVOID] = 5;
    HcdQuirkMsiRefused(Ext);
    CHECK(Ext->Quirk.MsiRefused == 1, "counted");
    CHECK(outcome(XHCI_QK_MSI_AVOID) == XHCI_QK_OUT_DONE, "the outcome done");
    CHECK(why(XHCI_QK_MSI_AVOID) == 5, "the reason kept");
    HcdQuirkMsiRefused(Ext);
    CHECK(Ext->Quirk.MsiRefused == 2, "counted again");
    CHECK(Ext->Quirk.AsmWrites == 0 && Ext->Quirk.LinkNoOps == 0, "no other count touched");
}

static void casePublish(void)
{
    XHCIHC_COUNTERS c;
    PXHCI_QUIRK_STATE st;
    ULONG i;

    Case = "the counter block's copy";
    reset();
    st = &Ext->Quirk;
    for (i = 0; i < XHCI_QK_COUNT; i++) {
        XhciQuirkSetEffective(st, i, (i & 1), (i % 3) == 0, (i % 4) == 0);
        st->Raw[i] = 0x100 + i;
        st->Mode[i] = i % 3;
        XhciQuirkOutcome(st, i, (i % 3) + 1, i % 15);
    }
    st->Identity = 0x1B731000UL;
    st->PciRevision = 0x31;
    st->MsiRefused = 101;
    st->HaltsLong = 102;
    st->HaltDelays = 103;
    st->SavesSkipped = 104;
    st->StuckLinkResets = 105;
    st->PaddedBlocks = 106;
    st->LinkNoOps = 107;
    st->IsochDropped = 108;
    st->TiCapped = 109;
    st->AsmWrites = 110;
    st->AsmGiveUps = 111;
    st->AmdBitClears = 112;
    st->AmdBitSkips = 113;
    st->ShutEhciWrites = 114;
    st->ShutResets = 115;
    st->ShutFlushes = 116;
    st->ShutFlushSinkOff = 117;
    st->ShutFlushUnacked = 118;
    st->Restores = 119;
    memset(&c, 0xA5, sizeof(c));
    HcdQuirkPublishLocked(Ext, &c);
    CHECK(c.QuirkMsiAvoid == XhciQuirkPacked(st, 0), "packed word 0");
    CHECK(c.QuirkStreamsOff == XhciQuirkPacked(st, 1), "packed word 1");
    CHECK(c.QuirkResumeReinit == XhciQuirkPacked(st, 2), "packed word 2");
    CHECK(c.QuirkShutdownToEhci == XhciQuirkPacked(st, 3), "packed word 3");
    CHECK(c.QuirkShutdownReset == XhciQuirkPacked(st, 4), "packed word 4");
    CHECK(c.QuirkHaltDelay == XhciQuirkPacked(st, 5), "packed word 5");
    CHECK(c.QuirkHaltTimeout == XhciQuirkPacked(st, 6), "packed word 6");
    CHECK(c.QuirkAsmediaFlow == XhciQuirkPacked(st, 7), "packed word 7");
    CHECK(c.QuirkTiIntervalCap == XhciQuirkPacked(st, 8), "packed word 8");
    CHECK(c.QuirkStuckLinkReset == XhciQuirkPacked(st, 9), "packed word 9");
    CHECK(c.QuirkStreamRingPad == XhciQuirkPacked(st, 10), "packed word 10");
    CHECK(c.QuirkControlLinkNoOp == XhciQuirkPacked(st, 11), "packed word 11");
    CHECK(c.QuirkIsochSuccess == XhciQuirkPacked(st, 12), "packed word 12");
    CHECK(c.QuirkAmdSuspendBit == XhciQuirkPacked(st, 13), "packed word 13");
    CHECK(c.QuirkStreamDequeueAvoid == XhciQuirkPacked(st, XHCI_QK_DEQ_AVOID),
          "the fifteenth value's word");
    CHECK(c.QuirkPciRevision == 0x31 && c.QuirkIdentity == 0x1B731000UL, "revision and identity");
    CHECK(c.QuirkMsiRefused == 101, "MsiRefused");
    CHECK(c.QuirkHaltsLong == 102, "HaltsLong");
    CHECK(c.QuirkHaltDelays == 103, "HaltDelays");
    CHECK(c.QuirkSavesSkipped == 104, "SavesSkipped");
    CHECK(c.QuirkStuckLinkResets == 105, "StuckLinkResets");
    CHECK(c.QuirkPaddedBlocks == 106, "PaddedBlocks");
    CHECK(c.QuirkLinkNoOps == 107, "LinkNoOps");
    CHECK(c.QuirkIsochDropped == 108, "IsochDropped");
    CHECK(c.QuirkTiCapped == 109, "TiCapped");
    CHECK(c.QuirkAsmWrites == 110, "AsmWrites");
    CHECK(c.QuirkAsmGiveUps == 111, "AsmGiveUps");
    CHECK(c.QuirkAmdBitClears == 112, "AmdBitClears");
    CHECK(c.QuirkAmdBitSkips == 113, "AmdBitSkips");
    CHECK(c.QuirkShutEhciWrites == 114, "ShutEhciWrites");
    CHECK(c.QuirkShutResets == 115, "ShutResets");
    CHECK(c.QuirkShutFlushes == 116, "ShutFlushes");
    CHECK(c.QuirkShutFlushSinkOff == 117, "ShutFlushSinkOff");
    CHECK(c.QuirkShutFlushUnacked == 118, "ShutFlushUnacked");
    CHECK(c.TransfersSubmitted == 0xA5A5A5A5UL && c.TimerLate[31] == 0xA5A5A5A5UL &&
              c.StreamErrorExits == 0xA5A5A5A5UL,
          "no other counter touched");

    memset(&Core.Counters, 0xA5, sizeof(Core.Counters));
    hcdQuirkPublish(&Core);
    CHECK(LockTakes == 1 && LockHeld == 0 && LockFaults == 0, "the other entry takes the lock once and lets it go");
    CHECK(Core.Counters.QuirkAsmWrites == 110 && Core.Counters.QuirkMsiRefused == 101 &&
              Core.Counters.QuirkStreamDequeueAvoid == XhciQuirkPacked(st, XHCI_QK_DEQ_AVOID),
          "and copies into the core's own block");

    Case = "the note of one quirk";
    for (i = 0; i < XHCI_QK_COUNT; i++) {
        Notes = 0;
        hcdQuirkNote(&Core, i);
        CHECK(Notes == 1 && noteIs(0, i), "the label and the packed word of that quirk");
        CHECK(NotesUnderLock == 0, "the lock not held by the caller");
    }
}

static void asmOn(void)
{
    on(XHCI_QK_ASM_FLOW);
}

static void caseAsmOk(void)
{
    Case = "the ASMedia write";
    reset();
    HcdQuirkAsmFlow(&Core);
    CHECK(AccCount == 0 && Notes == 0 && outcome(XHCI_QK_ASM_FLOW) == 0, "a quirk not applying does nothing");

    reset();
    asmOn();
    HcdQuirkAsmFlow(&Core);
    CHECK(AccCount == 8, "eight accesses: a read, three writes, a read, three writes");
    CHECK(accIs(0, 1, 0xE0, 1, 0), "the control byte read first");
    CHECK(accIs(1, 0, 0xF8, 4, 0x00010423UL), "the command to F8h, four bytes");
    CHECK(accIs(2, 0, 0xFC, 4, 0x0000FA30UL), "the address to FCh");
    CHECK(accIs(3, 0, 0xE0, 1, 0x02), "the write bit to E0h, one byte");
    CHECK(accIs(4, 1, 0xE0, 1, 0), "the wait before the second half");
    CHECK(accIs(5, 0, 0xF8, 4, 0x000000BAUL), "the data to F8h");
    CHECK(accIs(6, 0, 0xFC, 4, 0x00000000UL), "the pseudo data to FCh");
    CHECK(accIs(7, 0, 0xE0, 1, 0x02), "the write bit again");
    CHECK(Ext->Quirk.AsmWrites == 1 && Ext->Quirk.AsmGiveUps == 0, "counted as a write");
    CHECK(outcome(XHCI_QK_ASM_FLOW) == XHCI_QK_OUT_DONE && why(XHCI_QK_ASM_FLOW) == XHCI_QK_WHY_NONE,
          "done, no reason");
    CHECK(Notes == 1 && noteIs(0, XHCI_QK_ASM_FLOW), "noted once, the word after the outcome");
    CHECK(Core.Counters.QuirkAsmWrites == 1, "published");
    CHECK(Stalls == 0, "no stall when the bit is clear");
    CHECK(LockHeld == 0 && LockFaults == 0, "the lock balanced");

    reset();
    asmOn();
    AsmBusyLeft = 3;
    HcdQuirkAsmFlow(&Core);
    CHECK(Stalls == 3 && StallUs == 150, "three busy reads, three 50 us stalls");
    CHECK(accIs(0, 1, 0xE0, 1, 0) && accIs(3, 1, 0xE0, 1, 0) && accIs(4, 0, 0xF8, 4, 0x00010423UL),
          "four reads, then the writes");
    CHECK(Ext->Quirk.AsmWrites == 1, "then done");
}

static void caseAsmGiveUps(void)
{
    ULONG k;

    Case = "the ASMedia write that gives up";
    reset();
    asmOn();
    Ext->HcInfoStatus = XHCI_HC_BAD_RTSOFF;
    HcdQuirkAsmFlow(&Core);
    CHECK(AccCount == 0, "a window that does not decode: no access");
    CHECK(Ext->Quirk.AsmGiveUps == 1 && Ext->Quirk.AsmWrites == 0, "counted as a give-up");
    CHECK(outcome(XHCI_QK_ASM_FLOW) == XHCI_QK_OUT_SKIPPED && why(XHCI_QK_ASM_FLOW) == XHCI_QK_WHY_UNREADABLE,
          "skipped, unreadable");
    CHECK(Notes == 1 && noteIs(0, XHCI_QK_ASM_FLOW) && Core.Counters.QuirkAsmGiveUps == 1, "noted and published");

    reset();
    asmOn();
    Ext->Tol.Unreadable = 1;
    HcdQuirkAsmFlow(&Core);
    CHECK(AccCount == 0 && why(XHCI_QK_ASM_FLOW) == XHCI_QK_WHY_UNREADABLE, "latched unreadable: the same");

    reset();
    asmOn();
    AsmBusyLeft = 100000UL;
    HcdQuirkAsmFlow(&Core);
    CHECK(AccCount == 1000, "never clear: a thousand reads");
    CHECK(Stalls == 1000 && StallUs == 50000UL, "and a thousand stalls of 50 us");
    CHECK(Ext->Quirk.AsmGiveUps == 1 && outcome(XHCI_QK_ASM_FLOW) == XHCI_QK_OUT_FAILED &&
              why(XHCI_QK_ASM_FLOW) == XHCI_QK_WHY_BUSY,
          "failed, busy");
    CHECK(WriteCount == 0, "nothing written");

    reset();
    asmOn();
    AsmReadFF = 1;
    HcdQuirkAsmFlow(&Core);
    CHECK(AccCount == 1 && WriteCount == 0, "a read of FFh: one read, no write");
    CHECK(outcome(XHCI_QK_ASM_FLOW) == XHCI_QK_OUT_FAILED && why(XHCI_QK_ASM_FLOW) == XHCI_QK_WHY_READ_FF,
          "failed, FFh");

    reset();
    asmOn();
    FailReadAt = 0xE0;
    HcdQuirkAsmFlow(&Core);
    CHECK(AccCount == 1 && WriteCount == 0, "a read that fails: one read, no write");
    CHECK(why(XHCI_QK_ASM_FLOW) == XHCI_QK_WHY_READ_FF && Ext->Quirk.AsmGiveUps == 1, "taken as FFh");

    for (k = 1; k <= 6; k++) {
        reset();
        asmOn();
        FailWriteNo = k;
        HcdQuirkAsmFlow(&Core);
        CHECK(WriteCount == k, "the writes after the failed one not made");
        CHECK(Ext->Quirk.AsmGiveUps == 1 && Ext->Quirk.AsmWrites == 0, "a give-up, no write counted");
        CHECK(outcome(XHCI_QK_ASM_FLOW) == XHCI_QK_OUT_FAILED &&
                  why(XHCI_QK_ASM_FLOW) == XHCI_QK_WHY_WRITE_FAILED,
              "failed, write failed");
        CHECK(Notes == 1 && Core.Counters.QuirkAsmGiveUps == 1, "noted and published");
    }

    reset();
    asmOn();
    AsmBusyAfterWrite = 100000UL;
    HcdQuirkAsmFlow(&Core);
    CHECK(WriteCount == 3, "the second wait giving up: the first half's three writes made");
    CHECK(AccCount == 1 + 3 + 1000, "one read before, three writes, a thousand reads");
    CHECK(why(XHCI_QK_ASM_FLOW) == XHCI_QK_WHY_BUSY && outcome(XHCI_QK_ASM_FLOW) == XHCI_QK_OUT_FAILED,
          "failed, busy");
    CHECK(Ext->Quirk.AsmGiveUps == 1 && Ext->Quirk.AsmWrites == 0, "a give-up");
}

static void caseAmd(void)
{
    Case = "the AMD suspend bit";
    reset();
    Core.QuirkMapped = Core.QuirkStarted = 1; Core.QuirkPowerAllowed = 1;
    HcdQuirkSuspendRun(&Core);
    CHECK(Reads32 == 0 && Notes == 0 && Ext->Quirk.AmdBitSkips == 0 && Ext->Quirk.AmdBitClears == 0,
          "a quirk not applying does nothing");

    reset();
    on(XHCI_QK_AMD_BIT);
    BarValue = 0xDEADBEEFUL;
    Core.QuirkMapped = Core.QuirkStarted = 1; Core.QuirkPowerAllowed = 1;
    HcdQuirkSuspendRun(&Core);
    CHECK(Reads32 == 1 && LastReadOffset == 0xC12CUL, "one read, at C12Ch");
    CHECK(Writes32 == 1 && LastWriteOffset == 0xC12CUL, "one write, at C12Ch");
    CHECK(LastWriteValue == (0xDEADBEEFUL & ~0x00020000UL), "bit 17 cleared, the rest kept");
    CHECK(Ext->Quirk.AmdBitClears == 1 && Ext->Quirk.AmdBitSkips == 0, "counted a clear");
    CHECK(outcome(XHCI_QK_AMD_BIT) == XHCI_QK_OUT_DONE && why(XHCI_QK_AMD_BIT) == XHCI_QK_WHY_NONE,
          "done");
    CHECK(Notes == 1 && noteIs(0, XHCI_QK_AMD_BIT) && Core.Counters.QuirkAmdBitClears == 1,
          "noted and published");

    reset();
    on(XHCI_QK_AMD_BIT);
    BarValue = 0x00020001UL;
    Core.QuirkMapped = Core.QuirkStarted = 1; Core.QuirkPowerAllowed = 1;
    HcdQuirkSuspendRun(&Core);
    CHECK(LastWriteValue == 0x00000001UL, "another value");

    reset();
    on(XHCI_QK_AMD_BIT);
    BarValue = 0x00000005UL;
    Core.QuirkMapped = Core.QuirkStarted = 1; Core.QuirkPowerAllowed = 1;
    HcdQuirkSuspendRun(&Core);
    CHECK(Writes32 == 1 && LastWriteValue == 5, "the bit already clear: written back as read");

    reset();
    on(XHCI_QK_AMD_BIT);
    Core.QuirkMapped = Core.QuirkStarted = 1; Core.QuirkPowerAllowed = 1;
    Core.QuirkPowerAllowed = 0;
    HcdQuirkSuspendRun(&Core);
    CHECK(Reads32 == 0 && Writes32 == 0, "the host's verdict not clear: no access");
    CHECK(Ext->Quirk.AmdBitSkips == 1 && outcome(XHCI_QK_AMD_BIT) == XHCI_QK_OUT_SKIPPED &&
              why(XHCI_QK_AMD_BIT) == XHCI_QK_WHY_NOT_D0,
          "skipped with the host's reason");
    CHECK(Notes == 1 && Core.Counters.QuirkAmdBitSkips == 1, "noted and published");

    reset();
    on(XHCI_QK_AMD_BIT);
    Core.QuirkMapped = Core.QuirkStarted = 1; Core.QuirkPowerAllowed = 1;
    Core.QuirkStarted = 0;
    HcdQuirkSuspendRun(&Core);
    CHECK(why(XHCI_QK_AMD_BIT) == XHCI_QK_WHY_NOT_STARTED, "not started");

    reset();
    on(XHCI_QK_AMD_BIT);
    Ext->HcInfoStatus = XHCI_HC_BAD_DBOFF;
    Core.QuirkMapped = Core.QuirkStarted = 1; Core.QuirkPowerAllowed = 1;
    HcdQuirkSuspendRun(&Core);
    CHECK(Reads32 == 0 && why(XHCI_QK_AMD_BIT) == XHCI_QK_WHY_UNREADABLE, "a window that does not decode");

    reset();
    on(XHCI_QK_AMD_BIT);
    Ext->Tol.Unreadable = 1;
    Core.QuirkMapped = Core.QuirkStarted = 1; Core.QuirkPowerAllowed = 1;
    HcdQuirkSuspendRun(&Core);
    CHECK(Reads32 == 0 && why(XHCI_QK_AMD_BIT) == XHCI_QK_WHY_UNREADABLE, "latched unreadable");

    reset();
    on(XHCI_QK_AMD_BIT);
    Ext->IoSpaceLength = 0xC12CUL + 3UL;
    Core.QuirkMapped = Core.QuirkStarted = 1; Core.QuirkPowerAllowed = 1;
    HcdQuirkSuspendRun(&Core);
    CHECK(Reads32 == 0 && why(XHCI_QK_AMD_BIT) == XHCI_QK_WHY_WINDOW_SMALL, "a window one byte short");

    reset();
    on(XHCI_QK_AMD_BIT);
    Ext->IoSpaceLength = 0xC12CUL + 4UL;
    BarValue = 0x00020000UL;
    Core.QuirkMapped = Core.QuirkStarted = 1; Core.QuirkPowerAllowed = 1;
    HcdQuirkSuspendRun(&Core);
    CHECK(Reads32 == 1 && Writes32 == 1 && outcome(XHCI_QK_AMD_BIT) == XHCI_QK_OUT_DONE,
          "a window that just reaches it");

    reset();
    on(XHCI_QK_AMD_BIT);
    BarValue = 0xFFFFFFFFUL;
    Core.QuirkMapped = Core.QuirkStarted = 1; Core.QuirkPowerAllowed = 1;
    HcdQuirkSuspendRun(&Core);
    CHECK(Reads32 == 1 && Writes32 == 0, "all ones: read, not written");
    CHECK(why(XHCI_QK_AMD_BIT) == XHCI_QK_WHY_ALL_ONES && Ext->Quirk.AmdBitSkips == 1, "skipped, all ones");
    CHECK(LockHeld == 0 && LockFaults == 0, "the lock balanced");
}

static void shutOn(void)
{
    on(XHCI_QK_SHUT_TO_EHCI);
}

static void caseShutdown(void)
{
    ULONG r;

    Case = "the shutdown, the routing hand-back";
    reset();
    memset(&Core.Counters, 0xA5, sizeof(Core.Counters));
    Core.QuirkMapped = Core.QuirkStarted = 1; Core.QuirkPowerAllowed = 1;
    r = HcdQuirkShutdownRun(&Core, 1);
    CHECK(r == 0 && AccCount == 0 && Notes == 0 && ShutResetCalls == 0,
          "neither quirk on: nothing, 0");
    CHECK(LockTakes == 0 && Core.Counters.QuirkShutResets == 0xA5A5A5A5UL,
          "and nothing published");

    reset();
    shutOn();
    Core.QuirkMapped = Core.QuirkStarted = 1; Core.QuirkPowerAllowed = 1;
    r = HcdQuirkShutdownRun(&Core, 1);
    CHECK(r == 1, "attempted: 1");
    CHECK(AccCount == 4, "four accesses");
    CHECK(accIs(0, 0, 0xD8, 4, 0), "USB3_PSSEN written 0 first");
    CHECK(accIs(1, 1, 0xD8, 4, 0), "read back");
    CHECK(accIs(2, 0, 0xD0, 4, 0), "XUSB2PR written 0");
    CHECK(accIs(3, 1, 0xD0, 4, 0), "read back");
    CHECK(Ext->Quirk.ShutEhciWrites == 1, "counted");
    CHECK(outcome(XHCI_QK_SHUT_TO_EHCI) == XHCI_QK_OUT_DONE && why(XHCI_QK_SHUT_TO_EHCI) == XHCI_QK_WHY_NONE,
          "done");
    CHECK(Notes == 1 && noteIs(0, XHCI_QK_SHUT_TO_EHCI), "noted");
    CHECK(Core.Counters.QuirkShutEhciWrites == 1, "published");
    CHECK(Dw[0xD8] == 0 && Dw[0xD0] == 0, "both registers zero");

    reset();
    shutOn();
    Core.QuirkMapped = Core.QuirkStarted = 1; Core.QuirkPowerAllowed = 1;
    r = HcdQuirkShutdownRun(&Core, 0);
    CHECK(r == 1 && AccCount == 0, "the port switchover held: no access, still attempted");
    CHECK(outcome(XHCI_QK_SHUT_TO_EHCI) == XHCI_QK_OUT_SKIPPED && why(XHCI_QK_SHUT_TO_EHCI) == XHCI_QK_WHY_PSW_HELD,
          "skipped, held");
    CHECK(Notes == 2 && strcmp(NoteLabel[0], "quirk.shutdown.held") == 0 && NoteValue[0] == 1,
          "the held note first");
    CHECK(noteIs(1, XHCI_QK_SHUT_TO_EHCI), "then the quirk's note");
    CHECK(Ext->Quirk.ShutEhciWrites == 0, "no write counted");

    reset();
    shutOn();
    Core.QuirkMapped = Core.QuirkStarted = 1; Core.QuirkPowerAllowed = 1;
    Core.QuirkPowerAllowed = 0;
    r = HcdQuirkShutdownRun(&Core, 1);
    CHECK(r == 1 && AccCount == 0, "the host not ready: no access");
    CHECK(outcome(XHCI_QK_SHUT_TO_EHCI) == XHCI_QK_OUT_SKIPPED && why(XHCI_QK_SHUT_TO_EHCI) == XHCI_QK_WHY_NOT_D0,
          "skipped with the host's reason");

    reset();
    shutOn();
    Ext->HcInfoStatus = XHCI_HC_BAD_DBOFF;
    Core.QuirkMapped = Core.QuirkStarted = 1; Core.QuirkPowerAllowed = 1;
    r = HcdQuirkShutdownRun(&Core, 1);
    CHECK(r == 1 && AccCount == 0 && why(XHCI_QK_SHUT_TO_EHCI) == XHCI_QK_WHY_UNREADABLE,
          "a window that does not decode: unreadable");

    reset();
    shutOn();
    Ext->Tol.Unreadable = 1;
    Core.QuirkMapped = Core.QuirkStarted = 1; Core.QuirkPowerAllowed = 1;
    HcdQuirkShutdownRun(&Core, 1);
    CHECK(AccCount == 0 && why(XHCI_QK_SHUT_TO_EHCI) == XHCI_QK_WHY_UNREADABLE, "latched unreadable");

    reset();
    shutOn();
    StickD8 = 0x00000100UL;
    Core.QuirkMapped = Core.QuirkStarted = 1; Core.QuirkPowerAllowed = 1;
    HcdQuirkShutdownRun(&Core, 1);
    CHECK(AccCount == 4, "the first read-back nonzero: the second register still made");
    CHECK(outcome(XHCI_QK_SHUT_TO_EHCI) == XHCI_QK_OUT_FAILED && why(XHCI_QK_SHUT_TO_EHCI) == XHCI_QK_WHY_READBACK,
          "failed, read back");
    CHECK(Ext->Quirk.ShutEhciWrites == 0, "no write counted");

    reset();
    shutOn();
    StickD0 = 0x00000001UL;
    Core.QuirkMapped = Core.QuirkStarted = 1; Core.QuirkPowerAllowed = 1;
    HcdQuirkShutdownRun(&Core, 1);
    CHECK(outcome(XHCI_QK_SHUT_TO_EHCI) == XHCI_QK_OUT_FAILED && why(XHCI_QK_SHUT_TO_EHCI) == XHCI_QK_WHY_READBACK,
          "the second read-back nonzero: failed");
    CHECK(Ext->Quirk.ShutEhciWrites == 0, "no write counted");

    reset();
    shutOn();
    FailWriteNo = 1;
    StickD0 = 0x00000001UL;
    Core.QuirkMapped = Core.QuirkStarted = 1; Core.QuirkPowerAllowed = 1;
    HcdQuirkShutdownRun(&Core, 1);
    CHECK(why(XHCI_QK_SHUT_TO_EHCI) == XHCI_QK_WHY_WRITE_FAILED, "the first failure reported, not the second");
    CHECK(accIs(1, 0, 0xD0, 4, 0), "the second register tried after a failed write of the first");
    CHECK(AccCount == 3, "the failed write is not read back: three accesses");

    reset();
    shutOn();
    FailWriteNo = 2;
    Core.QuirkMapped = Core.QuirkStarted = 1; Core.QuirkPowerAllowed = 1;
    HcdQuirkShutdownRun(&Core, 1);
    CHECK(outcome(XHCI_QK_SHUT_TO_EHCI) == XHCI_QK_OUT_FAILED && why(XHCI_QK_SHUT_TO_EHCI) == XHCI_QK_WHY_WRITE_FAILED,
          "the second write failing: failed");
    CHECK(Ext->Quirk.ShutEhciWrites == 0, "no write counted");

    reset();
    shutOn();
    FailReadAt = 0xD8;
    Core.QuirkMapped = Core.QuirkStarted = 1; Core.QuirkPowerAllowed = 1;
    HcdQuirkShutdownRun(&Core, 1);
    CHECK(outcome(XHCI_QK_SHUT_TO_EHCI) == XHCI_QK_OUT_FAILED && why(XHCI_QK_SHUT_TO_EHCI) == XHCI_QK_WHY_WRITE_FAILED,
          "a read-back that fails: failed, not taken as zero");
    CHECK(Ext->Quirk.ShutEhciWrites == 0, "no write counted");

    Case = "the shutdown, the reset";
    reset();
    on(XHCI_QK_SHUT_RESET);
    Core.QuirkMapped = Core.QuirkStarted = 1; Core.QuirkPowerAllowed = 1;
    r = HcdQuirkShutdownRun(&Core, 0);
    CHECK(r == 1 && ShutResetCalls == 1, "the reset made, whatever the switchover says");
    CHECK(Ext->Quirk.ShutResets == 1 && outcome(XHCI_QK_SHUT_RESET) == XHCI_QK_OUT_DONE &&
              why(XHCI_QK_SHUT_RESET) == XHCI_QK_WHY_NONE,
          "done and counted");
    CHECK(Notes == 1 && noteIs(0, XHCI_QK_SHUT_RESET) && Core.Counters.QuirkShutResets == 1, "noted and published");
    CHECK(AccCount == 0, "no routing access");

    reset();
    on(XHCI_QK_SHUT_RESET);
    ShutResetAnswer = XHCI_QK_WHY_RESET_REFUSED;
    Core.QuirkMapped = Core.QuirkStarted = 1; Core.QuirkPowerAllowed = 1;
    HcdQuirkShutdownRun(&Core, 1);
    CHECK(outcome(XHCI_QK_SHUT_RESET) == XHCI_QK_OUT_FAILED && why(XHCI_QK_SHUT_RESET) == XHCI_QK_WHY_RESET_REFUSED &&
              Ext->Quirk.ShutResets == 0,
          "refused: failed, not counted");

    reset();
    on(XHCI_QK_SHUT_RESET);
    ShutResetAnswer = XHCI_QK_WHY_NOT_HALTED;
    Core.QuirkMapped = Core.QuirkStarted = 1; Core.QuirkPowerAllowed = 1;
    HcdQuirkShutdownRun(&Core, 1);
    CHECK(outcome(XHCI_QK_SHUT_RESET) == XHCI_QK_OUT_SKIPPED && why(XHCI_QK_SHUT_RESET) == XHCI_QK_WHY_NOT_HALTED &&
              Ext->Quirk.ShutResets == 0,
          "any other answer: skipped with its reason");

    reset();
    on(XHCI_QK_SHUT_RESET);
    r = Core.QuirkMapped = Core.QuirkStarted = 1; Core.QuirkPowerAllowed = 1;
    Core.QuirkStarted = 0;
    HcdQuirkShutdownRun(&Core, 1);
    CHECK(r == 1 && ShutResetCalls == 0, "the host not ready: no reset");
    CHECK(outcome(XHCI_QK_SHUT_RESET) == XHCI_QK_OUT_SKIPPED && why(XHCI_QK_SHUT_RESET) == XHCI_QK_WHY_NOT_STARTED,
          "skipped with the host's reason");

    reset();
    on(XHCI_QK_SHUT_RESET);
    Ext->Tol.Unreadable = 1;
    Core.QuirkMapped = Core.QuirkStarted = 1; Core.QuirkPowerAllowed = 1;
    HcdQuirkShutdownRun(&Core, 1);
    CHECK(ShutResetCalls == 0 && why(XHCI_QK_SHUT_RESET) == XHCI_QK_WHY_UNREADABLE, "latched unreadable: no reset");

    Case = "the shutdown, both";
    reset();
    shutOn();
    on(XHCI_QK_SHUT_RESET);
    Core.QuirkMapped = Core.QuirkStarted = 1; Core.QuirkPowerAllowed = 1;
    r = HcdQuirkShutdownRun(&Core, 1);
    CHECK(r == 1 && AccCount == 4 && ShutResetCalls == 1, "both attempted");
    CHECK(Notes == 2 && noteIs(0, XHCI_QK_SHUT_TO_EHCI) && noteIs(1, XHCI_QK_SHUT_RESET),
          "noted in that order");
    CHECK(Core.Counters.QuirkShutEhciWrites == 1 && Core.Counters.QuirkShutResets == 1, "both published");
    CHECK(LockTakes == 1 && LockHeld == 0 && LockFaults == 0, "published once");
}

static void caseResumed(void)
{
    ULONG i;

    Case = "a resume";
    reset();
    on(XHCI_QK_STUCK_LINK);
    Ext->Quirk.Restores = 3;
    Ext->PortMap.PortCount = 6;
    Usb3[2] = 1;
    Usb3[3] = 1;
    Usb3[6] = 1;
    Usb3[7] = 1;                        /* past the map's count */
    HcdQuirkResumed(&Core, 2);
    for (i = 0; i < 8; i++) {
        CHECK(Core.Ports[i].Link.StuckCheck == ((i == 1 || i == 2 || i == 5) ? 1UL : 0UL),
              "the USB 3 root ports of the map armed, no other");
    }
    CHECK(AccCount == 0, "no ASMedia write: the quirk does not apply");

    reset();
    on(XHCI_QK_STUCK_LINK);
    Ext->Quirk.Restores = 3;
    Ext->PortMap.PortCount = 4;
    Usb3[1] = 1;
    HcdQuirkResumed(&Core, 3);
    CHECK(Core.Ports[0].Link.StuckCheck == 0, "nothing restored: not armed");

    reset();
    Ext->Quirk.Restores = 3;
    Ext->PortMap.PortCount = 4;
    Usb3[1] = 1;
    HcdQuirkResumed(&Core, 2);
    CHECK(Core.Ports[0].Link.StuckCheck == 0, "the quirk not applying: not armed");

    reset();
    on(XHCI_QK_STUCK_LINK);
    Ext->Quirk.Restores = 1;
    Ext->PortMap.PortCount = XHCI_MAX_ROOT_PORTS;
    Usb3[XHCI_MAX_ROOT_PORTS] = 1;
    Usb3[1] = 1;
    HcdQuirkResumed(&Core, 0);
    CHECK(Core.Ports[XHCI_MAX_ROOT_PORTS - 1].Link.StuckCheck == 1 && Core.Ports[0].Link.StuckCheck == 1,
          "the first and the last port of the largest map");

    reset();
    asmOn();
    HcdQuirkResumed(&Core, 0);
    CHECK(Ext->Quirk.AsmWrites == 1 && AccCount == 8, "the ASMedia write after a resume that restored nothing");
    reset();
    asmOn();
    on(XHCI_QK_STUCK_LINK);
    Ext->Quirk.Restores = 1;
    HcdQuirkResumed(&Core, 0);
    CHECK(Ext->Quirk.AsmWrites == 1, "and after one that restored");
}

static void caseLinkNoOp(void)
{
    Case = "the link no-op";
    reset();
    CHECK(HcdQuirkLinkNoOp(&Core, &Dev) == 0, "the quirk not applying: 0");
    CHECK(SpeedCalls == 0, "the host not asked");
    on(XHCI_QK_LINK_NOOP);
    CHECK(HcdQuirkLinkNoOp(&Core, NULL) == 0, "no device: 0");
    CHECK(SpeedCalls == 0, "the host not asked");
    SpeedAnswer = XHCI_SPEED_HIGH;
    CHECK(HcdQuirkLinkNoOp(&Core, &Dev) == 0, "a high-speed device: 0");
    CHECK(SpeedCalls == 1 && SpeedDev == &Dev, "the host asked about that device");
    SpeedAnswer = XHCI_SPEED_SUPER - 1;
    CHECK(HcdQuirkLinkNoOp(&Core, &Dev) == 0, "one below SuperSpeed: 0");
    SpeedAnswer = XHCI_SPEED_SUPER;
    CHECK(HcdQuirkLinkNoOp(&Core, &Dev) == 1, "SuperSpeed: 1");
    SpeedAnswer = XHCI_SPEED_SUPER + 1;
    CHECK(HcdQuirkLinkNoOp(&Core, &Dev) == 1, "faster: 1");

    Case = "a padded block";
    reset();
    HcdQuirkLinkPadded(Ext, 0);
    CHECK(Ext->Quirk.LinkNoOps == 0 && outcome(XHCI_QK_LINK_NOOP) == 0, "nothing padded: nothing");
    HcdQuirkLinkPadded(Ext, 7);
    CHECK(Ext->Quirk.LinkNoOps == 1, "a padded submission counts one, whatever the number");
    CHECK(outcome(XHCI_QK_LINK_NOOP) == XHCI_QK_OUT_DONE && why(XHCI_QK_LINK_NOOP) == XHCI_QK_WHY_NONE,
          "done");
    HcdQuirkLinkPadded(Ext, 1);
    CHECK(Ext->Quirk.LinkNoOps == 2, "counted again");
    CHECK(outcome(XHCI_QK_ASM_FLOW) == 0 && Ext->Quirk.PaddedBlocks == 0, "no other quirk touched");
}

/* Exclusive start work, no lock; runs the actual reader and consumer. */
static void caseReaders(void)
{
    ULONG mode;
    ULONG known;
    ULONG i;
    ULONG expected;
    for (mode = 0; mode < 6; mode++) {
        for (known = 0; known <= 1; known++) {
            reset();
            Case = "start reader";
            Ext->PciVendorDevice = mode < 3 ? 0x01941033UL : 0x1E318086UL;
            Dw[0x08] = 0xA7;
            XhciQuirkSetValue(&Ext->Quirk, XHCI_QK_DEQ_AVOID,
                              XHCI_QK_FOUND_DWORD, mode % 3);
#if defined(XHCI_FLAVOUR_QEMU)
            Core.TestFault.ResyncOff = 9;
#endif
            Core.QuirkAttemptKnown = known;
            Core.QuirkAttemptIdentity = 0x12345678UL;
            HcdQuirkStartRun(&Core);
            expected = mode % 3 == 2 || (mode % 3 == 1 &&
                XhciQuirkMatches(XHCI_QK_DEQ_AVOID, Ext->PciVendorDevice));
            CHECK(Ext->Quirk.PciRevision == 0xA7, "revision byte");
            CHECK(Ext->Quirk.Identity == Ext->PciVendorDevice, "matched identity");
            CHECK(Core.StreamSetDeqUntrusted == expected &&
                  Core.Counters.StreamDeqUntrusted == expected,
                  "neutral stream consumer and counter");
            CHECK(HookCalls == 1 && HookFaults == 0 && LockFaults == 0,
                  "hook after matching notes and mirror, unlocked");
            CHECK(strcmp(NoteLabel[0], "hc.pci.rev") == 0 &&
                  strcmp(NoteLabel[1], "quirk.identity") == 0,
                  "revision and identity note order");
            CHECK(Notes == XHCI_QK_COUNT + 2 + known, "mismatch only for known identity");
            for (i = 0; i < XHCI_QK_COUNT; i++) {
                CHECK(noteIs(2 + known + i, i), "all matched words noted in order");
            }
        }
    }
    reset();
    Case = "revision failure and stream override";
    FailReadAt = 8;
    HookOverride = 1;
    Core.QuirkAttemptKnown = 1;
    Core.QuirkAttemptIdentity = 0;
    HcdQuirkStartRun(&Core);
    CHECK(Ext->Quirk.PciRevision == 0xFFFFFFFFUL,
          "failed byte read preserves unread sentinel");
    CHECK(Notes == XHCI_QK_COUNT + 2, "equal identity has no mismatch");
    CHECK(Core.StreamSetDeqUntrusted == 1 && Core.Counters.StreamDeqUntrusted == 1 &&
          HookFaults == 0,
          "host milestone may override and re-mirror after neutral consumption");
#if defined(XHCI_FLAVOUR_QEMU)
    CHECK(Core.TestFault.ResyncOff == 1, "test milestone owns the resync override");
#endif
}

/* Exclusive start work, no lock; exercise the real PCI/decision body. */
static void caseEarlyAvoid(void)
{
    XHCI_QUIRK_ID_READ id;
    ULONG mode;
    ULONG found;
    ULONG raw;
    ULONG r;

    for (found = XHCI_QK_FOUND_NONE; found <= XHCI_QK_FOUND_OTHER; found++) {
        for (mode = 0; mode <= XHCI_POLL_MODE_MSG4; mode++) {
            reset();
            Case = "early decision modes and raw sentinels";
            Dw[0] = 0;
            id.Identity = 0;
            id.Known = 0;
            id.Fresh = 9;
            raw = 2;
            r = HcdQuirkMsiAvoidRun(&Core, found, raw, mode, 3, &id);
            CHECK(!id.Known && !id.Fresh, "zero PCI identity rejected");
            CHECK(Core.MsiAvoidDecided == 1 && !Core.QuirkAttemptKnown,
                  "decision belongs to this attempt even without identity");
            CHECK(Ext->Quirk.Raw[0] == (found == XHCI_QK_FOUND_DWORD ? raw :
                  (found == XHCI_QK_FOUND_OTHER ? XHCI_QK_RAW_NONE : XHCI_QK_RAW_NONE)),
                  "raw value ignored unless DWORD");
            CHECK(r == ((mode == XHCI_POLL_MODE_AUTO || mode == XHCI_POLL_MODE_MSG4) ? 1UL : 0UL),
                  "automatic and mode four avoid, forced message overrides");
            CHECK(Ext->Quirk.Overridden[0] == (mode == XHCI_POLL_MODE_MESSAGE ? 1UL : 0UL),
                  "forced message records override");
            CHECK(Ext->Quirk.MsiRefused == ((mode == XHCI_POLL_MODE_MESSAGE ||
                  mode == XHCI_POLL_MODE_MSG4) ? 0UL : 3UL),
                  "filter strips counted only on original paths");
            CHECK(LockTakes == 0 && AccCount == 1, "one PCI read and no lock");
        }
    }
    reset();
    Case = "identity cache fallback and refresh";
    id.Identity = 0x10001B73UL;
    id.Known = 1;
    id.Fresh = 7;
    Dw[0] = 0xFFFFFFFFUL;
    (void)HcdQuirkMsiAvoidRun(&Core, XHCI_QK_FOUND_DWORD, 1, 0, 0, &id);
    CHECK(id.Identity == 0x10001B73UL && id.Known && !id.Fresh,
          "all ones read keeps AddDevice identity");
    CHECK(Ext->Quirk.Why[0] == XHCI_QK_WHY_ID_KEPT, "kept identity reason");
    Dw[0] = 0x12345678UL;
    (void)HcdQuirkMsiAvoidRun(&Core, XHCI_QK_FOUND_DWORD, 0, 0, 0, &id);
    CHECK(id.Identity == Dw[0] && id.Known && id.Fresh,
          "fresh changed identity replaces cached identity");
    CHECK(Core.QuirkAttemptIdentity == Dw[0] && Core.QuirkAttemptKnown,
          "attempt diagnostic follows refreshed identity");
    CHECK(Ext->Quirk.On[0] == 0 && Ext->Quirk.Raw[0] == 0,
          "fresh raw setting replaces earlier decision");
    IdentityFails = 1;
    (void)HcdQuirkMsiAvoidRun(&Core, XHCI_QK_FOUND_DWORD, 1, 0, 0, &id);
    CHECK(id.Identity == 0x12345678UL && id.Known && !id.Fresh,
          "failed PCI read preserves the supplied identity even if buffer changed");
    CHECK(Ext->Quirk.Why[0] == XHCI_QK_WHY_ID_KEPT,
          "failed read preserves kept versus unread diagnostic");

}

static void casePermission(void)
{
    Case = "private permission";
    reset();
    HcdQuirkPowerAccess(&Core, 1);
    CHECK(!Core.QuirkPowerOwned && !Core.QuirkPowerAllowed, "unmapped grant ignored");
    Core.QuirkMapped = Core.QuirkStarted = 1;
    HcdQuirkPowerAccess(&Core, 1);
    CHECK(Core.QuirkPowerOwned && Core.QuirkPowerAllowed, "mapped host owns permission");
    on(XHCI_QK_AMD_BIT);
    HcdQuirkPowerAccess(&Core, 0);
    HcdQuirkSuspendRun(&Core);
    CHECK(!Reads32 && !Writes32 && why(XHCI_QK_AMD_BIT) == XHCI_QK_WHY_NOT_D0, "actual power revoked");
    HcdQuirkPowerAccess(&Core, 1);
    Core.QuirkStarted = 0;
    HcdQuirkSuspendRun(&Core);
    CHECK(!Reads32 && !Writes32 && why(XHCI_QK_AMD_BIT) == XHCI_QK_WHY_NOT_STARTED, "stopped mapped powered refusal");
    Core.QuirkStarted = 1;
    HcdQuirkSuspendRun(&Core);
    CHECK(Reads32 == 1 && Writes32 == 1, "permission restored while started");
    shutOn();
    Ext->Flags |= XHCI_EXT_FLAG_SUSPENDED;
    AccCount = 0;
    (void)HcdQuirkShutdownRun(&Core, 1);
    CHECK(AccCount != 0, "part-owned permission survives suspend for shutdown writes");
    HcdQuirkPowerAccess(&Core, 0);
    AccCount = 0;
    (void)HcdQuirkShutdownRun(&Core, 1);
    CHECK(!AccCount && why(XHCI_QK_SHUT_TO_EHCI) == XHCI_QK_WHY_NOT_D0, "shutdown revoked makes no configuration access");
}

int main(void)
{
    casePermission();
    caseEarlyAvoid();
    caseStart();
    caseReaders();
    casePublish();
    caseAsmOk();
    caseAsmGiveUps();
    caseAmd();
    caseShutdown();
    caseResumed();
    caseLinkNoOp();
    printf("test_xhci_quirkctl: %d checks, %d failure(s)\n", Checks, Fails);
    return Fails ? 1 : 0;
}
