# 0033: the xHCI command timeout as a setting

Agreed under the maintainers' decision on proposed records relied on by shipped code (roadmap, "Decided"). Questions 60, 61 and 63 decided under the maintainers' standing instruction, each by its recommended option with [an independent review] agreeing, not by the maintainers' own choice ("Decided" below); question 62 answered by the maintainers ("Decided" below). Written before its code. Roadmap task 4.7.

## Decided

Under the maintainers' standing instruction (maintainers: "If agent raises a question or you need to make a decision, you may take the recommended option and consult [an independent review] with it."): for questions 60, 61 and 63 the recommended option was taken, and [an independent review] agreed. The words in brackets stand in for a name in the instruction as given.

- Question 60, the range: (a) 1,000 to 60,000 ms; outside it, or of another type, the default 5,000.
- Question 61, the abort interval and the backstop: (a) the abort interval stays 5,000 ms; the backstop is timeout + 3 x abort + 12,000 ms. With the review's addition (section 3, items 2 and 5): the health poll's age comparison itself takes the computed backstop, not only its sizing check; and the Windows host's synchronous waiter, which waits for the command (5,000 ms) and then for the engine's verdict (16,000 ms) before it gives up and asks for a reset, takes its first phase from the same latched timeout, so its nominal order against the ladder and the backstop is the same whatever the setting. Nominal only, not guaranteed: the ladder re-arms each abort interval from when its callback ran, so callback delays add up while the waiter's verdict phase runs on its own clock, and its 1 s margin (which predates this record) does not guarantee the waiter never gives up on a ladder still progressing; recorded as rdc-usb-windows's issue 0012, with its direction, not fixed here.
- Question 63, when it is read: (a) at every start, latched for that start.

- Question 62, the Windows setting's name and who writes it, answered by the maintainers: (maintainers: "INFs write 5,000 (Recommended)"), put to them as: "Core question 62: the new xHCI command timeout setting. rdc-usb-windows's AGENTS.md requires every registry value the driver reads to be written by its INF. Name RdcUsbXhciCommandTimeoutMs, a DWORD in milliseconds (1,000-60,000, default 5,000). Which?" Option (b): `RdcUsbXhciCommandTimeoutMs`, written by both INFs at 5,000, as built.

## 1. Why

The maintainers decided the command timeout: "A setting, default 5,000 ms": xHCI98's value is the default and the host may set it (record 0002, "Decided"; roadmap task 4.7). The contract already carries it: `RDCU_SET_XHCI_COMMAND_TIMEOUT_MS` (index 0) with `RDCU_SET_XHCI_COMMAND_TIMEOUT_DEFAULT` 5,000 in the settings table the host pushes with `RdcuCtlStart` (`src/include/rdcuhost.h`, choice 15 (b)): each entry carries the value, and whether it was found and valid, the host giving its default for an absent or invalid one. The candidate does not read it yet: the timeout is a constant.

## 2. What the candidate does today

- `XHCI_COMMAND_TIMEOUT_MS` 5,000 (`xhci_hw.h`): the command watchdog is armed for it at each command's submit (`xhci_cmd.c`, the one use outside the sizing check). It is the specification's figure: "If software doesn't see CRR negated in a timely manner (e.g. longer than 5 seconds), then it should assume that there are larger problems with the xHC and assert HCRST" (xHCI 1.2, section 4.6.1.2, the implementation note).
- `XHCI_COMMAND_ABORT_MS` 5,000 and `XHCI_COMMAND_ABORT_WAITS` 2: how long the abort may take, and how many further abort intervals the ladder waits for the Command Ring Stopped event; from the same note, which times the abort too.
- `XHCI_COMMAND_AGE_MS` 32,000: the health poll's backstop for a command no watchdog is timing, sized beyond the ladder's legitimate worst case, timeout + (waits + 1) x abort = 20,000 ms, with 12,000 ms of margin; the relation is a compile-time assertion in `xhci_cmd.c` ("the poll-clock sizing rule", `xhci_hw.h`).

## 3. What changes

