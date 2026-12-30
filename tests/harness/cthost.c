/*
 * cthost.c - the harness's host of the host contract (src/include/rdcuhost.h):
 * the services a core asks for and the calls into its entries, on bare
 * metal, for the images built with RDCU_ON_CONTRACT (design record 0056,
 * section 7, step 8; roadmap tasks 2.4 and 2.5). Written new here; not from
 * WINUSB 1.4. The seam build's os.c, main.c, tclass.c and irq.c are not
 * linked into these images and are unchanged: they stay the seam's host,
 * built and run as before, while a host of the seam lives.
 *
 * What it is: the host rdcuhost.h describes for a system with one processor
 * and no thread (RDCU_CAP_WORK_THREAD clear): the services' waits stall and
 * run the deferred entry of the same controller between their stalls, never
 * a deferred run in progress and never the work entry, and never park (the
 * harness gives every call the whole of its time); the deferred entry is
 * run at every poll point of a polled controller (its waits' and the main
 * loop's) and after each kick, claim or deadline; the work entry after a
 * wake, or WorkPeriodMs after its last pass. Its own memory is the seam
 * harness's: a bump allocator below 112 MB that frees nothing, identity
 * mapped, so that a device address is the CPU's address. Discovery is the
 * host's (record 0056, G-a): the functions of class 0C03h on the buses up
 * to RdcUsbMaxPciBus, their decoding turned on, each given to
 * RdcuCtlCreate with its identity; the image's list (RdcuCoreList) holds the
 * tables of the cores the image links, so a function no core takes is
 * answered RDCU_E_NOT_SUPPLIED and never started. These images link no
 * xHCI core, so they serve no xHCI.
 *
 * The settings, the commands on COM1 (ls, work, pollms, debug, the test
 * class's, tirq, the sleep's of sleep.c, tstop) and the lines the runner
 * reads are the seam
 * harness's where the two have the same thing to say; what is the host's
 * own here starts "harness: ". Where it finds the core breaking a rule of
 * rdcuhost.h that a host can see (a wait with a controller lock held, an
 * unlock with none held, a wait or a work entry inside a deferred run of
 * the controller, a kick, wake or deadline after RdcuCtlClose, a work entry
 * not idle within 10 s with the cancel word set), it logs a
 * line starting "harness: contract: ", which fails the configuration.
 *
 * With RdcUsbUseInterrupts 1 (CT_IRQ images, with irqstub.S): the interrupt
 * set-up of irq.c, the start's IrqMode RDCU_IRQ_LINE, each line unmasked at
 * its controller's RDCU_STEP_BEFORE_ENABLE (by whose return the handler is
 * connected, rdcuhost.h), a line's interrupt asking each controller whose
 * handler is connected on it through RdcuCtlInterrupt to the first that
 * claims, and no periodic
 * deferred run: a deferred run follows a claim or a kick of the core's own
 * (record 0049's harness has no timer poll either).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include "usbnt.h"
#include "cthost.h"

extern char _end[];

RDCU_HOST CtHosts[CT_MAX_HC];
ULONG CtHostCount;

/* The image's cores (rdcuhost.h, RdcuCoreList): those the image links, by
   the runner's HAVE_ defines, no xHCI core among them. */
const RDCU_CORE *const RdcuCoreList[] = {
#if defined(HAVE_EHCI)
    &RdcuCoreEhci,
#endif
#if defined(HAVE_OHCI)
    &RdcuCoreOhci,
#endif
#if defined(HAVE_UHCI)
    &RdcuCoreUhci,
#endif
    RDCU_NULL
};

static ULONG HeapPtr;
static ULONG HeapEnd = 0x07000000;
static ULONG TscPerMs;
static ULONG TscPerUs;
static ULONG PollMs;                    /* the "pollms" command: the main loop's deferred runs at most this often */
static ULONG LastPoll;
static int LockDepth;                   /* controller locks held, any controller */
static RDCU_HOST *Current;              /* whose entry runs, for the log's marker */
static RDCU_HOST *Logged;               /* whose line the log took last */
static ULONG Breaches;

/* The event in the core's storage (rdcuhost.h, RDCU_EVENT): a flag and its
   kind, through a wrapper of the host's own, its size asserted. */
typedef struct _CT_EVENT {
    volatile ULONG Signalled;
    ULONG Kind;
} CT_EVENT;
#define CEV(e) ((CT_EVENT *)(void *)(e))
OS_ASSERT(CtEventFits, sizeof(CT_EVENT) <= sizeof(RDCU_EVENT));

static inline void outb(unsigned short p, unsigned char v) { __asm__ volatile("outb %0,%1" : : "a"(v), "Nd"(p)); }
static inline void outw(unsigned short p, unsigned short v) { __asm__ volatile("outw %0,%1" : : "a"(v), "Nd"(p)); }
static inline void outl(unsigned short p, unsigned long v) { __asm__ volatile("outl %0,%1" : : "a"(v), "Nd"(p)); }
static inline unsigned char inb(unsigned short p) { unsigned char v; __asm__ volatile("inb %1,%0" : "=a"(v) : "Nd"(p)); return v; }
static inline unsigned short inw(unsigned short p) { unsigned short v; __asm__ volatile("inw %1,%0" : "=a"(v) : "Nd"(p)); return v; }
static inline unsigned long inl(unsigned short p) { unsigned long v; __asm__ volatile("inl %1,%0" : "=a"(v) : "Nd"(p)); return v; }

static void rdtsc(ULONG *lo, ULONG *hi)
{
    __asm__ volatile("rdtsc" : "=a"(*lo), "=d"(*hi));
}

/* 64 bit by 32 bit division without libgcc (os.c's) */
static ULONG div64(ULONG hi, ULONG lo, ULONG d)
{
    ULONG q = 0;
    ULONG r = 0;
    int i;

    for (i = 63; i >= 0; i--) {
        ULONG bit = (i >= 32) ? ((hi >> (i - 32)) & 1) : ((lo >> i) & 1);
        ULONG carry = r >> 31;
        r = (r << 1) | bit;
        if (carry || r >= d) {
            r -= d;
            if (i < 32) {
                q |= 1UL << i;
            }
        }
    }
    return q;
}

/* ---- COM1 and the log ---------------------------------------------- */

static void SerialInit(void)
{
    outb(0x3F9, 0x00);
    outb(0x3FB, 0x80);
    outb(0x3F8, 0x01);
    outb(0x3F9, 0x00);
    outb(0x3FB, 0x03);
    outb(0x3FA, 0xC7);
    outb(0x3FC, 0x0B);
}

static void SerialPut(char c)
{
    while ((inb(0x3FD) & 0x20) == 0) {
    }
    outb(0x3F8, (unsigned char)c);
}

static int SerialGet(void)
{
    if (inb(0x3FD) & 1) {
        return inb(0x3F8);
    }
    return -1;
}

static void PutStr(const char *Str)
{
    while (*Str) {
        if (*Str == '\n') {
            SerialPut('\r');
        }
        SerialPut(*Str++);
    }
}

void HarnessPrintf(const char *Fmt, ...)
{
    char buf[512];
    va_list ap;

    va_start(ap, Fmt);
    UsbVFormat(buf, sizeof(buf), Fmt, ap);
    va_end(ap);
    PutStr(buf);
}

static void Breach(RDCU_HOST *Host, const char *What)
{
    Breaches++;
    HarnessPrintf("harness: contract: %s (hc %d)\n", What, Host != NULL ? (int)Host->Index : -1);
}

/* One line of the core's: before it, when another controller's entry wrote
   the last one, a marker of whose line follows, so that the runner can tell
   two controllers' devices of one slot number apart. Any context; never
   waits; nothing dropped. */
RDCU_BOOL RdcuSvcLogLine(const char *text)
{
    if (Current != Logged && Current != NULL) {
        HarnessPrintf("harness: hc %u %s\n", Current->Index, Current->Name);
        Logged = Current;
    }
    PutStr(text);
    return RDCU_TRUE;
}

/* ---- The clock and the stall ---------------------------------------- */

static void ClockInit(void)
{
    ULONG lo0, hi0, lo1, hi1;

    /* the TSC calibrated by PIT channel 2, a 10 ms one shot, as os.c does */
    outb(0x61, (inb(0x61) & ~0x02) | 0x01);
    outb(0x43, 0xB0);
    outb(0x42, 11932 & 0xFF);
    outb(0x42, 11932 >> 8);
    rdtsc(&lo0, &hi0);
    while ((inb(0x61) & 0x20) == 0) {
    }
    rdtsc(&lo1, &hi1);
    TscPerMs = (lo1 - lo0) / 10;
    if (TscPerMs < 1000) {
        TscPerMs = 1000;
    }
    TscPerUs = TscPerMs / 1000;
    if (TscPerUs == 0) {
        TscPerUs = 1;
    }
}

/* Floored to the millisecond: two readings differ from the real time
   between them by less than one (rdcuhost.h, RdcuSvcClockMs). */
RDCU_U32 RdcuSvcClockMs(void)
{
    ULONG lo, hi;

    rdtsc(&lo, &hi);
    return div64(hi, lo, TscPerMs);
}

ULONG CtTimeMs(void)
{
    return RdcuSvcClockMs();
}

