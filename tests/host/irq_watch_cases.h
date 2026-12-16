/* Shared scenarios for the three contract register models.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

struct _HUB *FhSpentHub(USB_HC *Hc);
void FhFreeSpentHub(struct _HUB *Hub);

/* Work context, no lock held. Drive work at a chosen virtual time. */
static void WatchLook(RDCU_U32 Ms)
{
    RDCU_U32 unused = 0;

    FhSetClock(Ms);
    (void)RdcuCtlWork(Ctl, &unused);
}

/* Work context, no lock held, except inside the simulated ISR. */
static void WatchClaim(void)
{
    int saved = FhContext();
    RDCU_BOOL claimed;

    WatchCause();
    FhSetContext(FH_CTX_INTERRUPT);
    claimed = RdcuCtlInterrupt(Ctl);
    FhSetContext(saved);
    CHECK(claimed == RDCU_TRUE, "the interrupt entry claimed the enabled cause");
}

static unsigned WatchOffCall;

/* Simulated asynchronous cancellation after a synchronized hardware step. */
static void WatchCancelAfterSync(RDCU_HOST *HostArg)
{
    FhAfterIrqSync = NULL;
    HostArg->Cancel = RDCU_CANCEL_STOPPING;
}

/* Simulated interrupt context immediately before exclusion takes effect. */
static void WatchRace(RDCU_HOST *HostArg)
{
    (void)HostArg;
    if (Host.IrqSyncCalls == WatchOffCall) {
        FhBeforeIrqSync = NULL;
        WatchClaim();
    }
}

