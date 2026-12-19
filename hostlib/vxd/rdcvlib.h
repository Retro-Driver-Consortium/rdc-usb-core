/* rdcvlib.h - the VxD helpers' interface: what a VxD host gives them, and what they
   give it (design record 0035, section 3).

   Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.

   Source fingerprints for the rdc-usb-windows files as moved:
   src/vxd/rdcuhost.h
     SHA-256 b6e5bb721ae8fad8eb92c563ca9bc2a45a250ed35d7ae3d742c0dec21a60708d
     Git blob 4b6c5d335f3ad15e0d8bf41f6f7db03ba40b2b2d
   src/vxd/rdcuos.c
     SHA-256 ccd75071ea26b1e7c923b4a063c758968403997f12b46460c74872be5bdcf198
     Git blob e25fa57b7d6a65d395af3baf7cca99dda2879276

   The types, the counters, the event and the wrappers' and thunks' declarations
   are moved from rdc-usb-windows's src/vxd/rdcuhost.h and rdcuos.c (record 0035 snapshot), every line placed in
   scripts/arrival/vxdhost-ranges.json; the host's table, the states and the
   functions written new from record 0035.

   The helpers know nothing of the core: no file of hostlib/vxd includes usbnt.h,
   usbos.h or rdcuhost.h. A host gives its work as the callbacks of RDCV_HOST and
   implements the core's services on top of the functions below, in a thin file of
   its own (section 3).

   Contexts, as each function below states its own:
     "control"   in the host's control entry, at the message the host names (ring 0,
                 interrupts on), never inside a callback of the helpers;
     "pump"      inside a pump (the global event, or a host's synchronous entry),
                 on the caller's stack or on the work stack;
     "work"      on the work stack, inside work_body or what it calls;
     "any"       any of those, and with the helpers' lock held, but not at
                 interrupt time unless it says so. */
#ifndef RDCVLIB_H
#define RDCVLIB_H

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned long u32;
typedef signed long s32;

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

#ifndef NULL
#define NULL ((void *)0)
#endif

/* ---- constants ---- */

/* the levels given to logf: usbnt.h's LOG_ERR and LOG_INFO, held equal by a
   compile-time check in each host's seam file (section 3.5) */
#define RDCV_LOG_ERR            1
#define RDCV_LOG_INFO           2

/* the identity a kept function answers: usbos.h's OS_PCI_ID_HIDDEN (record 0014),
   held equal by a compile-time check in each host's seam file (section 3.5) */
#define RDCV_PCI_ID_HIDDEN      0x0001FFFFUL

/* results */
#define RDCV_OK                 0
#define RDCV_ERR_STATE          (-1)    /* not callable in the helpers' present state */
#define RDCV_ERR_NOPCI          (-2)    /* no PCI configuration mechanism #1 */
#define RDCV_ERR_NOPOOL         (-3)    /* every rung of the pool's ladder refused */
#define RDCV_ERR_CLOCK          (-4)    /* the Windows 3.0 clock failed its check */
#define RDCV_ERR_BUSY           (-5)    /* a pump is running, or admission is closed */
#define RDCV_ERR_ACTIVE         (-6)    /* the stop found a callback still active */
#define RDCV_ERR_DMA            (-8)    /* invalid or overlapping supplied DMA range */
#define RDCV_ERR_FENCE          (-7)    /* containment could not be verified */

/* the host's choice of clock (section 3.3) */
#define RDCV_CLOCK_AUTO         0       /* from Get_VMM_Version, logged */
#define RDCV_CLOCK_VTD          1       /* VTD_Get_Real_Time, forced, not logged */

/* the clock chosen */
#define RDCV_CLK_VTD            0       /* VTD_Get_Real_Time, 1,193 counts a millisecond */
#define RDCV_CLK_SYSTIME        1       /* Get_System_Time, 1 count a millisecond (RDCV_WIN3) */

/* the helpers' states (section 3.10) */
#define RDCV_S_INIT             0
#define RDCV_S_PREPARED         1
#define RDCV_S_ARMED            2
#define RDCV_S_STOPPED          3
#define RDCV_S_FAILED           4

/* the worker's states (rdcv_worker_state) */
#define RDCV_W_NEW              0
#define RDCV_W_RUNNING          1
#define RDCV_W_PARKED           2
#define RDCV_W_IDLE             3
#define RDCV_W_DEAD             4

