/*
 * xhci_devcall.c - the device layer's call-outs that the core answers
 * itself, and one sum the transfer events make. The core calls the
 * XhciSlot* and XhciRootHub* functions of xhci_hw.h into the layer above
 * it; five of them the bus driver answered with nothing, since its own
 * work entry does what they stood for (the deferred work of the slots and
 * the root hub, the resume's sweep, the retirement of the root hub's
 * operations), and the root hub's report through the deferred run is never
 * taken. They moved here from the bus driver's own files, rdc-usb-windows's
 * src/wdm (rdcu_hcd_dev.c), with the sum of a queue's counts, by
 * scripts/arrival/hcd-ranges.json; their code is unchanged.
 *
 * What stays with the host: every call-out that reaches the host's device
 * and pipe records (HCD_USB_DEVICE, HCD_PIPE, which hold its request
 * queues) or its controller structure, through HcdControllerFromExt, which
 * record 0006 would replace by the core keeping its host handle (G19,
 * proposed); the hand-off of retired transfers to the host's transfer path;
 * the wake of the host's thread and the events it waits on; and every use
 * of the system time (the 'at' notes and the stream trace), which no
 * service of the contract gives.
 */

#include "xhci_hw.h"
#include "xhci_devcall.h"

/* The kit's macro, for the build host, whose suites have no DDK. */
#ifndef UNREFERENCED_PARAMETER
#define UNREFERENCED_PARAMETER(p) ((VOID)(p))
#endif

/* The queue's counts moved by one event, added to the controller-wide sums
 * the snapshot carries; the queue's own stay where they were. Context:
 * deferred; lock held. */
VOID hcdTolSumQueue(PXHCI_EXTENSION ext,
                    const XHCI_TRANSFER_QUEUE *queue, ULONG errors,
                    ULONG badCodes, ULONG unmatched, ULONG foreign)
{
    ext->Tol.Stats.QueueErrors += queue->Errors - errors;
    ext->Tol.Stats.QueueBadCodes += queue->BadCodes - badCodes;
    ext->Tol.Stats.QueueUnmatched += queue->UnmatchedEvents - unmatched;
    ext->Tol.Stats.QueueForeign += queue->ForeignEvents - foreign;
}

/* Nothing: the host's deferred work serves the slots. Context: deferred or
 * work; lock not held. */
VOID XhciSlotDeferredWorkForced(PXHCI_EXTENSION ext, ULONG armMode)
{
    UNREFERENCED_PARAMETER(ext);
    UNREFERENCED_PARAMETER(armMode);
}

/* Nothing: the work entry settles the ports after a resume. Context:
 * deferred or work; lock not held. */
VOID XhciSlotResumeSweep(PXHCI_EXTENSION ext)
{
    UNREFERENCED_PARAMETER(ext);
}

/* Nothing: the work entry reads the root ports itself. Context: deferred
 * or work; lock not held. */
VOID XhciRootHubDeferredWork(PXHCI_EXTENSION ext, ULONG armMode)
{
    UNREFERENCED_PARAMETER(ext);
    UNREFERENCED_PARAMETER(armMode);
}

/* The root hub's report through the deferred run, which is never taken
 * (its switch is 0): nothing reported. Context: deferred; lock held or
 * not. */
ULONG XhciRootHubDeferredReport(PXHCI_EXTENSION ext)
{
    UNREFERENCED_PARAMETER(ext);
    return 0;
}

/* Nothing: no root hub operation is outstanding in the core. Context:
 * deferred or work; lock held. */
VOID XhciRootHubRetireOperations(PXHCI_EXTENSION ext)
{
    UNREFERENCED_PARAMETER(ext);
}
