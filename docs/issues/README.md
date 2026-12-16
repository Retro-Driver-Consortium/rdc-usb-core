# Issues

Known issues and field reports, each with what was observed, on what, and its state.

- [rdcuqual-stated-limits.md](rdcuqual-stated-limits.md): RDCUQUAL, the limits its own documents state (what it needs to run, what a run does not prove, what has not been read on hardware, what QEMU cannot reach); known issue, open (design record 0028, section 7; roadmap task 7.4).

- [01-ehci-late-iaa-after-timed-out-unlink.md](01-ehci-late-iaa-after-timed-out-unlink.md): EHCI can credit a timed-out doorbell's late reply to a later asynchronous unlink. Known issue, open (design record 0109).

- [02-fatal-status-reads-in-polls.md](02-fatal-status-reads-in-polls.md): three narrow cases in how the UHCI, OHCI and EHCI polls read and acknowledge a fatal cause the handler may also claim. Known issue, open (design record 0109).
