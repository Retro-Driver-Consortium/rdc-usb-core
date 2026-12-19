/* rdcvtime.h - private qualified timing hooks for the VxD helpers and DOS.
   DOS owns VPICD entry and exit and the per-controller span brackets. DOS
   calls the private qualified timing and IRQ-span hooks from those paths.
   Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng. */
#ifndef RDCVTIME_H
#define RDCVTIME_H

#include "rdcvlib.h"

/* Any context. True after a qualification attempt, including refusal. */
int rdcv_clock_opted_in(void);
/* Any context. Snapshot, then ensure the span and safe stop fit the
   remaining allowance. Can publish a reading or latch a fault. */
int rdcv_clock_window(u32 span_us);
/* Any context during stop. Check the prospective span against the original
   hard expiries on the stop witness. While live, check live admission. */
int rdcv_clock_stop_window(u32 span_us);
/* Any context during stop. Capture an interval stamp on the stop witness. */
int rdcv_clock_stop_stamp(RDCV_ELAPSED *stamp);
/* Any context during stop. Measure the interval from an existing stamp. */
int rdcv_clock_stop_bounds(const RDCV_ELAPSED *start, u32 lower[2], u32 upper[2]);
/* Any context. Revoke admission and count the overrun under saved flags. */
void rdcv_clock_span_fault(void);
/* Any context. Capture the private monotone interval stamp. The reused
   storage type does not give these fields the public service meanings.
   Rejects closing, and can publish a reading or latch a clock fault. */
int rdcv_clock_stamp(RDCV_ELAPSED *stamp);
/* Any context during the live epoch. Snapshot with the stamp's side effects.
   Return lower and upper us since start, or from the epoch if start is NULL.
   Split values are low word first. */
int rdcv_clock_bounds(const RDCV_ELAPSED *start, u32 lower[2], u32 upper[2]);

#define RDCV_RESERVE_SYNC 1
#define RDCV_RESERVE_IRQ  2
#define RDCV_RESERVE_STOP 3

/* Caller-owned handle for one entry on the helper's reservation stack. */
typedef struct {
    u32 Slot;
} RDCV_RESERVATION;

/* Any IF, InterruptDepth or lock state. Bracket public helper entries. */
void rdcv_clock_entry_begin(void);
/* Any context. End a counted entry and issue an owed handoff. */
void rdcv_clock_entry_end(void);
/* Any context. Read the latched closing state. */
int rdcv_clock_closing(void);
/* Heartbeat callback, any IF, InterruptDepth or lock state. */
void rdcv_clock_callout(void);
/* Any context. Latch a fault and close admission. */
void rdcv_clock_fault(u32 reason);
/* Any context. Check for a STOP reservation on the stack. */
int rdcv_stop_reserved(void);
/* Any context. Check for a SYNC reservation on the stack. */
int rdcv_sync_reserved(void);
/* Any context while closing. Check StopSegmentUs plus BoundaryUs. */
int rdcv_clock_stop_segment_window(void);
/* IF clear at the region's entry. max_us covers CLI through flags restore.
   End only a successful begin, immediately before restoring flags. */
int rdcv_clock_exclusion_try_begin(u32 max_us);
/* IF clear at entry and return. Retry once if the saved flags allow IF. */
int rdcv_clock_exclusion_admit(u32 *flags, u32 max_us);
/* IF clear immediately after CLI, then again after callback bookkeeping. */
void rdcv_clock_exclusion_origin(u32 origin[2]);
int rdcv_clock_exclusion_admit_from(u32 *flags, u32 max_us, const u32 origin[2]);
/* IF clear at entry and return. End the scan with exclusion_end before
   restoring flags, then end the shared reservation after the callback. */
int rdcv_clock_scan_begin(u32 *flags, u32 kind, u32 max_us, RDCV_RESERVATION *r);

/* IF clear inside an admitted scan. Push only the selected callback. */
void rdcv_clock_scan_reserve(u32 kind, u32 max_us, RDCV_RESERVATION *r);
/* IF clear. The origin precedes the scan's window and slot checks.
   Joint admission charges BoundaryUs plus the largest inventory IfOffUs.
   A NULL reservation defers the push to the dispatch decision. */
int rdcv_clock_scan_begin_from(u32 *flags, u32 kind, u32 max_us, RDCV_RESERVATION *r,
                               const u32 origin[2]);
