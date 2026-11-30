/*
 * test_xhci_cntrace.c - host test of the trace of a counter block
 * (src/xhci/xhci_cntrace.c): one site per field, in the test build's live
 * trace channel only (XHCI_DBG_TRACE, compiled in here with DBG and
 * XHCI_DBG_LIVE), over a fake channel that records each line's label and
 * value. The file is included:
 *
 * - the first call prints every site, a zero field's first sample too, each
 *   under its own label with its field's value, in the order of the table
 *   the test holds (the labels the device matrix knows the fields by), and
 *   each field once: as many sites as the table has fields, no label
 *   twice, no field twice;
 * - the same block again prints nothing (change-gated), and the block is
 *   not written;
 * - a block of distinct values prints each site once with the new value;
 * - one field changed prints that site alone, with the new value; a field
 *   that changes and returns is printed each time;
 * - each site's budget: no more than XHCI_DBG_VALUE_LIMIT lines per site
 *   over the image's life, the other sites' not spent by it.
 *
 * The file under test is included by XHCI_CNTRACE_C_PATH when it is defined,
 * so that an altered copy can be built against the same cases. The table
 * was written from the sites of the file as it arrived (comparison by
 * scripts/arrival/hcd-ranges.json).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <stddef.h>
#include <string.h>

#if defined(__WATCOMC__)
#pragma disable_message(201, 202, 300)
#endif

#ifndef DBG
#define DBG 1
#endif
#ifndef XHCI_DBG_LIVE
#define XHCI_DBG_LIVE 1
#endif

#ifndef XHCI_CNTRACE_C_PATH
#define XHCI_CNTRACE_C_PATH "../../src/xhci/xhci_cntrace.c"
#endif
#include XHCI_CNTRACE_C_PATH

static int Fails;
static int Checks;
static const char *Case = "";

#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

/* The sites: the label and the field, in the order of the file. */
#define SITES(X) \
    X("devices addressed", DevicesAddressed) \
    X("slots enabled", SlotsEnabled) \
    X("port speed decoded - high speed", PortSpeedHigh) \
    X("port speed decoded - full speed", PortSpeedFull) \
    X("port speed decoded - low speed", PortSpeedLow) \
    X("slot context speed - high speed", SlotSpeedHigh) \
    X("slot context speed - full speed", SlotSpeedFull) \
    X("slot context speed - low speed", SlotSpeedLow) \
    X("slot speed disagreeing with port speed", SpeedDisagreements) \
    X("endpoints opened", EndpointsOpened) \
    X("select endpoints requested", SelectEndpointsRequested) \
    X("select endpoints refused", SelectEndpointsRefused) \
    X("endpoint refusals - type", EndpointRefusalsType) \
    X("endpoint refusals - params", EndpointRefusalsParams) \
    X("endpoint refusals - ring pool", EndpointRefusalsPool) \
    X("endpoint configure failures", EndpointConfigureFailures) \
    X("endpoints refused - no bandwidth", EndpointsNoBandwidth) \
    X("endpoints refused - no resources", EndpointsNoResources) \
    X("URBs refused - malformed", UrbsMalformed) \
    X("selects failed", SelectsFailed) \
    X("fatal controller status", FatalStatus) \
    X("transfer events for no open endpoint", TransferEventsUnclaimed) \
    X("interrupt mask failures", InterruptMaskFailures) \
    X("commands the engine gave up on", CommandsGivenUp) \
    X("transfers submitted", TransfersSubmitted) \
    X("transfers completed", TransfersCompleted) \
    X("transfers cancelled", TransfersCancelled) \
    X("iso packets answered", IsoPacketsAnswered) \
    X("iso missed service errors", IsoMissedService) \
    X("iso packet errors", IsoPacketErrors) \
    X("hubs started by the bus", HubsStarted) \
    X("topology: hub descriptors folded", TopoDescriptors) \
    X("topology: hub descriptors malformed", TopoDescriptorsBad) \
    X("topology: hub slots marked", TopoHubSlotsMarked) \
    X("topology: nodes dropped", TopoNodesDropped) \
    X("topology: behind-hub devices addressed", TopoBehindHubAddressed) \
    X("topology: behind-hub opens", TopoBehindHubOpens) \
    X("topology: behind-hub refused - too deep", TopoBehindHubTooDeep) \
    X("topology: TT pairs programmed", TopoTtProgrammed) \
    X("port speed decoded - superspeed", PortSpeedSuper) \
    X("slot context speed - superspeed", SlotSpeedSuper) \
    X("port rate above gen 1 - superspeedplus", PortSpeedSuperPlus) \
    X("superspeed: warm resets", SsWarmResets) \
    X("superspeed: hot resets converted to warm", SsResetsConverted) \
    X("superspeed: links given up", SsLinksGivenUp) \
    X("superspeed: usb 3 devices on usb 2.0", SsDevicesOnUsb2) \
    X("superspeed: BOS reads failed", SsBosMissing) \
    X("superspeed: endpoints refused - ESIT", SsEndpointsEsitRefused) \
    X("hold: paired", HoldsPaired) \
    X("hold: unidentified", HoldsUnidentified) \
    X("hold: orphan", HoldsOrphan) \
    X("hold: released", HoldsReleased) \
    X("hold: companion visits by another device", HoldCompanionOthers) \
    X("hold: requests refused", HoldRequestsRefused) \
    X("hold: dropped by a controller reset", HoldsDropped) \
    X("superspeed hubs: started", SsHubsStarted) \
    X("superspeed hubs: halves paired", SsHubPairs) \
    X("superspeed hubs: refused - hub depth", SsHubDepthRefused) \
    X("superspeed hubs: port warm resets", SsHubWarmResets) \
    X("superspeed hubs: port links given up", SsHubLinksGivenUp) \
    X("superspeed hubs: port config errors", SsHubConfigErrors) \
    X("superspeed hubs: superspeedplus devices", SsHubDevicesPlus) \
    X("superspeed hubs: rates without an ID", SsHubRateUnmatched) \
    /* end of the table */