#define RDCV_LADDER_MAX         4       /* rungs of the pool's ladder */
#define RDCV_WINDOWS_MAX        16      /* register windows mapped ahead */
#define RDCV_DEFER_SLOTS        8       /* deadline slots, one per controller (section 3.9) */

#define RDCV_RESERVE_DEPTH      8       /* maximum nested reservations */

/* ---- what the host gives: one table, given to rdcv_init, read-only after ----

   Each callback's rules (record 0035, section 3.8):

   work_body     called once, from the pump, on the work stack, the lock not held;
                 calls rdcv_pass_begin, its pass, rdcv_pass_end and rdcv_yield in a
                 loop and never returns (rdcv_work_end when it has nothing to run).
                 May park only at rdcv_sleep, rdcv_wait and rdcv_yield, never with
                 the lock held. May call any rdcv_ function but the pump,
                 rdcv_sync_begin, rdcv_prepare, rdcv_arm and rdcv_stop.
   deferred      called from the pump at most once a millisecond, never while the
                 worker runs and never nested in itself, on the caller's stack, once
                 the host has called rdcv_deferred_ready(1). Must not park: a wait
                 inside it is served inline and counted. May call the lock, events,
                 rdcv_wake, rdcv_kick, memory, PCI, the log, rdcv_defer_at.
   inline_poll   the deferred run inside a wait, never nested in itself or in
                 deferred; as deferred. NULL when the host has none.
   after_event   optional (NULL): called at the end of each outermost pump pass, on
                 the caller's stack; must not park or enter the pump; may call
                 rdcv_kick and the host's own services allowed at event time.
   defer_run     optional (NULL until the host takes the contract's deadline
                 service): the deferred run of one slot whose deadline has come,
                 its slot consumed before the call; as deferred.
   pci_kept      whether the host keeps a function from the core; called with
                 interrupts on or off and the lock perhaps held; calls nothing.
   logf          the formatter the helpers' messages go through (the core's UsbLog,
                 so that every line is written as the host writes it today); never
                 called from a time-out or at interrupt time; must allow a call with
                 the lock held, and must not block or schedule. */
typedef struct {
    void (*work_body)(void);
    void (*deferred)(void);
    void (*inline_poll)(void);
    void (*after_event)(void);
    void (*defer_run)(u32 slot);
    int (*pci_kept)(u32 bus, u32 dev, u32 fn);
    void (*logf)(u32 level, const char *fmt, ...);
    u32 *stack;                 /* the work stack: the host's locked data */
    u32 stack_dwords;           /* its size in dwords (4,096 for 16 KB) */
    u32 period_ms;              /* the time-out's period (10) */
    u32 pass_ms;                /* an idle worker's pass (100) */
    u32 budget_ms;              /* a pump's budget (2) */
    u32 heap_part;              /* the heap's bytes, at most a quarter of the pool (64 KB) */
    u32 ladder[RDCV_LADDER_MAX];        /* the pool's rungs in pages, largest first, 0 ends */
    u32 max_phys_page;          /* the highest physical page number (0FFFFFh: below 4 GB) */
    u32 clock;                  /* RDCV_CLOCK_AUTO or RDCV_CLOCK_VTD */
    u32 com_port;               /* COM1's base (3F8h) to copy the log there, 0 for E9h only */
    u32 map_ahead;              /* register windows mapped ahead (Windows 3.x), else on demand */
    u32 callback_us;            /* qualified maximum indivisible IF-enabled callback */
    u32 boundary_us;            /* qualified dispatch/after_event/check overhead */
    /* Any context. Bounded by StopRequestUs. No log. May call only rdcv_contain,
       rdcv_contain_status, rdcv_contain_generation and rdcv_clock_get_limits. */
    void (*stop_request)(u32 generation, u32 reason);
    u32 host_size;              /* sizeof(RDCV_HOST) for qualified hosts, zero for legacy */
    u32 dma_lin, dma_phys, dma_bytes; /* qualified host's locked contiguous range */
} RDCV_HOST;

/* ---- the counters the figures print ---- */
typedef struct {
    u32 heap_size, heap_used, heap_peak, allocs, frees;
    u32 dma_pages, dma_used;
    u32 parks, stalls, late_max, breaches, lock_max, changes;
    u32 devices;                /* the host's: the devices its client saw */
    u32 stall_80;               /* stalls made of port 80h reads (RDCV_WIN3, below VMM 3.0Ah) */
    u32 tsc_held;               /* waits whose clock showed their length before the counter did */
    u32 dma_align_loss, dma_boundary_loss, dma_peak, dma_high, dma_bad_free;
} RDCV_STATS;

