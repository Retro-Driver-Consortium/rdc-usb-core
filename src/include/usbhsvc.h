/*
 * usbhsvc.h - the names the cores of src/common and the controller folders
 * call their host by, each a service of the host contract (rdcuhost.h) on
 * the controller's host handle, USB_HC.Host (design record 0056, section 3;
 * roadmap task 2.3). Until the interim seam's end (record 0056, step 11)
 * the same names were mapped by default to the seam's Os* services
 * (usbos.h), which went with it; the call sites of the cores did not change.
 *
 * Private to the cores: a host and a class core call none of these names.
 * usbnt.h includes it; it is here because every host has this folder on its
 * include path. No unit comes with it.
 *
 * Names with no handle to add keep the seam's spelling: OsStallUs,
 * OsTimeMs, OsAlloc, OsFree, OsIn*, OsOut*, MmioRd*, MmioWr*, OsLogStr, the
 * types OS_IRQL, OS_EVENT and USB_UPTR, and OS_ASSERT and OS_OFFSET; they
 * are macros and typedefs of this file's.
 *
 * The first argument hc of a name is a USB_HC *. It is evaluated once
 * (twice in HsWake and HsKick, which read its closed word first), so it has
 * no side effect. Each name's context is its services' (record 0056,
 * section 2):
 *
 *   HsLock, HsUnlock        deferred, work; none held on entry: the
 *                           controller's own lock, so no code holds two
 *                           controllers' at once. The argument of HsUnlock
 *                           is read before the lock is let go
 *   HsSleep                 work, no lock; it ends early when the cancel
 *                           word is set, its answer then RDCU_WAIT_CANCELLED
 *   HsSleepWhole            work, no lock: the whole time passes whatever
 *                           the cancel word says, for a wait the code takes
 *                           for the controller's reach (class R of section
 *                           4); a few milliseconds; no value
 *   HsEventInit             any, not held. A notification event
 *   HsEventSet, HsEventReset   any, held allowed
 *   HsEventWait             work, no lock. Its answer is read with
 *                           HsSignalled and HsCancelled and no other way
 *   HsIrqSync               deferred, work, controller lock held or not,
 *                           poll and staging locks free, before stop step 4.
 *                           Returns the value of its RDCU_IRQ_FN.
 *   HsWake                  any, held allowed
 *   HsKick                  any, held allowed: asks for the deferred run
 *   HsPciRead, HsPciWrite   work, no lock: the controller's own function,
 *                           size 1, 2 or 4. A failed read is all ones; a
 *                           write answers its RDCU_STATUS
 *   HsPciReadAt             work, no lock: another function, read only; all
 *                           ones where the host has no route
 *   HsBusMasterOff          work, not held: nonzero when the function no
 *                           longer masters
 *   HsDev                   any: the i-th of the controller's USB_MAX_DEVICES
 *                           device slots
 *   HsPageAlloc, HsPageFree work, not held: memory the controller reads,
 *                           zeroed, contiguous, below 4 GB, aligned to its
 *                           size rounded up to a power of two (a page at
 *                           least), which it then does not cross (the
 *                           blocks dmapool.c divides are these)
 *
 * Step 5b (design record 0056, section 7, "Step 5b as built"):
 *
 *   HsSleepB(hc, ms, onstop)   work, no lock: a sleep of class B of
 *                           section 4 (a start, a reset, a resume, a
 *                           retry), written as a statement: when the cancel
 *                           word ends it, the statement onstop runs, which
 *                           takes the function's failure path (a goto, a
 *                           return or a break of the enclosing loop; it is
 *                           not wrapped, so a break or continue in it is the
 *                           loop's). It is an if with an else of its own:
 *                           never the body of an if that has an else
 *   HsAbandon(hc)           the status a function abandoned so answers:
 *                           USB_ERR_NODEV when the cancel word says gone,
 *                           USB_ERR_ABORTED when it says stopping (section
 *                           4, class B)
 *   HsPollAfter(hc)         any, no lock: after a transfer was ended or
 *                           given to the core, its callback asked for: a
 *                           kick, the deferred run, which work may not
 *                           call, running it later (section 5.3)
 *   HsGetConfig(hc, index, name, def)   work: a setting, the value latched
 *                           at the controller's start, USB_HC.Set[index],
 *                           index an RDCU_SET_* (section 6.2); name and def
 *                           are the seam's spelling, kept at the call sites
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#ifndef USBHSVC_H
#define USBHSVC_H

/* The compiler's own header, for va_list, which UsbVFormat's declaration
   in usbnt.h needs (roadmap questions 46 and 510). */
