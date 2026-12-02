# xHCI enumeration detach wait

The MSVC 6.0 x86 `test_xhci_enumctl` fixture scripts three cancelled
waits before the detach notification is signalled. With the source
at `3f392a95`, the detach returned after the first wait, clearing its
leave bit without a signal and calling no delay (250 checks, three
failures). With question 1014's correction, it waited for the signal
and made three unlocked 1 ms delays (256 checks, no failures).

The other MSVC 6.0 x86 fixtures that compile `xhci_enumctl.c` passed:
`test_xhci_ep0ctl`, 1747 checks; `test_x98_enumport`, 48 checks;
`test_x98_speedroot`, 12 checks. All builds had zero warnings.

A single MSVC 6.0 x86 reading also exercised a host that returns
cancellation after the detach notification is set. The worker can
acknowledge detach or be joined while cancellation remains set. Two
unfinished answers each yielded 1 ms. The answer after completion
released the leave bit without another delay. A separate timeout
case exercised a join after the exit signal had been reset.
The prior body failed five checks in 283, including both completion
markers and the reset case. The updated body passed 271 checks.
Both readings built without warnings.