void RdcuSvcClockFine(RDCU_U32 *lo, RDCU_U32 *hi, RDCU_U32 *cpu)
{
    ULONG l, h;

    rdtsc(&l, &h);
    *lo = l;
    *hi = h;
    *cpu = 0;
}

void RdcuSvcStall(RDCU_U32 us)
{
    ULONG lo0, hi0, lo, hi;
    ULONG target = us * TscPerUs;

    rdtsc(&lo0, &hi0);
    do {
        rdtsc(&lo, &hi);
    } while (lo - lo0 < target);
}

void CtStallMs(ULONG Ms)
{
    ULONG start = RdcuSvcClockMs();

    while (RdcuSvcClockMs() - start <= Ms) {
        RdcuSvcStall(100);
    }
}

/* ---- Memory --------------------------------------------------------- */

void *RdcuSvcMemAlloc(RDCU_SIZE size)
{
    ULONG p = (HeapPtr + 15) & ~15UL;

    if (p + size > HeapEnd || p + size < p) {
        HarnessPrintf("harness: memory of %u bytes refused, heap at %08x\n", (ULONG)size, HeapPtr);
        return RDCU_NULL;
    }
    HeapPtr = p + size;
    UsbMemSet((void *)p, 0, size);
    return (void *)p;
}

void RdcuSvcMemFree(void *p)
{
    (void)p;
}

/* Below 112 MB, identity mapped: the device address is the CPU's. The
   block is moved to the next boundary when it would cross one. */
void *RdcuSvcDmaAlloc(RDCU_HOST *host, RDCU_SIZE size, RDCU_SIZE align, RDCU_SIZE boundary,
                      RDCU_DEVADDR *devaddr)
{
    ULONG p;

    if (size == 0 || align == 0 || (align & (align - 1)) != 0 || (boundary & (boundary - 1)) != 0 ||
        (boundary != 0 && size > boundary)) {
        return RDCU_NULL;
    }
    p = (HeapPtr + align - 1) & ~(align - 1);
    if (boundary != 0 && (p & ~(boundary - 1)) != ((p + size - 1) & ~(boundary - 1))) {
        p = (p + boundary - 1) & ~(boundary - 1);
    }
    if (p + size > HeapEnd || p + size < p) {
        HarnessPrintf("harness: DMA memory of %u bytes refused (hc %u), heap at %08x\n", (ULONG)size,
                      host != RDCU_NULL ? host->Index : 0, HeapPtr);
        return RDCU_NULL;
    }
    HeapPtr = p + size;
    UsbMemSet((void *)p, 0, size);
    *devaddr = p;
    return (void *)p;
}

void *CtDmaAlloc(ULONG Size, ULONG *Phys)
{
    RDCU_DEVADDR a = 0;
    void *p = RdcuSvcDmaAlloc(RDCU_NULL, Size, 4096, 0, &a);

    *Phys = a;
    return p;
}

void RdcuSvcDmaFree(RDCU_HOST *host, void *p, RDCU_SIZE size)
{
    (void)host;
    (void)p;
    (void)size;
}

void RdcuSvcDmaKeep(RDCU_HOST *host)
{
    host->Kept++;
    HarnessPrintf("harness: %s at %02x:%02x.%u: memory kept\n", host->Name, host->Bus, host->Dev, host->Fn);
}

/* ---- PCI configuration, mechanism #1 --------------------------------- */

static ULONG PciRd(ULONG Bus, ULONG Dev, ULONG Fn, ULONG Off, int Size)
{
    ULONG v;

    outl(0xCF8, 0x80000000UL | (Bus << 16) | (Dev << 11) | (Fn << 8) | (Off & 0xFC));
    v = inl(0xCFC) >> ((Off & 3) * 8);
    if (Size == 1) {
        v &= 0xFF;
    } else if (Size == 2) {
        v &= 0xFFFF;
    }
    return v;
}

static void PciWr(ULONG Bus, ULONG Dev, ULONG Fn, ULONG Off, ULONG Val, int Size)
{
    outl(0xCF8, 0x80000000UL | (Bus << 16) | (Dev << 11) | (Fn << 8) | (Off & 0xFC));
    if (Size == 1) {
        outb((unsigned short)(0xCFC + (Off & 3)), (UCHAR)Val);
    } else if (Size == 2) {
        outw((unsigned short)(0xCFC + (Off & 2)), (USHORT)Val);
    } else {
        outl(0xCFC, Val);
    }
}

static RDCU_STATUS PciReadOn(ULONG Bus, ULONG Dev, ULONG Fn, RDCU_U32 offset, void *buffer, RDCU_U32 length,
                             RDCU_U32 *moved)
{
    RDCU_U8 *b = (RDCU_U8 *)buffer;
    RDCU_U32 i;

    *moved = 0;
    if (offset + length > 256 || offset + length < offset) {
        UsbMemSet(buffer, 0, length);
        return RDCU_E_PARAM;
    }
    for (i = 0; i < length; i++) {
        b[i] = (RDCU_U8)PciRd(Bus, Dev, Fn, offset + i, 1);
    }
    *moved = length;
    return RDCU_OK;
}

RDCU_STATUS RdcuSvcPciRead(RDCU_HOST *host, RDCU_U32 offset, void *buffer, RDCU_U32 length, RDCU_U32 *moved)
{
    return PciReadOn(host->Bus, host->Dev, host->Fn, offset, buffer, length, moved);
}

/* A naturally aligned word or doubleword in one access, as the cores write
   their registers of configuration space; anything else byte by byte. */
RDCU_STATUS RdcuSvcPciWrite(RDCU_HOST *host, RDCU_U32 offset, const void *buffer, RDCU_U32 length,
                            RDCU_U32 *moved)
{
    const RDCU_U8 *b = (const RDCU_U8 *)buffer;
    RDCU_U32 i;

    *moved = 0;
    if (offset + length > 256 || offset + length < offset) {
        return RDCU_E_PARAM;
    }
    if (length == 4 && (offset & 3) == 0) {
        PciWr(host->Bus, host->Dev, host->Fn, offset, b[0] | ((ULONG)b[1] << 8) | ((ULONG)b[2] << 16) |
              ((ULONG)b[3] << 24), 4);
    } else if (length == 2 && (offset & 1) == 0) {
        PciWr(host->Bus, host->Dev, host->Fn, offset, b[0] | ((ULONG)b[1] << 8), 2);
    } else {
        for (i = 0; i < length; i++) {
            PciWr(host->Bus, host->Dev, host->Fn, offset + i, b[i], 1);
        }
    }
    *moved = length;
    return RDCU_OK;
}

RDCU_STATUS RdcuSvcPciReadAt(RDCU_HOST *host, RDCU_U32 bus, RDCU_U32 device, RDCU_U32 function,
                             RDCU_U32 offset, void *buffer, RDCU_U32 length, RDCU_U32 *moved)
{
    (void)host;
    if (bus > 255 || device > 31 || function > 7) {
        *moved = 0;
        UsbMemSet(buffer, 0, length);
        return RDCU_E_PARAM;
    }
    return PciReadOn(bus, device, function, offset, buffer, length, moved);
}

/* Bit 2 of the Command register cleared and read back (osfence.c's). */
RDCU_STATUS RdcuSvcBusMasterOff(RDCU_HOST *host)
{
    ULONG cmd = PciRd(host->Bus, host->Dev, host->Fn, 4, 2);

    if (cmd == 0xFFFF) {
        return RDCU_OK;
    }
    PciWr(host->Bus, host->Dev, host->Fn, 4, cmd & ~4UL, 2);
    cmd = PciRd(host->Bus, host->Dev, host->Fn, 4, 2);
    return (cmd == 0xFFFF || !(cmd & 4)) ? RDCU_OK : RDCU_E_FAILED;
}

RDCU_STATUS RdcuSvcPhysMap(RDCU_HOST *host, RDCU_U32 address, RDCU_SIZE length, volatile void **va)
{
    (void)host;
    (void)length;
    *va = (volatile void *)address;
    return RDCU_OK;
}

void RdcuSvcPhysUnmap(RDCU_HOST *host, volatile void *va, RDCU_SIZE length)
{
    (void)host;
    (void)va;
    (void)length;
}

/* ---- Registers -------------------------------------------------------- */

RDCU_U8 RdcuSvcRegRead8(volatile void *base, RDCU_U32 offset)
{
    return *(volatile RDCU_U8 *)((volatile RDCU_U8 *)base + offset);
}

RDCU_U16 RdcuSvcRegRead16(volatile void *base, RDCU_U32 offset)
{
    return *(volatile RDCU_U16 *)((volatile RDCU_U8 *)base + offset);
}

RDCU_U32 RdcuSvcRegRead32(volatile void *base, RDCU_U32 offset)
{
    return *(volatile RDCU_U32 *)((volatile RDCU_U8 *)base + offset);
}

void RdcuSvcRegWrite8(volatile void *base, RDCU_U32 offset, RDCU_U8 value)
{
    *(volatile RDCU_U8 *)((volatile RDCU_U8 *)base + offset) = value;
}

void RdcuSvcRegWrite16(volatile void *base, RDCU_U32 offset, RDCU_U16 value)
{
    *(volatile RDCU_U16 *)((volatile RDCU_U8 *)base + offset) = value;
}