#include <stdarg.h>

/* rdcuhost.h through rdcucore.h, whose heads USB_HC, USB_DEV and USB_PIPE
   begin with (record 0057, question 555; record 0056, step 5b) */
#include "rdcucore.h"
#include "rdcutypes.h"

/* The seam's types, their spelling kept. */
typedef RDCU_TOKEN      OS_IRQL;
typedef RDCU_EVENT      OS_EVENT;
typedef RDCU_UPTR       USB_UPTR;
#define OS_EVENT_SIZE               RDCU_EVENT_SIZE
#define OS_ASSERT(name, cond)       typedef char name[(cond) ? 1 : -1]
#define OS_OFFSET(type, field)      ((ULONG)(USB_UPTR)&(((type *)0)->field))

/* The services with no handle, their spelling kept. */
#define OsAlloc(size)               RdcuSvcMemAlloc((RDCU_SIZE)(size))
#define OsFree(p)                   RdcuSvcMemFree(p)
#define OsStallUs(us)               RdcuSvcStall((RDCU_U32)(us))
#define OsTimeMs()                  ((ULONG)RdcuSvcClockMs())
#define OsLogStr(str)               ((void)RdcuSvcLogLine(str))
#define OsIn8(port)                 ((UCHAR)RdcuSvcIoIn8((RDCU_U32)(port)))
#define OsIn16(port)                ((USHORT)RdcuSvcIoIn16((RDCU_U32)(port)))
#define OsIn32(port)                ((ULONG)RdcuSvcIoIn32((RDCU_U32)(port)))
#define OsOut8(port, val)           RdcuSvcIoOut8((RDCU_U32)(port), (RDCU_U8)(val))
#define OsOut16(port, val)          RdcuSvcIoOut16((RDCU_U32)(port), (RDCU_U16)(val))
#define OsOut32(port, val)          RdcuSvcIoOut32((RDCU_U32)(port), (RDCU_U32)(val))
#define MmioRd8(a)                  ((UCHAR)RdcuSvcRegRead8((volatile void *)(a), 0))
#define MmioRd16(a)                 ((USHORT)RdcuSvcRegRead16((volatile void *)(a), 0))
#define MmioRd32(a)                 ((ULONG)RdcuSvcRegRead32((volatile void *)(a), 0))
#define MmioWr8(a, v)               RdcuSvcRegWrite8((volatile void *)(a), 0, (RDCU_U8)(v))
#define MmioWr16(a, v)              RdcuSvcRegWrite16((volatile void *)(a), 0, (RDCU_U16)(v))
#define MmioWr32(a, v)              RdcuSvcRegWrite32((volatile void *)(a), 0, (RDCU_U32)(v))

extern  ULONG UsbDebugLevel;

/* The bodies of the names that are more than one service's expression. A
   unit that calls none of them keeps none of them. */
#if defined(__GNUC__)
#define HS_INLINE                   static __inline__
#else
#define HS_INLINE                   static __inline
#endif

/* Little-endian, as the bytes of configuration space lie in the buffer;
   all ones of the size for a read that did not move all of it. */
HS_INLINE ULONG HsPciValue(const RDCU_U8 *b, RDCU_STATUS r, RDCU_U32 moved, int size)
{
    ULONG v = 0;
    int i;

    if (r != RDCU_OK || moved != (RDCU_U32)size) {
        return (size == 1) ? 0xFFUL : (size == 2) ? 0xFFFFUL : 0xFFFFFFFFUL;
    }
    for (i = size - 1; i >= 0; i--) {
        v = (v << 8) | b[i];
    }
    return v;
}

HS_INLINE ULONG HsPciReadOn(RDCU_HOST *host, ULONG off, int size)
{
    RDCU_U8 b[4];
    RDCU_U32 moved = 0;
    RDCU_STATUS r;

    r = RdcuSvcPciRead(host, (RDCU_U32)off, b, (RDCU_U32)size, &moved);
    return HsPciValue(b, r, moved, size);
}

