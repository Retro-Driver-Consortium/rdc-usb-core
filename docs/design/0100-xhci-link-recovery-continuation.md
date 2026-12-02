# 0100. Continue xHCI SuperSpeed link recovery at the port budget

Status: Agreed under the maintainers' standing decision.

## 1. Observed behaviour

The SuperSpeed hub executor waits once for BH_PORT_RESET, clears the
completion changes and then returns only the connect decision. An
SS.Inactive or Compliance Mode result still needs recovery. When the
completion was the last outstanding hub interrupt, the status pipe can
be armed again with no report owed and no further port look scheduled.
At a root port, the consecutive budget returns GIVE_UP after three
warm resets. The root executor accounts for flaps only on WARM_RESET,
so a persistently failing link can skip the USB 2.0 send entirely.

## 2. Hub continuation

After clearing a failed warm reset completion, mark that port Changed
when the fresh status still calls for recovery. The next hub service
pass consumes the bit and reads the port again. The host work contract
already calls the idle work entry again at its period, 100 ms for xHCI,
even without a status interrupt. The failed outcome is charged when
the next recovery is chosen. The old device and its subtree are still
torn down before any new reset.

Keep an explicit per-port count of up to three deferred looks after a
failed reset or a reset still training when the wait timed out. An
unanswered read spends a look and explicitly keeps the port Changed
while looks remain. Exhaustion on an unanswered read clears the
continuation without taking action on an unknown port state. The
worker's general bounded retry for unanswered hub status still applies.

A powered, nonempty port already training at the pre-reset status
read starts the same bounded looks without sending or charging a reset.
A port still resetting or training spends a look and does not connect
or start another reset. If the last look still shows training on a
powered, nonempty port, end that reset with the existing SS.Disabled
send and re-arm when fallback is enabled and the USB 2.0 half is live.
Otherwise record the give-up. The terminal action requires a live hub,
a port with no device and no unanswered location hold. A port already
stopped, owned by a device or held by the location ends the deferred
looks under that owner's policy. A hub being removed discards its work.
A pending disable retry still applies to powered training without a
connection change. A fresh connection, power loss or departure cancels
a pending send when seen by a look or on the retry tick. Completion,
attempt exhaustion and cancellation clear the training eligibility.
USB 3.2 sections 7.5.1 and 10.16.2.10 allow directing a downstream
port to SS.Disabled from training.

An enabled U0 result refills the consecutive budget whether seen
before a recovery reset is sent or on a deferred look. It uses the
normal port decision. A separate successful enumeration reset cancels
the older recovery's deferred looks and any pending disable send. An
error after training ends uses normal recovery. Empty, unpowered and
disabled readings end the continuation.

USB 3.2 sections 7.4.2, 7.5.2 and 7.5.5.2 describe link reset and the
error states. Table 10-9 supplies the hub feature selectors. Within
the existing 60 s window the first three failures may ask for warm
reset. The fourth failure sends SS.Disabled when fallback is enabled
and the USB 2.0 half is live. The existing SS.Disabled attempt count
and re-arm schedule still own that send. The in-place recovery,
location holds, window and reset limits retain their existing roles.
A refused stale-change clear or a refused BH_PORT_RESET request ends
that recovery attempt as before. The general look retry covers an
unanswered port look.

## 3. Root budget transition

When the service decision first gives up on a USB 3 root link in
SS.Inactive or Compliance Mode, use the existing flap hold and PED
path if fallback is enabled and there is a companion. The consecutive
budget has already been exhausted, so the send is eligible even if
the window budget was refreshed and there is no warm-reset charge to
refund. If the hold cannot be taken, give up. Fallback disabled and
ports without a companion keep the existing give-up. CAS and the
post-resume stuck Polling path retain their existing decisions.
xHCI 1.2c section 4.19.1.2.1 describes PED disabling the SuperSpeed
port.

## 4. Lineage and calling context

The read-only xHCI98 checkout has the same continuation gap in
`src/hcd_sshub.c` at lines 612-700 and `src/hcd_enum.c` at lines
7133-7185. Its Issue 29 root-port bench sequence supplied a new failure
notification after the link trained to U0 and dropped before debounce
(`docs/contributing/design/13-superspeed-hcd.md`, lines 17863-17886,
18040-18052 and 18119-18134). Both projects keep the flap count
across an enabled reset. The xHCI98 record extends the root-port
policy to downstream hub ports. xHCI98's `src/xhci_link.c` at lines 147-160
and `src/hcd_enum.c` at lines 4892-4949 and 5138-5146 likewise give
up a persistently inactive root link before the WARM_RESET-only flap
handler can take it. The comparison supplies behaviour evidence.
The changes are written here.

The host contract in `src/include` is unaffected. The per-port hub
state, status reads, resets and rechecks belong to powered, serialized
controller work with no controller lock held across a request or
sleep. This is the passive work path on NT-family hosts. The root
executor already takes the controller lock briefly to claim a hold
and releases it before the register write. Interrupt and deferred
contexts publish the existing notifications and do not own the
continuation.

## 5. Host tests

`test_xhci_hubctl` models immediate failed completions, an enabled
reset followed by a fresh drop and failed completions, and a reset
still training at the synchronous timeout. Check completion clears,
the next look, a single charge per failure, exactly three BH requests,
SS.Disabled on failure four, and the existing re-arm without another
status interrupt. Advance the hub clock across the 60 s boundary and
check that the window starts a new flap count and issues a warm
reset. Check unanswered reads, late U0 and its budget refill, and
cancellation after a separate successful reset or when the port goes
empty or disabled. Check SS.Disabled or give-up when the last look
still shows training. Check training and
enabled U0 on the pre-reset status read, a held location at expiry,
and pending-disable cancellation and completion. Check a refused
disable request on the existing re-arm tick. `test_x98_speedroot` drives
the actual root port executor through repeated SS.Inactive completions
with fallback enabled and paired, disabled, and enabled without a
companion. Check the three WPR writes, one PED and a hold on the
eligible port, and give-up for the controls. Advance the root clock to the 60 s boundary
before the first GIVE_UP and check that the refreshed flap count
still results in a send on that pass. Run the build-host suites on both
compilers. See the [test record](../testing/xhci-link-recovery-continuation.md).