/* Work context except for the model's simulated ISR and deferred entry. */
static void TestContractWatch(void)
{
    unsigned i;
    unsigned pci;
    unsigned off;
    RDCU_U32 claims;

    WatchStart("0109 watchdog storm across count and clock wrap");
    Hc->IrqClaims = 0xFFFFFFF0UL;
    WatchLook(0xFFFFFFCEUL);
    for (i = 0; i < 20001; i++) {
        WatchClaim();
    }
    CHECK(Hc->IrqClaims == 19985UL, "each true claim counted across wrap");
    WatchLook(49);
    CHECK(Hc->Irq.Live && Host.DeliveryPolled == 0, "99 ms wake leaves the line live");
    WatchOffCall = Host.IrqSyncCalls + 1;
    FhBeforeIrqSync = WatchRace;
    WatchLook(50);
    CHECK(FhBeforeIrqSync == NULL && Hc->IrqClaims == 19986UL &&
          !Hc->Irq.Live && !Hc->Irq.Armed && Hc->Irq.Fallback == USB_IRQ_STORM &&
          WatchMasked() && Host.DeliveryPolled == 1, "storm masks delivery despite the intervening claim and tells the host once");
    WatchLook(150);
    CHECK(Host.DeliveryPolled == 1, "later work does not tell the host again");
    WatchFinish();

    WatchStart("0109 watchdog exact storm threshold");
    WatchLook(0);
    for (i = 0; i < 20000; i++) {
        WatchClaim();
    }
    off = WatchMaskWrites();
    pci = Host.PciWrites;
    WatchLook(100);
    CHECK(Hc->IrqClaims == 20000UL && Hc->Irq.Live && Host.DeliveryPolled == 0 &&
          WatchMaskWrites() == off && Host.PciWrites == pci,
          "exactly 20000 claims in 100 ms leave the line live");
    WatchFinish();

    WatchStart("0109 watchdog stale pending and early wake");
    WatchLook(0);
    WatchPending();
    FhSetContext(FH_CTX_DEFERRED);
    RdcuCtlDeferred(Ctl);
    FhSetContext(FH_CTX_WORK);
    CHECK(WatchPendingSet(), "the live poll leaves a fresh enabled cause for the handler");
    WatchLook(100);
    WatchLook(200);
    CHECK(Hc->Irq.Live && Hc->Irq.Stale == 2 && Host.DeliveryPolled == 0,
          "two stale looks are insufficient");
    WatchLook(299);
    CHECK(Hc->Irq.Live && Hc->Irq.Stale == 2 && Host.DeliveryPolled == 0,
          "a third pass spanning 199 ms is too early for a third look");
    WatchLook(300);
    CHECK(!Hc->Irq.Live && Hc->Irq.Fallback == USB_IRQ_UNROUTED && WatchMasked() &&
          Host.DeliveryPolled == 1, "three stale looks over 200 ms mask delivery and tell the host");
    CHECK(WatchPendingSet(), "the mask preserves the cause for deferred polling");
    claims = Hc->IrqClaims;
    FhSetContext(FH_CTX_INTERRUPT);
    CHECK(RdcuCtlInterrupt(Ctl) == RDCU_FALSE && Hc->IrqClaims == claims,
          "declined interrupt adds no claim");
    FhSetContext(FH_CTX_DEFERRED);
    RdcuCtlDeferred(Ctl);
    FhSetContext(FH_CTX_WORK);
    CHECK(!WatchPendingSet(), "the poll acknowledged the formerly enabled cause");
    WatchFinish();

    WatchStart("0109 watchdog healthy claims with pending status");
    WatchLook(0);
    for (i = 1; i <= 4; i++) {
        WatchClaim();
        WatchPending();
        WatchLook(i * 100);
        CHECK(Hc->IrqClaims == i && Hc->Irq.Claims == i,
              "the work look sampled the rising claim count");
    }
    CHECK(Hc->Irq.Live && Hc->Irq.Stale == 0 && Host.DeliveryPolled == 0,
          "a rising claim count keeps delivery live");
    WatchFinish();

    WatchStart("0109 watchdog cancelled and explicit NONE");
    Host.Cancel = RDCU_CANCEL_STOPPING;
    WatchPending();
    off = Host.IrqSyncCalls;
    for (i = 0; i <= 4; i++) {
        WatchLook(i * 100);
    }
    CHECK(Hc->Irq.Live && !Hc->Irq.Looked && Host.IrqSyncCalls == off &&
          Host.DeliveryPolled == 0, "cancel prevents even a pending look");
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK && WatchMasked() &&
          Host.DeliveryPolled == 0, "explicit NONE does not tell the host");
    WatchFinish();

    WatchStart("0109 watchdog skips a closed controller");
    WatchPending();
    off = Host.IrqSyncCalls;
    Hc->Closed = 1;
    for (i = 0; i <= 4; i++) {
        WatchLook(i * 100);
    }
    CHECK(Hc->Irq.Live && !Hc->Irq.Looked && Host.IrqSyncCalls == off &&
          Host.DeliveryPolled == 0, "close prevents a watchdog pending look");
    Hc->Closed = 0;
    WatchFinish();

    WatchStart("0109 watchdog cancellation before pending");
    WatchLook(0);
    WatchPending();
    off = Host.IrqSyncCalls;
    Host.CancelAtRead = 2;
    WatchLook(100);
    CHECK(Host.Cancel == RDCU_CANCEL_STOPPING && Host.IrqSyncCalls == off &&
          Hc->Irq.Live && Host.DeliveryPolled == 0,
          "cancel after work entry prevents the pending look");
    WatchFinish();

    WatchStart("0109 watchdog cancellation before OFF");
    WatchLook(0);
    WatchPending();
    WatchLook(100);
    WatchLook(200);
    off = WatchMaskWrites();
    pci = Host.PciWrites;
    claims = Host.IrqSyncCalls;
    FhAfterIrqSync = WatchCancelAfterSync;
    WatchLook(300);
    CHECK(Host.Cancel == RDCU_CANCEL_STOPPING && Host.IrqSyncCalls == claims + 1 &&
          Hc->Irq.Live && Hc->Irq.Armed && Host.DeliveryPolled == 0 &&
          WatchMaskWrites() == off && Host.PciWrites == pci,
          "cancel after the pending look prevents excluded OFF");
    WatchFinish();

    WatchStart("0109 watchdog fresh claim vetoes OFF");
    WatchLook(0);
    WatchPending();
    WatchLook(100);
    WatchLook(200);
    pci = Host.PciWrites;
    off = WatchMaskWrites();
    WatchOffCall = Host.IrqSyncCalls + 2;
    FhBeforeIrqSync = WatchRace;
    WatchLook(300);
    CHECK(FhBeforeIrqSync == NULL && Hc->IrqClaims == 1 && Hc->Irq.Live &&
          !Hc->Irq.Looked && Host.DeliveryPolled == 0 &&
          Host.PciWrites == pci && WatchMaskWrites() == off && !WatchMasked(),
          "claim before excluded OFF vetoes every mask write and resets the looks");
    WatchFinish();
}