HS_INLINE ULONG HsPciReadAtOn(RDCU_HOST *host, ULONG bus, ULONG dev, ULONG fn, ULONG off, int size)
{
    RDCU_U8 b[4];
    RDCU_U32 moved = 0;
    RDCU_STATUS r;

    r = RdcuSvcPciReadAt(host, (RDCU_U32)bus, (RDCU_U32)dev, (RDCU_U32)fn, (RDCU_U32)off, b, (RDCU_U32)size,
                         &moved);
    return HsPciValue(b, r, moved, size);
}

/* RDCU_OK when every byte was written; RDCU_E_SHORT when fewer were. */
HS_INLINE RDCU_STATUS HsPciWriteOn(RDCU_HOST *host, ULONG off, ULONG val, int size)
{
    RDCU_U8 b[4];
    RDCU_U32 moved = 0;
    RDCU_STATUS r;

    b[0] = (RDCU_U8)(val & 0xFF);
    b[1] = (RDCU_U8)((val >> 8) & 0xFF);
    b[2] = (RDCU_U8)((val >> 16) & 0xFF);
    b[3] = (RDCU_U8)((val >> 24) & 0xFF);
    r = RdcuSvcPciWrite(host, (RDCU_U32)off, b, (RDCU_U32)size, &moved);
    if (r == RDCU_OK && moved != (RDCU_U32)size) {
        r = RDCU_E_SHORT;
    }
    return r;
}

/* Cancelled, the whole of the time again in stalls of 100 us: how much of
   it the sleep had passed is not known (record 0056, section 4). */
HS_INLINE void HsSleepWholeOn(RDCU_HOST *host, ULONG ms)
{
    ULONG n;

    if (RdcuSvcSleep(host, (RDCU_U32)ms) == RDCU_WAIT_CANCELLED) {
        for (n = ms * 10; n != 0; n--) {
            RdcuSvcStall(100);
        }
    }
}

/* USB_PAGE_SIZE (usbnt.h), which is not declared here yet. */
#define HS_PAGE                     4096UL

/* A block above a page (the interim xHCI core's scratchpad) is aligned to
   its size rounded up, since the service refuses one that crosses its
   boundary and a boundary below the size always would. */
HS_INLINE void *HsPageAllocOn(RDCU_HOST *host, ULONG size, ULONG *phys)
{
    RDCU_DEVADDR at = 0;
    RDCU_SIZE align = HS_PAGE;
    void *p;

    while (align < (RDCU_SIZE)size && align < 0x80000000UL) {
        align *= 2;
    }
    p = RdcuSvcDmaAlloc(host, (RDCU_SIZE)size, align, align, &at);
    *phys = (ULONG)at;
    return p;
}

/* Publish descriptor words before making them reachable by the controller.
   Deferred or work context, with the controller lock held or free. */
HS_INLINE void HsOrder(void)
{
    volatile RDCU_U32 word = 0;

    (void)RdcuSvcAtomicXchg(&word, 0);
}

#define HsLock(hc)                      RdcuSvcCtlLock((hc)->Host)
#define HsUnlock(hc, irql)              RdcuSvcCtlUnlock((hc)->Host, irql)
#define HsSleep(hc, ms)                 RdcuSvcSleep((hc)->Host, (RDCU_U32)(ms))
#define HsSleepWhole(hc, ms)            HsSleepWholeOn((hc)->Host, ms)
#define HsEventInit(hc, ev)             RdcuSvcEventInit((hc)->Host, ev, RDCU_EVENT_NOTIFICATION)
#define HsEventSet(hc, ev)              RdcuSvcEventSet((hc)->Host, ev)
#define HsEventReset(hc, ev)            RdcuSvcEventReset((hc)->Host, ev)
#define HsEventWait(hc, ev, ms)         RdcuSvcEventWait((hc)->Host, ev, (RDCU_U32)(ms))
#define HsSignalled(answer)             ((answer) == RDCU_WAIT_SIGNALLED)
#define HsCancelled(answer)             ((answer) == RDCU_WAIT_CANCELLED)
#define HsIrqSync(hc, fn, ctx)          RdcuSvcIrqSync((hc)->Host, fn, ctx)
/* nothing after RdcuCtlClose, whose word they read (USB_HC.Closed; design
   record 0056, section 5.5, step 5b): a callback the release runs wakes and
   kicks nothing */
