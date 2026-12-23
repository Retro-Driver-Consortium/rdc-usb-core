/*
 * xadapt_rest.c - stubs for the calls of the xHCI core's units that
 * test_xhci_adapt.c links (xhci_xferio.c, xhci_ctl.c, xhci_pipe.c,
 * xhci_xpipe.c, xhci_pages.c, xhci_tol.c, xhci_timers.c) and does not
 * drive: the controller's recovery and containment, the retry's steps,
 * staging, the isochronous engine, the hubs' and the Bulk-Only machine's
 * retirements, configuration space and the host's interim calls
 * that design record 0061 builds at a later step or leaves off; what the
 * lifecycle of its step 3 reaches is xadapt_life.c's fakes. Each
 * of the first kind counts a stray call and answers 0, and the suite
 * checks the count; the second kind (REST_QUIET) are the notes, the trace
 * and the steps a transfer's ordinary path passes through, answering 0
 * uncounted. The fake ring, the doorbell, the controller lock and the
 * configuration's abort are the suite's own. A unit of its own, with no
 * header: each stub is an old-style definition taking whatever it is
 * passed. Made by a script from the link's undefined names.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

unsigned long RestStrayCalls;
const char *RestStrayLast;

#define REST_STUB(n)                                                         \
    unsigned long n()                                                        \
    {                                                                        \
        RestStrayCalls++;                                                    \
        RestStrayLast = #n;                                                  \
        return 0;                                                            \
    }

#define REST_QUIET(n)                                                        \
    unsigned long n()                                                        \
    {                                                                        \
        return 0;                                                            \
    }

REST_STUB(HcdEnumContain)
REST_STUB(HcdHubXferRetired)
REST_STUB(HcdRetryAttemptLocked)
REST_STUB(HcdRetryDefersLocked)
REST_STUB(HcdStageCancelLocked)
REST_STUB(HcdStageComplete)
REST_STUB(HcdStageIsoFill)
REST_STUB(HcdStageMulti)
REST_STUB(HcdStagePublishedLocked)
REST_STUB(HcdStageSubmit)
REST_STUB(XhciFrameIdNow)
REST_STUB(XhciFrameSample)
REST_STUB(XhciMaskInterrupts)
REST_STUB(XhciReadPciConfig)
REST_STUB(XhciRecoverCharge)
REST_STUB(XhciRecoverController)
REST_STUB(XhciSlotInvalidateAll)
REST_STUB(XhciWritePciConfig)
REST_STUB(XhciXferIsoBei)
REST_STUB(XhciXferIsoFinalise)
REST_STUB(XhciXferIsoFlowNext)
REST_STUB(XhciXferIsoFramePolicy)
REST_STUB(XhciXferIsoSiaNote)
REST_STUB(XhciXferIsoStartPlan)
REST_STUB(XhciXferSubmitIso)
REST_STUB(XhciXferSubmitIsoDirect)

REST_QUIET(HcdQuirkLinkNoOp)
REST_QUIET(HcdQuirkLinkPadded)
REST_QUIET(HcdTraceLocked)
/* The adapter's notes kept for its suite: cfg.stranded's count and
   start.common.pa's address (record 0072, section 8), and the refused
   undecoded debt (record 0073, section 4); every other note is quiet. */
unsigned long XaStrandedNotes;
unsigned long XaUndecodedNotes;
unsigned long XaStrandedValue;
unsigned long XaCommonPaNotes;
unsigned long XaCommonPaValue;
const char *XaBmeNote;
unsigned long XaBmeValue;
unsigned long XaBmeNotes;

static int XaSame(const char *a, const char *b)
{
    while (*a != 0 && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

/* Context: work or deferred, no controller lock held. */
unsigned long XhciLogNote(void *ext, const char *label, unsigned long value)
{
    (void)ext;
    if (label != 0 && XaSame(label, "bios.owed.undecoded") && value == 1) {
        XaUndecodedNotes++;
    }
    if (label != 0 && XaSame(label, "cfg.stranded")) {
        XaStrandedNotes++;
        XaStrandedValue = value;
    }
    if (label != 0 && (XaSame(label, "bme.clear.granted") ||
                       XaSame(label, "bme.set.granted") ||
                       XaSame(label, "bme.resume.granted"))) {
        XaBmeNote = label;
        XaBmeValue = value;
        XaBmeNotes++;
    }
    return 0;
}

unsigned long XhciLogNoteAddress(void *ext, const char *label, unsigned long value)
{
    (void)ext;
    if (label != 0 && XaSame(label, "start.common.pa")) {
        XaCommonPaNotes++;
        XaCommonPaValue = value;
    }
    return 0;
}

REST_QUIET(XhciLogNoteLocked)
unsigned long XhciRingCapacity(const void *ring)
{
    (void)ring;
    return 62;
}
REST_QUIET(XhciRingFree)
REST_QUIET(XhciStreamDoorbell)
REST_QUIET(XhciTdSizeFormOf)

/* Work, controller lock held; not driven by this suite. */
REST_STUB(hcdRetryRevalLocked)

/* Work, lifecycle exclusion held; no sweep is driven in this suite. */
REST_STUB(HcdTolLocObserve)

/* The lifecycle model never powers or configures a suspend client. */
REST_STUB(HcdCfgFaultMarked)
REST_STUB(RdcuXhciCfgLinkReadyLocked)
REST_STUB(HcdThreadCommand)
REST_STUB(HcdCfgRewind)
REST_STUB(XhciWritePortsc)
REST_STUB(HcdHubPortFeature)
REST_STUB(HcdHubPortStatus)
REST_STUB(XhciEndpointContextOffset)
REST_STUB(XhciTrbStopEndpoint)
REST_STUB(XhciRingDequeuePA)
REST_STUB(XhciPortIsUsb3)
REST_STUB(XhciSsHubLinkState)

REST_STUB(HcdEnumBotCaptureEligible)
REST_STUB(HcdBotProbeCommand)
REST_STUB(HcdBotProbeControl)
REST_STUB(XhciRingDequeueCycle)
REST_STUB(XhciTrbResetEndpoint)
REST_STUB(XhciTrbSetTrDequeue)
