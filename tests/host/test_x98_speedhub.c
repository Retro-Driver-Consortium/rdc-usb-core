/* Issue 13, VL805's integrated HS hub, through HcdHubPlace.
 * Traced capabilities from test_replay_vl805; the root table has no FS/LS.
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */
#undef main
#define main x98_unused_hub_main
#include "test_xhci_hubctl.c"
#undef main
#ifdef RDCU_TEST_WRAPPED
#define main RdcuTestMain
#endif
#undef CHECK
static int Checks;
#define CHECK(c, w) do { Checks++; if (!(c)) { printf("FAIL %s: %s (line %d)\n", Case, w, __LINE__); Fails++; } } while (0)
#include "x98_speedmap.h"
static const char *Label[4];
static ULONG Value[4], Notes;
static void Observe(const char *label, ULONG value)
{ if (Notes < 4) { Label[Notes] = label; Value[Notes++] = value; } }

/* Issue 13: docs/issues/13-via-vl805-usb2-integrated-hub-speed-ids.md, DW2
 * 10060101, PSI 01E00023. Child port 1 reports FS or LS; fallback enabled
 * gives it an ID and provenance. Disabled, placement fails with notes.
 */
static void Child(ULONG cls, int fallback)
{
    PHCD_HUB h;
    PHCD_PORT p;
    HCD_USB_DEVICE dev;
    ULONG ok;
    ULONG id = cls == XHCI_SPEED_LOW ? 2UL : 1UL;
    resetAll(fallback ? "issue13 fallback" : "issue13 no mapping");
    CHECK(SpeedMap(&Core.Hc.PortMap, 1) == XHCI_CAPS_OK, "VL805 table parsed");
    h = setHub(0, 4);
    CHECK(XhciTopoAttachRoot(&Core.Hc.Topology, h->SlotId, 1, 1, XHCI_SPEED_HIGH), "integrated hub in graph");
    p = HcdHubPort(&Core, h, 1);
    memset(&dev, 0, sizeof(dev));
    Core.HubSpeedFallback = fallback;
    Notes = 0;
    NoteObserver = Observe;
    ok = HcdHubPlace(&Core, p, cls, &dev);
    CHECK(ok == (ULONG)fallback, "placement result");
    CHECK(Notes == 2 && strcmp(Label[0], "hub.speed.place") == 0 &&
          strcmp(Label[1], "hub.speed.route") == 0, "placement and route notes");
    CHECK(Value[0] == XhciHubSpeedNotePlace(1, h->SlotId, 1, cls,
          fallback ? XHCI_HUB_SPEED_FALLBACK : XHCI_HUB_SPEED_DISABLED), "fallback or failure cause noted");
    CHECK(Value[1] == XhciHubSpeedNoteRoute(fallback ? id : 0, 1), "speed ID and child route noted");
    if (fallback) {
        CHECK(dev.SpeedFallback == 1 && dev.Speed == id && dev.Port == 1 && dev.Route == 1,
              "child carries raw ID and fallback provenance");
        CHECK(Core.Counters.Usb2HubSpeedFallbacks == 1 && Core.Counters.TopoBehindHubOpens == 1,
              "fallback and placement counted");
    } else {
        CHECK(Core.Counters.TopoBehindHubNoSpeed == 1 && !Core.Counters.TopoBehindHubOpens,
              "failure counted, no placement");
    }
    CHECK(!WrongHost && !LockFaults && !LockHeld, "host and locks valid");
    NoteObserver = NULL;
}
int main(void)
{
    Child(XHCI_SPEED_FULL, 1);
    Child(XHCI_SPEED_LOW, 1);
    Child(XHCI_SPEED_FULL, 0);
    Child(XHCI_SPEED_LOW, 0);
    printf("test_x98_speedhub: %d checks, %d failures\n", Checks, Fails);
    return Fails != 0;
}
