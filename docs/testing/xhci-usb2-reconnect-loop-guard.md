# xHCI USB 2 root-port reconnect-loop guard

Design record [0102](../design/0102-xhci-usb2-reconnect-loop-guard.md).

The Windows build host ran the `test_x98_speedroot` fake root controller
with MSVC 6.0 and Open Watcom. Both runs reported 150 checks, zero
failures and zero build warnings.

- A held port kept CCS set after its last CSC was acknowledged. Four
  powered service passes before the deadline did not read the port. At
  the deadline the port reached Enable Slot once, its hold byte returned
  to zero, the reconnect count restarted at one, and one
  `usb2.flap.release` note carried reason 4. The fixture stops the
  enumeration at Enable Slot. A subsequent pass made no second attempt
  and appended no second release note.
- An empty held port cleared its hold and reconnect history at the
  deadline without an enumeration attempt, look note or release note.
- With the guard disabled, the reconnect events reached Enable Slot
  normally and the service passes did not inspect the port at expiry.

The same fixture built against the preceding enumeration code with
MSVC 6.0 reproduced both expiry failures. The connected and empty ports
stayed held and the connected device made no Enable Slot attempt.

## Tolerance charges and unreadable expiry

The expanded root-port fixture spends one re-enumeration and one repower
charge before the guard engages. A replug, resume, and back-off expiry
with either connection state each cleared the charges. Resume preserved
an over-current hold that had superseded the guard and kept its charges.

With all-ones PORTSC at the deadline, the hold stayed in place and the
port was queued for another inspection. The enumeration generation
stayed pending until the next readable pass released the empty port.

The expanded fixture ran 199 checks under MSVC 6.0 and Open Watcom.
Both reported zero failures and zero build warnings. With the preceding
enumeration code, the MSVC 6.0 build reported nine failures, including
retained tolerance charges and premature settle.