#define HsWake(hc)                      ((hc)->Closed ? (void)0 : RdcuSvcWakeWork((hc)->Host))
#define HsKick(hc)                      ((hc)->Closed ? (void)0 : RdcuSvcKick((hc)->Host))
#define HsPciRead(hc, off, size)        HsPciReadOn((hc)->Host, off, size)
#define HsPciWrite(hc, off, val, size)  HsPciWriteOn((hc)->Host, off, val, size)
#define HsPciReadAt(hc, bus, dev, fn, off, size)    HsPciReadAtOn((hc)->Host, bus, dev, fn, off, size)
#define HsBusMasterOff(hc)              (RdcuSvcBusMasterOff((hc)->Host) == RDCU_OK)
#define HsDev(hc, i)                    (&(hc)->Devs[i])
#define HsPageAlloc(hc, size, phys)     HsPageAllocOn((hc)->Host, size, phys)
#define HsPageFree(hc, p, size)         RdcuSvcDmaFree((hc)->Host, p, (RDCU_SIZE)(size))
#define HsSleepB(hc, ms, onstop)        if (!HsCancelled(HsSleep(hc, ms))) { } else { onstop; }
/* The failed start's status after cancellation, in work context. */
HS_INLINE RDCU_STATUS HsAbandonOn(RDCU_HOST *host)
{
    return RdcuSvcWaitCancelled(host) == RDCU_CANCEL_GONE ? RDCU_E_GONE : RDCU_E_CANCELLED;
}

#define HsAbandon(hc)                  HsAbandonOn((hc)->Host)

typedef ULONG (*HS_POLL_READ)(void *context, ULONG reg);

#define HS_START_POLL_STALL_US 1000UL
#define HS_POLL_STEP_US          20UL

/* Work context, no lock. The host supplies this statement at start. */
HS_INLINE RDCU_U32 HsStartPollStallUs(RDCU_U32 caps)
{
    return (caps & RDCU_CAP_SEGMENT_BOUNDED) ? 0 : HS_START_POLL_STALL_US;
}

typedef struct HS_WAIT_BOUND {
    RDCU_U32 Limit;
    RDCU_U32 Left;
    RDCU_U32 Sample;
    RDCU_U32 ProbeLeft;
} HS_WAIT_BOUND;

#define HS_WAIT_PACE  0
#define HS_WAIT_PROBE 1
#define HS_WAIT_SPENT 2

/* Work context, no lock. Limit and nonzero step use the same units. */
HS_INLINE void HsWaitBoundInit(HS_WAIT_BOUND *bound, RDCU_U32 limit,
                                RDCU_U32 step, RDCU_U32 sample)
{
    RDCU_U32 polls = limit / step + (limit % step != 0);

    bound->Limit = polls > (0xFFFFFFFFUL - 64UL) / 4UL ?
                   0xFFFFFFFFUL : polls * 4UL + 64UL;
    bound->Left = bound->Limit;
    bound->Sample = sample;
    bound->ProbeLeft = 0;
}

/* Work context, no lock. The caller checks completion and cancellation
   before each look and leaves on HS_WAIT_SPENT. A probe replaces the
   usual delay and leaves one final look after 16 ms of guaranteed stalls. */
HS_INLINE int HsWaitBoundSpent(HS_WAIT_BOUND *bound, RDCU_U32 sample,
                               RDCU_U32 probe_stalls, const char *trace)
{
    if (sample != bound->Sample) {
        bound->Sample = sample;
        bound->Left = bound->Limit;
        bound->ProbeLeft = 0;
    }
    if (bound->Left != 0) {
        if (--bound->Left != 0)
            return HS_WAIT_PACE;
        bound->ProbeLeft = 16000UL / (50UL * probe_stalls);
    }
    if (bound->ProbeLeft != 0) {
        while (probe_stalls-- != 0)
            RdcuSvcStall(50);
        bound->ProbeLeft--;
        return HS_WAIT_PROBE;
    }
    (void)RdcuSvcLogLine(trace);
    return HS_WAIT_SPENT;
}