typedef struct {
    const char *Label;
    size_t Offset;
} SITE;

#define SITE_ROW(label, field) { label, offsetof(XHCIHC_COUNTERS, field) },
static const SITE Sites[] = {
    SITES(SITE_ROW)
    { NULL, 0 }
};
#define SITE_COUNT ((ULONG)(sizeof(Sites) / sizeof(Sites[0]) - 1))

/* ---- The fake channel ----------------------------------------------- */

#define LINES_MAX 4096
#define SITE_COUNT_MAX 128
static const char *LineMsg[LINES_MAX];
static ULONG LineVal[LINES_MAX];
static ULONG Lines;

static ULONG Total[SITE_COUNT_MAX];

VOID XhciDbgValue(const char *msg, ULONG value)
{
    ULONG i;

    for (i = 0; Sites[i].Label != NULL; i++) {
        if (strcmp(Sites[i].Label, msg) == 0) {
            Total[i]++;
        }
    }
    if (Lines < LINES_MAX) {
        LineMsg[Lines] = msg;
        LineVal[Lines] = value;
    }
    Lines++;
}

VOID XhciDbgText(const char *msg)
{
    (void)msg;
}

VOID XhciDbgCallback(const char *name, ULONG a, ULONG b, ULONG c)
{
    (void)name;
    (void)a;
    (void)b;
    (void)c;
}

VOID XhciDbgWords(const char *msg, const ULONG *words, ULONG count)
{
    (void)msg;
    (void)words;
    (void)count;
}

/* ---- Helpers --------------------------------------------------------- */

static XHCIHC_COUNTERS Block;

static ULONG *fieldOf(ULONG i)
{
    return (ULONG *)((PUCHAR)&Block + Sites[i].Offset);
}

static void fill(ULONG base)
{
    ULONG i;

    memset(&Block, 0, sizeof(Block));
    for (i = 0; i < SITE_COUNT; i++) {
        *fieldOf(i) = base + i;
    }
}

/* ---- The cases ------------------------------------------------------ */

static void caseTable(void)
{
    ULONG i;
    ULONG j;

    Case = "the table";
    CHECK(SITE_COUNT == 63, "sixty-three sites");
    for (i = 0; i < SITE_COUNT; i++) {
        for (j = i + 1; j < SITE_COUNT; j++) {
            if (strcmp(Sites[i].Label, Sites[j].Label) == 0) {
                CHECK(0, "a label twice");
            }
            if (Sites[i].Offset == Sites[j].Offset) {
                CHECK(0, "a field twice");
            }
        }
    }
}