extern RDCV_STATS rdcv_stats;
extern const RDCV_HOST *rdcv_host;

/* ---- an event: a flag ---- */
typedef struct {
    volatile u32 signaled;
} RDCV_EVENT;

/* ---- the lifecycle (rdcvvmm.c; section 3.10) ----
   rdcv_init      control, first: the table kept, nothing called.
   rdcv_prepare   control: the clock's choice and, where it can be made then, the
                  Windows 3.0 check; the PCI probe; the pool by its ladder; the
                  windows mapped ahead. No time-out, no event, no register of a
                  controller written, no callback called. Once only.
   rdcv_arm       control, after rdcv_prepare: the check if rdcv_prepare left it,
                  then the time-out armed and the pump admitted. Once only; refused
                  after a failed arm (no retry).
   rdcv_stop      control (System_Exit): admission closed, the time-outs and the
                  event cancelled, the active entries counted; RDCV_ERR_ACTIVE, and
                  nothing to be given back, when one is still active. Qualified
                  hosts finish their stop and worker unwind before calling this
                  delivery shutdown entry, with IF enabled and no contract lock.
   rdcv_pool      any: the pool taken (0s before it). */
void rdcv_init(const RDCV_HOST *host);
int rdcv_prepare(void);
/* IF-enabled control. Qualified prepare leaves controller mapping to arm. */
int rdcv_prepare_qualified(void);
int rdcv_arm(void);
int rdcv_stop(void);
u32 rdcv_state(void);
void rdcv_pool(u32 *pages, u32 *phys, u32 *lin);

/* ---- the pump (rdcvexec.c; section 3.8) ----
   rdcv_sync_begin   a host's synchronous entry (a V86 callback), first: the pump's
                     guard taken, or RDCV_ERR_BUSY (a pump is running, or admission
                     is closed) with nothing changed; never from inside a pump.
   rdcv_pump_until   after rdcv_sync_begin succeeds, on the caller's stack.
                     Gives back the guard. Returns 1 when done(ctx) succeeds,
                     or 0 after timeout, with expire(ctx) called under the
                     guard. The legacy path also calls expire on closed admission.
                     The qualified path returns RDCV_ERR_STATE on entry while
                     closing, or 0 if closing latches during a pass or if
                     expire cannot be reserved. Neither case calls expire. DOS
                     publishes its cancellation and drives the stop entries.
                     ms may be any of the u32 range.
   rdcv_deferred_ready  any: whether deferred may be called (the host's start done). */
int rdcv_sync_begin(void);
int rdcv_pump_until(int (*done)(void *ctx), void (*expire)(void *ctx), void *ctx, u32 ms);
void rdcv_deferred_ready(int on);

/* ---- deadlines (rdcvexec.c; section 3.9) ----
   rdcv_defer_at     legacy host entry, any, interrupts on or off: the slot's request kept when it is
                     earlier than the one outstanding (1), ignored when later (0),
                     refused when the slot is closed (-1); its run comes through
                     defer_run, out of interrupt context and never re-entered, and
                     the time-out is armed from the pump's end (a request made
                     outside a pump schedules the event for it).
   rdcv_defer_close  any, including interrupt time and with a contract lock held.
                     After RdcuCtlClose returns, discard the request and close
                     the slot under saved flags. Returns within BoundaryUs
                     without waiting. Later requests for the slot are dropped. */
int rdcv_defer_at(u32 slot, u32 ms);
void rdcv_defer_close(u32 slot);

/* Opt-in Windows 3.x service clocks (record 0115). Time bounds are in
   microseconds unless otherwise stated. Split counts are low word first. */
#define RDCV_CLOCK_VERSION          3
#define RDCV_CLOCK_CPU_EMULATED     1
#define RDCV_CLOCK_CPU_PHYSICAL     2
#define RDCV_CLOCK_CPU_PENTIUM_M_D800 1
#define RDCV_CLOCK_CPU_PROOF_EMULATOR 1UL
#define RDCV_CLOCK_CPU_PROOF_PHYSICAL 2UL
#define RDCV_CLOCK_CLOSED           0
#define RDCV_CLOCK_LIVE             1
#define RDCV_CLOCK_BRIDGING         2
#define RDCV_CLOCK_CLOSING          3