/* IF clear in the closing scan. retry_budget is slack beyond the final charge.
   Joint admission charges BoundaryUs plus the largest inventory IfOffUs.
   On refusal, fallback permits reuse of the original CLI's stamp. */
int rdcv_clock_stop_scan_begin_from(u32 *flags, u32 max_us, const u32 stamp[2],
                                   u32 retry_budget, int *fallback);
/* IF clear under the original CLI for this scan. */
int rdcv_clock_stop_exclusion_admit_from(u32 *flags, u32 maximum, const u32 stamp[2],
                                        u32 retry_budget);
/* IF-enabled, without a contract lock. Prove a gap before another exclusion. */
int rdcv_clock_gap(void);
/* Any context. Compute the published synchronous deadline lateness bound. */
int rdcv_clock_sync_deadline(u32 ms, u32 *limit_us);
/* Any context with the caller's flags intact. Legacy entries retain their
   own context checks. Qualified work requires IF, zero IRQ depth and no lock. */
int rdcv_clock_work_context(void);
/* IF clear. Capture the opportunity baseline before restoring saved flags.
   Returns RDCV_ERR_CLOCK when the exclusion exceeded its applicable bound. */
int rdcv_clock_exclusion_end(void);
/* IF-enabled control, no contract lock. */
int rdcv_clock_normal_close(u32 reason);
/* Any context. Convert an interval stamp to a raw TSC due point. */
int rdcv_clock_deadline(const RDCV_ELAPSED *stamp, u32 ms, u32 due[2]);
/* IF clear, any InterruptDepth or lock state. */
void rdcv_close_delivery(void);

/* Any context. STOP is admitted only while closing, after the current
   generation's handoff has been claimed. */
int rdcv_reserve_begin(u32 kind, u32 controller, u32 max_us, RDCV_RESERVATION *r);
/* As reserve_begin for SYNC or STOP work that can select any controller. */
int rdcv_reserve_set(u32 kind, u32 max_us, RDCV_RESERVATION *r);
/* IF-enabled stop, no lock or InterruptDepth. Budget includes the segment
   and boundary. Only the measured retry is debited on success. */
int rdcv_reserve_stop_set(u32 max_us, u32 *budget_us, RDCV_RESERVATION *r);
/* The context and stack of a successful begin. */
void rdcv_reserve_end(RDCV_RESERVATION *r);

/* IF-enabled control, no contract lock. */
int rdcv_close_admission(u32 reason);
/* While closing: IF enabled, InterruptDepth zero, no contract lock and
   outside the pump. */
int rdcv_stop_unwind(void);
/* While closing: IF enabled, InterruptDepth zero, no contract lock and
   outside the pump. */
int rdcv_stop_pump(u32 budget_us);
/* The context of the matching rdcv_sync_begin: IF enabled, InterruptDepth
   zero and no contract lock. */
int rdcv_sync_end(void);

/* VPICD dispatch with InterruptDepth raised, before controller access.
   With saved IF set, the begin exclusion ends at restore and the
   reservation still covers the full elapsed IRQ span. */
int rdcv_irq_span_begin(u32 controller, RDCV_RESERVATION *r);
/* VPICD dispatch after the last access, with InterruptDepth still raised. */
void rdcv_irq_span_end(u32 controller, RDCV_RESERVATION *r);

/* Any context inside a reservation. */
void rdcv_stall_reserved(u32 us);
/* Any context inside a reservation. Takes the exclusion unconditionally. */
u32 rdcv_lock_reserved(void);
/* IF clear, in the context and stack of the matching lock. */
void rdcv_unlock_reserved(u32 flags);

/* Any context, including under a contract lock. */
void rdcv_defer_record(u32 slot, u32 ms);
/* While closing: IF enabled, InterruptDepth zero, no contract lock and
   outside the pump. */
int rdcv_defer_service(u32 budget_us);

/* Any context, including interrupt time and under a contract lock. */
u32 rdcv_contain_generation(void);
/* Any context. Clears Bus Master Enable for the current generation. */
int rdcv_contain(u32 generation, u32 *unverified);
/* Any context. Reads the generation's fence status without touching PCI. */
int rdcv_contain_status(u32 generation, u32 *verified, u32 *unverified);
/* Any context while closing with a STOP reservation. No VMM call or log. */
void *rdcv_map_stop(u32 phys, u32 len);

#endif
