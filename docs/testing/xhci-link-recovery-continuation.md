# xHCI SuperSpeed link recovery continuation

Design record [0100](../design/0100-xhci-link-recovery-continuation.md).
Build-host model readings on the 0.1.2.0 core line.

## Before the fix

The tests-only commit `2f70da84` was run on the base core with 32-bit
GCC in WSL. `test_xhci_hubctl` reported 14 failures. Immediate failures
and failures after a successful train both cleared their completion
latches and left no fresh look owed. The timeout case lost its look too
and missed the late U0 result. `test_x98_speedroot` reported 30 checks
and three failures. The eligible root port gave up and neither wrote
PED nor acquired a flap hold. The fallback-disabled and no-companion
controls passed.

## After the fix

`test_xhci_hubctl` models the hub control requests and the service
loop's consumption of the Changed bit. It sees three BH_PORT_RESET
requests and one SS.Disabled on failure four both for immediate failed
completions and for a train, drop and failed completions. The re-arm
remains scheduled. It also checks late U0, exhaustion of three deferred
training looks, and cancellation when an intervening reading finds an
empty or disabled port.

`test_x98_speedroot` drives the root service routine through repeated
SS.Inactive completions. The port with fallback enabled and a companion
issues three WPR writes, claims a flap hold and writes PED once. The
two controls issue three WPR writes and give up without a PED write.

On the source at `cfa25aac`, `scripts/test-usb.ps1 -Rebuild` built
and ran 159 suites each with MSVC 6.0 and Open Watcom 2. Both runs
had zero build warnings. The focused outputs were
`test_xhci_hubctl: all passed` and
`test_x98_speedroot: 30 checks, 0 failures`.

The standalone xHCI98 host runner passed 55 suites with zero build
warnings. Its WDK 7.1 amd64 packet and common-buffer suites reported
237 and 2341 checks respectively, with zero failures in each.

These are host-model readings. The archived emulator readings in the
diagnosis are from before the correction.

## Deferred reset edge cases

The added hub tests compiled with MSVC 6.0 on the source at
`66f34eb4`. They reported nine failures across the deferred wakeup,
persistent training and successful reset cancellation cases.
The added hub window checks and the expanded root suite passed on
that source.

On `8bf89590`, both MSVC 6.0 and Open Watcom 2 built and ran the
two suites with zero warnings. `test_xhci_hubctl` reported all tests
passed. An unanswered deferred status read left the port Changed
while looks remained. Three unanswered reads exhausted the count
without a reset or disable. A separate enabled reset cancelled the
old count. A port still training after the third look went to
SS.Disabled on the paired path and queued the RxDetect re-arm.
A refused disable was retried on the re-arm tick, and the
fallback-disabled case gave up after the third look.

The hub flap window gave the fourth failure SS.Disabled at 59.9 s
and a fresh warm reset at 60 s. `test_x98_speedroot` reported 45
checks and zero failures. With the root clock advanced to 60 s
before the first GIVE_UP, the flap counter restarted at one and
the executor took the hold and wrote PED. Both models supplied the
tolerance clock in 100 ms ticks.

The post-change readings are from host models.

## Recovery preflight and disable lifetime

MSVC 6.0 built the expanded suites against `9aaa87c7` with zero
warnings. `test_xhci_hubctl` reported 18 failed assertions across
preflight training and the U0 refill, pending-disable cancellation
and retirement of training eligibility. The held-expiry and window
checks passed. `test_x98_speedroot` passed all 45 checks.

With the correction, the hub suite saw a bounded look after the
preflight found powered training. A later enabled U0 sample offered
a connect and refilled the consecutive budget. An already enabled
U0 sample refilled it immediately. An unpowered sample ended the
preflight and a location hold ended the expired looks.

The hub suite also saw a successful reset cancel a pending training
disable. Both a port look and the retry tick cancelled pending sends
on power loss or a connection change. Training eligibility cleared
on a successful, ended or exhausted send. At window expiry the hub
issued its fourth BH_PORT_RESET request across the two windows.

Both hub and root suites passed on MSVC 6.0 and Open Watcom 2 with
zero build warnings. The root suite reported 45 checks per compiler.
These readings are from host models.