/* The time a waiter saw pass (design record 0125): each look adds the
   clock's time since the look before. Up to 17 ms, above the coarsest
   clock's step (16), counts whole; more counts for at most a quarter of
   the limit, from 1 to 50 ms. A machine that stood still, or a clock that
   jumped, forward or back, so uses up a quarter of a wait, and does not
   end it: a millisecond is left for a look after it, once. limit is the
   first value of Spent at which the caller ends its wait. Any context; the caller serializes. */
#define HS_SEEN_STEP_MS     50UL
#define HS_SEEN_LEAST_MS    17UL
typedef struct _HS_SEEN {
    RDCU_U32    Last;       /* the clock at the latest look */
    RDCU_U32    Spent;      /* the time seen since the start */
    RDCU_U32    Held;       /* the look after a long gap was given */
} HS_SEEN;

HS_INLINE void HsSeenStart(HS_SEEN *seen, RDCU_U32 now)
{
    seen->Last = now;
    seen->Spent = 0;
    seen->Held = 0;
}

HS_INLINE RDCU_U32 HsSeenMs(HS_SEEN *seen, RDCU_U32 now, RDCU_U32 limit)
{
    RDCU_U32 step = limit / 4;
    RDCU_U32 gone = (RDCU_U32)(now - seen->Last);

    if (step > HS_SEEN_STEP_MS)
        step = HS_SEEN_STEP_MS;
    if (step == 0)
        step = 1;
    seen->Last = now;
    if (gone <= HS_SEEN_LEAST_MS) {
        seen->Spent += gone;
        return seen->Spent;
    }
    if (gone < step)
        step = gone;
    if (!seen->Held && limit != 0 && seen->Spent + step >= limit) {
        seen->Held = 1;
        seen->Spent = limit - 1;
    } else {
        seen->Spent += step;
    }
    return seen->Spent;
}

/* Work context, no lock. The reader performs one register read, with no
   wait. Test once even at a zero timeout, and once after the last wake:
   a sleep may resume after the deadline. The time is the time seen
   (HsSeenMs), so a standstill of the machine does not end the wait. The initial spin uses only
   the budget granted for this start. A stopped-clock probe has its own
   stall bound. */
HS_INLINE RDCU_STATUS HsPollRegOn(RDCU_HOST *host, HS_POLL_READ read, void *context,
                                   ULONG reg, ULONG mask, ULONG value,
                                   RDCU_U32 timeout_ms, RDCU_U32 stall_us)
{
    RDCU_U32 start = OsTimeMs();
    HS_WAIT_BOUND bound;
    HS_SEEN seen;
    RDCU_U32 now;
    RDCU_U32 probe_stalls = stall_us == 0 ? 2 : 1;
    int count;

    HsWaitBoundInit(&bound, timeout_ms, 1, start);
    HsSeenStart(&seen, start);
    for (;;) {
        if (RdcuSvcWaitCancelled(host) != RDCU_CANCEL_NONE)
            return HsAbandonOn(host);
        if ((read(context, reg) & mask) == value)
            return RDCU_OK;
        now = OsTimeMs();
        if (HsSeenMs(&seen, now, timeout_ms) >= timeout_ms)
            return RDCU_E_TIMEOUT;
        count = HsWaitBoundSpent(&bound, now, probe_stalls, "start.reg.poll.cap");
        if (count == HS_WAIT_SPENT)
            return RDCU_E_TIMEOUT;
        if (count == HS_WAIT_PROBE && probe_stalls == 1)
            continue;
        if (stall_us != 0) {
            RdcuSvcStall(HS_POLL_STEP_US);
            stall_us = stall_us > HS_POLL_STEP_US ? stall_us - HS_POLL_STEP_US : 0;
            continue;
        }
        if (HsCancelled(RdcuSvcSleep(host, 1)))
            return HsAbandonOn(host);
    }
}

#define HsPollReg(hc, read, context, reg, mask, value, timeout_ms) \
    HsPollRegOn((hc)->Host, read, context, reg, mask, value, timeout_ms, 0)

#define HsPollAfter(hc)                 HsKick(hc)
#define HsGetConfig(hc, index, name, def)   ((ULONG)(hc)->Set[index])

#endif
