/*
 * xhci_cntrace.c - the trace of a counter block (xhci_counters.h), one
 * site per field, in the test build's live trace channel only
 * (XHCI_DBG_TRACE). It moved here from the bus driver's own files,
 * rdc-usb-windows's src/wdm (rdcu_hcd_log.c, where it was static), by
 * scripts/arrival/hcd-ranges.json; its code is unchanged.
 *
 * The block is handed in, already filled: the host's poll copies the
 * extension's words into it under the controller lock and calls this
 * after letting the lock go. The log ring's flush, which emits through the
 * host, and the counters' start-up, which numbers starts across
 * controllers, stay with the host.
 */

#include "xhci_cntrace.h"

#ifdef XHCI_DBG_TRACE
/*
 * One site per field, its label a single literal, the name the device
 * matrix knows the field by: the matrix reads the block itself, by fixed
 * offsets, and its table of offsets is derived from these sites, so each
 * field has exactly one. Change-gated, so an idle poll prints nothing; a
 * site's memory of its last value is per image, not per controller
 * (xhci_dbg.h). Context: work (the controller's thread, or the stop after
 * it has gone); lock not held.
 */
VOID hcdCountersTrace(const XHCIHC_COUNTERS *cnt)
{
    XHCI_DBG_VALUE_CHANGED("devices addressed", cnt->DevicesAddressed);
    XHCI_DBG_VALUE_CHANGED("slots enabled", cnt->SlotsEnabled);
    XHCI_DBG_VALUE_CHANGED("port speed decoded - high speed",
                           cnt->PortSpeedHigh);
    XHCI_DBG_VALUE_CHANGED("port speed decoded - full speed",
                           cnt->PortSpeedFull);
    XHCI_DBG_VALUE_CHANGED("port speed decoded - low speed",
                           cnt->PortSpeedLow);
    XHCI_DBG_VALUE_CHANGED("slot context speed - high speed",
                           cnt->SlotSpeedHigh);
    XHCI_DBG_VALUE_CHANGED("slot context speed - full speed",
                           cnt->SlotSpeedFull);
    XHCI_DBG_VALUE_CHANGED("slot context speed - low speed",
                           cnt->SlotSpeedLow);
    XHCI_DBG_VALUE_CHANGED("slot speed disagreeing with port speed",
                           cnt->SpeedDisagreements);

    XHCI_DBG_VALUE_CHANGED("endpoints opened", cnt->EndpointsOpened);
    XHCI_DBG_VALUE_CHANGED("select endpoints requested",
                           cnt->SelectEndpointsRequested);
    XHCI_DBG_VALUE_CHANGED("select endpoints refused",
                           cnt->SelectEndpointsRefused);
    XHCI_DBG_VALUE_CHANGED("endpoint refusals - type",
                           cnt->EndpointRefusalsType);
    XHCI_DBG_VALUE_CHANGED("endpoint refusals - params",
                           cnt->EndpointRefusalsParams);
    XHCI_DBG_VALUE_CHANGED("endpoint refusals - ring pool",
                           cnt->EndpointRefusalsPool);
    XHCI_DBG_VALUE_CHANGED("endpoint configure failures",
                           cnt->EndpointConfigureFailures);
    XHCI_DBG_VALUE_CHANGED("endpoints refused - no bandwidth",
                           cnt->EndpointsNoBandwidth);
    XHCI_DBG_VALUE_CHANGED("endpoints refused - no resources",
                           cnt->EndpointsNoResources);
    XHCI_DBG_VALUE_CHANGED("URBs refused - malformed", cnt->UrbsMalformed);
    XHCI_DBG_VALUE_CHANGED("selects failed", cnt->SelectsFailed);

    XHCI_DBG_VALUE_CHANGED("fatal controller status", cnt->FatalStatus);
    XHCI_DBG_VALUE_CHANGED("transfer events for no open endpoint",
                           cnt->TransferEventsUnclaimed);
    XHCI_DBG_VALUE_CHANGED("interrupt mask failures",
                           cnt->InterruptMaskFailures);
    XHCI_DBG_VALUE_CHANGED("commands the engine gave up on",
                           cnt->CommandsGivenUp);

    XHCI_DBG_VALUE_CHANGED("transfers submitted", cnt->TransfersSubmitted);
    XHCI_DBG_VALUE_CHANGED("transfers completed", cnt->TransfersCompleted);
    XHCI_DBG_VALUE_CHANGED("transfers cancelled", cnt->TransfersCancelled);
    XHCI_DBG_VALUE_CHANGED("iso packets answered", cnt->IsoPacketsAnswered);
    XHCI_DBG_VALUE_CHANGED("iso missed service errors",
                           cnt->IsoMissedService);
    XHCI_DBG_VALUE_CHANGED("iso packet errors", cnt->IsoPacketErrors);

    XHCI_DBG_VALUE_CHANGED("hubs started by the bus", cnt->HubsStarted);
    XHCI_DBG_VALUE_CHANGED("topology: hub descriptors folded",
                           cnt->TopoDescriptors);
    XHCI_DBG_VALUE_CHANGED("topology: hub descriptors malformed",
                           cnt->TopoDescriptorsBad);
    XHCI_DBG_VALUE_CHANGED("topology: hub slots marked",
                           cnt->TopoHubSlotsMarked);
    XHCI_DBG_VALUE_CHANGED("topology: nodes dropped", cnt->TopoNodesDropped);
    XHCI_DBG_VALUE_CHANGED("topology: behind-hub devices addressed",
                           cnt->TopoBehindHubAddressed);
    XHCI_DBG_VALUE_CHANGED("topology: behind-hub opens",
                           cnt->TopoBehindHubOpens);
    XHCI_DBG_VALUE_CHANGED("topology: behind-hub refused - too deep",
                           cnt->TopoBehindHubTooDeep);
    XHCI_DBG_VALUE_CHANGED("topology: TT pairs programmed",
                           cnt->TopoTtProgrammed);

    XHCI_DBG_VALUE_CHANGED("port speed decoded - superspeed",
                           cnt->PortSpeedSuper);
    XHCI_DBG_VALUE_CHANGED("slot context speed - superspeed",
                           cnt->SlotSpeedSuper);
    XHCI_DBG_VALUE_CHANGED("port rate above gen 1 - superspeedplus",
                           cnt->PortSpeedSuperPlus);
    XHCI_DBG_VALUE_CHANGED("superspeed: warm resets", cnt->SsWarmResets);
    XHCI_DBG_VALUE_CHANGED("superspeed: hot resets converted to warm",
                           cnt->SsResetsConverted);
    XHCI_DBG_VALUE_CHANGED("superspeed: links given up",
                           cnt->SsLinksGivenUp);
    XHCI_DBG_VALUE_CHANGED("superspeed: usb 3 devices on usb 2.0",
                           cnt->SsDevicesOnUsb2);
    XHCI_DBG_VALUE_CHANGED("superspeed: BOS reads failed", cnt->SsBosMissing);
    XHCI_DBG_VALUE_CHANGED("superspeed: endpoints refused - ESIT",
                           cnt->SsEndpointsEsitRefused);
    XHCI_DBG_VALUE_CHANGED("hold: paired", cnt->HoldsPaired);
    XHCI_DBG_VALUE_CHANGED("hold: unidentified", cnt->HoldsUnidentified);
    XHCI_DBG_VALUE_CHANGED("hold: orphan", cnt->HoldsOrphan);
    XHCI_DBG_VALUE_CHANGED("hold: released", cnt->HoldsReleased);
    XHCI_DBG_VALUE_CHANGED("hold: companion visits by another device",
                           cnt->HoldCompanionOthers);
    XHCI_DBG_VALUE_CHANGED("hold: requests refused",
                           cnt->HoldRequestsRefused);
    XHCI_DBG_VALUE_CHANGED("hold: dropped by a controller reset",
                           cnt->HoldsDropped);

    XHCI_DBG_VALUE_CHANGED("superspeed hubs: started", cnt->SsHubsStarted);
    XHCI_DBG_VALUE_CHANGED("superspeed hubs: halves paired",
                           cnt->SsHubPairs);
    XHCI_DBG_VALUE_CHANGED("superspeed hubs: refused - hub depth",
                           cnt->SsHubDepthRefused);
    XHCI_DBG_VALUE_CHANGED("superspeed hubs: port warm resets",
                           cnt->SsHubWarmResets);
    XHCI_DBG_VALUE_CHANGED("superspeed hubs: port links given up",
                           cnt->SsHubLinksGivenUp);
    XHCI_DBG_VALUE_CHANGED("superspeed hubs: port config errors",
                           cnt->SsHubConfigErrors);
    XHCI_DBG_VALUE_CHANGED("superspeed hubs: superspeedplus devices",
                           cnt->SsHubDevicesPlus);
    XHCI_DBG_VALUE_CHANGED("superspeed hubs: rates without an ID",
                           cnt->SsHubRateUnmatched);
}
#endif
