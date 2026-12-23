# Issues

Known issues and field reports, each with what was observed, on what, and its state.

- [rdcuqual-stated-limits.md](rdcuqual-stated-limits.md): RDCUQUAL, the limits its own documents state (what it needs to run, what a run does not prove, what has not been read on hardware, what QEMU cannot reach); known issue, open (design record 0028, section 7; roadmap task 7.4).

- [01-ehci-late-iaa-after-timed-out-unlink.md](01-ehci-late-iaa-after-timed-out-unlink.md): EHCI can credit a timed-out doorbell's late reply to a later asynchronous unlink. Known issue, open (design record 0109).

- [02-fatal-status-reads-in-polls.md](02-fatal-status-reads-in-polls.md): three narrow cases in how the UHCI, OHCI and EHCI polls read and acknowledge a fatal cause the handler may also claim. Known issue, open (design record 0109).

- [03-ohci-isochronous-slot-reuse.md](03-ohci-isochronous-slot-reuse.md): the OHCI core of releases 0.1.1.0 to 0.1.6.0 reuses an isochronous descriptor that can still be on the controller's done queue. Fixed after 0.1.6.0 (design record 0024, section 6).

- [04-isochronous-cancel-can-report-success.md](04-isochronous-cancel-can-report-success.md): an isochronous request marked for a cancel can end with success during the cancel's wait, on the UHCI, OHCI and EHCI cores. Known issue, open.

- [05-ohci-refuses-zero-length-isochronous-packets.md](05-ohci-refuses-zero-length-isochronous-packets.md): the OHCI core refuses an isochronous request with a zero-length packet among those it can still schedule. Known issue, open.

- [06-renesas-upd720201-wifi-and-uas.md](06-renesas-upd720201-wifi-and-uas.md): a High Speed Wi-Fi adapter and a UAS stick fail on a Renesas uPD720201 while they work on an Intel controller with this core and on the Renesas card with Microsoft's stack; the logs show no transfer error. Field report, open (roadmap task 4.18).