void RdcuSvcRegWrite32(volatile void *base, RDCU_U32 offset, RDCU_U32 value)
{
    *(volatile RDCU_U32 *)((volatile RDCU_U8 *)base + offset) = value;
}

RDCU_U8 RdcuSvcIoIn8(RDCU_U32 port) { return inb((unsigned short)port); }
RDCU_U16 RdcuSvcIoIn16(RDCU_U32 port) { return inw((unsigned short)port); }
RDCU_U32 RdcuSvcIoIn32(RDCU_U32 port) { return inl((unsigned short)port); }
void RdcuSvcIoOut8(RDCU_U32 port, RDCU_U8 value) { outb((unsigned short)port, value); }
void RdcuSvcIoOut16(RDCU_U32 port, RDCU_U16 value) { outw((unsigned short)port, value); }
void RdcuSvcIoOut32(RDCU_U32 port, RDCU_U32 value) { outl((unsigned short)port, value); }

/* ---- Locks and atomic operations --------------------------------------- */

/* One processor, no thread: nothing runs beside a holder but the interrupt
   entry, which the lock does not exclude (rdcuhost.h). Counted, so that a
   wait made with one held is seen. */
RDCU_TOKEN RdcuSvcCtlLock(RDCU_HOST *host)
{
    (void)host;
    LockDepth++;
    return 0;
}

void RdcuSvcCtlUnlock(RDCU_HOST *host, RDCU_TOKEN token)
{
    (void)token;
    if (LockDepth <= 0) {
        Breach(host, "unlock with no lock held");
        return;
    }
    LockDepth--;
}

RDCU_TOKEN RdcuSvcPollLock(RDCU_HOST *host) { (void)host; return 0; }
void RdcuSvcPollUnlock(RDCU_HOST *host, RDCU_TOKEN token) { (void)host; (void)token; }
RDCU_TOKEN RdcuSvcStageLock(RDCU_HOST *host) { (void)host; return 0; }
void RdcuSvcStageUnlock(RDCU_HOST *host, RDCU_TOKEN token) { (void)host; (void)token; }

/* The timer lock (0.13), innermost: as the poll and staging locks, nothing
   to exclude on one processor with no thread; these images' cores do not
   take it. */
RDCU_TOKEN RdcuSvcTimerLock(RDCU_HOST *host) { (void)host; return 0; }
void RdcuSvcTimerUnlock(RDCU_HOST *host, RDCU_TOKEN token) { (void)host; (void)token; }

/* The harness names no device by its serial number: unique, no lock. */
RDCU_BOOL RdcuSvcSerialHold(RDCU_HOST *host, RDCU_DEV *dev)
{
    (void)host;
    (void)dev;
    return RDCU_TRUE;
}

void RdcuSvcSerialUnhold(RDCU_HOST *host)
{
    (void)host;
}

RDCU_U32 RdcuSvcAtomicAdd(volatile RDCU_U32 *p, RDCU_I32 delta)
{
    RDCU_U32 v = (RDCU_U32)delta;

    __asm__ volatile("lock xaddl %0, %1" : "+r"(v), "+m"(*p) : : "memory", "cc");
    return v + (RDCU_U32)delta;
}

RDCU_U32 RdcuSvcAtomicXchg(volatile RDCU_U32 *p, RDCU_U32 value)
{
    __asm__ volatile("xchgl %0, %1" : "+r"(value), "+m"(*p) : : "memory");
    return value;
}

/* Interrupts off for fn, as osfence.c's OsInterruptSync: the handler cannot
   begin while it runs, and none is in progress. */
RDCU_U32 RdcuSvcIrqSync(RDCU_HOST *host, RDCU_IRQ_FN fn, void *context)
{
    ULONG flags;
    RDCU_U32 r;

    (void)host;
    __asm__ volatile("pushfl; popl %0; cli" : "=r"(flags) : : "memory");
    r = fn(context);
    __asm__ volatile("pushl %0; popfl" : : "r"(flags) : "memory", "cc");
    return r;
}

void RdcuSvcDeliveryPolled(RDCU_HOST *host)
{
    host->Polled++;
    host->Live = 0;
    HarnessPrintf("harness: %s at %02x:%02x.%u: moved to polling by the core\n", host->Name, host->Bus,
                  host->Dev, host->Fn);
}

/* ---- Deferred runs and the waits ---------------------------------------- */

void RdcuSvcKick(RDCU_HOST *host)
{
    if (host->Closed) {
        Breach(host, "kick after the close");
    }
    host->Kick = 1;
}

void RdcuSvcWakeWork(RDCU_HOST *host)
{
    if (host->Closed) {
        Breach(host, "wake after the close");
    }
    host->Wake = 1;
}

void RdcuSvcDeferAt(RDCU_HOST *host, RDCU_U32 ms)
{
    ULONG due = RdcuSvcClockMs() + ms + 1;

    if (host->Closed) {
        Breach(host, "deadline asked after the close");
    }
    if (!host->DeferSet || (LONG)(due - host->DeferDue) < 0) {
        host->DeferDue = due;
        host->DeferSet = 1;
    }
}

void RdcuSvcTickWant(RDCU_HOST *host, RDCU_U32 us)
{
    (void)host;
    (void)us;
}

/* The deferred entry of one controller, unless one of its runs is in
   progress (a wait inside a callback is the core's error, reported). */
static void RunDeferred(RDCU_HOST *Host)
{
    RDCU_HOST *was = Current;

    if (Host->InDeferred) {
        return;
    }
    Host->InDeferred = 1;
    Host->Kick = 0;
    Host->Claimed = 0;
    Host->DeferSet = 0;
    Host->LastDeferred = RdcuSvcClockMs();
    Current = Host;
    RdcuCtlDeferred(Host->Ctl);
    Current = was;
    Host->InDeferred = 0;
}

#if defined(CT_IRQ)
static ULONG PollRuns;                  /* deferred runs after a claim */
static ULONG KickRuns;                  /* deferred runs after a kick of the core's own, no claim */
static ULONG PollSkipped;               /* poll points with nothing asked */
#endif

/* A poll point of one controller: its waits', the main loop's. Polled, a
   deferred run each time; with delivery live, only after a claim, a kick
   or a deadline due. */
void CtServe(RDCU_HOST *Host)
{
    if (Host->Ctl == RDCU_NULL || !Host->Started || Host->Closed || Host->InDeferred) {
        return;
    }
#if defined(CT_IRQ)
    if (Host->Live) {
        if (Host->Claimed) {
            PollRuns++;
        } else if (Host->Kick || (Host->DeferSet && (LONG)(RdcuSvcClockMs() - Host->DeferDue) >= 0)) {
            KickRuns++;
        } else {
            PollSkipped++;
            return;
        }
    }
#endif
    RunDeferred(Host);
}

static RDCU_U32 WaitCheck(RDCU_HOST *Host)
{
    if (LockDepth != 0) {
        Breach(Host, "a wait with the controller lock held");
    }
    if (Host->InDeferred && Current == Host) {
        Breach(Host, "a wait inside a deferred run");
    }
    return Host->Cancel != RDCU_CANCEL_NONE ? RDCU_WAIT_CANCELLED : RDCU_WAIT_ELAPSED;
}

/* At least ms: the clock floors, so a difference above ms is more than ms
   of real time. */
RDCU_U32 RdcuSvcSleep(RDCU_HOST *host, RDCU_U32 ms)
{
    ULONG start = RdcuSvcClockMs();

    if (WaitCheck(host) == RDCU_WAIT_CANCELLED) {
        return RDCU_WAIT_CANCELLED;
    }
    while (RdcuSvcClockMs() - start <= ms) {
        if (host->Cancel != RDCU_CANCEL_NONE) {
            return RDCU_WAIT_CANCELLED;
        }
        CtServe(host);
        RdcuSvcStall(100);
    }
    /* cancelled over elapsed: a word set in the last deferred run counts */
    return host->Cancel != RDCU_CANCEL_NONE ? RDCU_WAIT_CANCELLED : RDCU_WAIT_ELAPSED;
}

void RdcuSvcEventInit(RDCU_HOST *host, RDCU_EVENT *ev, RDCU_U32 kind)
{
    (void)host;
    CEV(ev)->Signalled = 0;
    CEV(ev)->Kind = kind;
}

void RdcuSvcEventSet(RDCU_HOST *host, RDCU_EVENT *ev)
{
    (void)host;
    CEV(ev)->Signalled = 1;
}

void RdcuSvcEventReset(RDCU_HOST *host, RDCU_EVENT *ev)
{
    (void)host;
    CEV(ev)->Signalled = 0;
}

static RDCU_U32 Taken(RDCU_EVENT *Ev)
{
    if (CEV(Ev)->Kind == RDCU_EVENT_SYNCHRONIZATION) {
        CEV(Ev)->Signalled = 0;
    }
    return RDCU_WAIT_SIGNALLED;
}

