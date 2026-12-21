/* Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng. */
#undef main
#define main legacy_fencestop_main
#include "test_xhci_fencestop.c"
#undef main
#if defined(RDCU_TEST_WRAPPED)
#define main RdcuTestMain
#endif

static void erdp_case(ULONG loss)
{
    XHCI_TRB tail;

    if (!fresh() || !load_first(&tail)) {
        return;
    }
    CHECK_EQ(Common[Core.Hc.Layout.ErstOffset / 4 + 2], 1024,
             "ERST contains the actual segment size");
    Core.IsoWideRings = 1;
    Core.IsoCapOut = 213;
    Core.IsoWideCapOut = 71;
    Core.IsoCreditsPending = 142;
    Core.IsoWideCreditsPending = 71;
    first_pass();
    CHECK_EQ(Core.IsoCapOut, 213, "bounded drain keeps both reservations");
    CHECK_EQ(CreditsAtErdp, 213, "reserved when the first ERDP is written");
    if (loss) {
        Events[0].Control = XHCI_TRB_TYPE(XHCI_TRB_TYPE_HOST_CONTROLLER);
        Events[0].Status = XHCI_CC_EVENT_RING_FULL << 24;
    }
    (void)XhciEventDpc(&Core.Hc, FALSE);
    CHECK_EQ(CreditsAtErdp, 213, "reserved at the final ERDP write");
    CHECK_EQ(Core.IsoCapOut, loss ? 213 : 71,
             "only a clean fence returns credits");
    CHECK_EQ(Core.IsoWideCapOut, loss ? 71 : 0,
             "wide ledger moves with the actual ledger");
    CHECK_EQ(Core.IsoCreditsPending, loss ? 142 : 0, "returned only once");
}

static void erdp_after_stop(void)
{
    XHCI_TRB tail;

    if (!fresh() || !load_first(&tail)) {
        return;
    }
    Core.IsoWideRings = 1;
    /* The stop cleared the ledger before a published wide pipe was freed. */
    Core.IsoCapOut = Core.IsoWideCapOut = 0;
    Core.IsoCreditsPending = Core.IsoWideCreditsPending = 71;
    first_pass();
    (void)XhciEventDpc(&Core.Hc, FALSE);
    CHECK_EQ(Core.IsoCapOut, 0, "late return cannot underflow total credits");
    CHECK_EQ(Core.IsoWideCapOut, 0, "late return cannot underflow wide credits");
    CHECK_EQ(Core.IsoCreditsPending, 0, "late total return consumed");
    CHECK_EQ(Core.IsoWideCreditsPending, 0, "late wide return consumed");
}

static void erdp_deep_pressure(void)
{
    PHCD_PIPE p;
    ULONG used;
    ULONG i;
    ULONG done;
    ULONG drained;

    p = deep_arm();
    if (p == NULL) {
        return;
    }
    deep_submit(p, 0, DEEP_PACKETS, 0);
    used = XhciRingCapacity(p->Ring) + HCD_ISO_DEEP_XFERS + 1UL;
    CHECK(used + XHCI_ISO_EVENT_RESERVE < Core.Hc.EventRing.Trbs,
          "the charged producer and global reserve fit the event segment");
    for (i = 0; i < used; i++) {
        memset(&Events[i], 0, sizeof(Events[i]));
        if (i < DEEP_PACKETS) {
            Events[i].Param0 = XhciRingTrbPA(p->Ring, i);
            Events[i].Status = XHCI_CC_SUCCESS << 24;
            Events[i].Control = XHCI_TRB_TYPE(XHCI_TRB_TYPE_TRANSFER_EVENT) |
                                (Device.SlotId << 24) | (p->Dci << 16);
        } else {
            Events[i].Control = XHCI_TRB_TYPE(VENDOR_EVENT);
        }
        Events[i].Control |= XHCI_TRB_CYCLE;
    }
    drained = 0;
    while (drained < used) {
        (void)XhciEventDpcDrained(&Core.Hc, FALSE, &done);
        if (done == 0) {
            break;
        }
        drained += done;
    }
    CHECK_EQ(drained, used, "drain the full charge before event-ring overflow");
    CHECK_EQ(Core.Hc.IsoLossLatched, 0, "no loss at full charge");
    CHECK_EQ(p->Queue->Count, 0, "all live packet tails consumed");
    CHECK(Core.IsoFenceEpoch != 0, "the clean ERDP verdict advanced");
    CHECK_EQ(DeepArena.Arena.Free, 0, "event retirement does not release the chain");
    HcdIsoSlotsGiveLocked(&p->Xfers[0]);
    CHECK_EQ(DeepArena.Arena.Free, DEEP_PACKETS, "record release returns its chain");

    /* An event for the retired address arrives after the slot was detached.
     * The ring page and credits remain on the retirement list at ERDP. */
    Core.IsoCapOut = Core.IsoCreditsPending = used;
    Core.IsoDeepRetiring = p;
    Device.Pipes[2] = NULL;
    Events[used].Param0 = XhciRingTrbPA(p->Ring, 0);
    Events[used].Status = XHCI_CC_SUCCESS << 24;
    Events[used].Control = XHCI_TRB_TYPE(XHCI_TRB_TYPE_TRANSFER_EVENT) |
                           (Device.SlotId << 24) | (p->Dci << 16) | XHCI_TRB_CYCLE;
    ProbeCredits = 1;
    (void)XhciEventDpc(&Core.Hc, FALSE);
    CHECK_EQ(CreditsAtErdp, used, "late event consumed before credits returned");
    CHECK_EQ(Core.IsoCapOut, 0, "ERDP returns the deep charge");
    CHECK(Core.IsoDeepRetiring == NULL && Core.IsoDeepReap == p,
          "only the clean fence makes detached backing releasable");
    CHECK_EQ(DeepArena.Arena.Free, DEEP_PACKETS, "late event leaves the free chain intact");
}