#define RDCV_CLOCK_NO_TSC           1
#define RDCV_CLOCK_NO_TIMER_PROOF   2
#define RDCV_CLOCK_BAD_INVENTORY    3
#define RDCV_CLOCK_NO_CONTINUITY    4
#define RDCV_CLOCK_RATE             5
#define RDCV_CLOCK_CHECK_EXPIRED    6
#define RDCV_CLOCK_PHASE_EXPIRED    7

#define RDCV_CLOCK_STALL_SOURCE     8
#define RDCV_CLOCK_BAD_CONFIGURATION 9
#define RDCV_CLOCK_UNRESERVED       10
#define RDCV_CLOCK_NO_WITNESS       11

#define RDCV_SOURCE_NONE            0
#define RDCV_SOURCE_TSC             1
#define RDCV_SOURCE_VTD             2

#define RDCV_CLOCK_IRQ0_VERIFIED    0x01
#define RDCV_CLOCK_CATCHUP_PENDING  0x02
#define RDCV_CLOCK_WINDOW_DIRTY     0x04
#define RDCV_CLOCK_CONTINUITY_LOST  0x08
#define RDCV_CLOCK_TRANSIENT_FAULT  0x10

typedef struct {
    u32 Controller;
    u32 DeliveryMode;
    u32 LockUs;
    u32 IfOffUs;
    u32 PciAddress;              /* bus 15-8, device 7-3, function 2-0 */
    u32 PciVendor, PciDevice;
    u32 PciClass;                /* (base class << 16) | (subclass << 8) | interface */
} RDCV_CLOCK_SPAN;

typedef struct {
    u32 Flags;
    u32 ServiceGeneration;       /* changes on any break in clean IRQ0 service */
    u32 ServicedTicks[2];        /* cumulative verified IRQ0 services */
    u32 PhaseUs;                 /* from the last PIT boundary */
    u32 PhaseUncertaintyUs;
} RDCV_CLOCK_EVIDENCE;

typedef struct {
    u32 Version;
    u32 Size;
    u32 VmmVersion;
    u32 Configuration;           /* caller hint, ignored by recorded-leg binding */
    u32 CpuLeg;                  /* emulated or physical */
    u32 CpuModel;
    u32 CpuProof;                /* caller hint, ignored by recorded-leg binding */
    u32 Usb4Requested;
    u32 ManagerFineRate;
    u32 PitReload;
    u32 SystemTimeIncrement;     /* whole milliseconds per serviced tick */
    u32 SystemTimeCarryNum;      /* additional milliseconds per serviced tick */
    u32 SystemTimeCarryDen;
    u32 SystemTimeCarryPhase;    /* numerator remainder at serviced tick zero */
    u32 TimerProof;
    u32 BiosHandoff;
    u32 SmiBounded;
    u32 Continuity;
    u32 ReferencePpm;            /* interval error relative to observed time, including sleep */
    u32 ReferenceErrorUs;        /* per read error including quantization/skew */
    u32 StallOverheadUs;         /* complete piece upper bound above request */
    const volatile u32 *InterruptDepth; /* the host's VPICD handler nesting */
    u32 TransientPpm;
    u32 DeviationPpm;
    u32 MeasurementPpm;
    u32 MismatchPpm;
    u32 AnchorErrorUs;
    u32 PresentationErrorUs;
    u32 MinWindowUs;
    u32 MaxUncheckedUs;
    u32 MaxCatchupUs;
    u32 MaxSampleGapUs;
    u32 MaxAnchorUs;
    u32 ConvergenceUs;
    u32 IrqLatencyUs;
    u32 DiagnosticHoldUs;
    u32 StopReserveUs;
    u32 TickMs;
    u32 InventoryCount;
    RDCV_CLOCK_SPAN Inventory[RDCV_DEFER_SLOTS];
    u32 SetLockUs;
    u32 SetIfOffUs;
    u32 CallbackUs;
    u32 BoundaryUs;
    u32 ActualCount;
    RDCV_CLOCK_SPAN Actual[RDCV_DEFER_SLOTS];
    /* IF-enabled control/pump, no contract lock. Bracket timer service and
       report interval faults since the prior observation. ServicedTicks[0]
       gives the sampled value of Irq0Serviced. Zero refuses proof. */
    int (*Evidence)(void *context, RDCV_CLOCK_EVIDENCE *sample);
    /* On 3.1x: IF enabled, InterruptDepth zero, no contract lock. Returns
       the extended VTD reference epoch in microseconds, or zero on loss of proof. */
    int (*ContinuityRead)(void *context, u32 us[2]);
    /* Any context, including IF clear. Independent stop-witness read in
       the reference epoch. NULL when either selected source is TSC. */
    int (*StopRead)(void *context, u32 us[2]);
    /* Any context, including IF clear. Delay on the selected stall source,
       between us and us + StallOverheadUs. NULL when either source is TSC. */
    void (*StallPiece)(void *context, u32 us);
    /* Reserved in this pin. Public qualification requires NULL. Historical
       diagnostics may certify the closed interval in IF-enabled control. */
    int (*RecoveryProof)(void *context, const u32 since[2], const u32 until[2]);
    void *Context;
    u32 StallSource;
    u32 WitnessSource;
    u32 TimeoutLateUs;
    u32 DispatchUs;
    u32 StopRequestUs;
    u32 DosStopCapUs;
    u32 ContainUs;
    u32 VpicdEntryUs;
    u32 VpicdExitUs;
    u32 ForeignUs;
    u32 IrqArrivals;
    u32 IrqDepth;
    u32 MapUs;
    u32 ArmSetupUs;
    u32 TscReadUs;               /* bound on one bracketed TSC read */
    u32 StopSegmentUs, ForeignRateUs, Irq0ServiceUs;
    volatile u32 *Irq0Serviced;   /* optional aligned IRQ0 service word in locked host data */
    u32 Irq0Advance;              /* 0 disables advance proof; 1 at acceptance, 2 distinct passes */
    u32 TailFixedUs, TailSlotUs;  /* measured fixed and per-slot scan costs */
    u32 PumpTailUs;               /* measured complete pump tail bound */
    u32 EdgeUs;                  /* exclusion edges and one retry poll iteration */
} RDCV_CLOCK_PROFILE;

