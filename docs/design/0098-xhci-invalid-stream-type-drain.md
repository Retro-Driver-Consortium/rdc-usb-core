# 0098. Drain the xHCI endpoint on an unattributed Invalid Stream Type

Status: Agreed by the maintainers for finding X24.1.

Invalid Stream Type Error (code 10) reports an invalid Stream Context
Type (xHCI Table 6-90, section 4.12.2.1). If the Transfer Event points
into a stream ring outside every queued TD, the shared completion
decoder currently refuses the code before checking the pointer. With
tolerance enabled, that refusal marks the device for cycling. An
event with pointer zero already schedules an endpoint drain.

Add code 10 to the Invalid Stream ID (code 34) arm of
`XhciXferCodeInfo`: error class, `INTERNAL_HC_ERROR`, byte residual,
and neither controller nor slot fatal. The queue can then identify
the event as unattributed and leave the queued TDs in place.
`XhciTolStreamHaltDrain` already accepts both codes for events with
ED clear, so the existing endpoint drain path schedules recovery.
Pointer-zero and foreign-ring stream halts still take their existing
drain path. Fatal-event consumers still take no fatal action for code
10. The change leaves the ring lookup, cycle policy, drain implementation
and host contract as they stand. A code 10 event outside the stream
drain paths no longer qualifies for cycling solely as an unrecognized
code.

Table 6-90 and section 4.12.2.1 define code 10 as a stream-context
error that halts the endpoint. Sections 4.17.4 and 4.11.3.1 explain why
it has no valid Transfer TRB pointer. The endpoint ring therefore
continues to reject it for TD retirement. An isochronous ring also
rejects it because Streams apply to SuperSpeed bulk endpoints
(section 4.12).

If a controller supplies a pointer that matches a live TD,
`XhciXferEvent` uses the existing matched-error path. It requests
recovery and counts the halt before calling `xhciXferFinishGroup`.
That function completes the TD with `INTERNAL_HC_ERROR` and explicitly
places the dequeue past it. The completion, recovery request and
dequeue match the code 34 control, and `OrphanedGroups` stays unchanged.

xHCI98: same gap - its xhci_xfer.c (D:/OneDrive/git-projects/xhci98/src/xhci_xfer.c:177,
READ-ONLY) lists only INVALID_STREAM_ID; Linux xhci-ring.c treats both
COMP_INVALID_STREAM_TYPE_ERROR and COMP_INVALID_STREAM_ID_ERROR as
transferless events. Linux serves as interface documentation only.
[Linux xhci-ring.c](https://github.com/torvalds/linux/blob/master/drivers/usb/host/xhci-ring.c)

## Host test

In `test_xhci_devev`, enable cycling via tolerance and queue a TD
on the stream. Deliver code 10 at a different TRB on that ring.
Check the completion classification and the queue's unmatched and
bad-code counters. Check that the endpoint schedules a drain, wakes
the worker, keeps the queued TD and leaves the cycle mark clear.
Keep controls for code 34 on the ring and code 10 with pointer zero.
Run the new checks against the base decoder and then the fixed decoder,
and run the host suites. In `test_xfer`, compare all 256 codes across
the two decoders and assert their distinct answers for code 10.
Send each stream error to the tail of a live Normal TD with a second
TD queued behind it. Check the failed completion, the recovery
request and count, the dequeue at the second TD and the unchanged
`OrphanedGroups` counter. Run this case before and after the
matched-error fix. Keep the isochronous code 10 rejection check.
See the [test record](../testing/xhci-invalid-stream-type-drain.md).