RDCU_U32 RdcuSvcEventWait(RDCU_HOST *host, RDCU_EVENT *ev, RDCU_U32 ms)
{
    ULONG start = RdcuSvcClockMs();

    if (WaitCheck(host) == RDCU_WAIT_CANCELLED) {
        return RDCU_WAIT_CANCELLED;
    }
    for (;;) {
        if (host->Cancel != RDCU_CANCEL_NONE) {
            return RDCU_WAIT_CANCELLED;
        }
        if (CEV(ev)->Signalled) {
            return Taken(ev);
        }
        CtServe(host);
        if (host->Cancel != RDCU_CANCEL_NONE) {
            return RDCU_WAIT_CANCELLED;
        }
        if (CEV(ev)->Signalled) {
            return Taken(ev);
        }
        if (RdcuSvcClockMs() - start > ms) {
            return RDCU_WAIT_TIMED_OUT;
        }
        RdcuSvcStall(20);
    }
}

/* Gone replaces stopping, never the other way. */
void RdcuSvcWaitCancel(RDCU_HOST *host, RDCU_U32 reason)
{
    if (reason > host->Cancel) {
        host->Cancel = reason;
    }
}

RDCU_U32 RdcuSvcWaitCancelled(RDCU_HOST *host)
{
    return host->Cancel;
}

/* ---- What the harness offers no route for ---------------------------- */

RDCU_STATUS RdcuSvcXbufMap(RDCU_HOST *host, RDCU_XFER *xfer, RDCU_SIZE offset, RDCU_SIZE length, void **va)
{
    (void)host;
    (void)xfer;
    (void)offset;
    (void)length;
    *va = RDCU_NULL;
    return RDCU_E_NOT_SUPPLIED;
}

void RdcuSvcXbufUnmap(RDCU_HOST *host, RDCU_XFER *xfer, void *va)
{
    (void)host;
    (void)xfer;
    (void)va;
}

RDCU_U32 RdcuSvcConfigPut(RDCU_HOST *host, RDCU_U32 setting, RDCU_U32 value, RDCU_U32 keep)
{
    (void)host;
    (void)setting;
    (void)value;
    return keep == RDCU_KEEP_BOOT ? RDCU_STORE_FAILED : RDCU_STORE_NOT_KEPT;
}

RDCU_U32 RdcuSvcConfigGet(RDCU_HOST *host, RDCU_U32 setting, RDCU_U32 keep, RDCU_U32 *value)
{
    (void)host;
    (void)setting;
    (void)keep;
    *value = 0;
    return RDCU_STORE_ABSENT;
}

/* ---- The notices and the upcalls ------------------------------------- */

void RdcuSvcReportFailed(RDCU_HOST *host, RDCU_U32 reason, const RDCU_FAIL_PLACE *place)
{
    (void)place;
    host->Failed++;
    HarnessPrintf("harness: %s at %02x:%02x.%u: failed, reason %u\n", host->Name, host->Bus, host->Dev,
                  host->Fn, reason);
}

void RdcuSvcXferKept(RDCU_HOST *host, RDCU_XFER *xfer)
{
    (void)xfer;
    host->XferKept++;
    HarnessPrintf("harness: %s at %02x:%02x.%u: a transfer kept\n", host->Name, host->Bus, host->Dev, host->Fn);
}

void RdcuSvcKeptDone(RDCU_HOST *host)
{
    host->KeptDone++;
}

/* The host's steps (record 0039): a polled host has nothing to do at
   either; an interrupt host connects its handler, the line unmasked, at
   the second, by whose return the start may switch delivery on. */
#if defined(CT_IRQ)
static void LineOn(ULONG Line);
static void LineOff(ULONG Line);
#endif

/* The handler disconnected (the stop order's step 4, a failed start's or
   a resume's that stopped): no dispatch to the controller from here; its
   line masked once no connected controller is left on it. */
static void Disconnect(RDCU_HOST *h)
{
    if (!h->Connected) {
        return;
    }
    h->Connected = 0;
#if defined(CT_IRQ)
    LineOff(h->Line);
#endif
}

RDCU_STATUS RdcuSvcCtlStep(RDCU_HOST *host, RDCU_U32 step)
{
    if (step >= 1 && step <= 3) {
        host->Steps[step]++;
        if (host->StepOrder < 100000000UL) {
            host->StepOrder = host->StepOrder * 10 + step;
        }
    }
#if defined(CT_IRQ)
    /* the handler connected by this step's return: dispatched to from now,
       the start still running (rdcuhost.h, RDCU_STEP_BEFORE_ENABLE) */
    if (step == RDCU_STEP_BEFORE_ENABLE && host->IrqMode != RDCU_IRQ_NONE) {
        host->Connected = 1;
        LineOn(host->Line);
    }
#endif
    return RDCU_OK;
}

RDCU_STATUS RdcuSvcDevPresent(RDCU_HOST *host, RDCU_DEV *dev)
{
    return TcPresent(host, dev);
}

RDCU_U32 RdcuSvcDevAbsent(RDCU_HOST *host, RDCU_DEV *dev)
{
    return TcAbsent(host, dev);
}

/* No resume keep clients. Context: serialized work, no contract lock. */
RDCU_U32 RdcuSvcDevClientState(RDCU_HOST *host, RDCU_DEV *dev)
{
    (void)host;
    (void)dev;
    return 0;
}

/* Context: deferred/work, controller lock held; no host request queue. */
RDCU_BOOL RdcuSvcDevRequestsIdle(RDCU_HOST *host, RDCU_DEV *dev)
{
    (void)host;
    (void)dev;
    return RDCU_TRUE;
}

RDCU_BOOL RdcuSvcDevAbsentDone(RDCU_HOST *host, RDCU_U32 ticket)
{
    (void)host;
    (void)ticket;
    return RDCU_TRUE;
}

RDCU_STATUS RdcuSvcDevRefunction(RDCU_HOST *host, RDCU_DEV *dev)
{
    (void)host;
    (void)dev;
    return RDCU_OK;
}

void RdcuSvcDevDormantAll(RDCU_HOST *host)
{
    (void)host;
}

void RdcuSvcDevResetBegin(RDCU_HOST *host, RDCU_DEV *dev)
{
    (void)host;
    (void)dev;
}

RDCU_STATUS RdcuSvcDevResetRestore(RDCU_HOST *host, RDCU_DEV *dev)
{
    (void)host;
    (void)dev;
    return RDCU_OK;
}

void RdcuSvcDevResetEnd(RDCU_HOST *host, RDCU_DEV *dev, RDCU_STATUS status)
{
    (void)host;
    (void)dev;
    (void)status;
}

/* ---- The settings, from the kernel's command line (os.c's form) ------ */

#define CT_SETTINGS 16

static struct {
    char Name[32];
    ULONG Value;
    int Set;
} Config[CT_SETTINGS];