typedef struct {
    u32 State;
    u32 Reason;
} RDCV_CLOCK_STATUS;

typedef struct {
    u32 Version;
    u32 Size;
    RDCV_CLOCK_STATUS Status;
    u32 Source;
    u32 Configuration;
    u32 RateNum[2];              /* TSC ticks per RateDen microseconds */
    u32 RateDen;
    u32 SlowRateNum[2];          /* same denominator as RateNum */
    u32 FastRateNum[2];
    u32 MeasurementPpm;
    u32 DeviationPpm;
    u32 MinWindowUs;
    u32 MaxUncheckedUs;
    u32 MaxCatchupUs;
    u32 MaxSampleGapUs;
    u32 MaxAnchorUs;
    u32 EnvelopePpm;
    u32 TransientPpm;
    u32 ReferencePpm;
    u32 ReferenceErrorUs;
    u32 AnchorErrorUs;
    u32 PresentationErrorUs;
    u32 SpanOverruns;
    u32 PhaseBoundUs;
    u32 LifetimeUs[2];          /* from epoch, zero when no cumulative expiry */
    u32 StopReserveUs;
    u32 ClockResolutionMs;
    u32 TickMs;
    u32 FineRate;               /* counts per millisecond */
    u32 PeriodNum;              /* PIT reload, over PeriodDen Hz */
    u32 PeriodDen;
    u32 InventoryCount;
    RDCV_CLOCK_SPAN Inventory[RDCV_DEFER_SLOTS];
    u32 SetLockUs;
    u32 SetIfOffUs;
    u32 CallbackUs;
    u32 BoundaryUs;
    u32 DetectUs;
    u32 HandoffUs;
    u32 ArmUs;
    u32 DispatchUs;
    u32 ProofFixedUs;            /* 2 * TscReadUs + 1 */
    u32 IntervalEnvelopePpm;    /* (FastRateNum - SlowRateNum) / SlowRateNum in ppm */
    u32 IrqArrivals;
    u32 IrqDepth;
    u32 HandoffReason;
    u32 ContainVerified;        /* inventory-index mask */
    u32 ContainUnverified;      /* inventory-index mask */
    u32 ContainGone;            /* inventory-index mask */
    u32 TimeoutLateUs;
    u32 MapUs;
    u32 ArmSetupUs;
    u32 ContainUs;
    u32 StopSegmentUs, ForeignRateUs, Irq0ServiceUs;
    volatile u32 *Irq0Serviced;   /* optional aligned IRQ0 service word in locked host data */
    u32 Irq0Advance;              /* 0 disables advance proof; 1 at acceptance, 2 distinct passes */
    u32 TailFixedUs, TailSlotUs;  /* measured fixed and per-slot scan costs */
    u32 PumpTailUs;               /* measured complete pump tail bound */
    u32 SyncDeadlineBaseUs;       /* includes fixed proof cost; add rate margin */
    u32 EdgeUs;                  /* measured exclusion and retry edge bound */
    u32 RetryUs;                 /* maximum window from the latest retained end */
} RDCV_CLOCK_LIMITS;

