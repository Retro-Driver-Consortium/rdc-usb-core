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

int main(void)
{
    erdp_case(0);
    erdp_case(1);
    erdp_after_stop();
    printf("test_xhci_isoerdp: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
