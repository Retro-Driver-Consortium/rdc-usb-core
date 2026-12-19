#!/usr/bin/env python3
"""Record 0115 altered copies, built by the normal host-suite runner.

Run from the qualified service-clock checkout with the kits configured for
scripts/test-usb.ps1. --list prints the source replacements and assertions.
Each replacement must match once and its named assertion must fail on both kits.
Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
from threading import Lock

ROOT = Path(__file__).resolve().parent.parent
CLOCK = "rdcvclk.c"
EXEC = "rdcvexec.c"
OUTPUT_LOCK = Lock()
# Each edit isolates a regression and names its independent host assertion.
MUTATIONS = (
    ("treat a widened lower position as the only valid bridge sample", CLOCK, "clock",
     "0115 witness interval must reach the anchor for a near-anchor bridge stamp",
     "                } else if (elapsed_ms_before(ref, anchor_ref) &&\n"
     "                           !elapsed_ms_before(hi, anchor_ref)) {",
     "                } else if (elapsed_ms_before(hi, anchor_ref) &&\n"
     "                           !elapsed_ms_before(ref, anchor_ref)) {"),
    ("ignore discarded pending brackets for cleanliness", CLOCK, "clock", "0115 pending retry prevents a live VTD anchor at the same generation",
     "                 (RDCV_CLOCK_CONTINUITY_LOST | RDCV_CLOCK_TRANSIENT_FAULT |\n                  RDCV_CLOCK_CATCHUP_PENDING);",
     "                 (RDCV_CLOCK_CONTINUITY_LOST | RDCV_CLOCK_TRANSIENT_FAULT);"),
    ("age catch-up from the retried endpoint", CLOCK, "clock", "0115 live catch-up expires at the first pending bracket threshold",
     "                    elapsed_recovery_ref = s.pending_ref;",
     "                    elapsed_recovery_ref = el_words(s.ref, s.ref_hi);"),
    ("count legs before matching the measured period", CLOCK, "clock", "0115 measured period distinguishes overlapping leg rates",
     "        if (window && !el_period_matches(leg, window)) continue;",
     "        if (window && !el_period_matches(leg, window)) {\n"
     "            count++;\n            continue;\n        }"),
    ("ignore calibrated period", CLOCK, "clock", "0115 binding refuses physical, wrong rate/period, duplicate or malformed leg",
     "        if (window && !el_period_matches(leg, window)) continue;",
     "        if (window) (void)el_period_matches(leg, window);"),
    ('recharge the set-wide lock bound inside an admitted reservation', CLOCK, 'clock',
     '0115 short reserved lock uses the enclosing segment proof',
     '        el_merge_observe(reserved_lock_start);\n'
     '        el_merge_begin(reserved_lock_start);',
     '        el_merge_observe(reserved_lock_start);\n'
     '        if (reservation_depth && !el_merge_fits(reserved_lock_start, elapsed_profile.SetLockUs))\n'
     '            rdcv_clock_span_fault();\n'
     '        el_merge_begin(reserved_lock_start);'),
    ("clamp the witness lower position to the pair", CLOCK, "clock", "0115 witness widens the position below the pair and above the advance",
     "    *lo = el_sub(el_add(elapsed_pair.reference, lower), el_words(elapsed_pair.uncertainty, 0));",
     "    *lo = lower.lo >= elapsed_pair.uncertainty ?\n        el_sub(el_add(elapsed_pair.reference, lower), el_words(elapsed_pair.uncertainty, 0)) :\n        elapsed_pair.reference;"),
    ("allow an understated complete pump tail", CLOCK, "clock", "0115 refuses a missing or insufficient deadline tail proof",
     "if (!measured->TickMs || profile->TickMs < measured->TickMs ||\n                profile->PumpTailUs < measured->PumpTailUs)",
     "if (!measured->TickMs || profile->TickMs < measured->TickMs)"),
    ("arm using BoundaryUs", CLOCK, "clock", "0115 complete pump tail dominates ArmUs without using BoundaryUs",
     "l->ArmUs = delay > p->PumpTailUs ? delay : p->PumpTailUs;",
     "l->ArmUs = delay > p->BoundaryUs ? delay : p->BoundaryUs;"),
    ('skip prospective accounting for IF-enabled reservations', CLOCK, 'clock',
     '0115 IF-enabled segment admits lock or stall only when merged span fits',
     '        u32 if_off = excludes ? max_us : el_entry_if_off(controller, whole_set);',
     '        u32 if_off = excludes ? max_us : el_entry_if_off(controller, whole_set);\n'
     '        if (!excludes) if_off = 0;'),
    ('skip helper-owned exclusion admission', CLOCK, 'clock',
     '0115 helper callback refuses an inherited span without headroom',
     '    if (!el_merge_fits(origin, charge)) {\n'
     '        if (!(*flags & 0x200) || merged_active ||',
     '    if (!el_merge_fits(origin, charge == elapsed_profile.BoundaryUs ? 0 : charge)) {\n'
     '        if (!(*flags & 0x200) || merged_active ||'),
    ("permit work with IRQ depth or a contract lock", CLOCK, "clock", "0115 work context rejects IF, depth and lock violations",
     "    if (elapsed_initialized) return elapsed_epoch && el_primary_context(&elapsed_profile);",
     "    if (elapsed_initialized) return elapsed_epoch && (cpu_flags() & 0x200);"),
    ('start IRQ measurements after admission', CLOCK, 'clock',
     '0115 IRQ origin charges the prospective check',
     'el_reservation_push(kind, max_us, excludes, excludes ? origin : now, r);',
     'el_reservation_push(kind, max_us, excludes, now, r);'),
    ('sample the IRQ end before the expiry check',
     CLOCK,
     'clock',
     '0115 IRQ end charges the final expiry check',
     '        el_finished_span();\n'
     '        if (slot->excludes) (void)el_merge_end(slot->start, slot->maximum, NULL, 0);\n'
     '        else if (el_span_upper(el_tsc(), slot->start) > slot->maximum) rdcv_clock_span_fault();',
     '        if (slot->excludes) (void)el_merge_end(slot->start, slot->maximum, NULL, 0);\n'
     '        else if (el_span_upper(el_tsc(), slot->start) > slot->maximum) rdcv_clock_span_fault();\n'
     '        el_finished_span();'),
    ("permit a qualified wait from IRQ context", EXEC, "pump",
     "IRQ work context: IF-enabled worker wait faults without parking",
     "if (!rdcv_on_work_stack() || !rdcv_clock_work_context()) {",
     "if (!rdcv_on_work_stack() || lock_depth || !(cpu_flags() & 0x200)) {"),
    ("permit inline polling from IRQ context", EXEC, "pump",
     "IRQ work context: IF-enabled inline poll runs no callback",
     "if (in_poll || (qualified && (!running || !rdcv_clock_work_context()))) return;",
     "if (in_poll || (qualified && (!running || !(cpu_flags() & 0x200) || lock_depth))) return;"),
    ('readmit a selected callback after the due scan',
     CLOCK,
     'defer',
     'combined due scan: selected callback runs within the deadline at every IRQ0 phase',
     'result = el_helper_exclusion(flags, boundary, boundary + if_off, origin,',
     'result = el_helper_exclusion(flags, boundary, boundary + max_us, origin,'),
    ('return early from a cancelled halt sleep', 'src/xhci/xhci_adapt.c', 'test_xhci_adapt',
     'cancelled halt spends the rounded forty milliseconds and keeps DMA',
     '    if (RdcuSvcSleep(host, (RDCU_U32)milliseconds) == RDCU_WAIT_CANCELLED &&\n'
     '        ext->StopHaltWait == XHCI_STOP_HALT_ACTIVE) {',
     '    if (RdcuSvcSleep(host, (RDCU_U32)milliseconds) == RDCU_WAIT_TIMED_OUT &&\n'
     '        ext->StopHaltWait == XHCI_STOP_HALT_ACTIVE) {'),
    ('make cancelled waits whole without the stop halt marker',
     'src/xhci/xhci_adapt.c', 'test_xhci_adapt',
     'cancelled stop port pass adds one sleep and no stalls',
     '    if (RdcuSvcSleep(host, (RDCU_U32)milliseconds) == RDCU_WAIT_CANCELLED &&\n'
     '        ext->StopHaltWait == XHCI_STOP_HALT_ACTIVE) {',
     '    if (RdcuSvcSleep(host, (RDCU_U32)milliseconds) == RDCU_WAIT_CANCELLED) {'),
    ('omit the lifecycle stop halt request', 'src/xhci/xhci_ctl.c', 'test_xhci_adapt',
     'cancelled halt sleep is made whole before the next successful poll',
     '        ext->StopHaltWait = XHCI_STOP_HALT_REQUESTED;',
     '        ext->StopHaltWait = XHCI_STOP_HALT_NONE;'),
    ("omit the real quiesce halt marker", "src/xhci/xhci_init.c", "test_xhci_adapt",
     "cancelled halt sleep is made whole before the next successful poll",
     "    if (wholeHalt)\n        ext->StopHaltWait = XHCI_STOP_HALT_ACTIVE;",
     "    if (wholeHalt)\n        ext->StopHaltWait = XHCI_STOP_HALT_NONE;"),
    ("drop the lifecycle stop argument at real quiesce", "src/xhci/xhci_init.c", "test_xhci_adapt",
     "cancelled halt sleep is made whole before the next successful poll",
     "        quiesced = xhciQuiesceBounded(ext, XHCI_HALT_TIMEOUT_MS, wholeHalt);",
     "        (void)wholeHalt;\n"
     "        quiesced = xhciQuiesceBounded(ext, XHCI_HALT_TIMEOUT_MS, 0);"),
    ("leave the real halt marker set in slot teardown", "src/xhci/xhci_init.c", "test_xhci_adapt",
     "stop halt marker is clear when slot teardown runs",
     "    if (wholeHalt)\n        ext->StopHaltWait = XHCI_STOP_HALT_NONE;\n"
     "    /* RdcUsbXhciSuspendHaltTimeout:",
     "    /* RdcUsbXhciSuspendHaltTimeout:"),
    ("stall ClockFine", CLOCK, "clock", "0115 hold progress:",
     "        el_elapsed_copy(elapsed);\n    }\n    cpu_restore(f);",
     "        el_elapsed_copy(elapsed);\n"
     "        if (!(f & 0x200)) {\n"
     "            elapsed->ClockFine[0] = elapsed_position.us.lo;\n"
     "            elapsed->ClockFine[1] = elapsed_position.us.hi;\n"
     "        }\n    }\n    cpu_restore(f);"),
    ("apply catch-up twice", CLOCK, "clock", "0115 catch-up once:",
     "elapsed_position = bridge;\n        elapsed_apply_phase(vtd_position, bridge_position);",
     "elapsed_position = kind == RDCV_CLK_SYSTIME ? bridge :\n"
     "            el_add_pit(bridge, s.raw - elapsed_anchor.raw);\n"
     "        elapsed_apply_phase(vtd_position, bridge_position);"),
    ('wait reports early', EXEC, 'exec', '0115 parked minimum:',
     'return elapsed_lower_us >= due_us;',
     'return elapsed_lower_us >= (due_us > 1000UL ? due_us - 1000UL : 0);'),
    ("deadline uses only the fixed reference error instead of the bridge interval bound",
     CLOCK, "defer", "deadline endpoint error: the fixed reference error alone is too small",
     "        lo = el_div(ticks, elapsed_limits.FastRateNum[0], NULL);\n"
     "        hi = el_div(ticks, elapsed_limits.SlowRateNum[0], &rem);\n"
     "        margin = el_words(2 * elapsed_profile.TscReadUs, 0);",
     "        lo = el_div(ticks, elapsed_limits.FastRateNum[0], NULL);\n"
     "        hi = el_div(ticks, elapsed_limits.SlowRateNum[0], &rem);\n"
     "        margin = el_words(elapsed_profile.ReferenceErrorUs, 0);"),
    ("ignore live rate failure", CLOCK, "clock", "0115 live rate: outside-envelope",
     "if (!elapsed_rate_valid(&elapsed_profile, &window, nominal_rate_num,",
     "if (0 && !elapsed_rate_valid(&elapsed_profile, &window, nominal_rate_num,"),
    ("validate recovery on IRQ0 clear", CLOCK, "clock", "0115 catch-up: a plausible count",
     "elapsed_vtd_converged(&window)) return 1;",
     "(elapsed_vtd_converged(&window) || el_clean(s))) return 1;"),
    ("drop ClockMs presentation hold", CLOCK, "clock", "0115 downward hold: ClockMs",
     "if (elapsed_ms_before(ms, published_ms)) ms = published_ms;",
     "if (elapsed_ms_before(ms, published_ms)) ms = el_div(bridge.us, 1000, NULL);"),
    ("publish a backstep as a wrap", CLOCK, "clock", "0115 VTD backstep publication:",
     "                        el_publish(bridge);",
     "                        if (kind != RDCV_CLK_SYSTIME && elapsed_previous.raw - elapsed_anchor.raw >= EL_HALF)\n"
     "                            bridge = el_add_pit(bridge, elapsed_previous.raw - elapsed_anchor.raw);\n"
     "                        el_publish(bridge);"),
    ("use the minimum-wait rate for elapsed time", CLOCK, "clock", "0115 fraction:",
     "elapsed_convert_tsc(tsc_delta, nominal_rate_num, nominal_rate_den);",
     "elapsed_convert_tsc(tsc_delta, tsc_pm, nominal_rate_den);"),
    ("forget completed wait intervals", EXEC, "exec", "0115 long wait:",
     "span->credit[0] = total[0];\n        span->credit[1] = total[1];",
     "span->credit[0] = 0;\n        span->credit[1] = 0;"),
    ('ignore caller cancellation', EXEC, 'exec', '0115 precedence: cancellation',
     'int result;\n'
     '    u32 f = cpu_save_cli();\n'
     '    if (cancel && *cancel) result = RDCV_WAIT_CANCELLED;',
     'int result;\n'
     '    u32 f = cpu_save_cli();\n'
     '    if (cancel && *cancel == 0xFFFFFFFFUL) result = RDCV_WAIT_CANCELLED;'),
    ('retain synchronization signal', EXEC, 'exec', '0115 synchronization signal:',
     'if (consume) rdcv_event_reset(ev);\n'
     '        result = RDCV_WAIT_SIGNALED;\n'
     '    } else {\n'
     '        result = rdcv_clock_closing()',
     'if (consume == 9999) rdcv_event_reset(ev);\n'
     '        result = RDCV_WAIT_SIGNALED;\n'
     '    } else {\n'
     '        result = rdcv_clock_closing()'),
    ('return lock token after admission failure', EXEC, 'exec', '0115 lock refusal:',
     'if (rdcv_clock_opted_in() && (!service_started || !running)) return RDCV_LOCK_REFUSED;',
     'if (rdcv_clock_opted_in() && (!service_started || !running)) return cpu_flags();'),
    ('test only the current lock instant', EXEC, 'exec', '0115 lock window: refuse',
     'if (!measure || !running || rdcv_clock_window(limit) != RDCV_OK) {',
     'if (!measure || !running || rdcv_clock_window(limit - limit) != RDCV_OK) {'),
    ('skip slice check between deadlines', EXEC, 'defer',
     '0115 defer slice: no second scan once its budget is spent',
     '        if (qualified && rdcv_budget_spent()) break;',
     '        if (qualified && !running && rdcv_budget_spent()) break;'),
    ('resume worker inside a failed heartbeat', EXEC, 'pump',
     'heartbeat drain: the heartbeat closes without resuming the parked worker',
     '    if (measured) rdcv_clock_exclusion_end();\n    cpu_restore(f);\n'
     '    rdcv_clock_entry_end();\n}\n\n/* VMM one-shot',
     '    if (measured) rdcv_clock_exclusion_end();\n'
     '    if (!running && w.state == W_PARKED) work_run();\n'
     '    cpu_restore(f);\n    rdcv_clock_entry_end();\n}\n\n/* VMM one-shot'),
    ('omit inline callback exit check', EXEC, 'exec', '0115 inline span:',
     'if (qualified) rdcv_reserve_end(&reservation);\n'
     '    }\n'
     '    defer_due();\n'
     '    if (!own)',
     'if (qualified && !service_started) rdcv_reserve_end(&reservation);\n'
     '    }\n'
     '    defer_due();\n'
     '    if (!own)'),
    ('omit after_event exit check',
     EXEC,
     'pump',
     '0115 after_event:',
     '                    rdcv_host->after_event();\n                rdcv_reserve_end(&reservation);',
     '                    rdcv_host->after_event();\n                if (!service_started) rdcv_reserve_end(&reservation);'),
    ("ignore initial heartbeat", EXEC, "pump", "0115 heartbeat:",
     "        heartbeat_seen = 1;\n    }\n    budget_fine",
     "        heartbeat_seen = 0;\n    }\n    budget_fine"),
    ('drop dispatch span check', CLOCK, 'exec',
     '0115 IRQ span: dispatch overrun',
     '    (void)controller;\n'
     '    el_reserve_end_entry(r);',
     '    (void)controller;\n'
     '    (void)r;'),
    ("disable reserved publication", CLOCK, "clock", "0115 stop clock: reserved witness",
     "if (elapsed_limits.Status.State == RDCV_CLOCK_CLOSING) result = el_stop_read(0, NULL);",
     "if (elapsed_limits.Status.State == RDCV_CLOCK_CLOSING) result = RDCV_ERR_CLOCK;"),
    ("discard frequency error in elapsed proof", CLOCK, "clock", "0115 wait accuracy: measured interval",
     "margin = el_div(el_mul(delta, elapsed_profile.ReferencePpm), EL_SECOND, NULL);",
     "margin = el_words(0, 0);"),
    ("permit ordinary anchor to borrow diagnostic time", CLOCK, "clock",
     "0115 anchor deadline: ordinary dirty service",
     "(!elapsed_diagnostic && kind == RDCV_CLK_SYSTIME &&",
     "(p->MaxAnchorUs == 1 && !elapsed_diagnostic && kind == RDCV_CLK_SYSTIME &&"),
    ("allow TSC backstep above anchor", CLOCK, "clock", "0115 TSC ordering: reject adjacent backstep",
     "if (el_tsc_before(tsc, last) || el_tsc_before(tsc, elapsed_anchor.tsc))",
     "if ((last.lo == 0 && el_tsc_before(tsc, last)) || el_tsc_before(tsc, elapsed_anchor.tsc))"),
    ("convert an oversized TSC delta", CLOCK, "clock", "0115 TSC ordering: reject adjacent backstep",
     "if (d.hi >= 0x00400000UL) return 0;",
     "if (d.hi >= EL_HALF) return 0;"),
    ("renew anchor on duplicate VTD", CLOCK, "clock", "0115 duplicate VTD: repeated short samples",
     "    if (!el_vtd_phase(p, s, *position) ||",
     "    if (!adjacent && elapsed_limits.Status.State == RDCV_CLOCK_LIVE) return 1;\n"
     "    if (!el_vtd_phase(p, s, *position) ||"),
    ("wrap serviced increment multiplication", CLOCK, "clock",
     "0115 carry phase: two serviced increments",
     "delta = el_add(el_mul32(ticks.lo, p->SystemTimeIncrement),",
     "delta = el_add(el_words(ticks.lo * p->SystemTimeIncrement, 0),"),
    ("forget an IF-clear qualification attempt", CLOCK, "vmm", "0115 arm refusal:",
     "    elapsed_initialized = 1;\n    if (!diagnostic_recovery",
     "    if (f & 0x200) elapsed_initialized = 1;\n    if (!diagnostic_recovery"),
    ("truncate the fake serviced counter", "tests/host/vxdfake/fakevmm.c", "vmm",
     "0115 fake serviced wrap:",
     "double ticks = fake_serviced_ticks();",
     "double ticks = fake_mod32(fake_serviced_ticks());"),
    ("wrap fake scheduler without extending reference", "tests/host/vxdfake/fakevmm.c", "vmm",
     "0115 fake schedule:",
     "        fake_advance(1000);\n        fake_fire_timers();",
     "        fake_us += 1000;\n        fake_fire_timers();"),
    ("queue deadline after qualified stop", EXEC, "defer", "qualified stopped deadline:",
     "if (slot[s].state == SLOT_CLOSED || rdcv_clock_opted_in()) r = -1;",
     "if (slot[s].state == SLOT_CLOSED || (rdcv_clock_opted_in() && running)) r = -1;"),
    ("order wrapped deadlines as unsigned", EXEC, "defer", "wrapped legacy deadline is not due before rollover",
     "return (s32)(now - due) >= 0;",
     "return now >= due;"),
    ("truncate virtual timer deadline", "tests/host/vxdfake/fakevmm.c", "defer", "long timer: no low-word alias",
     "fake_tmr[i].due = fake_reference_us() + (double)ms * 1000.0;",
     "fake_tmr[i].due = fake_us + ms * 1000UL;"),
    ('notify the host twice after a callback overrun', EXEC, 'pump', '0115 after_event: called once',
     'fault:\n'
     '    slice_active = 0;\n'
     '    return 0;',
     'fault:\n'
     '    slice_active = 0;\n'
     '    if (rdcv_host->after_event != NULL) rdcv_host->after_event();\n'
     '    return 0;'),
    ('take event entry stamp before holding an active reference', EXEC, 'pump',
     'qualified active entry: stop sees the active event',
     '    f = cpu_save_cli();\n'
     '    active++;\n'
     '    rdcv_clock_entry_begin();\n'
     '    if (running) event_handle = 0;\n'
     '    if (service_started && running && !busy) {\n'
     '        if (!work_context) rdcv_clock_span_fault();\n'
     '        else if (rdcv_clock_stamp(&entry) == RDCV_OK) start = &entry;\n'
     '    }',
     '    if (service_started && running && !busy && work_context &&\n'
     '        rdcv_clock_stamp(&entry) == RDCV_OK) start = &entry;\n'
     '    f = cpu_save_cli();\n'
     '    active++;\n'
     '    rdcv_clock_entry_begin();\n'
     '    if (running) event_handle = 0;\n'
     '    if (service_started && running && !busy && !work_context) rdcv_clock_span_fault();'),
    ("exclude event entry from the slice", EXEC, "pump", "event entry overhead: close",
     "        if (entry != NULL) w.call_start = *entry;",
     "        if (entry != NULL && !service_started) w.call_start = *entry;"),
    ("exclude event tail from the slice", EXEC, "pump", "event tail slice: registration crosses",
     "if (qualified_slice && running && span_over(&w.call_start, slice_us))",
     "if (!qualified_slice && running && slice_active && span_over(&w.call_start, slice_us))"),
    ('delay heartbeat check until the pump', EXEC, 'pump', 'late heartbeat timer: fault latched',
     'if (running && heartbeat_seen && span_over(&heartbeat_start, heartbeat_us))\n'
     '                rdcv_clock_span_fault();',
     'if (!service_started && heartbeat_seen && span_over(&heartbeat_start, heartbeat_us))\n'
     '                rdcv_clock_span_fault();'),
    ('ignore periodic registration failure', EXEC, 'pump', 'heartbeat registration: failure',
     'if (service_started && !timer_handle) rdcv_clock_fault(RDCV_CLOCK_NO_TIMER_PROOF);',
     'if (service_started && !timer_handle && !event_handle) rdcv_clock_fault(RDCV_CLOCK_NO_TIMER_PROOF);'),
    ('skip startup proof before mapping', "rdcvvmm.c", 'vmm', 'qualified map gate: first dispatch',
     'if (rdcv_startup_window(remaining, 1) != RDCV_OK) return RDCV_ERR_CLOCK;',
     'if (rdcv_clock_window(remaining - remaining) != RDCV_OK) return RDCV_ERR_CLOCK;'),
    ("return a map-ahead window after stop", "rdcvvmm.c", "vmm", "qualified map gate: stopped",
     "if (state != RDCV_S_ARMED || rdcv_clock_window(0) != RDCV_OK) return NULL;",
     "if ((state != RDCV_S_ARMED && state != RDCV_S_STOPPED) ||\n"
     "            rdcv_clock_window(0) != RDCV_OK) return NULL;"),
    ('skip final proof after timer setup', EXEC, 'vmm', 'qualified timer setup: do not publish',
     'if (timer_handle && rdcv_clock_stamp(&heartbeat_start) == RDCV_OK &&\n'
     '                rdcv_startup_window(0, 0) == RDCV_OK && !startup_consumed) {',
     'if (timer_handle && rdcv_clock_stamp(&heartbeat_start) == RDCV_OK && !startup_consumed) {'),
    ('register a timer without reserving the first callback', EXEC, 'vmm', '0115 arm refusal: avoid timer setup',
     'if (rdcv_startup_window(0, 1) != RDCV_OK) break;',
     'if (rdcv_clock_window(0) != RDCV_OK) break;'),
    ("let VTD exhaust the reserved phase budget", CLOCK, "clock", "0115 VTD epoch envelope:",
     "return el_phase_close(position, reference, 2 * p->AnchorErrorUs + 2);",
     "return el_phase_close(position, reference, 4 * p->AnchorErrorUs + 2);"),
    ("allow ambiguous PIT reconstruction", CLOCK, "clock", "0115 closed PIT: actual anchor span",
     "if (!el_pit_unique(p, uncertainty)) return 0;",
     "if (uncertainty == 0) return 0;"),
    ('begin recovery proof at detection', CLOCK, 'clock', '0115 recovery proof start:',
     'previous = elapsed_profile.WitnessSource == RDCV_SOURCE_TSC ?\n'
     '               elapsed_pair.reference : elapsed_proved_ref;',
     'previous = elapsed_closing_ref;'),
    ("discard the paired fraction on recovery", CLOCK, "clock", "0115 recovery fraction:",
     "position = el_add_pit(elapsed_position, delta);",
     "position = el_add_pit(elapsed_position, delta);\n            position.frac = 0;"),
    ("run a refused stall", CLOCK, "clock", "0115 unreserved stall:",
     "        cpu_restore(f);\n        return;\n    }\n    remaining = budget;",
     "        cpu_restore(f);\n        before = 1;\n    }\n    remaining = budget;"),
    ("skip remaining stop reservation after a stall fault", CLOCK, "clock", "0115 interrupted stall:",
     "if (!before && rdcv_clock_stop_window(remaining) != RDCV_OK) return;",
     "if (!before && !remaining) return;"),
    ("extend absolute stop check deadline", CLOCK, "clock", "0115 hard stop: detection",
     "check_age + el_ref_margin(p, check_age) > p->MaxUncheckedUs",
     "check_age + el_ref_margin(p, check_age) > p->MaxUncheckedUs + p->StopReserveUs"),
    ("extend absolute stop catch-up deadline", CLOCK, "clock", "0115 hard stop: detection",
     "catchup_age + el_ref_margin(p, catchup_age) > p->MaxCatchupUs",
     "catchup_age + el_ref_margin(p, catchup_age) > p->MaxCatchupUs + p->StopReserveUs"),
    ("retain rate evidence across a VTD plateau", CLOCK, "clock", "0115 VTD plateau: duplicate",
     "if (!el_clean(s) || (kind == RDCV_CLK_VTD && s->raw == elapsed_previous.raw)) {",
     "if (!el_clean(s)) {"),
    ('treat physical profile label as proof', CLOCK, 'clock', '0115 physical identity:',
     'p->CpuLeg != RDCV_CLOCK_CPU_EMULATED ||\n'
     '            p->CpuProof != RDCV_CLOCK_CPU_PROOF_EMULATOR ||',
     '(p->CpuLeg != RDCV_CLOCK_CPU_EMULATED && p->CpuLeg != RDCV_CLOCK_CPU_PHYSICAL) ||\n'
     '            p->CpuProof != (p->CpuLeg == RDCV_CLOCK_CPU_PHYSICAL ?\n'
     '                            RDCV_CLOCK_CPU_PROOF_PHYSICAL : RDCV_CLOCK_CPU_PROOF_EMULATOR) ||'),
    ("lose the fractional carry on anchor adoption", CLOCK, "clock", "0115 VTD rebase: exact carry",
     "elapsed_position.frac = target.frac;",
     "elapsed_position.frac = 0;"),
    ('deadline requests schedule VMM', EXEC, 'defer', '0115 relative deadline: recording calls no VMM delivery service',
     '    rdcv_clock_entry_begin();\n'
     '    f = cpu_save_cli();\n'
     '    if (rdcv_clock_opted_in() && i < RDCV_DEFER_SLOTS) {',
     '    rdcv_clock_entry_begin();\n'
     '    f = cpu_save_cli();\n'
     '    if (rdcv_clock_opted_in() && i < RDCV_DEFER_SLOTS) {\n'
     '        (void)vmm_global_event((void *)thk_event, 0);'),
    ('deadline uses the epoch bound', EXEC, 'defer', '0115 deadline bridge: slow TSC cannot satisfy the interval early',
     'rdcv_clock_bounds(&slot[i].stamp, lo, hi);',
     'rdcv_clock_bounds(NULL, lo, hi);'),
    ('resumed stop waits always fault', EXEC, 'pump', 'xHCI quiesce: normal exit proves USBSTS.HCH after the resumed waits',
     '        park_wait(rdcv_clock_closing() ? 0 : wait_hint(&span, due), ev, cancel);',
     '        park_wait(rdcv_clock_closing() ? 0 : wait_hint(&span, due), ev, cancel);\n'
     '        if (rdcv_clock_closing()) return RDCV_WAIT_FAULT;'),
    ('primary callback ignores IF and IRQ context', CLOCK, 'clock', '0115 witness interval uses fast lower and slow upper bounds without VTD',
     '    if (elapsed_limits.Status.State != RDCV_CLOCK_CLOSING && el_primary_context(p))\n'
     '        paired = el_take_pair(p, elapsed_limits.SlowRateNum[0], &pair) ? 1 : -1;',
     '    if (elapsed_limits.Status.State != RDCV_CLOCK_CLOSING) {\n'
     '        if (el_primary_context(p)) paired = el_take_pair(p, elapsed_limits.SlowRateNum[0], &pair) ? 1 : -1;\n'
     '        else { u32 words[2]; (void)p->ContinuityRead(p->Context, words); }\n'
     '    }'),
    ('stall ends on primary', CLOCK, 'clock', '0115 stall finishes on TSC with source attribution',
     '        } while (elapsed_ms_before(ticks, target));',
     '            if (paired && (f & 0x200)) {\n'
     '                EL_PAIR mutated_ref;\n'
     '                u32 mutated_us;\n'
     '                cpu_restore(f);\n'
     '                if (el_stall_reference(&mutated_ref) > 0 && el_ref_delta(mutated_ref.reference, before.reference, &mutated_us) && mutated_us >= piece) {\n'
     '                    f = cpu_save_cli();\n'
     '                    break;\n'
     '                }\n'
     '                f = cpu_save_cli();\n'
     '            }\n'
     '        } while (elapsed_ms_before(ticks, target));'),
    ('fence skips generation check', CLOCK, 'clock', '0115 fence refuses stale generation without port access',
     '        if (!generation || generation != contain_generation) {',
     '        if (!generation) {'),
    ('timestamp bounds swap rates', CLOCK, 'clock', '0115 witness fast lower and slow upper straddle reference elapsed',
     '        lo = el_div(ticks, elapsed_limits.FastRateNum[0], NULL);\n'
     '        hi = el_div(ticks, elapsed_limits.SlowRateNum[0], &rem);',
     '        lo = el_div(ticks, elapsed_limits.SlowRateNum[0], NULL);\n'
     '        hi = el_div(ticks, elapsed_limits.FastRateNum[0], &rem);'),
    ('handoff dispatched twice', CLOCK, 'clock', '0115 handoff occurs once with generation and restored flags',
     '    if (request) request(generation, reason);',
     '    if (request) { request(generation, reason); request(generation, reason); }'),
    ("ignore a zero event handle", EXEC, "pump", "0115 kick registration:",
     "if (service_started && !event_handle) rdcv_clock_fault(RDCV_CLOCK_NO_TIMER_PROOF);",
     "if (service_started && !event_handle && !timer_handle) rdcv_clock_fault(RDCV_CLOCK_NO_TIMER_PROOF);"),
    ('omit unrun slots from the stop budget',
     EXEC,
     'defer',
     '0115 stop deadline: prove remaining budget',
     '        result = stop_scan_charge(&start, allowance, &budget_us);',
     '        result = due ? stop_scan_charge(&start, allowance, &budget_us) : RDCV_OK;'),
    ("omit heartbeat deadline arming", EXEC, "defer",
     "heartbeat scan: checks through the last slot and registers one timer",
     "            if (running) defer_arm();",
     "            if (running && defer_handle) defer_arm();"),
    ("run the first closing deferred pass below budget", EXEC, "pump",
     "stop pump: do not enter a deferred pass without one charge",
     "    if (budget_us < charge ||\n"
     "        rdcv_reserve_stop_set(rdcv_host->callback_us, &budget_us, &reservation)",
     "    if ((budget_us < charge && budget_us == 0) ||\n"
     "        rdcv_reserve_set(RDCV_RESERVE_STOP, rdcv_host->callback_us, &reservation)"),
    ("compare primary reads at the first TSC stamp", CLOCK, "clock",
     "0115 stamp accepts a longer primary bracket",
     "    ticks = el_sub(pair->tsc_end, previous->tsc);\n"
     "    if (ticks.hi >= 0x00400000UL) return 0;\n"
     "    upper = el_div(el_mul(ticks, 1000), slow, &rem);\n"
     "    margin = previous->uncertainty + pair->uncertainty + el_drift(span, p->ReferencePpm);",
     "    ticks = el_sub(pair->tsc, previous->tsc);\n"
     "    if (ticks.hi >= 0x00400000UL) return 0;\n"
     "    upper = el_div(el_mul(ticks, 1000), slow, &rem);\n"
     "    margin = previous->uncertainty + el_ref_margin(p, span);"),
    ("compare the full reference advance against the piece end", CLOCK, "clock",
     "0115 stall restore IRQ does not fault agreeing clocks",
     "            else if (paired > 0 && !el_stall_agrees(p, &before, &after))",
     "            else if (paired > 0 &&\n"
     "                     (after.tsc = after.tsc_end = end, !el_stall_agrees(p, &before, &after)))"),
    ("omit the witness retry on the closing threshold", EXEC, "defer",
     "threshold deadline: empty slot stamped on witness",
     "if (status == RDCV_ERR_CLOCK && rdcv_clock_closing())",
     "if (status == RDCV_OK && rdcv_clock_closing())"),
    ("drop a proved deadline on stamp refusal", EXEC, "defer",
     "stop deadline: an unproved request preserves the pending proved deadline",
     "                (proved && due_before(count, slot[i].due_count))) {",
     "                !proved || due_before(count, slot[i].due_count)) {"),
    ("report a late refusal after running the deferred pass", EXEC, "pump",
     "partial stop pump: completed pass survives refusal",
     "return stop_leave(ran && result == RDCV_ERR_CLOCK ? 0 : result);",
     "return stop_leave(ran && result == RDCV_ERR_CLOCK ? RDCV_ERR_CLOCK : result);"),
    ("accept invalid startup configuration before mapping", EXEC, "vmm",
     "startup configuration: refuse invalid arm parameters before mapping",
     "rdcv_host->budget_ms * 1000UL, limit)) return RDCV_ERR_CLOCK;",
     "rdcv_host->budget_ms * 1000UL, limit) && !mappings) return RDCV_ERR_CLOCK;"),
    ("stop unwind charges the live callback cap", EXEC, "pump",
     "UHCI halt: STOP segment reaches the final register read",
     "rdcv_reserve_stop_set(stop_segment_us, &budget_us, &reservation)",
     "rdcv_reserve_stop_set(rdcv_host->callback_us, &budget_us, &reservation)"),
    ("ignore heartbeat exclusion at return", EXEC, "pump",
     "heartbeat exclusion: callback and timer setup share the preceding IRQ span",
     "    if (measured) rdcv_clock_exclusion_end();\n    cpu_restore(f);\n"
     "    rdcv_clock_entry_end();\n}\n\n/* VMM one-shot",
     "    if (measured && !running) rdcv_clock_exclusion_end();\n    cpu_restore(f);\n"
     "    rdcv_clock_entry_end();\n}\n\n/* VMM one-shot"),
    ("finish the pump exclusion before clearing its guard", EXEC, "pump",
     "pump tail exclusion: guard cleanup precedes the final exclusion sample",
     "    owed = 0;\n    busy = 0;\n    if (measured) rdcv_clock_exclusion_end();",
     "    if (measured) rdcv_clock_exclusion_end();\n    owed = 0;\n    busy = 0;"),
    ("make the cancelled suspend halt wait whole", "src/xhci/xhci_init.c", "test_xhci_adapt",
     "cancelled halt sleeps outside controller stop add no stalls",
     "                                : XHCI_HALT_TIMEOUT_MS, 0)) {",
     "                                : XHCI_HALT_TIMEOUT_MS, 1)) {"),
    ("request a whole halt during failed-start cleanup", "src/xhci/xhci_ctl.c", "test_xhci_adapt",
     "cancelled halt sleeps outside controller stop add no stalls",
     "    if (reset) {\n        proven = XhciStopController(ext);",
     "    if (reset) {\n        ext->StopHaltWait = XHCI_STOP_HALT_REQUESTED;\n"
     "        proven = XhciStopController(ext);"),
    ("expire with spare headroom before the synchronous post-tail poll", EXEC, "pump",
     "synchronous due tail: spare headroom still requires IRQ0 proof",
     "            if (rdcv_clock_gap() != RDCV_OK || !running) goto cancelled;\n"
     "            if (r) goto expired;",
     "            if (r) goto expired;\n"
     "            if (rdcv_clock_gap() != RDCV_OK || !running) goto cancelled;"),
    ("retry expiry without the synchronous post-tail fault latch", EXEC, "pump",
     "synchronous due tail: exhausted expiry retry latches a span fault",
     "            if (rdcv_clock_gap() != RDCV_OK || !running) goto cancelled;\n"
     "            if (r) goto expired;",
     "            if (r) goto expired;\n"
     "            if (rdcv_clock_gap() != RDCV_OK || !running) goto cancelled;"),
    ("irq-if-set-leaves-begin-open", CLOCK, "clock",
     "0115 outer IRQ retains its begin edge before restoring IF",
     "                        result = el_merge_end(origin, max_us, NULL, 0);",
     "                        result = RDCV_OK;"),
    ("sample the IRQ end edge on every IF-enabled reservation end", CLOCK, "clock",
     "0115 IF-enabled SYNC and STOP ends take only the elapsed sample",
     "    u32 f = cpu_save_cli();\n"
     "    EL_WORDS origin;\n"
     "    int split = reservation_depth && reservations[reservation_depth - 1].handle == r &&\n"
     "        reservations[reservation_depth - 1].kind == RDCV_RESERVE_IRQ &&\n"
     "        !reservations[reservation_depth - 1].excludes;\n"
     "    if (split && elapsed_epoch && (f & 0x200)) origin = el_tsc();\n",
     "    u32 f = cpu_save_cli();\n"
     "    EL_WORDS origin;\n"
     "    if (elapsed_epoch && (f & 0x200)) origin = el_tsc();\n"),
    ("irq-if-set-skips-end-edge", CLOCK, "clock",
     "0115 outer IRQ retains its separate end edge and pops the reservation",
     "                (void)el_merge_finish(origin, slot->maximum, NULL, 0, slot);",
     "            (void)0;"),
    ("irq-if-set-drops-reservation-ceiling", CLOCK, "clock",
     "0115 IF-enabled IRQ enforces its whole reservation ceiling",
     "                (void)el_merge_finish(origin, slot->maximum, NULL, 0, slot);",
     "                (void)el_merge_finish(origin, slot->maximum, NULL, 0, NULL);"),
    ("expire a request when its synchronous tail is refused", EXEC, "pump",
     "synchronous tail refusal: no early expire and ownership released",
     "            retry = 0;\n"
     "            for (;;) {\n"
     "                rdcv_clock_entry_begin();\n"
     "                f = cpu_save_cli();\n"
     "                rdcv_clock_exclusion_origin(origin);\n"
     "                /* The synchronous gap check owns the retry and latches\n"
     "                   exhaustion before it restores IF. */\n"
     "                excluded = 0;\n"
     "                measured = running &&\n"
     "                    rdcv_clock_exclusion_admit_from(&excluded, rdcv_host->boundary_us,\n"
     "                                                   origin) == RDCV_OK;\n"
     "                if (measured) {\n"
     "                    pump_tail(tail);\n"
     "                    rdcv_clock_exclusion_end();\n"
     "                }\n"
     "                cpu_restore(f);\n"
     "                rdcv_clock_entry_end();\n"
     "                if (!running) goto cancelled;\n"
     "                if (measured) break;\n"
     "                if (retry || rdcv_clock_gap() != RDCV_OK) goto cancelled;\n"
     "                retry = 1;\n"
     "            }",
     "            retry = 0;\n"
     "            excluded = 0;\n"
     "            (void)retry;\n"
     "            (void)excluded;\n"
     "            rdcv_clock_entry_begin();\n"
     "            f = cpu_save_cli();\n"
     "            rdcv_clock_exclusion_origin(origin);\n"
     "            measured = running &&\n"
     "                rdcv_clock_exclusion_admit_from(&f, rdcv_host->boundary_us, origin) == RDCV_OK;\n"
     "            if (measured) {\n"
     "                pump_tail(tail);\n"
     "                rdcv_clock_exclusion_end();\n"
     "            }\n"
     "            cpu_restore(f);\n"
     "            rdcv_clock_entry_end();\n"
     "            if (!measured || !running) goto expired;"),
    ("omit synchronous pump tail", EXEC, "pump",
     "synchronous tail: relative request armed before the next pass",
     "                    pump_tail(tail);",
     "                    if (!running) pump_tail(tail);"),
    ("allow synchronous guard release during a direct call", EXEC, "pump",
     "synchronous release: stacked SYNC preserves ownership",
     "    if (!sync_held || rdcv_sync_reserved()) return RDCV_ERR_STATE;\n    owed = 0;",
     "    if (!sync_held) return RDCV_ERR_STATE;\n    owed = 0;"),
    ("omit the first dispatch heartbeat limit", EXEC, "vmm", "0115 startup dispatch:",
     "if (steps[i] > limit - dispatch) return RDCV_ERR_CLOCK;",
     "if (steps[i] > 0xFFFFFFFFUL - dispatch + (limit - limit)) return RDCV_ERR_CLOCK;"),
    ("alias hard expiry after reference wrap", CLOCK, "clock", "0115 hard gate refuses an age beyond the reference low-word wrap",
     "    return !el_ref_delta(end, origin, &age) || age >= limit ||",
     "    age = end.lo - origin.lo;\n    return age >= limit ||"),
    ("drop hard gate reference rate error", CLOCK, "clock", "0115 witness hard gate charges the reference rate margin",
     "           el_ref_margin(&elapsed_profile, age) >= limit - age;",
     "           0;"),
    ("skip PCI header at BDF zero", CLOCK, "clock", "0115 fence rejects a bridge header or identity mismatch at 00:00.0",
     "((header >> 16) & 0x7F) ||",
     "(address && ((header >> 16) & 0x7F)) ||"),
    ("omit PCI handover identity", CLOCK, "clock", "0115 fence rejects a bridge header or identity mismatch at 00:00.0",
     "            (id & 0xFFFFUL) != entry->PciVendor || (id >> 16) != entry->PciDevice ||\n            (class_code >> 8) != entry->PciClass) return 0;",
     "            (class_code & 0UL)) return 0;"),
    ("stop uses callback cap", CLOCK, "clock", "0115 STOP reservation admits its cap above CallbackUs",
     "        max_us <= (kind == RDCV_RESERVE_STOP ? elapsed_profile.StopSegmentUs :\n                   elapsed_profile.CallbackUs)) {",
     "        max_us <= elapsed_profile.CallbackUs) {"),
    ("stop ignores necessary interrupt cost", CLOCK, "clock", "0115 stop segment rejects an impossible interrupt budget",
     "    return !cost.hi && cost.lo <= p->StopSegmentUs;",
     "    return !cost.hi;"),
    ("allow public recovery provider", CLOCK, "clock", "0115 public qualification refuses RecoveryProof",
     "profile->Size == sizeof(*profile) && profile->RecoveryProof))) {",
     "profile->Size == sizeof(*profile) && profile->RecoveryProof && recovering))) {"),
    ("certify recovery only through calibration", CLOCK, "clock", "0115 recovery proof ends at the installed primary endpoint",
     "        until[0] = covered.lo;\n        until[1] = covered.hi;",
     "        until[0] = ref.lo;\n        until[1] = ref.hi;"),
    ("discard the first pending sample", CLOCK, "clock", "0115 catch-up retains the first pending endpoint across a retried sample",
     "        if (!s->pending && ((before.Flags | s->evidence.Flags) & RDCV_CLOCK_CATCHUP_PENDING)) {",
     "        s->pending = 0;\n        if (!s->pending && ((before.Flags | s->evidence.Flags) & RDCV_CLOCK_CATCHUP_PENDING)) {"),
    ("ignore primary refusal at the stall entry", CLOCK, "clock", "0115 stall finishes and latches loss on its first primary read",
     "        u32 reason = paired < 0 ? RDCV_CLOCK_NO_CONTINUITY : 0;",
     "        u32 reason = 0;"),
    ("attribute a later primary refusal to the stall source", CLOCK, "clock", "0115 later primary loss is unrelated to the unobserved stall",
     "            if (!reason && paired < 0) reason = RDCV_CLOCK_NO_CONTINUITY;",
     "            if (!reason && paired < 0) reason = RDCV_CLOCK_STALL_SOURCE;"),
    ("lose matched stall disagreement", CLOCK, "clock", "0115 stall finishes on TSC with source attribution",
     "            else if (paired > 0 && !el_stall_agrees(p, &before, &after))\n                reason = RDCV_CLOCK_STALL_SOURCE;",
     "            else if (paired > 0 && !el_stall_agrees(p, &before, &after))\n                reason = 0;"),
    ("lose the mismatch when Evidence refuses the retry", CLOCK, "clock", "0115 Evidence refusal on an edge retry latches NO_TIMER_PROOF",
     "            if (attempt) (void)el_fault(RDCV_CLOCK_NO_TIMER_PROOF);",
     "            if (!attempt) (void)el_fault(RDCV_CLOCK_NO_TIMER_PROOF);"),
    ("compare the bridge to the old primary endpoint", CLOCK, "clock", "0115 scalar accepts IRQ after its primary bracket",
     "                        bridge_ref += elapsed_convert_tsc(ticks, nominal_rate_num, nominal_rate_den).us.lo;",
     "                        bridge_ref = pair.reference.lo;"),
    ("append an exclusion before the synchronous poll", CLOCK, "clock", "0115 synchronous gap polls from the tail at the ceiling",
     "    ready = el_gap_poll(&f, &origin, state, opportunity);",
     "    (void)opportunity;\n    f = cpu_save_cli();\n    origin = el_tsc();\n"
     "    el_merge_begin(origin);\n"
     "    ready = el_merge_end(origin, elapsed_profile.BoundaryUs, NULL, 0) == RDCV_OK &&\n"
     "            el_retry_gap(&f, &origin);"),
    ("append an exclusion before advancing the synchronous pump", CLOCK, "pump",
     "synchronous tight tail allows the second pump pass",
     "    ready = el_gap_poll(&f, &origin, state, opportunity);",
     "    (void)opportunity;\n    f = cpu_save_cli();\n    origin = el_tsc();\n"
     "    el_merge_begin(origin);\n"
     "    ready = el_merge_end(origin, elapsed_profile.BoundaryUs, NULL, 0) == RDCV_OK &&\n"
     "            el_retry_gap(&f, &origin);"),
    ("reopen the span after the synchronous poll", CLOCK, "clock", "0115 synchronous gap leaves the proved span closed for the next exclusion",
     "    ready = el_gap_poll(&f, &origin, state, opportunity);",
     "    ready = el_gap_poll(&f, &origin, state, opportunity);\n    if (ready) {\n        el_merge_begin(origin);\n        ready = el_merge_end(origin, elapsed_profile.BoundaryUs, NULL, 0) == RDCV_OK;\n    }"),
    ('allow IRQ beyond recorded nesting', CLOCK, 'clock',
     '0115 qualified IRQ depth refusal pushes nothing',
     '(max_us && irq_reservation_depth < elapsed_profile.IrqDepth &&\n'
     '              *elapsed_profile.InterruptDepth <= elapsed_profile.IrqDepth &&',
     '(max_us && irq_reservation_depth < RDCV_RESERVE_DEPTH &&'),
    ('ignore merged ceiling at IRQ exit',
     CLOCK,
     'clock',
     '0115 cumulative IRQ exit detects exceeding SetIfOffUs',
     '    if (over_piece || over_span) {',
     '    if (over_piece) {'),
    ('accept one service when two required',
     CLOCK,
     'clock',
     '0115 insufficient IRQ0 advance keeps the merged span',
     '    return advance >= p->Irq0Advance && advance < EL_HALF;',
     '    return advance >= 1 && advance < EL_HALF;'),
    ('reject a modular IRQ0 wrap',
     CLOCK,
     'clock',
     '0115 IRQ0 wrap releases the merged span',
     '    return advance >= p->Irq0Advance && advance < EL_HALF;',
     '    return advance >= p->Irq0Advance && advance < EL_HALF && *p->Irq0Serviced >= serviced;'),
    ('close a merged span without service',
     CLOCK,
     'clock',
     '0115 insufficient IRQ0 advance keeps the merged span',
     '    return advance >= p->Irq0Advance && advance < EL_HALF;',
     '    return advance < EL_HALF;'),
    ('reuse sampled IRQ0 service across nested begins', CLOCK, 'clock',
     '0115 nested IRQ cannot reuse consumed service to reset the outer span',
     '    if (!merged_open || !merged_end_seen || merged_active) return;',
     '    if (!merged_open) return;'),
    ('ignore mismatch of service word and Evidence', CLOCK, 'clock',
     '0115 mismatching IRQ0 sample latches NO_TIMER_PROOF',
     '        if (sample->ServicedTicks[0] == after) {',
     '        if (sample->ServicedTicks[0] == after || p->Irq0Serviced) {'),
    ('sample the IRQ0 word after restoring flags',
     CLOCK,
     'clock',
     '0115 IRQ0 on flag restore belongs after the exclusion',
     '                (void)el_merge_finish(origin, slot->maximum, NULL, 0, slot);',
     '                cpu_restore(f);\n'
     '                f = cpu_save_cli();\n'
     '                (void)el_merge_finish(origin, slot->maximum, NULL, 0, slot);'),
    ("omit the slot scan allowance", CLOCK, "clock", "0115 refuses a missing or insufficient deadline tail proof",
     "            p->TailSlotUs > (p->BoundaryUs - p->TailFixedUs) / RDCV_DEFER_SLOTS))",
     "            0))"),
    ("fence calls other services", CLOCK, "clock", "0115 fence calls no VMM, VPICD or log service",
     "    int result = RDCV_ERR_STATE;\n    for (i = 0; i < RDCV_DEFER_SLOTS; i++) {",
     "    int result = RDCV_ERR_STATE;\n    (void)vmm_version();\n    (void)vpicd_irq_status(0);\n    rdcv_log(\"fence\");\n    for (i = 0; i < RDCV_DEFER_SLOTS; i++) {"),
    ("accept an overflowing deadline resolution", CLOCK, "clock", "0115 deadline proof rejects an overflowing TickMs",
     "!p->TickMs || p->TickMs >= EL_HALF / 1000 || !p->StopReserveUs",
     "!p->TickMs || !p->StopReserveUs"),
    ('reject a legitimate tick at an Evidence edge', CLOCK, 'clock',
     '0115 Evidence retries one accepted service at the sample edge',
     '        if (attempt || before == after) {',
     '        if (attempt || before == after || p->Irq0Serviced) {'),
    ('require an IRQ0 advance word even when disabled', CLOCK, 'clock',
     '0115 qualification permits a disabled IRQ0 advance',
     '        p->Irq0Advance > 2 || (!p->Irq0Serviced && p->Irq0Advance) ||',
     '        !p->Irq0Serviced || p->Irq0Advance > 2 || (!p->Irq0Serviced && p->Irq0Advance) ||'),
    ('omit the joint inventory ceiling gate', CLOCK, 'clock',
     '0115 qualification rejects an impossible merged span bound',
     'p->BoundaryUs > p->SetIfOffUs - b->IfOffUs) return 0;',
     'p->BoundaryUs > p->SetIfOffUs) return 0;'),
    ('omit the foreign rate and latency qualification gate', CLOCK, 'clock',
     '0115 profile limits reject foreign service and latency filling a window',
     'p->ForeignRateUs >= 1000 - p->IrqLatencyUs)',
     'p->ForeignRateUs >= 1001 - p->IrqLatencyUs)'),
    ('disallow all PIC gap proofs',
     CLOCK,
     'clock',
     '0115 PIC gap requires clear mask at both edges and enough lower-bound time',
     '    return !elapsed_ms_before(lower, required);',
     '    return elapsed_ms_before(lower, required) && lower.hi;'),
    ('skip retry for the IF-enabled reservation',
     CLOCK,
     'clock',
     '0115 IF-enabled admission retries after one proved opportunity',
     'if (!el_merge_fits(origin, if_off) && (f & 0x200) && !merged_active) {',
     'if (!el_merge_fits(origin, if_off) && !(f & 0x200) && !merged_active) {'),
    ('allow STOP before its handoff is claimed', CLOCK, 'clock',
     '0115 STOP refuses until the generation handoff is claimed',
     '                (!stopping || handoff_claimed) &&',
     '                (!stopping || elapsed_epoch) &&'),
    ('allow an unreserved zero stall', CLOCK, 'clock',
     '0115 zero stall without a reservation faults',
     '    if (!reservation_depth || p->StallSource != RDCV_SOURCE_TSC) {',
     '    if (!us) { cpu_restore(f); return; }\n'
     '    if (!reservation_depth || p->StallSource != RDCV_SOURCE_TSC) {'),
    ('cache an all-ones PCI readback as gone', CLOCK, 'clock',
     '0115 all-ones fence readback remains unverified',
     '                if (command & 4U) contain_unverified |= mask;',
     '                if (command == 0xFFFFU) contain_gone |= mask;\n'
     '                else if (command & 4U) contain_unverified |= mask;'),
    ('freeze the scalar clocks at hard expiry', CLOCK, 'clock',
     '0115 expired scalar clocks progress while stop stamps refuse',
     '            if (scalar_expired && elapsed) el_expired_scalars();',
     '            if (scalar_expired && elapsed && stamp) el_expired_scalars();'),
    ('omit foreign IF-off time from the PIC gap',
     CLOCK,
     'clock',
     '0115 PIC gap requires clear mask at both edges and enough lower-bound time',
     'required = el_add(el_mul32(el_gap_windows(upper), p->ForeignRateUs),',
     'required = el_add(el_mul32(el_gap_windows(upper), 0),'),
    ('exclude unproved gaps from the merged span charge', CLOCK, 'pump',
     'merged wall age: charge the unproved gap before the second exclusion',
     '    u32 age = merged_open ? el_edge_upper(now, merged_start) : 0;',
     '    u32 age = merged_open ? el_edge_upper(now, merged_start) : 0;\n'
     '    if (merged_open && merged_end_seen && !merged_active)\n'
     '        age = el_edge_upper(merged_end, merged_start);'),
    ('ignore the closing scan exit overrun',
     EXEC,
     'pump',
     'closing scan: bracket overrun keeps the selected callback pending',
     '        if (rdcv_clock_exclusion_end() != RDCV_OK) {\n'
     '            if (dispatch) slot[i].state = SLOT_PENDING;\n'
     '            result = RDCV_ERR_CLOCK;',
     '        if (rdcv_clock_exclusion_end() == RDCV_ERR_STATE) {\n'
     '            if (dispatch) slot[i].state = SLOT_PENDING;\n'
     '            result = RDCV_ERR_CLOCK;'),
    ('sample before the closing PIC mask read',
     CLOCK,
     'clock',
     '0115 helper exit charges its PIC mask sample before restoring flags',
     '    if (callback) callback->start = el_tsc();\n    if (outer) {\n        merged_serviced = elapsed_profile.Irq0Serviced ? *elapsed_profile.Irq0Serviced : 0;\n        merged_pic_clear = !(inb(0x21) & 1);\n    }\n    now = el_tsc();',
     '    if (callback) callback->start = el_tsc();\n    now = el_tsc();\n    if (outer) {\n        merged_serviced = elapsed_profile.Irq0Serviced ? *elapsed_profile.Irq0Serviced : 0;\n        merged_pic_clear = !(inb(0x21) & 1);\n    }'),
    ('omit an exclusion maximum below the set ceiling',
     CLOCK,
     'clock',
     '0115 helper boundary overrun faults below the set ceiling',
     '    if (over_piece || over_span) {',
     '    if ((over_piece && stall_piece) || over_span) {'),
    ('floor the foreign PIC gap charge',
     CLOCK,
     'clock',
     '0115 PIC proof rounds the foreign charge up to complete milliseconds',
     '    return upper / 1000 + (upper % 1000 != 0);',
     '    return upper / 1000;'),
    ('omit the retry window from the synchronous deadline', CLOCK, 'clock',
     '0115 synchronous deadline publishes arm, gap, dispatch and proof costs',
     'profile->SetIfOffUs + limits.RetryUs, 0',
     'profile->SetIfOffUs, 0'),
    ('allow a stall to start past hard stop expiry', CLOCK, 'clock',
     '0115 stall refuses new work after stop proof expires',
     '        el_tsc_stop(bound.lo - age, NULL) != RDCV_OK) {',
     '        el_tsc_stop(bound.lo - age, NULL) == RDCV_OK) {'),
    ('allow a long entry to run a second exclusion without its exit latch',
     CLOCK,
     'clock',
     '0115 late second exclusion latches exactly once at exit',
     '    if (over_piece || over_span) {',
     '    if (over_piece) {'),
    ("call expire after an unproved synchronous gap", CLOCK, "pump",
     "synchronous gap refusal: no expiry callback before the request minimum",
     "    if (!ready && elapsed_limits.Status.State != RDCV_CLOCK_CLOSING)\n"
     "        rdcv_clock_span_fault();",
     "    if (!ready && elapsed_limits.Status.State == RDCV_CLOCK_CLOSING)\n"
     "        rdcv_clock_span_fault();"),
    ('sample before the lock expiry gate',
     CLOCK,
     'clock',
     '0115 lock exit charges the final expiry gate before restoring flags',
     '        el_finished_span();\n'
     '        (void)el_merge_end(reserved_lock_start, reservation_depth ? hold : EL_HALF, NULL, 0);',
     '        (void)el_merge_end(reserved_lock_start, reservation_depth ? hold : EL_HALF, NULL, 0);\n'
     '        el_finished_span();'),
    ('require callback headroom for a future closing slot',
     EXEC,
     'pump',
     'stop deadline scan: surplus call budget does not turn a future slot into a run',
     '        if (!admitted) {\n            retry_budget = !attempted && budget_us > boundary ? budget_us - boundary : 0;',
     '        if (!admitted) {\n            if (eligible) {\n                cpu_restore(f);\n                return runs ? runs : RDCV_ERR_CLOCK;\n            }\n            retry_budget = !attempted && budget_us > boundary ? budget_us - boundary : 0;'),
    ("resample the stop scan origin without restoring IF", EXEC, "pump",
     "stop scan fallback: IF-clear first attempt cannot release the inherited span",
     "        if (attempted && !admitted) {\n            if (!fallback ||",
     "        if (attempted && !admitted) {\n            rdcv_clock_exclusion_origin(origin);\n"
     "            if (!fallback ||"),
    ("ignore caller slack before polling for the stop deferred pass", CLOCK, "pump",
     "stop pump retry: exact caller budget refuses before polling",
     "                                 !el_stop_retry_fits(origin, budget, available - budget))) {",
     "                                 !el_stop_retry_fits(origin, budget, 0xFFFFFFFFUL))) {"),
    ("ignore the hard stop window before polling for unwind", CLOCK, "pump",
     "stop unwind retry: hard window refuses before polling",
     "    return retry <= budget && rdcv_clock_stop_window(base + retry) == RDCV_OK;",
     "    (void)base;\n    return retry <= budget;"),
    ("omit the measured stop retry debit", CLOCK, "pump",
     "stop pump retry debit: successful retry leaves the next due slot pending",
     "                    if (stop_budget) *stop_budget -= debit;",
     ""),
    ("ignore caller slack before retrying a joint stop scan", EXEC, "pump",
     "stop scan short retry: due slot refuses before overspending",
     "                                            budget_us - charge, &fallback) == RDCV_OK;",
     "                                            0xFFFFFFFFUL, &fallback) == RDCV_OK;"),
    ("ignore the hard stop window before polling for a deadline", CLOCK, "pump",
     "stop scan short retry: hard window refuses before polling",
     "    return retry <= budget && rdcv_clock_stop_window(base + retry) == RDCV_OK;",
     "    (void)base;\n    return retry <= budget;"),
    ("ignore caller slack before retrying stop bookkeeping", EXEC, "pump",
     "stop scan short retry: future slot refuses before overspending",
     "            result = rdcv_clock_stop_exclusion_admit_from(&f, boundary, origin, retry_budget);",
     "            (void)retry_budget;\n"
     "            result = rdcv_clock_stop_exclusion_admit_from(&f, boundary, origin, 0xFFFFFFFFUL);"),
    ('drop a consumed heartbeat after admission refusal', EXEC, 'pump',
     'heartbeat refusal: closes and hands off at the counted boundary',
     '                if (running) rdcv_clock_fault(RDCV_CLOCK_NO_TIMER_PROOF);\n'
     '                goto leave;',
     '                goto leave;'),
    ('refuse heartbeat retry even when the saved flags permit it',
     EXEC,
     'pump',
     'heartbeat retry: IF-enabled callback retries before registering delivery',
     '            measured = rdcv_clock_exclusion_admit_from(&f, rdcv_host->boundary_us, origin) == RDCV_OK;\n            if (!measured) {',
     '            u32 no_retry = 0;\n            measured = rdcv_clock_exclusion_admit_from(&no_retry, rdcv_host->boundary_us, origin) == RDCV_OK;\n            if (!measured) {'),
    ('wait through a close during the retry', CLOCK, 'clock',
     '0115 an interrupted retry preserves the fault and leaves promptly',
     '        } while (*state == initial_state && opportunity == merged_opportunity &&',
     '        } while (opportunity == merged_opportunity &&'),
    ('nest the IRQ admission stamp under an outer flags section',
     CLOCK,
     'clock',
     '0115 IRQ public entry and admission share their first CLI',
     '    result = el_reserve_begin_entry(RDCV_RESERVE_IRQ, controller, 0, r, 1, 0, NULL);\n    rdcv_clock_entry_end();',
     '    u32 f = cpu_save_cli();\n    result = el_reserve_begin_entry(RDCV_RESERVE_IRQ, controller, 0, r, 1, 0, NULL);\n    rdcv_clock_entry_end();\n    cpu_restore(f);'),
    ('begin the stall exclusion at the minimum-duration stamp', CLOCK, 'clock', '0115 stall charges its exclusion edge before the minimum-duration stamp',
     '        el_merge_begin(edge);\n        begin = el_tsc();',
     '        begin = el_tsc();\n        edge = begin;\n        el_merge_begin(edge);'),
    ("charge only the smaller inventory allowance to a live scan", CLOCK, "clock",
     "0115 live scan charges the set and refuses with saved IF clear",
     "    if_off = el_entry_if_off(0, 1);",
     "    if_off = stopping ? el_entry_if_off(0, 1) : p->Inventory[0].IfOffUs;"),
    ("charge only the smaller inventory allowance to a closing scan", CLOCK, "clock",
     "0115 closing scan charges the set and refuses without retry slack",
     "    if_off = el_entry_if_off(0, 1);",
     "    if_off = stopping ? p->Inventory[0].IfOffUs : el_entry_if_off(0, 1);"),
    ("accept duplicate IRQ controller identities", CLOCK, "clock",
     "0115 duplicate IRQ controller with unequal limits is refused",
     "            if (entry->PciAddress == prior->PciAddress ||\n"
     "                entry->Controller == prior->Controller) return 0;",
     "            if (entry->PciAddress == prior->PciAddress) return 0;"),
    ("charge the set maximum to an IRQ wrapper", CLOCK, "clock",
     "0115 smaller IRQ admits when only its own cap fits",
     "    if (irq_wrapper) max_us = irq_cap;",
     "    if (irq_wrapper) max_us = irq_cap = el_entry_if_off(controller, 1);"),
    ("raise the explicit IRQ admission ceiling to the set maximum", CLOCK, "clock",
     "0115 explicit smaller IRQ cannot reserve above its own cap",
     "              max_us <= irq_cap))) {",
     "              max_us <= el_entry_if_off(controller, 1)))) {"),
    ("check an IRQ exclusion at exit against the set maximum", CLOCK, "clock",
     "0115 smaller IRQ exit latches an overrun inside the larger cap",
     "        if (slot->excludes) (void)el_merge_end(slot->start, slot->maximum, NULL, 0);",
     "        if (slot->excludes) (void)el_merge_end(slot->start,\n"
     "            slot->kind == RDCV_RESERVE_IRQ ? el_entry_if_off(0, 1) : slot->maximum, NULL, 0);"),
    ("latch a span fault after an ordinary scan retry expires", CLOCK, "clock",
     "0115 live scan retry exhaustion only refuses",
     "        if (!el_retry_gap(flags, &origin)) return RDCV_ERR_CLOCK;",
     "        if (!el_retry_gap(flags, &origin)) {\n"
     "            rdcv_clock_span_fault();\n"
     "            return RDCV_ERR_CLOCK;\n"
     "        }"),
    ("latch a span fault after a closing scan retry expires", CLOCK, "clock",
     "0115 closing scan retry exhaustion only refuses",
     "        if (!el_retry_gap(flags, &origin)) return RDCV_ERR_CLOCK;",
     "        if (!el_retry_gap(flags, &origin)) {\n"
     "            rdcv_clock_span_fault();\n"
     "            return RDCV_ERR_CLOCK;\n"
     "        }"),
    ("fence on a later fault after DOS has claimed the stop", CLOCK, "clock",
     "0115 later fault leaves the claimed stop fence untouched",
     "        if (reason && !handoff_claimed && reason != RDCV_CLOCK_UNRESERVED &&",
     "        if (reason && reason != RDCV_CLOCK_UNRESERVED &&"),
    ("undercharge the live deadline scan for a mixed inventory", CLOCK, "pump",
     "set-wide live scan: retains the due slot when only the smaller charge fits",
     "    if_off = el_entry_if_off(0, 1);",
     "    if_off = !stopping && p->InventoryCount > 1 ?\n"
     "        p->Inventory[1].IfOffUs : el_entry_if_off(0, 1);"),
    ("undercharge the closing deadline scan for a mixed inventory", CLOCK, "defer",
     "set-wide closing scan: retains the due slot when only the smaller charge fits",
     "    if_off = el_entry_if_off(0, 1);",
     "    if_off = stopping && p->InventoryCount > 1 ?\n"
     "        p->Inventory[1].IfOffUs : el_entry_if_off(0, 1);"),
    ('charge controller zero instead of the whole set', CLOCK, 'clock', '0115 pump uses the full set extent even when controller zero would fit',
     '    result = el_reserve_begin_entry(kind, 0, max_us, r, 0, 1, NULL);',
     '    result = el_reserve_begin_entry(kind, 0, max_us, r, 0, 0, NULL);'),
    ('skip the callback slice check after admission',
     EXEC,
     'pump',
     'slice retry: admitted callback is skipped when its bound no longer fits',
     '    if (!rdcv_budget_spent() && running) return 1;',
     '    if (running) return 1;'),
    ('skip the deadline callback slice check after admission',
     EXEC,
     'pump',
     'slice retry: due scan retains its deadline when admission spends the slack',
     '              !rdcv_budget_spent() && running;',
     '              running;'),
    ('skip the after_event slice check after admission',
     EXEC,
     'pump',
     'after_event retry: admission spends the slack and leaves the tail',
     '                if (!span_over(&w.call_start, slice_us - need) && running)\n                    rdcv_host->after_event();',
     '                if (running)\n                    rdcv_host->after_event();'),
    ('charge only the future slot minimum despite elapsed admission',
     EXEC,
     'pump',
     'stop scan wall budget: future slot consumes more than its minimum debit',
     '    if (upper[0] > allowance) allowance = upper[0];',
     '    if (allowance != defer_slot_us && upper[0] > allowance) allowance = upper[0];'),
    ('exclude timeout bookkeeping from the callback origin',
     EXEC,
     'pump',
     'time-out prefix: counted-entry work belongs to the measured exclusion',
     '            measured = rdcv_clock_exclusion_admit_from(&f, rdcv_host->boundary_us, origin) == RDCV_OK;\n            if (!measured) {',
     '            rdcv_clock_exclusion_origin(origin);\n            measured = rdcv_clock_exclusion_admit_from(&f, rdcv_host->boundary_us, origin) == RDCV_OK;\n            if (!measured) {'),
    ('sample a scan exclusion before the callback stamp update',
     CLOCK,
     'pump',
     'scan stamp edge: callback stamp is charged before flags restore',
     '    if (callback) callback->start = el_tsc();\n'
     '    if (outer) {\n'
     '        merged_serviced = elapsed_profile.Irq0Serviced ? *elapsed_profile.Irq0Serviced : 0;\n'
     '        merged_pic_clear = !(inb(0x21) & 1);\n'
     '    }\n'
     '    now = el_tsc();',
     '    if (outer) {\n'
     '        merged_serviced = elapsed_profile.Irq0Serviced ? *elapsed_profile.Irq0Serviced : 0;\n'
     '        merged_pic_clear = !(inb(0x21) & 1);\n'
     '    }\n'
     '    now = el_tsc();\n'
     '    if (callback) callback->start = el_tsc();'),
    ('use a one-window proof throughout a synchronous retry',
     CLOCK,
     'pump',
     'synchronous rate gap: second foreign window is proved inside the retry cap',
     '                      el_gap_proved(now, end, upper));',
     '                      el_gap_proved(now, end, upper > 1000 ? 1000 : upper));'),
    ('use the original retained end throughout a synchronous retry',
     CLOCK,
     'pump',
     'synchronous moving gap: wait for proof from the new retained end',
     '    EL_WORDS end, now;\n'
     '    int proved;\n'
     '\n'
     '    for (;;) {\n'
     '        do {\n'
     '            revision = merged_revision;\n'
     '            now = el_tsc();\n'
     '            end = el_words(merged_end.lo, merged_end.hi);',
     '    EL_WORDS end, now;\n'
     '    const EL_WORDS first = el_words(merged_end.lo, merged_end.hi);\n'
     '    int proved;\n'
     '\n'
     '    for (;;) {\n'
     '        do {\n'
     '            revision = merged_revision;\n'
     '            now = el_tsc();\n'
     '            end = first;'),
    ('accept qualified primary backstep',
     CLOCK,
     'clock',
     '0115 qualified snapshot refuses a primary backstep',
     '    if (!el_ref_delta(pair->reference, previous->reference, &span) ||',
     '    if (elapsed_ms_before(pair->reference, previous->reference)) return 1;\n'
     '    if (!el_ref_delta(pair->reference, previous->reference, &span) ||'),
    ('stall qualified ClockFine',
     CLOCK,
     'clock',
     '0115 qualified ClockFine progresses through an IF-off hold',
     '    if (elapsed) el_elapsed_copy(elapsed);\n',
     '    if (elapsed) {\n        el_elapsed_copy(elapsed);\n        if (!(f & 0x200)) {\n            elapsed->ClockFine[0] = elapsed_position.us.lo;\n            elapsed->ClockFine[1] = elapsed_position.us.hi;\n        }\n    }\n'),
    ('allow polling to renew the phase age',
     CLOCK,
     'clock',
     '0115 polling and callouts cannot extend phase past its live edge',
     '    if ((kind == RDCV_CLK_VTD && p->WitnessSource == RDCV_SOURCE_TSC &&\n         el_hard_expired(reserved, el_words(elapsed_anchor.ref, elapsed_anchor.ref_hi),\n                         p->MaxSampleGapUs + p->StopReserveUs)) ||\n        el_hard_expired(reserved, elapsed_pair.reference, p->MaxSampleGapUs) ||',
     '    if (el_hard_expired(reserved, elapsed_pair.reference, p->MaxSampleGapUs) ||'),
    ('retain an older witness pair when the primary fails',
     CLOCK,
     'clock',
     '0115 primary loss retains the just-verified bracketed endpoint',
     '        if (sample_pair && !el_tsc_before(pair.tsc, elapsed_pair.tsc))\n            el_pair_copy(&elapsed_pair, sample_pair);',
     '        (void)sample_pair;'),
    ('discard the fractional part of the period at the ceiling',
     CLOCK,
     'clock',
     '0115 accepts IF-off plus latency below the exact fractional period',
     '(!period_rem && p->SetIfOffUs == period - p->IrqLatencyUs)',
     '(period_rem < period_den && p->SetIfOffUs == period - p->IrqLatencyUs)'),
    ('omit the callback stamp read from the full scan',
     CLOCK,
     'clock',
     '0115 joint scan charges the callback stamp at exclusion exit',
     '    if (callback) callback->start = el_tsc();',
     '    if (callback) callback->start = origin;'),
    ('charge only one foreign window when deciding to stop waiting',
     CLOCK,
     'clock',
     '0115 retry proves a 999-us allowance by charging both foreign windows',
     '                      el_gap_proved(now, end, upper));',
     '                      el_gap_proved(now, end, upper > 1000 ? 1000 : upper));'),
    ('keep the first gap end when a callback runs during the retry',
     CLOCK,
     'clock',
     '0115 interrupted retry proves the gap after the later exclusion',
     '    EL_WORDS end, now;\n'
     '    int proved;\n'
     '\n'
     '    for (;;) {\n'
     '        do {\n'
     '            revision = merged_revision;\n'
     '            now = el_tsc();\n'
     '            end = el_words(merged_end.lo, merged_end.hi);',
     '    EL_WORDS end, now;\n'
     '    const EL_WORDS first = el_words(merged_end.lo, merged_end.hi);\n'
     '    int proved;\n'
     '\n'
     '    for (;;) {\n'
     '        do {\n'
     '            revision = merged_revision;\n'
     '            now = el_tsc();\n'
     '            end = first;'),
    ('qualify a profile whose window proof exceeds the retry cap',
     CLOCK,
     'clock',
     '0115 qualification refuses a 999-us opportunity outside the retry cap',
     '        if (!limits.RetryUs) return el_fault(RDCV_CLOCK_BAD_INVENTORY);',
     '        if (!limits.RetryUs) limits.RetryUs = 2000;'),
    ('qualify a synchronous profile with no attainable gap',
     CLOCK,
     'pump',
     'synchronous rate gap: refuse when no foreign-window proof fits the cap',
     '        if (!limits.RetryUs) return el_fault(RDCV_CLOCK_BAD_INVENTORY);',
     '        if (!limits.RetryUs) limits.RetryUs = 800;'),
    ("omit EdgeUs from the exclusion ceiling", CLOCK, "clock",
     "0115 exclusion maximum includes the unsampled suffix",
     "    u32 edge = elapsed_profile.EdgeUs;",
     "    u32 edge = 2 * elapsed_profile.TscReadUs;"),
    ("allow a profile with no EdgeUs or one below the read uncertainty", CLOCK, "clock",
     "0115 rejects the exclusion or stall bound before admission",
     "        if (!p->EdgeUs || p->EdgeUs < 2 * p->TscReadUs ||\n            p->StallOverheadUs <= p->EdgeUs ||",
     "        if (p->StallOverheadUs <= p->EdgeUs ||"),
    ("permit a stall allowance below the edge and loop charges", CLOCK, "clock",
     "0115 rejects the exclusion or stall bound before admission",
     "            p->StallOverheadUs <= p->EdgeUs ||\n            (leg && (!leg->stall_loop_us ||\n                     p->StallOverheadUs - p->EdgeUs < leg->stall_loop_us)))",
     "            (leg && !leg->stall_loop_us))"),
    ("keep host EdgeUs instead of using the measured leg", CLOCK, "clock",
     "0115 binding uses the selected leg's active and published constants",
     "    p->EdgeUs = measured->EdgeUs;",
     "    (void)measured->EdgeUs;"),
    ("omit the reference rate margin across a primary bracket", CLOCK, "clock",
     "0115 primary comparison retains reference drift over the span",
     "margin = previous->uncertainty + pair->uncertainty + el_drift(span, p->ReferencePpm);",
     "(void)p;\n    margin = previous->uncertainty + pair->uncertainty;"),
    ("start a new exclusion before polling for direct SYNC admission", CLOCK, "clock",
     "0115 direct SYNC polls from the tail at the ceiling",
     "                if (!el_retry_gap(&f, &origin)) {",
     "                if (kind == RDCV_RESERVE_SYNC) {\n"
     "                    el_merge_begin(origin);\n"
     "                    if (el_merge_end(origin, elapsed_profile.BoundaryUs, NULL, 0) != RDCV_OK) {\n"
     "                        cpu_restore(f);\n"
     "                        return RDCV_ERR_CLOCK;\n"
     "                    }\n"
     "                }\n"
     "                if (!el_retry_gap(&f, &origin)) {"),
    ("start a new exclusion before polling for IRQ admission", CLOCK, "clock",
     "0115 IRQ polls from the tail at the ceiling",
     "                if (!el_retry_gap(&f, &origin)) {",
     "                if (excludes) {\n"
     "                    el_merge_begin(origin);\n"
     "                    if (el_merge_end(origin, elapsed_profile.BoundaryUs, NULL, 0) != RDCV_OK) {\n"
     "                        cpu_restore(f);\n"
     "                        return RDCV_ERR_CLOCK;\n"
     "                    }\n"
     "                }\n"
     "                if (!el_retry_gap(&f, &origin)) {"),
    ("start a new exclusion before polling for helper admission", CLOCK, "clock",
     "0115 helper polls from the tail at the ceiling",
     "        if (!el_retry_gap(flags, &origin)) return RDCV_ERR_CLOCK;",
     "        el_merge_begin(origin);\n"
     "        if (el_merge_end(origin, maximum, NULL, 0) != RDCV_OK || !el_retry_gap(flags, &origin))\n"
     "            return RDCV_ERR_CLOCK;"),
    ("start a new exclusion before polling for a live due scan", CLOCK, "pump",
     "saturated due scan: polls from the retained end and runs within RetryUs",
     "        if (!el_retry_gap(flags, &origin)) return RDCV_ERR_CLOCK;",
     "        el_merge_begin(origin);\n"
     "        if (el_merge_end(origin, maximum, NULL, 0) != RDCV_OK || !el_retry_gap(flags, &origin))\n"
     "            return RDCV_ERR_CLOCK;"),
    ("poll for helper admission with saved IF clear", CLOCK, "clock",
     "0115 saturated admission with saved IF clear refuses without polling",
     "        if (!(*flags & 0x200) || merged_active ||",
     "        if (merged_active ||"),
    ("treat the rejected stop entry as elapsed merged charge", CLOCK, "clock",
     "0115 closing scan polls from the tail at the ceiling",
     "    if (!merged_open || el_tsc_before(origin, merged_start)) return 0;",
     "    if (!merged_open || el_tsc_before(origin, merged_start) ||\n"
     "        elapsed_ms_before(el_exclusion_ticks(p->SetIfOffUs), ticks)) return 0;"),
    ("cache the retained PIC endpoint across joins", CLOCK, "clock",
     "0115 interrupted retry reloads the joining IRQ's clear PIC endpoint",
     "    int proved;\n\n    for (;;) {\n        do {\n            revision = merged_revision;\n"
     "            now = el_tsc();\n            end = el_words(merged_end.lo, merged_end.hi);\n"
     "            upper = el_edge_upper(now, end);\n            proved = el_gap_irq0(merged_serviced) ||\n"
     "                     (merged_pic_clear && !(inb(0x21) & 1) &&",
     "    int proved;\n    int pic_clear = merged_pic_clear;\n\n    for (;;) {\n        do {\n"
     "            revision = merged_revision;\n            now = el_tsc();\n"
     "            end = el_words(merged_end.lo, merged_end.hi);\n"
     "            upper = el_edge_upper(now, end);\n            proved = el_gap_irq0(merged_serviced) ||\n"
     "                     (pic_clear && !(inb(0x21) & 1) &&"),
    ("end the synchronous retry on a candidate that fails the PIC", CLOCK, "pump",
     "synchronous PIC retry: failed PIC poll leaves time for IRQ0 proof",
     "            proved = el_gap_irq0(merged_serviced) ||\n                     (merged_pic_clear && !(inb(0x21) & 1) &&\n                      el_gap_proved(now, end, upper));",
     "            proved = el_gap_irq0(merged_serviced) ||\n                     (merged_pic_clear && !(inb(0x21) & 1) &&\n                      el_gap_proved(now, end, upper));\n            if (!proved && el_gap_proved(now, end, upper)) upper = elapsed_limits.RetryUs + 1;"),
    ("withdraw the reserved callback when closing arrives after restore", EXEC, "pump",
     "due restore: reserved callback runs and leaves the later request pending",
     "        if (due) rdcv_host->defer_run(i);\n        if (reservation.Slot) rdcv_reserve_end(&reservation);",
     "        if (due && running) rdcv_host->defer_run(i);\n        if (reservation.Slot) rdcv_reserve_end(&reservation);"),
    ("credit both unsampled edges to the IRQ0 gap", CLOCK, "clock",
     "0115 rule b deducts EdgeUs from the unwidened lower bound once",
     "                      el_words(p->IrqLatencyUs + p->EdgeUs, 0));",
     "                      el_words(p->IrqLatencyUs, 0));"),
    ("charge EdgeUs again for the next exclusion in a merged span", CLOCK, "clock",
     "0115 merged span charges EdgeUs once",
     "    EL_WORDS merged_cap = el_exclusion_ticks(elapsed_profile.SetIfOffUs);",
     "    EL_WORDS merged_cap = el_exclusion_ticks(elapsed_profile.SetIfOffUs -\n                                             (merged_end_seen ? elapsed_profile.EdgeUs : 0));"),
    ("restart after an IRQ already proved the waited gap at begin", CLOCK, "clock",
     "0115 an IRQ proving at begin ends the waited span",
     "        if (opportunity != merged_opportunity) return 1;",
     "        if (opportunity != merged_opportunity) {\n            opportunity = merged_opportunity;\n            continue;\n        }"),
    ("leave out the polling step from the qualified retry window", CLOCK, "clock",
     "0115 full foreign hold at the poll candidate fits the retry window",
     "        upper = el_add(el_add(upper, el_words(p->EdgeUs, 0)), step);",
     "        (void)step;\n        upper = el_add(upper, el_words(p->EdgeUs, 0));"),
    ("stall admission skips the live per-piece wait", CLOCK, "clock",
     "0115 live stall chain completes without a span fault",
     "            gap_failed = !el_retry_gap(&f, &edge);",
     "            gap_failed = 0;"),
    ("stall admission skips the stop per-piece wait", CLOCK, "pump",
     "UHCI halt: stall chain preserves the stop reason without span faults",
     "            gap_failed = !el_retry_gap(&f, &edge);",
     "            gap_failed = 0;"),
    ("stall admission skips the xHCI per-piece wait", CLOCK, "pump",
     "xHCI stop budget: one segment covers all forty milliseconds under cancellation",
     "            gap_failed = !el_retry_gap(&f, &edge);",
     "            gap_failed = 0;"),
    ("stall admission charges waits by total duration", CLOCK, "clock",
     "0115 nineteen-piece stall refuses a reservation sized for only two waits",
     "            u32 waits = el_stall_waits(p, whole + (piece != 0), maximum);",
     "            u32 waits = bound.lo / p->SetIfOffUs + (bound.lo % p->SetIfOffUs != 0);"),
    ("stall keeps waiting after a failed IRQ0 wait", CLOCK, "pump",
     "UHCI halt: masked IRQ0 does not exhaust the stop budget or leave the controller retained",
     "        if (gap_failed) skip_waits = 1;",
     "        if (gap_failed) skip_waits = 0;"),
    ("stall admission omits qualification retry charges", CLOCK, "clock",
     "0115 stop segment qualification includes stall retry charges",
     "    cost = el_add(cost, el_mul32(waits, retry_us));",
     "    if (!waits && retry_us) return 0;"),
    ("qualification ignores the lock hold ceiling", CLOCK, "clock",
     "0115 qualification rejects a lock above the hold ceiling",
     "b->LockUs > (lock_cap > p->BoundaryUs ? lock_cap - p->BoundaryUs : 0) ||",
     "b->LockUs > lock_cap ||"),
    ("split IRQ end silently accepts IF clear", CLOCK, "clock",
     "0115 split IRQ end with IF clear latches a span fault",
     "                if (!(f & 0x200)) {\n"
     "                    rdcv_clock_span_fault();\n"
     "                    cpu_restore(f);\n"
     "                    return;\n"
     "                }",
     "                if (!(f & 0x200)) origin = el_tsc();"),
)


def suite_name(suffix):
    return suffix if suffix.startswith("test_") else "test_vxd_" + suffix


def run_suite(tree, suite):
    env = dict(os.environ, PYTHONDONTWRITEBYTECODE="1")
    # Watcom tries relative includes from its working directory first.
    # Run beside the host sources so ../../src resolves inside the copy.
    return subprocess.run(
        ["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
         str(tree / "scripts/test-usb.ps1"), "-Suite", suite, "-Rebuild"],
        cwd=tree / "tests" / "host", env=env, text=True, capture_output=True, timeout=360,
    )


def assert_rejected(result, suite, target):
    # The runner emits a suite's checks before its compiler/suite summary.
    # Require that check in each compiler's output and reject build failures.
    output = result.stdout
    for kit in ("msvc6", "ow"):
        summary = f"{kit} {suite}: exit 1, 0 build warnings"
        before, found, output = output.partition(summary)
        if not found or not re.search(r"(?m)^ *FAIL .*" + re.escape(target), before):
            raise RuntimeError(f"{kit} {suite}: missing targeted failure {target}")
    if result.returncode != 1:
        raise RuntimeError(f"{suite}: expected runner exit 1, received {result.returncode}")


def report(message):
    with OUTPUT_LOCK:
        print(message, flush=True)


def run_batch(mutations):
    work = ROOT / "out"
    work.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="service-clock-mutations-", dir=work) as directory:
        tree = Path(directory)
        for part in ("src", "hostlib", "tests", "scripts"):
            shutil.copytree(ROOT / part, tree / part)
        suites = sorted({suite_name(mutation[2]) for mutation in mutations})
        for suite in suites:
            baseline = run_suite(tree, suite)
            if baseline.returncode != 0:
                report(baseline.stdout + baseline.stderr)
                raise RuntimeError(f"{suite}: ordinary implementation must pass before alteration")
            for kit in ("msvc6", "ow"):
                if f"{kit} {suite}: exit 0, 0 build warnings" not in baseline.stdout:
                    raise RuntimeError(f"{kit} {suite}: missing ordinary passing result")
        for name, file, suffix, target, old, new in mutations:
            path = tree / (file if "/" in file else f"hostlib/vxd/{file}")
            ordinary = path.read_bytes()
            source = ordinary.decode("ascii").replace("\r\n", "\n")
            if source.count(old) != 1:
                raise RuntimeError(f"{file}: {name}: expected one match for {old!r}")
            suite = suite_name(suffix)
            path.write_bytes(source.replace(old, new).replace("\n", "\r\n").encode("ascii"))
            try:
                result = run_suite(tree, suite)
                try:
                    assert_rejected(result, suite, target)
                except RuntimeError:
                    report(f"{name}:\n{result.stdout}{result.stderr}")
                    raise
                report(f"{name}: rejected by {suite} on MSVC 6 and Open Watcom")
            finally:
                path.write_bytes(ordinary)


def run(mutations, jobs):
    if jobs == 1:
        run_batch(mutations)
        return
    # Each batch owns its source copy and all of its compiler outputs.
    jobs = min(jobs, len(mutations))
    with ThreadPoolExecutor(max_workers=jobs) as pool:
        for _ in pool.map(run_batch, (mutations[i::jobs] for i in range(jobs))):
            pass


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--list", action="store_true", help="print the planned exact edits")
    parser.add_argument("--match", action="append", metavar="TEXT",
                        help="select names containing TEXT (repeat to select more)")
    parser.add_argument("--jobs", type=int, default=1,
                        help="number of independent build batches (default: 1)")
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be at least 1")
    mutations = [entry for entry in MUTATIONS
                 if not args.match or any(term in entry[0] for term in args.match)]
    if not mutations:
        parser.error("no mutation names match")
    if args.list:
        for name, file, suite, target, old, new in mutations:
            print(f"{name} ({file}, {suite_name(suite)}): {old!r} -> {new!r} [{target}]")
    else:
        run(mutations, args.jobs)