typedef struct {
    u32 ClockMs;
    u32 ClockFine[2];
    u32 ClockUnits;
} RDCV_ELAPSED;

/* Serialized IF-enabled control before controller use, with zero
   InterruptDepth and no contract lock. Prepared diagnostics may probe/map
   ahead. A qualified lifetime cannot requalify, even after delivery stops.
   A size or stop-hook refusal returns RDCV_ERR_STATE before opt-in.
   Other qualification attempts opt in and return RDCV_OK on admission
   or RDCV_ERR_CLOCK on refusal. */
int rdcv_clock_qualify(const RDCV_CLOCK_PROFILE *profile);
/* IF-enabled control with controller work quiesced. Reserve one diagnostic
   hold. Resume ordinary work only after check_live reconciles the timer. */
int rdcv_clock_diagnostic_begin(u32 us);
/* IF-enabled pump or control, no contract lock. RDCV_ERR_CLOCK revokes live
   admission. A verified bridge within its bounds returns RDCV_OK. */
int rdcv_clock_check_live(void);
/* Any context. Copies versioned limits and fault status under saved flags. */
int rdcv_clock_get_limits(RDCV_CLOCK_LIMITS *limits);
/* Any context, including interrupt, IF clear or a contract lock. Bounded
   snapshot from the live or reserved stop source. Returns RDCV_ERR_CLOCK
   when the source proof is exhausted. The caller must discard it on error. */
int rdcv_elapsed_read(RDCV_ELAPSED *elapsed);
/* Any context during a qualified epoch. Infallible scalar ClockUnits
   publication, including the stop reserve. */
u32 rdcv_clock_units(void);

/* ---- the clock (rdcvclk.c; section 3.3) ----
   rdcv_ms, rdcv_fine, rdcv_clock_read   any, interrupts on or off.
   rdcv_clock_sample    legacy: any but inside the timer's interrupt, interrupts
                        on or off, since it calls VPICD. Qualified: same
                        snapshot as rdcv_clock_read, held set to zero.
   rdcv_udelay          any but inside the timer's interrupt: a stall of at least us
                        microseconds (question 1209). Where VTD is there (VMM 3.0Ah
                        on), whichever clock, it holds interrupts off in pieces of
                        at most 50 us asked (question 1259); below it, interrupts
                        left as they are, of the time-stamp counter's ticks or of
                        port 80h reads at the rate taken by the check (question
                        1302). Qualified: the retained source supplies the
                        minimum through fault and drain, in bounded pieces.
   rdcv_step            any: a wait's step (50 us on VTD's counts where VTD is there;
                        below VMM 3.0Ah 50 us as rdcv_udelay makes it with
                        interrupts off, else until the count changes).
                        Qualified: one bounded 50 us stall.
   rdcv_clock_check     control (rdcv_prepare, rdcv_arm, or a host that chose
                        Get_System_Time), interrupts on (with them off it fails at
                        once): below VMM 3.0Ah it also takes the stalls' rates over
                        two windows of 100 counts (question 1302).
   rdcv_tsc_take        rdcv_prepare: the time-stamp counter's rate, where there is
                        one and VTD (question 1258); interrupts off for 10 ms;
                        quiet: no line unless the rate cannot be taken.
   rdcv_tsc_drop        any: no counter confirms the waits or makes the stalls from
                        now on, a host's own choice (a processor whose counter's
                        rate it knows to change).
   rdcv_tsc_ms          any, once the rate is taken (rdcv_tsc_per_ms not 0): the
                        counter's milliseconds since t, t moved on. */
