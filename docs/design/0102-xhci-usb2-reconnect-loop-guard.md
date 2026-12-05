# 0102. A reconnect-loop guard for xHCI USB 2 root ports

Directed by the maintainers for 0.1.3.0 (rdc-usb-windows record 0225 has the
case, the settings and the readings in guests). Test record:
[xhci-usb2-reconnect-loop-guard](../testing/xhci-usb2-reconnect-loop-guard.md).

## Decided

A device on a USB 2, full-speed or low-speed root port that disconnects and
connects again over and over is not set up each time. The core's
SuperSpeed link fallback does not apply to it, no budget trips (reset, slot and
address all succeed), and the fixed 100 ms debounce does not help.

- After `Usb2FlapCount` connects (default 6) within `Usb2FlapWindowMs`
  (default 10000), each after less than one second of disconnection, the port is held
  for `Usb2FlapBackoffMs` (default 60000). The count's clamp is 3 to 50, the
  window's 1000 to 120000 ms, the back-off's 5000 to 3600000 ms (pure helpers in
  `xhci_link.c`; the operating-system layer reads the registry).
- A connect after a disconnection of at least one second (a real unplug and
  plug) restarts the count at one and ends a hold. The end of the back-off
  ends it too: a connect then enumerates, and a device that stays connected with no
  new event is inspected again when the back-off ends.
- While held: no connect is fed, so no reset and no slot; a disconnect is
  processed as before; no per-look enumeration note is written. One note,
  `usb2.flap.guard` (port, count, window, back-off), on engaging, and one,
  `usb2.flap.release` (port, reason: 3 replug, 4 back-off, 5 resume), on
  release. A port found empty when the back-off ends clears its hold with no
  release note. Counter word 367, `Usb2FlapEngagements`.
- The hold is reported as hold byte 5, `XHCI_TOL_HOLD_USB2_LOOP`, in the root
  location holds answer the Tree reads. It does not depend on RdcUsbTolerance and
  the tolerance logic neither releases it nor charges a cycle for it.
- A controller start, reset, root hub removal and resume clear the guard.
  `Usb2FlapGuard` 0 runs none of the new code.

A release (replug, back-off, resume) leaves the port's tolerance record as for a
fresh attach, so a new device does not inherit the old one's charges. A held
port whose expiry inspection reads all ones stays pending, so an enumeration
generation does not complete as settled before it.

Not covered: hub ports; USB 3 ports (the link fallback keeps them). Known
limits: a service delay can merge a disconnection of a second or more into one
connect sample, which the guard cannot tell from a quick reconnect (a held port
then waits for the back-off); with `Usb2FlapGuard` 0 the OS layer still writes
its start note and the counter block still has the extra word.

## Implementation

The state machine is pure and in `xhci_link.c` (`XHCI_U2_FLAP`,
`XhciU2FlapInit`, `XhciU2FlapDisconnect`, `XhciU2FlapConnect`,
`XhciU2FlapHeld`), on the tolerance clock (100 ms ticks, unsigned
arithmetic). `xhci_enumctl.c` feeds it from the root port inspection
(`hcdU2FlapFeed`), clears it in the init, reset, removal and resume paths
(`HcdEnumUsb2FlapResume`), and adds the ports whose back-off has elapsed to the
powered service walk (`HcdEnumService`), under the existing power, settle and
tolerance checks; an unreadable PORTSC stays owed.

The expiry needs no wake of its own: rdc-usb-windows's controller thread waits
on its work event with a 100 ms timeout (`HCD_POLL_MS`, `hcdThread`) and runs
the work entry, hence `HcdEnumService`, on every wake and every timeout, so the
pass that finds the elapsed back-off (`hcdU2FlapBackoffDue`) runs within 100 ms
of the deadline whatever else happens. The host test steps the powered service
passes with no port event, as that thread does.

## Tests

Host: `tests/xhci98/test_link.c` (the state machine: defaults and clamps,
the sixth connect, held connects, expiry, replug release, a sliding window,
tick wrap, guard off, the 0.3 s loop and a replug after it) and
`test_x98_speedroot` (the root port path: five attempts reach Enable Slot, then
none, one note, hold byte 5; expiry with a connected and with an empty port;
guard off; tolerance on and off; resume). MSVC 6.0 and Open Watcom, every
suite.