static void caseFirst(void)
{
    ULONG i;

    Case = "the first call";
    memset(&Block, 0, sizeof(Block));
    Lines = 0;
    hcdCountersTrace(&Block);
    CHECK(Lines == SITE_COUNT, "every site printed, zero fields too");
    for (i = 0; i < SITE_COUNT && i < Lines; i++) {
        CHECK(strcmp(LineMsg[i], Sites[i].Label) == 0, "in the order of the table, each under its label");
        CHECK(LineVal[i] == 0, "a zero field's value");
    }

    Case = "the same block again";
    Lines = 0;
    hcdCountersTrace(&Block);
    CHECK(Lines == 0, "nothing printed: change-gated");
}

static void caseDistinct(void)
{
    ULONG i;
    XHCIHC_COUNTERS keep;

    Case = "a block of distinct values";
    fill(1000);
    keep = Block;
    Lines = 0;
    hcdCountersTrace(&Block);
    CHECK(memcmp(&keep, &Block, sizeof(Block)) == 0, "the block not written");
    CHECK(Lines == SITE_COUNT, "every site printed once");
    for (i = 0; i < SITE_COUNT && i < Lines; i++) {
        CHECK(strcmp(LineMsg[i], Sites[i].Label) == 0, "its label, in order");
        CHECK(LineVal[i] == 1000 + i, "the value of its own field");
    }
    Lines = 0;
    hcdCountersTrace(&Block);
    CHECK(Lines == 0, "unchanged: nothing");
}

static void caseOne(void)
{
    ULONG i;

    Case = "one field changed";
    for (i = 0; i < SITE_COUNT; i++) {
        Lines = 0;
        *fieldOf(i) += 7;
        hcdCountersTrace(&Block);
        CHECK(Lines == 1, "that site alone printed");
        CHECK(Lines >= 1 && strcmp(LineMsg[0], Sites[i].Label) == 0, "under its label");
        CHECK(Lines >= 1 && LineVal[0] == *fieldOf(i), "with the new value");
    }
    Lines = 0;
    hcdCountersTrace(&Block);
    CHECK(Lines == 0, "settled: nothing");
}

static void caseBudget(void)
{
    ULONG i;
    ULONG j;
    ULONG before;
    ULONG printed;

    Case = "a site's budget";
    before = Total[0];
    CHECK(before == 3, "three lines of the first site so far");
    printed = 0;
    for (i = 0; i < 60; i++) {
        Lines = 0;
        *fieldOf(0) = 5000 + i;
        hcdCountersTrace(&Block);
        printed += Lines;
    }
    CHECK(printed == XHCI_DBG_VALUE_LIMIT - before, "no more than the limit over the site's life");
    /* the other sites keep their own budget */
    Lines = 0;
    *fieldOf(1) += 1;
    hcdCountersTrace(&Block);
    CHECK(Lines == 1 && strcmp(LineMsg[0], Sites[1].Label) == 0, "another site still prints");
    /* a field that changes and returns prints each time */
    Lines = 0;
    *fieldOf(2) = 1;
    hcdCountersTrace(&Block);
    *fieldOf(2) = 2;
    hcdCountersTrace(&Block);
    *fieldOf(2) = 1;
    hcdCountersTrace(&Block);
    CHECK(Lines == 3, "a field that changes and returns printed each time");
    /* every site's own budget */
    for (i = 0; i < SITE_COUNT; i++) {
        for (j = 0; j < 80; j++) {
            *fieldOf(i) = 90000 + j;
            hcdCountersTrace(&Block);
        }
    }
    for (i = 0; i < SITE_COUNT; i++) {
        CHECK(Total[i] == XHCI_DBG_VALUE_LIMIT, "every site stops at the limit, no site's budget spent by another");
    }
}

int main(void)
{
    caseTable();
    caseFirst();
    caseDistinct();
    caseOne();
    caseBudget();
    printf("test_xhci_cntrace: %d checks, %d failure(s)\n", Checks, Fails);
    return Fails ? 1 : 0;
}