u32 rdcv_ms(void);
/* Any context. Legacy returns VTD's remainder. Qualified returns ClockMs
   and sets part to zero. Use rdcv_elapsed_read for the paired qualified values. */
u32 rdcv_clock_read(u32 *part);
/* Same context as read. Legacy reports pending IRQ0 in held; qualified
   sets held to zero and uses the coherent elapsed snapshot. */
u32 rdcv_clock_sample(u32 *part, int *held);
u32 rdcv_fine(void);
u32 rdcv_fine_per_ms(void);
void rdcv_udelay(u32 us);
void rdcv_step(void);
u32 rdcv_clock_kind(void);
/* Initialization only, before delivery. Drops the epoch and sticky opt-in. */
void rdcv_clock_init(u32 kind);
int rdcv_clock_advances(void);
int rdcv_clock_stands(void);
int rdcv_clock_check(void);
int rdcv_clock_has_vtd(void);
void rdcv_tsc_take(int quiet);
void rdcv_tsc_drop(void);
u32 rdcv_tsc_per_ms(void);
u32 rdcv_tsc_ms(u32 *t, u32 *rem);

/* ---- the lock and events (rdcvexec.c) ----
   any; the lock turns interrupts off and keeps EFLAGS; never park with it held. */
/* A qualified refusal leaves flags unchanged and grants no lock. */
#define RDCV_LOCK_REFUSED 0xFFFFFFFFUL
u32 rdcv_lock(void);
void rdcv_unlock(u32 flags);
void rdcv_event_init(RDCV_EVENT *ev);
void rdcv_event_set(RDCV_EVENT *ev);
void rdcv_event_reset(RDCV_EVENT *ev);
int rdcv_signalled(void *ev);

/* ---- the waits and the worker (rdcvexec.c; section 3.4) ----
   Legacy rdcv_sleep, rdcv_wait  any but inside the timer's interrupt (their clock's reads
                          call VPICD, rdcv_clock_sample): park on the work stack
                          once the budget is spent;
                          elsewhere, or with the lock held, served inline, counted
                          and logged once. rdcv_wait answers 1 when the event was set.
                          The length may be any of the u32 range; never early.
   rdcv_wake              any: the idle worker resumed at the next pump.
   rdcv_kick              any, interrupt time included: the event scheduled now.
   rdcv_yield             work: the end of a pass; returns at a later pump.
   rdcv_pass_begin, rdcv_pass_end  work: around each pass of work_body.
   rdcv_work_end          work: nothing more to run; never returns. */
void rdcv_sleep(u32 ms);
int rdcv_wait(RDCV_EVENT *ev, u32 ms);
/* The legacy wrappers map qualified timing faults to their legacy result
   types. The DOS adapter uses rdcv_wait_ex for a distinct fault outcome. */
#define RDCV_WAIT_FAULT     (-2)
#define RDCV_WAIT_CANCELLED (-1)
#define RDCV_WAIT_ELAPSED     0
#define RDCV_WAIT_SIGNALED    1
/* Qualified wait/sleep on the work stack, with IF enabled, zero
   InterruptDepth and no contract lock. A null event
   requests sleep. Cancellation wins over signal/timeout; consume clears a
   selected synchronization signal in the same saved-flags decision. The
   qualified DOS adapter always uses this entry for sleep and wait, and
   maps RDCV_WAIT_FAULT to cancellation. */
int rdcv_wait_ex(RDCV_EVENT *ev, u32 ms, const volatile u32 *cancel, int consume);
void rdcv_wake(void);
void rdcv_kick(void);
void rdcv_yield(void);
int rdcv_on_work_stack(void);
int rdcv_budget_spent(void);
void rdcv_park(u32 not_before, void *ev);
void rdcv_inline_poll(void);
void rdcv_pass_begin(void);
u32 rdcv_pass_end(void);
void rdcv_work_end(void);
u32 rdcv_worker_state(void);

/* ---- memory (rdcvheap.c) ----
   any; no DMA free: memory a controller may still reach is never reused. */
void rdcv_heap_init(u32 pool_lin, u32 pool_phys, u32 pool_size);
void rdcv_heap_drop(void);
void *rdcv_alloc(u32 size);
void rdcv_free(void *ptr);
void *rdcv_dma_alloc(u32 size, u32 *phys);

#define RDCV_DMA_MAX_PAGES     8192
#define RDCV_DMA_OWNERS        32
#define RDCV_DMA_SCRUB_PAGES   4