static int SameName(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

static void SetConfig(const char *Name, ULONG Value)
{
    int i;
    int n;

    for (i = 0; i < CT_SETTINGS; i++) {
        if (Config[i].Set && SameName(Config[i].Name, Name)) {
            Config[i].Value = Value;
            return;
        }
    }
    for (i = 0; i < CT_SETTINGS; i++) {
        if (!Config[i].Set) {
            for (n = 0; n < 31 && Name[n]; n++) {
                Config[i].Name[n] = Name[n];
            }
            Config[i].Name[n] = 0;
            Config[i].Value = Value;
            Config[i].Set = 1;
            return;
        }
    }
}

static ULONG GetConfig(const char *Name, ULONG Default, ULONG *State)
{
    int i;

    for (i = 0; i < CT_SETTINGS; i++) {
        if (Config[i].Set && SameName(Config[i].Name, Name)) {
            if (State != NULL) {
                *State = RDCU_SET_FOUND;
            }
            return Config[i].Value;
        }
    }
    if (State != NULL) {
        *State = RDCU_SET_ABSENT;
    }
    return Default;
}

static ULONG ParseNum(const char **p)
{
    ULONG v = 0;
    ULONG base = 10;
    const char *s = *p;

    while (*s == ' ') {
        s++;
    }
    if (s[0] == '0' && s[1] == 'x') {
        base = 16;
        s += 2;
    }
    for (;;) {
        char c = *s;
        ULONG d;
        if (c >= '0' && c <= '9') d = (ULONG)(c - '0');
        else if (base == 16 && c >= 'a' && c <= 'f') d = (ULONG)(c - 'a' + 10);
        else if (base == 16 && c >= 'A' && c <= 'F') d = (ULONG)(c - 'A' + 10);
        else break;
        v = v * base + d;
        s++;
    }
    *p = s;
    return v;
}

/* The host settings table, in contract order with the contract defaults. */
static const struct {
    const char *Name;
    ULONG Default;
} SetNames[RDCU_SET_COUNT] = {
    { "RdcUsbXhciCommandTimeoutMs", RDCU_SET_XHCI_COMMAND_TIMEOUT_DEFAULT },
    { "RdcUsbOhciOutPackets", RDCU_SET_OHCI_OUT_PACKETS_DEFAULT },
    { "RdcUsbDebugLevel", RDCU_SET_DEBUG_LEVEL_DEFAULT },
    { "RdcUsbHubMultiTt", RDCU_SET_HUB_MULTI_TT_DEFAULT },
    { "RdcUsbUsb3Hubs", RDCU_SET_USB3_HUBS_DEFAULT },
    { "RdcUsbVendorConfig", RDCU_SET_VENDOR_CONFIG_DEFAULT },
    { "RdcUsbAmdSmbusRev", RDCU_SET_AMD_SMBUS_REV_DEFAULT },
    { "RdcUsbMaxPciBus", RDCU_SET_MAX_PCI_BUS_DEFAULT },
    { "RdcUsbXhciExtendedTbc", RDCU_SET_XHCI_EXTENDED_TBC_DEFAULT },
    /* Entry 9 also sizes high-speed EHCI queues. Keep the baseline by default. */
    { "RdcUsbIsoQueueMs", RDCU_SET_ISO_QUEUE_MS_DEFAULT },
    { "RdcUsbXhciPacketAlign", RDCU_SET_XHCI_PACKET_ALIGN_DEFAULT },
    { "RdcUsbXhciDoorbellReadback", RDCU_SET_XHCI_DOORBELL_READBACK_DEFAULT },
    { "RdcUsbIsoBeforeInterrupt", RDCU_SET_ISO_BEFORE_INTERRUPT_DEFAULT }
};

static RDCU_SETTING Settings[RDCU_SET_COUNT];

/* ---- Interrupts (CT_IRQ images) -------------------------------------- */

#if defined(CT_IRQ)

void HarnessLoadGdt(const void *Gdtr);
void HarnessLoadIdt(const void *Idtr);
void HarnessIrqEntry(ULONG Vector, ULONG Error, ULONG Eip);
extern const ULONG HarnessVecTable[48];

#define IRQ_BASE        0x20
#define IRQ_VECTORS     48
#define STORM_RUN       1000            /* irq.c's storm guard (record 0049, question 336) */

static ULONG Gdt[6] __attribute__((aligned(8))) = {
    0x00000000UL, 0x00000000UL,
    0x0000FFFFUL, 0x00CF9A00UL,
    0x0000FFFFUL, 0x00CF9200UL
};
static ULONG Idt[IRQ_VECTORS * 2] __attribute__((aligned(8)));
static struct {
    USHORT Limit;
    ULONG  Base;
} __attribute__((packed)) Gdtr, Idtr;

static int Mode;                        /* RdcUsbUseInterrupts */
static ULONG Plant;                     /* RdcUsbHarnessIrqPlant: 1 lines left masked, 2 no core asked */
static volatile ULONG LineCount[16];
static volatile ULONG LineClaimed[16];
static volatile ULONG LineUnclaimed[16];
static volatile ULONG LineRun[16];
static volatile ULONG LineStorm[16];
static volatile ULONG Spurious7;
static volatile ULONG Spurious15;
static USHORT LinesUsed;
static USHORT Elcr;
static UCHAR Mask1 = 0xFF;
static UCHAR Mask2 = 0xFF;

static void PicMasks(void)
{
    outb(0x21, Mask1);
    outb(0xA1, Mask2);
}

static void LineOn(ULONG Line)
{
    if (Line < 3 || Line > 15 || Line == 8 || Plant == 1) {
        return;
    }
    LinesUsed |= (USHORT)(1 << Line);
    if (Line >= 8) {
        Mask2 &= (UCHAR)~(1 << (Line - 8));
        Mask1 &= (UCHAR)~(1 << 2);
    } else {
        Mask1 &= (UCHAR)~(1 << Line);
    }
    PicMasks();
}

/* The line masked when no controller whose handler is connected is left
   on it. */
static void LineOff(ULONG Line)
{
    ULONG i;

    for (i = 0; i < CtHostCount; i++) {
        if (CtHosts[i].Connected && CtHosts[i].Line == Line) {
            return;
        }
    }
    if (Line >= 8 && Line <= 15) {
        Mask2 |= (UCHAR)(1 << (Line - 8));
    } else if (Line < 8) {
        Mask1 |= (UCHAR)(1 << Line);
    }
    PicMasks();
}

static UCHAR PicIsr(unsigned short Port)
{
    outb(Port, 0x0B);
    return inb(Port);
}

/* Interrupt context: each controller whose handler is connected on the
   line asked through its interrupt entry, to the first that claims (irq.c's
   dispatch). */
void HarnessIrqEntry(ULONG Vector, ULONG Error, ULONG Eip)
{
    RDCU_HOST *was = Current;
    ULONG line;
    int claimed = 0;
    ULONG i;

    if (Vector < IRQ_BASE) {
        HarnessPrintf("harness: exception %u error %x eip %x\n", Vector, Error, Eip);
        for (;;) {
            __asm__ volatile("cli; hlt");
        }
    }
    line = Vector - IRQ_BASE;
    if (line == 7 && !(PicIsr(0x20) & 0x80)) {
        Spurious7++;
        return;
    }
    if (line == 15 && !(PicIsr(0xA0) & 0x80)) {
        Spurious15++;
        outb(0x20, 0x20);
        return;
    }
    LineCount[line]++;
    if (Plant != 2) {
        for (i = 0; i < CtHostCount && !claimed; i++) {
            RDCU_HOST *h = &CtHosts[i];
            if (h->Connected && !h->Closed && h->Line == line) {
                Current = h;
                if (RdcuCtlInterrupt(h->Ctl)) {
                    claimed = 1;
                    h->Claims++;
                    h->Claimed = 1;
                }
                Current = was;
            }
        }
    }
    if (claimed) {
        LineClaimed[line]++;
        LineRun[line] = 0;
    } else {
        LineUnclaimed[line]++;
        if (++LineRun[line] >= STORM_RUN && !LineStorm[line]) {
            LineStorm[line] = 1;
            if (line >= 8) {
                Mask2 |= (UCHAR)(1 << (line - 8));
            } else {
                Mask1 |= (UCHAR)(1 << line);
            }
            PicMasks();
        }
    }
    if (line >= 8) {
        outb(0xA0, 0x20);
    }
    outb(0x20, 0x20);
}

static void MsiState(UCHAR Dev, UCHAR Fn, int *Msi, int *Msix)
{
    ULONG ptr;
    int guard = 48;

    *Msi = 0;
    *Msix = 0;
    if (!(PciRd(0, Dev, Fn, 0x06, 2) & 0x10)) {
        return;
    }
    ptr = PciRd(0, Dev, Fn, 0x34, 1) & 0xFC;
    while (ptr >= 0x40 && guard-- > 0) {
        ULONG id = PciRd(0, Dev, Fn, ptr, 1);
        ULONG ctl = PciRd(0, Dev, Fn, ptr + 2, 2);
        if (id == 0x05 && (ctl & 0x0001)) {
            *Msi = 1;
        } else if (id == 0x11 && (ctl & 0x8000)) {
            *Msix = 1;
        }
        ptr = PciRd(0, Dev, Fn, ptr + 1, 1) & 0xFC;
    }
}

/* Before the starts, as irq.c's set-up: the tables, the 8259s remapped
   with every line masked, each USB function on bus 0 logged with its line;
   the lines are unmasked at each controller's RDCU_STEP_BEFORE_ENABLE. */
static void IrqInit(void)
{
    int v;
    UCHAR dev;
    UCHAR fn;

    Mode = (int)GetConfig("RdcUsbUseInterrupts", 0, NULL);
    Plant = GetConfig("RdcUsbHarnessIrqPlant", 0, NULL);
    if (!Mode) {
        HarnessPrintf("harness: irq: off, polled\n");
        return;
    }
    Gdtr.Limit = sizeof(Gdt) - 1;
    Gdtr.Base = (ULONG)Gdt;
    HarnessLoadGdt(&Gdtr);
    for (v = 0; v < IRQ_VECTORS; v++) {
        ULONG h = HarnessVecTable[v];
        Idt[v * 2] = (h & 0xFFFFUL) | (0x08UL << 16);
        Idt[v * 2 + 1] = (h & 0xFFFF0000UL) | 0x8E00UL;
    }
    Idtr.Limit = sizeof(Idt) - 1;
    Idtr.Base = (ULONG)Idt;
    HarnessLoadIdt(&Idtr);
    outb(0x20, 0x11);
    outb(0xA0, 0x11);
    outb(0x21, IRQ_BASE);
    outb(0xA1, IRQ_BASE + 8);
    outb(0x21, 0x04);
    outb(0xA1, 0x02);
    outb(0x21, 0x01);
    outb(0xA1, 0x01);
    PicMasks();
    Elcr = (USHORT)(inb(0x4D0) | (inb(0x4D1) << 8));
    for (dev = 0; dev < 32; dev++) {
        for (fn = 0; fn < 8; fn++) {
            ULONG id = PciRd(0, dev, fn, 0, 4);
            ULONG cls;
            if ((id & 0xFFFF) == 0xFFFF) {
                if (fn == 0) {
                    break;
                }
                continue;
            }
            cls = PciRd(0, dev, fn, 0x08, 4) >> 8;
            if ((cls >> 8) == 0x0C03) {
                ULONG pin = PciRd(0, dev, fn, 0x3D, 1);
                ULONG line = PciRd(0, dev, fn, 0x3C, 1);
                int msi;
                int msix;
                MsiState(dev, fn, &msi, &msix);
                if (pin != 0 && line >= 3 && line <= 15 && line != 8) {
                    HarnessPrintf("harness: irq: 00:%02x.%u class %06x pin %c line %u %s msi %s msix %s\n",
                                  dev, fn, cls, (char)('A' + pin - 1), line,
                                  (Elcr & (1 << line)) ? "level" : "edge", msi ? "on" : "off", msix ? "on" : "off");
                } else {
                    HarnessPrintf("harness: irq: 00:%02x.%u class %06x pin %u line %u not used\n", dev, fn, cls,
                                  pin, line);
                }
            }
            if (fn == 0 && !(PciRd(0, dev, 0, 0x0E, 1) & 0x80)) {
                break;
            }
        }
    }
    HarnessPrintf("harness: irq: on, vectors %02xh-%02xh, lines at each start, elcr %04x, masks %02x %02x, "
                  "plant %u, watch 0\n", IRQ_BASE, IRQ_BASE + 15, Elcr, Mask1, Mask2, Plant);
    __asm__ volatile("sti");
}

static void IrqReport(void)
{
    ULONG line;
    ULONG i;

    HarnessPrintf("TIRQ mode %u plant %u lines %04x elcr %04x polls %u skipped %u spurious7 %u spurious15 %u\n",
                  Mode, Plant, LinesUsed, Elcr, PollRuns, PollSkipped, Spurious7, Spurious15);
    HarnessPrintf("TIRQ watch 0 unlive 0\n");
    HarnessPrintf("TIRQ kicks %u\n", KickRuns);
    for (line = 0; line < 16; line++) {
        if ((LinesUsed & (1 << line)) || LineCount[line]) {
            HarnessPrintf("TIRQ line %u count %u claimed %u unclaimed %u storm %u\n",
                          line, LineCount[line], LineClaimed[line], LineUnclaimed[line], LineStorm[line]);
        }
    }
    for (i = 0; i < CtHostCount; i++) {
        RDCU_HOST *h = &CtHosts[i];
        HarnessPrintf("TIRQ hc %u %s %02x:%02x.%u line %u %s claims %u\n", i, h->Name, h->Bus, h->Dev, h->Fn,
                      h->Line, h->Started ? "running" : "stopped", h->Claims);
        HarnessPrintf("TIRQ live %u %u fallback %u\n", i, h->Live, h->Polled);
    }
}

#endif /* CT_IRQ */

/* ---- Discovery and the starts ----------------------------------------- */

static const char *TypeName(ULONG ProgIf)
{
    switch (ProgIf) {
    case 0x00: return "UHCI";
    case 0x10: return "OHCI";
    case 0x20: return "EHCI";
    default:   return "xHCI";
    }
}

/* One function of class 0C03h: its identity and its first BAR, its decoding
   turned on (bus mastering is the core's start's, record 0018), logged in
   the form of the seam's discovery line. */
static void Found(ULONG Bus, ULONG Dev, ULONG Fn, ULONG Class)
{
    RDCU_HOST *h;
    ULONG progif = Class & 0xFF;
    ULONG bar;
    ULONG cmd;

    if (CtHostCount >= CT_MAX_HC || (progif != 0x00 && progif != 0x10 && progif != 0x20 && progif != 0x30)) {
        return;
    }
    h = &CtHosts[CtHostCount];
    UsbMemSet(h, 0, sizeof(*h));
    h->Index = CtHostCount;
    h->Bus = (UCHAR)Bus;
    h->Dev = (UCHAR)Dev;
    h->Fn = (UCHAR)Fn;
    h->Id.Vendor = PciRd(Bus, Dev, Fn, 0, 2);
    h->Id.Device = PciRd(Bus, Dev, Fn, 2, 2);
    h->Id.Class = Class;
    h->Id.Revision = PciRd(Bus, Dev, Fn, 8, 1);
    h->Name = TypeName(progif);
    h->Line = (UCHAR)PciRd(Bus, Dev, Fn, 0x3C, 1);
    if (progif == 0x00) {
        bar = PciRd(Bus, Dev, Fn, 0x20, 4);
        if (!(bar & 1) || (bar & ~3UL) == 0) {
            return;
        }
        h->Base = bar & 0xFFE0;
    } else {
        bar = PciRd(Bus, Dev, Fn, 0x10, 4);
        if ((bar & 1) || (bar & ~0xFUL) == 0 || (((bar >> 1) & 3) == 2 && PciRd(Bus, Dev, Fn, 0x14, 4) != 0)) {
            return;
        }
        h->Base = bar & ~0xFUL;
    }
    cmd = PciRd(Bus, Dev, Fn, 4, 2);
    h->Cmd = cmd;
    PciWr(Bus, Dev, Fn, 4, (cmd | (progif == 0x00 ? 0x0001UL : 0x0002UL)) & ~0x0400UL, 2);
    CtHostCount++;
    HarnessPrintf("harness: found %s at %02x:%02x.%u (%04x:%04x) irq %u %s %08x\n", h->Name, Bus, Dev, Fn,
                  h->Id.Vendor, h->Id.Device, h->Line, progif == 0x00 ? "io" : "mem", h->Base);
}

static void Scan(ULONG MaxBus)
{
    ULONG bus, dev, fn;

    for (bus = 0; bus <= MaxBus; bus++) {
        for (dev = 0; dev < 32; dev++) {
            for (fn = 0; fn < 8; fn++) {
                ULONG id = PciRd(bus, dev, fn, 0, 4);
                ULONG cls;
                if (id == 0xFFFFFFFFUL || id == 0) {
                    if (fn == 0) {
                        break;
                    }
                    continue;
                }
                cls = PciRd(bus, dev, fn, 8, 4) >> 8;
                if ((cls >> 8) == 0x0C03) {
                    Found(bus, dev, fn, cls);
                }
                if (fn == 0 && !(PciRd(bus, dev, 0, 0x0E, 1) & 0x80)) {
                    break;
                }
            }
        }
    }
}

/* RdcuCtlStart, and the failed start's handshake (rdcuhost.h): close,
   then release. The cancel word cleared and the start's own counts reset
   first. */
static RDCU_STATUS StartCtl(RDCU_HOST *h, ULONG IrqMode)
{
    RDCU_START st;
    RDCU_STATUS r;
    ULONG progif = h->Id.Class & 0xFF;

    UsbMemSet(&st, 0, sizeof(st));
    st.Version = RDCU_CONTRACT_VERSION;
    st.Size = sizeof(st);
    st.Id = h->Id;
    if (progif == 0x00) {
        st.Windows[0].Kind = RDCU_WINDOW_IO;
        st.Windows[0].Port = h->Base;
        st.Windows[0].Length = 32;
    } else {
        st.Windows[0].Kind = RDCU_WINDOW_MEMORY;
        st.Windows[0].Base = (volatile void *)h->Base;
        st.Windows[0].Length = 0x1000;
    }
    st.Settings = Settings;
    st.SettingCount = RDCU_SET_COUNT;
    st.SettingsVersion = RDCU_SET_TABLE_VERSION;
    st.IrqMode = IrqMode;
    st.ClockResolutionMs = 1;
    st.TickMs = 1;
    st.FineRate = TscPerMs;
    st.Caps = 0;
    st.PciCommand = h->Cmd;
    st.PciCommandValid = (h->Cmd != 0xFFFF) ? RDCU_TRUE : RDCU_FALSE;
    h->IrqMode = IrqMode;
    h->Cancel = RDCU_CANCEL_NONE;
    h->Closed = 0;
    h->StepOrder = 0;
    h->KeptDone = 0;
    h->Kick = 0;
    h->Claimed = 0;
    h->Wake = 0;
    Current = h;
    r = RdcuCtlStart(h->Ctl, &st, &h->St);
    Current = RDCU_NULL;
    if (r != RDCU_OK) {
        HarnessPrintf("harness: %s at %02x:%02x.%u failed to start (%d)\n", h->Name, h->Bus, h->Dev, h->Fn, r);
        Disconnect(h);
        h->Closed = 1;
        RdcuCtlClose(h->Ctl);
        Current = h;
        RdcuCtlRelease(h->Ctl);
        Current = RDCU_NULL;
        return r;
    }
    h->Started = 1;
    h->Live = (IrqMode != RDCU_IRQ_NONE);
    h->NextWork = RdcuSvcClockMs();
    HarnessPrintf("harness: %s at %02x:%02x.%u started, deferred %u ms, work %u ms, steps %u\n", h->Name, h->Bus,
                  h->Dev, h->Fn, h->St.DeferredPeriodMs, h->St.WorkPeriodMs, h->StepOrder);
    if (IrqMode != RDCU_IRQ_NONE) {
        /* the switch made inside the start, after the step before the
           enable (record 0056, steps 5c and 6) */
        HarnessPrintf("harness: irq: switched on %s %02x:%02x.%u (0)\n", h->Name, h->Bus, h->Dev, h->Fn);
    }
    return RDCU_OK;
}

static void Start(RDCU_HOST *h, ULONG IrqMode)
{
    RDCU_STATUS r = RdcuCtlCreate(h, &h->Id, &h->Ctl);

    if (r != RDCU_OK) {
        h->Ctl = RDCU_NULL;
        HarnessPrintf("harness: %s at %02x:%02x.%u: no core in this image (%d)\n", h->Name, h->Bus, h->Dev, h->Fn,
                      r);
        return;
    }
    (void)StartCtl(h, IrqMode);
}

/* The seam's order (usbdisc.c, UsbInit): EHCI before its companions. */
static void StartAll(ULONG IrqMode)
{
    static const ULONG order[4] = { 0x30, 0x20, 0x00, 0x10 };
    ULONG t, i;

    for (t = 0; t < 4; t++) {
        for (i = 0; i < CtHostCount; i++) {
            if ((CtHosts[i].Id.Class & 0xFF) == order[t]) {
                Start(&CtHosts[i], IrqMode);
            }
        }
    }
}

/* The host's rule for companions (record 0056, section 5.1, "Companions"):
   while an EHCI is suspended with its devices kept, no work call of a
   UHCI or OHCI of its PCI device, whose ports it may take back at its
   resume. */
static int CompanionAsleep(RDCU_HOST *h)
{
    ULONG i;

    if ((h->Id.Class & 0xFF) != 0x00 && (h->Id.Class & 0xFF) != 0x10) {
        return 0;
    }
    for (i = 0; i < CtHostCount; i++) {
        RDCU_HOST *e = &CtHosts[i];
        if (e->Suspended && (e->Id.Class & 0xFF) == 0x20 && e->Bus == h->Bus && e->Dev == h->Dev) {
            return 1;
        }
    }
    return 0;
}

/* One pass of the work entry, from the harness's loop (no other work entry
   of the controller runs: there is one). */
static void Work(RDCU_HOST *h)
{
    RDCU_U32 nb = 0;
    RDCU_U32 r;

    if (h->Ctl == RDCU_NULL || !h->Started || h->InWork || h->Suspended || CompanionAsleep(h)) {
        return;
    }
    if (h->InDeferred) {
        Breach(h, "the work entry inside a deferred run");
        return;
    }
    h->Wake = 0;
    h->InWork = 1;
    Current = h;
    r = RdcuCtlWork(h->Ctl, &nb);
    Current = RDCU_NULL;
    h->InWork = 0;
    h->NextWork = (r == RDCU_WORK_IDLE) ? RdcuSvcClockMs() + h->St.WorkPeriodMs : nb;
}

void CtWorkAll(void)
{
    ULONG i;

    for (i = 0; i < CtHostCount; i++) {
        Work(&CtHosts[i]);
    }
}

/* The stop order (rdcuhost.h; record 0056, section 5.5) for every started
   controller: the cancel word set to stopping, the work entry called until
   it answers idle, RdcuCtlStop, the handler disconnected, RdcuCtlClose,
   nothing left queued (no deferred run after the close), RdcuCtlRelease,
   RdcuCtlDestroy. */
static void StopAll(void)
{
    ULONG i;

    for (i = 0; i < CtHostCount; i++) {
        RDCU_HOST *h = &CtHosts[i];
        RDCU_U32 nb = 0;
        RDCU_U32 w;
        RDCU_BOOL proven;
        ULONG start;
        int passes = 0;

        if (h->Ctl == RDCU_NULL || !h->Started) {
            continue;
        }
        RdcuSvcWaitCancel(h, RDCU_CANCEL_STOPPING);
        Current = h;
        /* the work entry until idle, each call at or after its not_before
           (deferred runs meanwhile); a core that never answers idle within
           10 s is a breach, and the stop is not made */
        start = RdcuSvcClockMs();
        for (;;) {
            w = RdcuCtlWork(h->Ctl, &nb);
            passes++;
            if (w == RDCU_WORK_IDLE || RdcuSvcClockMs() - start > 10000) {
                break;
            }
            while ((LONG)(RdcuSvcClockMs() - nb) < 0 && RdcuSvcClockMs() - start <= 10000) {
                CtServe(h);
                RdcuSvcStall(100);
            }
            /* no call before not_before and none after the bound: either
               ends the loop with the work entry not idle, the breach's */
            if ((LONG)(RdcuSvcClockMs() - nb) < 0 || RdcuSvcClockMs() - start > 10000) {
                break;
            }
        }
        if (w != RDCU_WORK_IDLE) {
            Current = RDCU_NULL;
            Breach(h, "the work entry not idle with the cancel word set; not stopped");
            continue;
        }
        proven = RdcuCtlStop(h->Ctl, RDCU_FALSE);
        h->Started = 0;
        h->Live = 0;
        Disconnect(h);
        h->Closed = 1;
        RdcuCtlClose(h->Ctl);
        RdcuCtlRelease(h->Ctl);
        RdcuCtlDestroy(h->Ctl);
        Current = RDCU_NULL;
        HarnessPrintf("TSTOP hc %u %s %02x:%02x.%u work %u proven %u steps %u kept %u xferkept %u keptdone %u "
                      "failed %u\n", i, h->Name, h->Bus, h->Dev, h->Fn, (ULONG)passes, proven ? 1 : 0, h->StepOrder,
                      h->Kept, h->XferKept, h->KeptDone, h->Failed);
        h->Ctl = RDCU_NULL;
    }
    HarnessPrintf("TSTOP done breaches %u\n", Breaches);
}

/* ---- An EHCI suspended and resumed (sleep.c's commands) ------------------ */

/* The host of record 0042, section 10.2, on the contract: RdcuCtlSuspend
   and RdcuCtlResume for each started EHCI, from the command loop (no other
   work entry of the controller runs), and on RDCU_E_LOST the rest of the
   stop order (rdcuhost.h, RdcuCtlResume: the handler disconnected,
   RdcuCtlClose, RdcuCtlRelease, no RdcuCtlStop) and a start again. tslose
   plays what a sleep may leave, as sleep.c does. The state lines read the
   core's marks from USB_HC and the registers, as sleep.c's do. */
#define EOP_USBCMD      0x00
#define EOP_USBSTS      0x04
#define EOP_USBINTR     0x08
#define EOP_FRINDEX     0x0C
#define EOP_CONFIGFLAG  0x40
#define EOP_PORTSC(p)   (0x44 + 4 * ((p) - 1))

static int IsEhci(RDCU_HOST *h)
{
    return h->Ctl != RDCU_NULL && (h->Id.Class & 0xFF) == 0x20;
}

static UCHAR *OpRegs(USB_HC *Hc)
{
    return Hc->Mmio + RdcuSvcRegRead8(Hc->Mmio, 0);
}

static void SleepState(void)
{
    ULONG i;
    int p;
    int d;

    for (i = 0; i < CtHostCount; i++) {
        RDCU_HOST *h = &CtHosts[i];
        USB_HC *hc = (USB_HC *)(void *)h->Ctl;
        UCHAR *op;
        int kept = 0;
        if (!IsEhci(h)) {
            continue;
        }
        op = OpRegs(hc);
        for (d = 0; d < USB_MAX_DEVICES; d++) {
            if (hc->Devs[d].InUse && !hc->Devs[d].Gone) {
                kept++;
            }
        }
        HarnessPrintf("TSLEEP hc %u %s %02x:%02x.%u running %u sleeping %u priv %u kept %u devices %d "
                      "cmd %08x sts %08x intr %08x configflag %08x\n",
                      i, h->Name, h->Bus, h->Dev, h->Fn, hc->Running, hc->Sleeping, hc->Priv != NULL, hc->DmaKept,
                      kept, RdcuSvcRegRead32(op, EOP_USBCMD), RdcuSvcRegRead32(op, EOP_USBSTS),
                      RdcuSvcRegRead32(op, EOP_USBINTR), RdcuSvcRegRead32(op, EOP_CONFIGFLAG));
        for (p = 1; p <= hc->NumPorts; p++) {
            USB_DEV *dv = hc->RootDev[p];
            HarnessPrintf("TSLEEP port %u %d portsc %08x dev %d\n", i, p, RdcuSvcRegRead32(op, EOP_PORTSC(p)),
                          dv != NULL ? dv->Index : -1);
        }
    }
}

static void SleepFrames(void)
{
    ULONG i;

    for (i = 0; i < CtHostCount; i++) {
        USB_HC *hc = (USB_HC *)(void *)CtHosts[i].Ctl;
        ULONG a;
        ULONG b;
        if (!IsEhci(&CtHosts[i])) {
            continue;
        }
        a = RdcuSvcRegRead32(OpRegs(hc), EOP_FRINDEX);
        RdcuSvcStall(50000);
        b = RdcuSvcRegRead32(OpRegs(hc), EOP_FRINDEX);
        HarnessPrintf("TSLEEP frindex %u %08x %08x\n", i, a, b);
    }
}

static void SleepSuspend(void)
{
    ULONG i;

    for (i = 0; i < CtHostCount; i++) {
        RDCU_HOST *h = &CtHosts[i];
        ULONG t;
        RDCU_STATUS r;
        if (!IsEhci(h) || !h->Started) {
            continue;
        }
        t = RdcuSvcClockMs();
        Current = h;
        r = RdcuCtlSuspend(h->Ctl);
        Current = RDCU_NULL;
        t = RdcuSvcClockMs() - t;
        h->Suspended = (r == RDCU_OK);
        HarnessPrintf("TSLEEP suspend %u answer %d ms %u\n", i, r, t);
    }
}

static void SleepResume(void)
{
    ULONG i;

    for (i = 0; i < CtHostCount; i++) {
        RDCU_HOST *h = &CtHosts[i];
        USB_HC *hc = (USB_HC *)(void *)h->Ctl;
        ULONG t;
        RDCU_STATUS r;
        if (!IsEhci(h) || !h->Started || !hc->Sleeping) {
            continue;
        }
        t = RdcuSvcClockMs();
        Current = h;
        r = RdcuCtlResume(h->Ctl);
        Current = RDCU_NULL;
        t = RdcuSvcClockMs() - t;
        h->Suspended = 0;
        HarnessPrintf("TSLEEP resume %u answer %d ms %u\n", i, r, t);
        if (r == RDCU_E_LOST || r == RDCU_E_FAILED || r == RDCU_E_GONE) {
            /* the stop's steps 1 to 3 made by the resume; the rest of the
               stop order (rdcuhost.h, RdcuCtlResume; record 0056, question
               1140), then, for a lost state alone, a start; a controller
               failed or gone is not started again, its memory staying as
               the core left it */
            RDCU_STATUS rs;
            h->Started = 0;
            h->Live = 0;
            Disconnect(h);
            h->Closed = 1;
            RdcuCtlClose(h->Ctl);
            Current = h;
            RdcuCtlRelease(h->Ctl);
            Current = RDCU_NULL;
            HarnessPrintf("harness: %s at %02x:%02x.%u released after the %s, steps %u, kept transfers told %u\n",
                          h->Name, h->Bus, h->Dev, h->Fn, r == RDCU_E_LOST ? "state lost" : "resume failed",
                          h->StepOrder, h->KeptDone);
            if (r == RDCU_E_LOST) {
                rs = StartCtl(h, h->IrqMode);
                /* the release answers nothing on the contract: 0 is the
                   seam's UsbReleaseController's USB_OK in the line's form */
                HarnessPrintf("TSLEEP fallback %u release 0 start %d\n", i, rs);
            }
        }
    }
    CtWorkAll();
}

static void SleepLose(const char *How)
{
    ULONG i;
    int reset = How[0] == 'r';

    for (i = 0; i < CtHostCount; i++) {
        USB_HC *hc = (USB_HC *)(void *)CtHosts[i].Ctl;
        UCHAR *op;
        ULONG n = 0;
        if (!IsEhci(&CtHosts[i]) || !hc->Sleeping) {
            continue;
        }
        op = OpRegs(hc);
        if (reset) {
            RdcuSvcRegWrite32(op, EOP_USBCMD, RdcuSvcRegRead32(op, EOP_USBCMD) | 2);
            while ((RdcuSvcRegRead32(op, EOP_USBCMD) & 2) && n++ < 500) {
                RdcuSvcStall(100);
            }
        } else {
            RdcuSvcRegWrite32(op, EOP_CONFIGFLAG, 0);
        }
        HarnessPrintf("TSLEEP lose %u %s %s configflag %08x cmd %08x\n", i, reset ? "reset" : "cf",
                      reset && (RdcuSvcRegRead32(op, EOP_USBCMD) & 2) ? "timeout" : "done",
                      RdcuSvcRegRead32(op, EOP_CONFIGFLAG), RdcuSvcRegRead32(op, EOP_USBCMD));
    }
}

/* ---- The commands ------------------------------------------------------ */

static int StartsWith(const char *s, const char *w)
{
    while (*w) {
        if (*s++ != *w++) {
            return 0;
        }
    }
    return *s == ' ' || *s == 0;
}

/* "ls": the controllers and the devices in use, read from the core's state
   (USB_HC, USB_DEV: the harness reads the core's layout, as tsched always
   has; no host of the contract does). */
static void CmdList(void)
{
    ULONG i;
    int d;

    for (i = 0; i < CtHostCount; i++) {
        RDCU_HOST *h = &CtHosts[i];
        USB_HC *hc = (USB_HC *)(void *)h->Ctl;
        int running = hc != NULL && h->Started && hc->Running;
        HarnessPrintf("HC %u %s %s ports=%u\n", i, h->Name, running ? "running" : "stopped",
                      running ? hc->NumPorts : 0);
    }
    for (i = 0; i < CtHostCount; i++) {
        USB_HC *hc = (USB_HC *)(void *)CtHosts[i].Ctl;
        if (hc == NULL) {
            continue;
        }
        for (d = 0; d < USB_MAX_DEVICES; d++) {
            USB_DEV *dv = &hc->Devs[d];
            if (dv->InUse) {
                HarnessPrintf("DEV %u.%d %04x:%04x speed=%u root=%u depth=%u port=%u addr=%u\n", i, d,
                              GET16(dv->DevDesc + 8), GET16(dv->DevDesc + 10), dv->Speed, dv->RootPort, dv->Depth,
                              dv->Port, dv->Address);
            }
        }
    }
}

static void Command(const char *c)
{
    const char *p;

    if (StartsWith(c, "ls")) {
        CmdList();
    } else if (StartsWith(c, "work")) {
        CtWorkAll();
    } else if (StartsWith(c, "pollms")) {
        p = c + 6;
        PollMs = ParseNum(&p);
        HarnessPrintf("POLLMS ok\n");
    } else if (StartsWith(c, "debug")) {
        p = c + 5;
        UsbDebugLevel = ParseNum(&p);
        HarnessPrintf("DEBUG ok\n");
    } else if (StartsWith(c, "tstop")) {
        StopAll();
    } else if (StartsWith(c, "tsstate")) {
        SleepState();
    } else if (StartsWith(c, "tsframes")) {
        SleepFrames();
    } else if (StartsWith(c, "tssusp")) {
        SleepSuspend();
        SleepState();
    } else if (StartsWith(c, "tsres")) {
        SleepResume();
        SleepState();
    } else if (StartsWith(c, "tslose")) {
        SleepLose(c[6] == ' ' ? c + 7 : "cf");
#if defined(CT_IRQ)
    } else if (StartsWith(c, "tirq")) {
        IrqReport();
#endif
    } else if (TcCommand(c)) {
        /* handled */
    } else if (c[0] != 0) {
        HarnessPrintf("ERR unknown\n");
    }
    HarnessPrintf("READY\n");
}

/* ---- The entry --------------------------------------------------------- */

static char Line[128];
static int LinePos;

void kmain(unsigned long magic, unsigned long info)
{
    ULONG irqMode = RDCU_IRQ_NONE;
    ULONG i;

    SerialInit();
    HeapPtr = ((ULONG)_end + 0xFFFF) & ~0xFFFFUL;
    ClockInit();
    HarnessPrintf("harness: start\n");
    if (magic == 0x2BADB002 && info != 0 && (*(ULONG *)info & 4)) {
        const char *cl = (const char *)*(ULONG *)(info + 16);
        while (cl != NULL && *cl) {
            char name[32];
            int n = 0;
            while (*cl == ' ') cl++;
            while (*cl && *cl != '=' && *cl != ' ' && n < 31) name[n++] = *cl++;
            name[n] = 0;
            if (*cl == '=') {
                const char *v = cl + 1;
                ULONG val = ParseNum(&v);
                cl = v;
                if (n) {
                    SetConfig(name, val);
                    HarnessPrintf("harness: %s=%u\n", name, val);
                }
            }
            while (*cl && *cl != ' ') cl++;
        }
    }
    HarnessPrintf("harness: on the host contract %u.%u, core %08x\n", RDCU_CONTRACT_MAJOR, RDCU_CONTRACT_MINOR,
                  RdcuCoreVersion());
    for (i = 0; i < RDCU_SET_COUNT; i++) {
        ULONG state;
        Settings[i].Id = i;
        Settings[i].Value = GetConfig(SetNames[i].Name, SetNames[i].Default, &state);
        Settings[i].State = state;
    }
    TcInit();
#if defined(CT_IRQ)
    IrqInit();
    if (Mode) {
        irqMode = RDCU_IRQ_LINE;
    }
#endif
    Scan(GetConfig("RdcUsbMaxPciBus", 255, NULL));
    StartAll(irqMode);
    for (i = 0; i < CtHostCount; i++) {
        if (CtHosts[i].Started) {
            break;
        }
    }
    if (i == CtHostCount) {
        HarnessPrintf("harness: no USB controller started\n");
    }
    CtWorkAll();
    CtWorkAll();
    HarnessPrintf("harness: ready\n");
    HarnessPrintf("READY\n");

    for (;;) {
        ULONG now = RdcuSvcClockMs();
        int ch;
        if (PollMs == 0 || now - LastPoll >= PollMs) {
            LastPoll = now;
            for (i = 0; i < CtHostCount; i++) {
                CtServe(&CtHosts[i]);
            }
        }
        for (i = 0; i < CtHostCount; i++) {
            RDCU_HOST *h = &CtHosts[i];
            if (h->Started && (h->Wake || (LONG)(RdcuSvcClockMs() - h->NextWork) >= 0)) {
                Work(h);
            }
        }
        TcService();
        while ((ch = SerialGet()) >= 0) {
            if (ch == '\r' || ch == '\n') {
                Line[LinePos] = 0;
                LinePos = 0;
                Command(Line);
            } else if (LinePos < (int)sizeof(Line) - 1) {
                Line[LinePos++] = (char)ch;
            }
        }
    }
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