/* A producer burst larger than the legacy pass bound must still
 * publish a clean ERDP on one pass on the opt-in segment. */
static void erdp_opt_in_segment(void)
{
    static XHCI_TRB segment[XHCI_EVENT_RING_ISO_TRBS];
    ULONG i;
    ULONG drained;

    if (!fresh()) {
        return;
    }
    Core.IsoQueueMs = 320;
    CHECK_EQ(XhciEventRingInit(&Core.Hc.EventRing, segment, EVENT_PA,
                               XHCI_EVENT_RING_ISO_TRBS),
             XHCI_RING_OK, "initialize the opt-in event segment");
    for (i = 0; i < 2 * 682; i++) {
        segment[i].Control = XHCI_TRB_TYPE(VENDOR_EVENT) | XHCI_TRB_CYCLE;
    }
    (void)XhciEventDpcDrained(&Core.Hc, FALSE, &drained);
    CHECK_EQ(drained, 2 * 682, "one pass drains both deep credit allowances");
    CHECK(Core.IsoFenceEpoch != 0 && !Core.Hc.IsoDrainPending,
          "the full pass publishes clean ERDP");
}

/* The restore's serialized stale walk is independent of the live DPC. */
static void restore_opt_in_segment(void)
{
    static XHCI_TRB segment[XHCI_EVENT_RING_ISO_TRBS];
    ULONG i;
    MPSTATUS status;

    if (!fresh()) {
        return;
    }
    DeepWork = 1;
    if (!deep_restart()) {
        CHECK(0, "start the controller before restore");
        DeepWork = 0;
        return;
    }
    CHECK_EQ(XhciEventRingInit(&Core.Hc.EventRing, segment, EVENT_PA,
                               XHCI_EVENT_RING_ISO_TRBS),
             XHCI_RING_OK, "initialize the saved event segment");
    for (i = 0; i < 1024; i++) {
        segment[i].Control = XHCI_TRB_TYPE(VENDOR_EVENT) | XHCI_TRB_CYCLE;
    }
    segment[i].Control = XHCI_TRB_TYPE(XHCI_TRB_TYPE_HOST_CONTROLLER) |
                         XHCI_TRB_CYCLE;
    segment[i].Status = XHCI_CC_EVENT_RING_FULL << 24;
    Core.Hc.SavedStateValid = 1;
    Core.Hc.Flags |= XHCI_EXT_FLAG_SUSPENDED;
    Core.Hc.Flags &= ~XHCI_EXT_FLAG_RUNNING;
    Regs[(OPS + XHCI_OP_USBCMD) / 4] = 0;
    Regs[(OPS + XHCI_OP_USBSTS) / 4] = XHCI_USBSTS_HCH;
    RestoreModel = 1;
    status = XhciResumeController(&Core.Hc);
    RestoreModel = 0;
    DeepWork = 0;
    CHECK_EQ(status, MP_STATUS_SUCCESS, "controller reinitializes after the fatal event");
    CHECK_EQ(Core.Hc.ResumeReinits, 1, "the stale walk refuses restoration");
    CHECK_EQ(Core.Hc.RestoreFatalKind, XHCI_RESTORE_FATAL_HOST_CONTROLLER,
             "restore consumes the fatal event after 1024 stale events");
    CHECK_EQ(Core.Hc.RestoreFatalCode, XHCI_CC_EVENT_RING_FULL,
             "restore records the late completion code");
    CHECK_EQ(Core.Hc.RestoreEventsDiscarded, 1024, "ordinary restore residue");
    CHECK_EQ(Core.Hc.RestoreEventsFatal, 1, "fatal event counted separately");
}

int main(void)
{
    restore_opt_in_segment();
    erdp_opt_in_segment();
    erdp_deep_pressure();
    erdp_case(0);
    erdp_case(1);
    erdp_after_stop();
    printf("test_xhci_isoerdp: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