/* Serialized IF-enabled work or pump context. Whole pages; phys is required. */
void *rdcv_dma_alloc_within(u32 size, u32 align, u32 boundary, u32 owner, u32 *phys);
int rdcv_dma_free(void *p, u32 size);
/* Any context, including while an owner is being stopped. */
void rdcv_dma_keep(u32 owner);
void rdcv_dma_range(u32 *lin, u32 *phys, u32 *bytes, u32 *high_bytes);
/* IF-enabled pump tail, outside callbacks, no lock or interrupt depth. */
u32 rdcv_dma_scrub(void);

/* ---- PCI configuration (rdcvpci.c; section 3.5) ----
   any, interrupts on or off; mechanism #1, interrupts off across each pair. */
int rdcv_pci_probe(void);
u32 rdcv_pci_raw(u32 bus, u32 dev, u32 fn, u32 off);
u32 rdcv_pci_read(u8 bus, u8 dev, u8 fn, u32 off, int size);
void rdcv_pci_write(u8 bus, u8 dev, u8 fn, u32 off, u32 val, int size);
int rdcv_pci_bm_off(u8 bus, u8 dev, u8 fn);

/* ---- register windows (rdcvvmm.c; section 3.6) ----
   rdcv_map_ahead  control, before rdcv_prepare: a window to map ahead.
   rdcv_map        any where the host maps on demand (VMM 4.0); from the table where
                   it maps ahead. NULL, logged, when refused or not in the table. */
int rdcv_map_ahead(u32 phys, u32 len);
void *rdcv_map(u32 phys, u32 len);

/* ---- the log (rdcvlog.c, rdcvcom.c, rdcvexec.c) ----
   any, interrupts on or off: port E9h byte by byte, and COM1 when the host gives
   its base. */
void rdcv_log(const char *s);
void rdcv_com_putc(char c);
extern u16 rdcv_com_port;
void rdcv_figures(const char *when);

/* ---- inside the helpers: the executor's start and stop (rdcvexec.c) ---- */
/* Serialized control under saved flags inside rdcv_arm, before delivery. */
void rdcv_contain_new_generation(void);
void rdcv_exec_init(const RDCV_HOST *host);
int rdcv_exec_arm(void);
int rdcv_exec_stop(void);

/* ---- the service wrappers (rdcvsvc.asm, from WINUSB; rdcvvtd.asm): __cdecl,
   EBX, ESI, EDI and EBP kept. vmm_system_time is assembled only
   with RDCV_WIN3, so that a host that never calls them does not link them (record
   0035, section 5.4). ---- */
u32 __cdecl vmm_version(void);
u32 __cdecl vmm_page_alloc(u32 npages, u32 alignmask, u32 maxphyspg, u32 flags, u32 *phys, u32 *lin);
u32 __cdecl vmm_set_timeout(u32 ms, void *func, u32 ref);
void __cdecl vmm_cancel_timeout(u32 h);
u32 __cdecl vmm_global_event(void *func, u32 ref);
void __cdecl vmm_cancel_event(u32 h);
u32 __cdecl vtd_real_time(void);       /* VTD_Get_Real_Time, the low dword: 1,193,182 Hz */
u32 __cdecl vpicd_irq_status(u32 irq); /* VPICD_Get_IRQ_Complete_Status: the IRQ's status bits */
u32 __cdecl vmm_map_phys(u32 phys, u32 len);    /* _MapPhysToLinear: the linear address, 0FFFFFFFFh failed */
#ifdef RDCV_WIN3
u32 __cdecl vmm_system_time(void);      /* Get_System_Time: milliseconds */
#endif
void __cdecl vmm_page_free(u32 handle); /* _PageFree */

/* the time-out, event and deadline thunks (rdcvsvc.asm), and their targets */
void __cdecl thk_timer(void);
void __cdecl thk_event(void);
void __cdecl thk_defer(void);
void __cdecl vxd_timer(u32 vm, void *crs);
void __cdecl vxd_event(u32 vm, void *crs);
void __cdecl vxd_defer(u32 vm, void *crs);

/* the work stack's switch (rdcvswt.asm), and the C entry its thunk calls */
void __cdecl rdcv_switch(u32 *save, u32 sp);
void __cdecl rdcv_work_start(void);
void __cdecl rdcv_work_entry(void);

#endif