1. **The value's home until `RdcuCtlStart` exists for this core.** A field of the core's state, `CommandTimeoutMs`, with the backstop computed beside it (`CommandAgeMs`), set at each start before the command ring runs through the core's `XhciCommandTimeoutSet`, which holds the range of question 60 (a value outside it gives the default; a field never set reads as the default) (the interim form of the start's settings table, as the quirk values and the other xHCI settings are set by the host's start today). The watchdog's arm at the submit takes it in place of the constant. `XHCI_COMMAND_TIMEOUT_MS` stays, renamed in meaning to the default (the contract's `RDCU_SET_XHCI_COMMAND_TIMEOUT_DEFAULT` has the same value, asserted equal at compile time).
2. **The bound and the backstop** as questions 60 and 61 decide; the sizing rule kept: whatever the timeout, the backstop sits beyond the ladder's worst case with the same margin. The health poll compares a command's age with the computed backstop (`xhci_cmd.c`, where it compared with `XHCI_COMMAND_AGE_MS`); the compile-time check becomes the margin's own, which holds for every timeout.
3. **The Windows host**: the setting read at each start from the controller's parameters with the other `RdcUsbXhci` settings (`rdcu_hcd_ctl.c`), validated as question 60 decides, its value and whether it was found noted in the log ring, and documented in `docs/using/settings.md`, which the settings check holds to the code; its name is the maintainers': `RdcUsbXhciCommandTimeoutMs`, written by both INFs at 5,000 (question 62, answered).
4. **Host tests**: `test_cmd` sets 1,000, 5,000 and 60,000 ms and the values outside the range (999, 60,001, 0), checks the timeout taken, the watchdog armed for it at a submit, the backstop computed and its order beyond the ladder.
5. **The Windows host's synchronous waiter** (`rdcu_hcd_enum.c`): its first phase, and the busy episode's and the completion wait's deadline, which were `HCD_COMMAND_WAIT_MS` (5,000), take the latched timeout; its second phase, the verdict's 16,000 ms (three abort intervals and a second), is unchanged. So the waiter gives up at timeout + 16,000 ms, after the ladder's nominal worst case (timeout + 15,000) and before the backstop (timeout + 27,000), whatever the timeout; its compile-time checks are restated in that form, which holds for every timeout. The order is nominal: delayed callbacks of the ladder can use up the 1 s margin (rdc-usb-windows issue 0012). Nothing else of that file is touched.

## 4. Questions for the maintainers

**Question 60: the range, and what an out-of-range value does.**
- (a) 1,000 to 60,000 ms; a value outside it, or of another type, is invalid and the default 5,000 is used, the reason noted (recommended: a timeout under a second would reset controllers that are only slow, past a minute a stuck controller holds the bus for too long; the contract already says an invalid setting takes the host's default).
- (b) Any value of 1 ms or more, as given.
- (c) 5,000 to 60,000 ms: never shorter than the specification's figure.

**Question 61: the abort interval and the backstop.**
- (a) The abort interval stays 5,000 ms (the specification's figure for the abort itself, which a longer command timeout does not change); the backstop is computed at each start as timeout + 3 x abort + 12,000 ms, so 32,000 at the default as today, and the compile-time assertion becomes the same check at the default plus the computation (recommended).
- (b) The abort interval follows the command timeout; the backstop computed as in (a).
- (c) Both fixed as today (abort 5,000, backstop 32,000), the timeout capped at 17,000 ms so that the backstop still clears the ladder.

**Question 62: the Windows setting's name and who writes it.** Answered (maintainers: "INFs write 5,000 (Recommended)"): option (b). The two views put to them: the recommendation first made was (a), an absent value meaning the default; [an independent review] disagrees, since rdc-usb-windows's `AGENTS.md` requires every registry value the driver reads to be written by its INF, and recommends (b), or an explicit exception from the maintainers for (a). Built as (b) meanwhile.
- (a) `RdcUsbXhciCommandTimeoutMs` (a draft, in the form of the other `RdcUsbXhci` settings), a DWORD in milliseconds in the controller's parameters, written by no INF: absent means the default (first recommended; needs an exception to rdc-usb-windows's rule).
- (b) The same name, written by both INFs at 5,000, so that it is visible in the registry (recommended by [an independent review]: the rule as it stands; built).
- (c) Another name the maintainers give.

**Question 63: when it is read.**
- (a) At every start, latched for that start (recommended: as the other xHCI settings are; a change takes effect at the next start, a disable and enable, or a restart).
- (b) Once, when the driver loads.

## 5. What stays

Every other timing; the ladder's order (the abort, the waits, the reset); the default behaviour, which is today's when the setting is absent. The contract does not change: the setting is already declared.

## 6. How it is tested

The candidate's checks and host suites, with the new cases of `test_cmd`; `scripts/build.ps1`. rdc-usb-windows: the arrival check, the settings check (the new setting documented), the four images and their imports, its host suites; one Windows 98 SE reading with the setting absent (today's behaviour), single. A value set on a guest is not read on a guest: the timeout fires only on a controller that does not answer a command, which QEMU's controller does not model, so the set value's effect is read by the host tests.
