/*
 * test_xhci_strictchk.c - host test of strict mode's check of each command
 * (src/xhci/xhci_strictchk.c; the table, src/xhci/xhci_strict.c, linked,
 * with the layout of the common buffer, src/xhci/xhci_mem.c): the check
 * observes and never changes what the driver does. The file is included,
 * over a model device context in a modelled common buffer, a counter block
 * and a log that records every note and, as the test build's channel is
 * compiled in here, every trace line:
 *
 * - before a command: every call counted checked; the type, the key (the
 *   type, plus 32 when DW3 bit 9 is set), the slot named by a command that
 *   names one (none for Enable Slot and the like), the endpoint of a
 *   command that names one, the slot's state read from the Output Slot
 *   Context where the slot id is in range and enabled by the host's own
 *   record (a slot never enabled, id 0 and an id past the last read as
 *   Disabled whatever the context says), the endpoint's state as the
 *   context's raw field (DCI 0 reads as the reserved 7, no context read),
 *   and the table's verdict;
 * - a violation: counted (undefined behaviour apart), and the first of
 *   each (command key, slot state, EP state) pair traced and noted under
 *   its own label by verdict (not enabled, slot state, endpoint state,
 *   undefined behaviour, not modelled), both with the packed value, the
 *   later ones counted and not traced, a pair of the second word of the
 *   map (slot state 4 and up) and a different key (bit 9) each its own;
 * - a Configure Endpoint with DC = 0: each endpoint its Input Control
 *   Context adds or drops checked as the table says, from the context the
 *   command points at only, bits 0 and 1 not endpoints, the report made on
 *   rows 6 (a drop) and 7 (an add) of the map, the command's own snapshot
 *   not changed; none when DC is set, the slot never enabled or the pointer
 *   elsewhere;
 * - after the completion: Enable Slot's success marks the slot it returned
 *   (an id in range only), Disable Slot's success the slot it named, a
 *   Slot Not Enabled code takes the mark away, a precondition code (Slot
 *   Not Enabled, Parameter, Context State) counted and traced once per
 *   (command, code, predicted or not) with the code noted, any other code
 *   ignored;
 * - the start: the extension and the counter block bound, the maps cleared
 *   (the first violation of each pair traced again) and the marks forgotten;
 *   forgetting the slots clears the marks alone;
 * - no change: the command, the device contexts and the snapshot given to
 *   the completion are as they were.
 *
 * The file under test is included by XHCI_STRICTCHK_C_PATH when it is
 * defined, so that an altered copy can be built against the same cases.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <string.h>

#if defined(__WATCOMC__)
#pragma disable_message(201, 202, 300)
#endif

/* The test build's trace channel, compiled in for this suite. */
#ifndef DBG
#define DBG 1
#endif
#ifndef XHCI_DBG_LIVE
#define XHCI_DBG_LIVE 1
#endif

#ifndef XHCI_STRICTCHK_C_PATH
#define XHCI_STRICTCHK_C_PATH "../../src/xhci/xhci_strictchk.c"
#endif
#include XHCI_STRICTCHK_C_PATH

static int Fails;
static int Checks;
static const char *Case = "";

#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

/* ---- The fake host -------------------------------------------------- */

static XHCI_EXTENSION Ext;
static XHCIHC_COUNTERS Counters;
static XHCI_STRICT_RUN Run;
static ULONG Common[XHCI_HC_RESOURCES_SIZE / sizeof(ULONG) + 16];

#define LOG_MAX 64
static const char *NoteLabel[LOG_MAX];
static ULONG NoteValue[LOG_MAX];
static ULONG Notes;
static const char *DbgMsg[LOG_MAX];
static ULONG DbgVal[LOG_MAX];
static ULONG Dbgs;

volatile ULONG *XhciCommonAt(PXHCI_EXTENSION ext, ULONG offset)
{
    return (volatile ULONG *)(ext->StartVA + offset);
}

ULONG XhciCommonPA(PXHCI_EXTENSION ext, ULONG offset)
{
    return ext->StartPA + offset;
}

VOID XhciLogNote(PXHCI_EXTENSION ext, const char *label, ULONG value)
{
    (void)ext;
    if (Notes < LOG_MAX) {
        NoteLabel[Notes] = label;
        NoteValue[Notes] = value;
    }
    Notes++;
}

VOID XhciDbgValue(const char *msg, ULONG value)
{
    if (Dbgs < LOG_MAX) {
        DbgMsg[Dbgs] = msg;
        DbgVal[Dbgs] = value;
    }
    Dbgs++;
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

#define PACK(type, slot, dci, ss, es) \
    ((((ULONG)(type)) << 24) | (((ULONG)(slot)) << 16) | (((ULONG)(dci)) << 8) | \
     (((ULONG)(ss)) << 4) | ((ULONG)(es)))

static void reset(void)
{
    ULONG status;

    memset(&Ext, 0, sizeof(Ext));
    memset(&Counters, 0, sizeof(Counters));
    memset(&Run, 0xA5, sizeof(Run));
    memset(Common, 0, sizeof(Common));
    Ext.StartVA = (ULONG_PTR)Common;
    Ext.StartPA = 0x40000000UL;
    status = XhciComputeLayout(XHCI_CONTEXT_SIZE_SMALL, XHCI_MAX_SLOTS, 0, 1, &Ext.Layout);
    CHECK(status == XHCI_LAYOUT_OK, "the layout");
    HcdStrictStart(&Run, &Ext, &Counters);
    Notes = 0;
    Dbgs = 0;
}

static volatile ULONG *slotCtx(ULONG slot)
{
    ULONG off;

    XhciSlotContextOffset(&Ext.Layout, slot, &off);
    return XhciCommonAt(&Ext, off);
}

static volatile ULONG *epCtx(ULONG slot, ULONG dci)
{
    ULONG off;

    XhciEndpointContextOffset(&Ext.Layout, slot, dci, &off);
    return XhciCommonAt(&Ext, off);
}

static void setSlot(ULONG slot, ULONG state)
{
    slotCtx(slot)[3] = state << 27;
}

static void setEp(ULONG slot, ULONG dci, ULONG state)
{
    epCtx(slot, dci)[0] = state;
}

static XHCI_TRB cmd(ULONG type, ULONG slot, ULONG dci, ULONG flags)
{
    XHCI_TRB t;

    memset(&t, 0, sizeof(t));
    t.Control = (type << 10) | (slot << 24) | (dci << 16) | flags;
    return t;
}

/* The completion of Enable Slot that returned `slot`. */
static void enableSlot(ULONG slot)
{
    XHCI_TRB t;
    HCD_STRICT_SNAP s;

    t = cmd(XHCI_TRB_TYPE_ENABLE_SLOT, 0, 0, 0);
    HcdStrictBefore(&Run, &t, &s);
    HcdStrictAfter(&Run, &s, XHCI_CC_SUCCESS, XHCI_TRB_SLOT_ID(slot));
}

static int noteIs(ULONG i, const char *label, ULONG value)
{
    return i < Notes && i < LOG_MAX && strcmp(NoteLabel[i], label) == 0 && NoteValue[i] == value;
}

static int dbgStarts(ULONG i, const char *prefix, ULONG value)
{
    return i < Dbgs && i < LOG_MAX && strncmp(DbgMsg[i], prefix, strlen(prefix)) == 0 &&
           DbgVal[i] == value;
}

/* ---- The cases ------------------------------------------------------ */

static void caseBefore(void)
{
    XHCI_TRB t;
    HCD_STRICT_SNAP s;

    Case = "before a command: what is read";
    reset();
    /* a never-enabled slot reads Disabled whatever the context says */
    setSlot(3, XHCI_SLOT_STATE_CONFIGURED);
    t = cmd(XHCI_TRB_TYPE_EVALUATE_CONTEXT, 3, 0, 0);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(Counters.StrictChecked == 1, "counted checked");
    CHECK(s.Type == XHCI_TRB_TYPE_EVALUATE_CONTEXT && s.Key == XHCI_TRB_TYPE_EVALUATE_CONTEXT, "type and key");
    CHECK(s.SlotId == 3 && s.Dci == 0, "the slot named, no endpoint");
    CHECK(s.SlotState == XHCI_STRICT_SLOT_DISABLED, "never enabled: Disabled");
    CHECK(s.Verdict == XHCI_STRICT_NOT_ENABLED, "the table's verdict");

    enableSlot(3);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(s.SlotState == XHCI_STRICT_SLOT_CONFIGURED && s.Verdict == XHCI_STRICT_OK,
          "enabled: the context's state, Configured");
    setSlot(3, XHCI_SLOT_STATE_DISABLED);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(s.SlotState == XHCI_STRICT_SLOT_ENABLED, "enabled with an empty context: Enabled");
    setSlot(3, XHCI_SLOT_STATE_DEFAULT);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(s.SlotState == XHCI_STRICT_SLOT_DEFAULT, "Default");
    setSlot(3, XHCI_SLOT_STATE_ADDRESSED);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(s.SlotState == XHCI_STRICT_SLOT_ADDRESSED, "Addressed");
    setSlot(3, 9);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(s.SlotState == XHCI_STRICT_SLOT_RESERVED, "a reserved state");

    /* a command that names no slot */
    t = cmd(XHCI_TRB_TYPE_ENABLE_SLOT, 3, 5, 0);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(s.SlotId == 0 && s.Dci == 0 && s.SlotState == XHCI_STRICT_SLOT_DISABLED &&
              s.Verdict == XHCI_STRICT_OK,
          "Enable Slot names no slot and no endpoint");

    /* ids out of range read Disabled and no context is read */
    t = cmd(XHCI_TRB_TYPE_EVALUATE_CONTEXT, 0, 0, 0);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(s.SlotId == 0 && s.SlotState == XHCI_STRICT_SLOT_DISABLED && s.Verdict == XHCI_STRICT_NOT_ENABLED,
          "slot 0");
    t = cmd(XHCI_TRB_TYPE_EVALUATE_CONTEXT, XHCI_MAX_SLOTS + 1, 0, 0);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(s.SlotId == XHCI_MAX_SLOTS + 1 && s.SlotState == XHCI_STRICT_SLOT_DISABLED,
          "a slot past the last");

    /* the last slot is in range */
    enableSlot(XHCI_MAX_SLOTS);
    setSlot(XHCI_MAX_SLOTS, XHCI_SLOT_STATE_ADDRESSED);
    t = cmd(XHCI_TRB_TYPE_EVALUATE_CONTEXT, XHCI_MAX_SLOTS, 0, 0);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(s.SlotState == XHCI_STRICT_SLOT_ADDRESSED, "the last slot read");

    /* the key */
    t = cmd(XHCI_TRB_TYPE_ADDRESS_DEVICE, 3, 0, 0x200);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(s.Type == XHCI_TRB_TYPE_ADDRESS_DEVICE && s.Key == (XHCI_TRB_TYPE_ADDRESS_DEVICE | 32UL),
          "bit 9 adds 32 to the key");

    Case = "before a command: the endpoint";
    reset();
    enableSlot(2);
    setSlot(2, XHCI_SLOT_STATE_CONFIGURED);
    setEp(2, 5, XHCI_EP_STATE_STOPPED);
    setEp(2, 6, XHCI_EP_STATE_RUNNING);
    t = cmd(XHCI_TRB_TYPE_STOP_EP, 2, 6, 0);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(s.Dci == 6 && s.EpState == XHCI_EP_STATE_RUNNING && s.Verdict == XHCI_STRICT_OK,
          "the endpoint's raw state read");
    t = cmd(XHCI_TRB_TYPE_STOP_EP, 2, 5, 0);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(s.Dci == 5 && s.EpState == XHCI_EP_STATE_STOPPED && s.Verdict == XHCI_STRICT_EP_STATE,
          "another endpoint of the slot");
    t = cmd(XHCI_TRB_TYPE_STOP_EP, 2, 0, 0);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(s.Dci == 0 && s.EpState == 7 && s.Verdict == XHCI_STRICT_EP_STATE, "DCI 0 reads as the reserved 7");
    setEp(2, 31, XHCI_EP_STATE_ERROR);
    t = cmd(XHCI_TRB_TYPE_SET_TR_DEQUEUE, 2, 31, 0);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(s.Dci == 31 && s.EpState == XHCI_EP_STATE_ERROR && s.Verdict == XHCI_STRICT_OK,
          "the last endpoint, Error: a Set TR Dequeue is accepted");
    setEp(3, 6, XHCI_EP_STATE_HALTED);
    t = cmd(XHCI_TRB_TYPE_RESET_EP, 3, 6, 0);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(s.SlotId == 3 && s.EpState == XHCI_EP_STATE_HALTED, "the endpoint of the slot named");
    t = cmd(XHCI_TRB_TYPE_EVALUATE_CONTEXT, 2, 6, 0);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(s.Dci == 0 && s.EpState == 0, "a command that names no endpoint: none");
    t = cmd(XHCI_TRB_TYPE_STOP_EP, 0, 6, 0);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(s.EpState == 7, "an endpoint of slot 0: reserved, nothing read");
}

static void caseReport(void)
{
    XHCI_TRB t;
    HCD_STRICT_SNAP s;
    ULONG i;
    ULONG viol;

    Case = "a violation";
    reset();
    t = cmd(XHCI_TRB_TYPE_ADDRESS_DEVICE, 3, 0, 0);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(Counters.StrictViolations == 1 && Counters.StrictUndefined == 0, "counted a violation");
    CHECK(Notes == 1 && noteIs(0, "strict.violation.notenabled", PACK(11, 3, 0, 0, 0)),
          "noted, not enabled, the packed value");
    CHECK(Dbgs == 1 && dbgStarts(0, "strict: violation, Slot Not Enabled expected", PACK(11, 3, 0, 0, 0)),
          "traced with the same value");
    for (i = 0; i < 3; i++) {
        HcdStrictBefore(&Run, &t, &s);
    }
    CHECK(Counters.StrictViolations == 4, "every occurrence counted");
    CHECK(Notes == 1 && Dbgs == 1, "only the first of the pair noted and traced");
    CHECK(Counters.StrictChecked == 4, "and checked");

    /* a different slot state of the same command: a new pair */
    enableSlot(3);
    setSlot(3, XHCI_SLOT_STATE_CONFIGURED);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(Counters.StrictViolations == 5 && Notes == 2 &&
              noteIs(1, "strict.violation.slotstate", PACK(11, 3, 0, 4, 0)),
          "Configured given an Address Device: a slot state error, row 4");
    CHECK(dbgStarts(1, "strict: violation, Context State Error (slot) expected", PACK(11, 3, 0, 4, 0)),
          "traced");
    /* slot state 4 is the second word of the map; the same pair again is quiet */
    HcdStrictBefore(&Run, &t, &s);
    CHECK(Notes == 2, "the second word's pair noted once");

    /* the same pair, another key (bit 9): its own */
    t = cmd(XHCI_TRB_TYPE_ADDRESS_DEVICE, 3, 0, 0x200);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(Notes == 3 && noteIs(2, "strict.violation.slotstate", PACK(11, 3, 0, 4, 0)),
          "bit 9 set: another key, noted again");

    /* an endpoint state error */
    reset();
    enableSlot(2);
    setSlot(2, XHCI_SLOT_STATE_CONFIGURED);
    setEp(2, 5, XHCI_EP_STATE_STOPPED);
    t = cmd(XHCI_TRB_TYPE_STOP_EP, 2, 5, 0);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(noteIs(0, "strict.violation.epstate", PACK(15, 2, 5, 4, 3)), "an endpoint state error noted");
    CHECK(dbgStarts(0, "strict: violation, Context State Error (endpoint) expected", PACK(15, 2, 5, 4, 3)),
          "traced");
    setEp(2, 5, XHCI_EP_STATE_HALTED);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(Notes == 2 && noteIs(1, "strict.violation.epstate", PACK(15, 2, 5, 4, 2)),
          "another endpoint state: another pair");
    setEp(2, 5, XHCI_EP_STATE_RUNNING);
    viol = Counters.StrictViolations;
    HcdStrictBefore(&Run, &t, &s);
    CHECK(Counters.StrictViolations == viol && Notes == 2, "an accepted command: nothing counted or noted");

    /* bit 9 (BSR of Address Device) is the table's: a Default slot takes the command without it only */
    reset();
    enableSlot(4);
    setSlot(4, XHCI_SLOT_STATE_DEFAULT);
    t = cmd(XHCI_TRB_TYPE_ADDRESS_DEVICE, 4, 0, 0);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(s.Verdict == XHCI_STRICT_OK, "Address Device, BSR clear, slot Default: accepted");
    t = cmd(XHCI_TRB_TYPE_ADDRESS_DEVICE, 4, 0, 0x200);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(s.Verdict == XHCI_STRICT_SLOT_STATE, "BSR set, slot Default: a slot state error");

    /* pairs that a narrower index or bit would join: each noted on its own */
    reset();
    enableSlot(4);
    enableSlot(5);
    setSlot(4, XHCI_SLOT_STATE_DEFAULT);
    setSlot(5, XHCI_SLOT_STATE_ADDRESSED);
    setEp(4, 4, XHCI_EP_STATE_ERROR);
    setEp(5, 4, XHCI_EP_STATE_DISABLED);
    t = cmd(XHCI_TRB_TYPE_STOP_EP, 4, 4, 0);
    HcdStrictBefore(&Run, &t, &s);
    t = cmd(XHCI_TRB_TYPE_STOP_EP, 5, 4, 0);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(Notes == 2 && noteIs(0, "strict.violation.epstate", PACK(15, 4, 4, 2, 4)) &&
              noteIs(1, "strict.violation.epstate", PACK(15, 5, 4, 3, 0)),
          "slot state 2 with EP state 4 and slot state 3 with EP state 0 are two pairs");
    reset();
    enableSlot(5);
    setSlot(5, XHCI_SLOT_STATE_ADDRESSED);
    t = cmd(XHCI_TRB_TYPE_STOP_EP, 6, 4, 0);
    HcdStrictBefore(&Run, &t, &s);
    t = cmd(XHCI_TRB_TYPE_STOP_EP, 5, 0, 0);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(Notes == 2 && noteIs(0, "strict.violation.notenabled", PACK(15, 6, 4, 0, 0)) &&
              noteIs(1, "strict.violation.epstate", PACK(15, 5, 0, 3, 7)),
          "(0, 0) and (3, 7) are two pairs");

    /* the reserved endpoint state of DCI 0, packed whole */
    reset();
    enableSlot(2);
    setSlot(2, XHCI_SLOT_STATE_CONFIGURED);
    t = cmd(XHCI_TRB_TYPE_STOP_EP, 2, 0, 0);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(noteIs(0, "strict.violation.epstate", PACK(15, 2, 0, 4, 7)), "DCI 0: the reserved state 7 in the word");

    /* a type the table does not model */
    reset();
    t = cmd(40, 0, 0, 0);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(s.Verdict == XHCI_STRICT_UNMODELLED, "not a command type");
    CHECK(Counters.StrictViolations == 1 && Counters.StrictUndefined == 0, "counted a violation");
    CHECK(Notes == 1 && noteIs(0, "strict.unmodelled", PACK(40, 0, 0, 0, 0)), "noted");
    CHECK(dbgStarts(0, "strict: command type not modelled", PACK(40, 0, 0, 0, 0)), "traced");
}

/* A Configure Endpoint whose Input Control Context is `drop`, `add`. */
static XHCI_TRB cfgCmd(ULONG slot, ULONG drop, ULONG add, ULONG dc, ULONG pointerAdd)
{
    XHCI_TRB t;
    ULONG off;

    XhciInputControlContextOffset(&Ext.Layout, &off);
    XhciCommonAt(&Ext, off)[0] = drop;
    XhciCommonAt(&Ext, off)[1] = add;
    t = cmd(XHCI_TRB_TYPE_CONFIGURE_EP, slot, 0, dc ? 0x200UL : 0UL);
    t.Param0 = XhciCommonPA(&Ext, Ext.Layout.InputContextOffset) + pointerAdd;
    return t;
}

static void caseConfigure(void)
{
    XHCI_TRB t;
    HCD_STRICT_SNAP s;

    Case = "a Configure Endpoint, per endpoint";
    reset();
    enableSlot(2);
    setSlot(2, XHCI_SLOT_STATE_CONFIGURED);
    setEp(2, 3, XHCI_EP_STATE_RUNNING);
    t = cfgCmd(2, 0, 1UL << 3, 0, 0);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(s.Verdict == XHCI_STRICT_OK, "the command itself accepted");
    CHECK(s.Dci == 0 && s.EpState == 0, "its snapshot not changed by the endpoint scan");
    CHECK(Counters.StrictUndefined == 1 && Counters.StrictViolations == 0, "an Add of a running endpoint: undefined");
    CHECK(Notes == 1 && noteIs(0, "strict.violation.undefined", PACK(12, 2, 3, 7, 1)),
          "noted on row 7, the endpoint's number and state");
    CHECK(dbgStarts(0, "strict: violation, undefined behaviour", PACK(12, 2, 3, 7, 1)), "traced");

    setEp(2, 4, XHCI_EP_STATE_HALTED);
    t = cfgCmd(2, 1UL << 4, 0, 0, 0);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(Counters.StrictUndefined == 2 && noteIs(1, "strict.violation.undefined", PACK(12, 2, 4, 6, 2)),
          "a Drop of a halted endpoint: row 6");

    setEp(2, 5, XHCI_EP_STATE_RUNNING);
    t = cfgCmd(2, 1UL << 5, 1UL << 5, 0, 0);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(Counters.StrictUndefined == 2, "an endpoint dropped and added in one command: accepted");

    setEp(2, 6, XHCI_EP_STATE_DISABLED);
    t = cfgCmd(2, 0, 1UL << 6, 0, 0);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(Counters.StrictUndefined == 2, "an Add of a disabled endpoint: accepted");

    setEp(2, 1, XHCI_EP_STATE_RUNNING);
    t = cfgCmd(2, 0, 0x3UL, 0, 0);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(Counters.StrictUndefined == 2, "bits 0 and 1 are not endpoints");

    t = cfgCmd(2, 0, 1UL << 31, 0, 0);
    setEp(2, 31, XHCI_EP_STATE_HALTED);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(Counters.StrictUndefined == 3 && noteIs(2, "strict.violation.undefined", PACK(12, 2, 31, 7, 2)),
          "the last endpoint is scanned");

    /* each endpoint, once per pair */
    t = cfgCmd(2, 0, (1UL << 3) | (1UL << 31), 0, 0);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(Counters.StrictUndefined == 5 && Notes == 3, "counted for each endpoint, noted once per pair");

    Case = "a Configure Endpoint not scanned";
    reset();
    enableSlot(2);
    setSlot(2, XHCI_SLOT_STATE_CONFIGURED);
    setEp(2, 3, XHCI_EP_STATE_RUNNING);
    t = cfgCmd(2, 0, 1UL << 3, 1, 0);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(Counters.StrictUndefined == 0, "DC set: not scanned");
    t = cfgCmd(2, 0, 1UL << 3, 0, 0x40);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(Counters.StrictUndefined == 0, "a pointer elsewhere: not scanned");
    reset();
    setSlot(2, XHCI_SLOT_STATE_CONFIGURED);
    setEp(2, 3, XHCI_EP_STATE_RUNNING);
    t = cfgCmd(2, 0, 1UL << 3, 0, 0);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(Counters.StrictViolations == 1 && Counters.StrictUndefined == 0,
          "a slot never enabled: the command's own violation only");

    Case = "no change";
    reset();
    enableSlot(2);
    setSlot(2, XHCI_SLOT_STATE_CONFIGURED);
    setEp(2, 3, XHCI_EP_STATE_RUNNING);
    setEp(2, 4, XHCI_EP_STATE_HALTED);
    t = cfgCmd(2, 1UL << 4, 1UL << 3, 0, 0);
    {
        XHCI_TRB keep;
        HCD_STRICT_SNAP keepSnap;
        static ULONG saved[sizeof(Common) / sizeof(ULONG)];

        keep = t;
        memcpy(saved, Common, sizeof(Common));
        HcdStrictBefore(&Run, &t, &s);
        CHECK(memcmp(&keep, &t, sizeof(t)) == 0, "the command as it was");
        CHECK(memcmp(saved, Common, sizeof(Common)) == 0, "the whole common buffer as it was");
        keepSnap = s;
        HcdStrictAfter(&Run, &s, XHCI_CC_CONTEXT_STATE_ERROR, 0);
        CHECK(memcmp(&keepSnap, &s, sizeof(s)) == 0, "the snapshot as it was after the completion");
    }
}

static void caseAfter(void)
{
    XHCI_TRB t;
    HCD_STRICT_SNAP s;
    HCD_STRICT_SNAP e;
    ULONG i;

    Case = "after a completion: the slot map";
    reset();
    t = cmd(XHCI_TRB_TYPE_EVALUATE_CONTEXT, 5, 0, 0);
    setSlot(5, XHCI_SLOT_STATE_CONFIGURED);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(s.SlotState == XHCI_STRICT_SLOT_DISABLED, "slot 5 not enabled");
    enableSlot(5);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(s.SlotState == XHCI_STRICT_SLOT_CONFIGURED, "enabled by an Enable Slot's success");
    CHECK(Run.StrictSlotEnabled[0] == (1UL << 5), "the mark in the map");

    /* Disable Slot's success takes the slot named */
    t = cmd(XHCI_TRB_TYPE_DISABLE_SLOT, 5, 0, 0);
    HcdStrictBefore(&Run, &t, &s);
    HcdStrictAfter(&Run, &s, XHCI_CC_SUCCESS, XHCI_TRB_SLOT_ID(7));
    t = cmd(XHCI_TRB_TYPE_EVALUATE_CONTEXT, 5, 0, 0);
    HcdStrictBefore(&Run, &t, &s);
    CHECK(s.SlotState == XHCI_STRICT_SLOT_DISABLED, "a Disable Slot success: the slot it named forgotten");
    CHECK(Run.StrictSlotEnabled[0] == 0, "the mark gone");

    /* a failed Enable Slot marks nothing; a success of another command nothing */
    t = cmd(XHCI_TRB_TYPE_ENABLE_SLOT, 0, 0, 0);
    HcdStrictBefore(&Run, &t, &s);
    HcdStrictAfter(&Run, &s, 9, XHCI_TRB_SLOT_ID(6));
    CHECK(Run.StrictSlotEnabled[0] == 0, "an Enable Slot that failed: no mark");
    t = cmd(XHCI_TRB_TYPE_NOOP_COMMAND, 0, 0, 0);
    HcdStrictBefore(&Run, &t, &s);
    HcdStrictAfter(&Run, &s, XHCI_CC_SUCCESS, XHCI_TRB_SLOT_ID(6));
    CHECK(Run.StrictSlotEnabled[0] == 0, "another command's success: no mark");

    /* ids out of range are not marked */
    t = cmd(XHCI_TRB_TYPE_ENABLE_SLOT, 0, 0, 0);
    HcdStrictBefore(&Run, &t, &s);
    HcdStrictAfter(&Run, &s, XHCI_CC_SUCCESS, XHCI_TRB_SLOT_ID(0));
    HcdStrictAfter(&Run, &s, XHCI_CC_SUCCESS, XHCI_TRB_SLOT_ID(XHCI_MAX_SLOTS + 1));
    HcdStrictAfter(&Run, &s, XHCI_CC_SUCCESS, XHCI_TRB_SLOT_ID(40));
    HcdStrictAfter(&Run, &s, XHCI_CC_SUCCESS, XHCI_TRB_SLOT_ID(255));
    CHECK(Run.StrictSlotEnabled[0] == 0 && Run.StrictSlotEnabled[1] == 0, "slot 0 and ids past the last: no mark");
    HcdStrictAfter(&Run, &s, XHCI_CC_SUCCESS, XHCI_TRB_SLOT_ID(XHCI_MAX_SLOTS));
    CHECK(Run.StrictSlotEnabled[XHCI_MAX_SLOTS / 32] == (1UL << (XHCI_MAX_SLOTS % 32)),
          "the last slot marked, in the second word");
    HcdStrictAfter(&Run, &s, XHCI_CC_SUCCESS, XHCI_TRB_SLOT_ID(31));
    CHECK(Run.StrictSlotEnabled[0] == (1UL << 31), "slot 31, the top of the first word");
    HcdStrictAfter(&Run, &s, XHCI_CC_SUCCESS, XHCI_TRB_SLOT_ID(30));
    HcdStrictAfter(&Run, &s, XHCI_CC_SUCCESS, XHCI_TRB_SLOT_ID(1));
    CHECK(Run.StrictSlotEnabled[0] == ((1UL << 31) | (1UL << 30) | 2UL), "three slots of the first word");
    t = cmd(XHCI_TRB_TYPE_DISABLE_SLOT, 30, 0, 0);
    HcdStrictBefore(&Run, &t, &s);
    HcdStrictAfter(&Run, &s, XHCI_CC_SUCCESS, 0);
    CHECK(Run.StrictSlotEnabled[0] == ((1UL << 31) | 2UL), "a Disable Slot clears its own bit and no other");
    t = cmd(XHCI_TRB_TYPE_DISABLE_SLOT, 1, 0, 0);
    HcdStrictBefore(&Run, &t, &s);
    HcdStrictAfter(&Run, &s, XHCI_CC_SUCCESS, 0);
    CHECK(Run.StrictSlotEnabled[0] == (1UL << 31), "back to slot 31 alone");
    /* Disable Slot of a slot out of range does not disturb the map */
    t = cmd(XHCI_TRB_TYPE_DISABLE_SLOT, 0, 0, 0);
    HcdStrictBefore(&Run, &t, &s);
    HcdStrictAfter(&Run, &s, XHCI_CC_SUCCESS, 0);
    CHECK(Run.StrictSlotEnabled[0] == (1UL << 31), "Disable Slot of slot 0: the map as it was");
    t = cmd(XHCI_TRB_TYPE_DISABLE_SLOT, XHCI_MAX_SLOTS, 0, 0);
    HcdStrictBefore(&Run, &t, &s);
    HcdStrictAfter(&Run, &s, XHCI_CC_SUCCESS, 0);
    CHECK(Run.StrictSlotEnabled[1] == 0 && Run.StrictSlotEnabled[0] == (1UL << 31),
          "Disable Slot of the last slot clears it alone");

    Case = "after a completion: a precondition code";
    reset();
    Counters.StrictRefusals = 0;
    enableSlot(4);
    setSlot(4, XHCI_SLOT_STATE_ADDRESSED);
    /* a command the table passed, refused: unpredicted */
    t = cmd(XHCI_TRB_TYPE_EVALUATE_CONTEXT, 4, 0, 0);
    HcdStrictBefore(&Run, &t, &s);
    Notes = 0;
    Dbgs = 0;
    HcdStrictAfter(&Run, &s, XHCI_CC_CONTEXT_STATE_ERROR, 0);
    CHECK(Counters.StrictRefusals == 1, "counted a refusal");
    CHECK(Notes == 2 && noteIs(0, "strict.refused.unpredicted", PACK(13, 4, 0, 3, 0)) &&
              noteIs(1, "strict.refused.code", XHCI_CC_CONTEXT_STATE_ERROR),
          "noted: the state before and the code");
    CHECK(Dbgs == 2 && dbgStarts(0, "strict: refused, completion code", XHCI_CC_CONTEXT_STATE_ERROR) &&
              dbgStarts(1, "strict: refused, the table passed it", PACK(13, 4, 0, 3, 0)),
          "traced");
    HcdStrictAfter(&Run, &s, XHCI_CC_CONTEXT_STATE_ERROR, 0);
    CHECK(Counters.StrictRefusals == 2 && Notes == 2, "the same again: counted, not noted");
    HcdStrictAfter(&Run, &s, XHCI_CC_PARAMETER_ERROR, 0);
    CHECK(Counters.StrictRefusals == 3 && Notes == 4 && noteIs(3, "strict.refused.code", XHCI_CC_PARAMETER_ERROR),
          "another code: noted afresh");
    HcdStrictAfter(&Run, &s, XHCI_CC_PARAMETER_ERROR, 0);
    CHECK(Notes == 4, "and once");
    /* Slot Not Enabled takes the mark away */
    HcdStrictAfter(&Run, &s, XHCI_CC_SLOT_NOT_ENABLED, 0);
    CHECK(Counters.StrictRefusals == 5 && Notes == 6 && noteIs(5, "strict.refused.code", XHCI_CC_SLOT_NOT_ENABLED),
          "Slot Not Enabled counted and noted");
    HcdStrictBefore(&Run, &t, &s);
    CHECK(s.SlotState == XHCI_STRICT_SLOT_DISABLED, "the controller says it is not ours: the mark taken away");
    /* a command the table refused too: predicted */
    reset();
    t = cmd(XHCI_TRB_TYPE_ADDRESS_DEVICE, 4, 0, 0);
    HcdStrictBefore(&Run, &t, &s);
    Notes = 0;
    Dbgs = 0;
    HcdStrictAfter(&Run, &s, XHCI_CC_SLOT_NOT_ENABLED, 0);
    CHECK(Counters.StrictRefusals == 1, "counted");
    CHECK(Notes == 2 && noteIs(0, "strict.refused.predicted", PACK(11, 4, 0, 0, 0)) &&
              noteIs(1, "strict.refused.code", XHCI_CC_SLOT_NOT_ENABLED),
          "predicted by the table");
    CHECK(Dbgs == 2 && dbgStarts(1, "strict: refused as the table predicted", PACK(11, 4, 0, 0, 0)),
          "traced as predicted");
    /* the same code unpredicted is its own pair */
    enableSlot(4);
    setSlot(4, XHCI_SLOT_STATE_DEFAULT);
    t = cmd(XHCI_TRB_TYPE_ADDRESS_DEVICE, 4, 0, 0);
    HcdStrictBefore(&Run, &t, &s);
    e = s;
    HcdStrictAfter(&Run, &e, XHCI_CC_SLOT_NOT_ENABLED, 0);
    CHECK(Notes == 4 && noteIs(2, "strict.refused.unpredicted", PACK(11, 4, 0, 2, 0)),
          "predicted and unpredicted are apart");

    /* other codes ignored */
    reset();
    t = cmd(XHCI_TRB_TYPE_EVALUATE_CONTEXT, 4, 0, 0);
    HcdStrictBefore(&Run, &t, &s);
    Notes = 0;
    Dbgs = 0;
    for (i = 0; i < 40; i++) {
        if (i == XHCI_CC_SLOT_NOT_ENABLED || i == XHCI_CC_PARAMETER_ERROR ||
            i == XHCI_CC_CONTEXT_STATE_ERROR || i == XHCI_CC_SUCCESS) {
            continue;
        }
        HcdStrictAfter(&Run, &s, i, 0);
    }
    CHECK(Counters.StrictRefusals == 0 && Notes == 0 && Dbgs == 0, "any other code ignored");

    /* the once-per-pair map is per command key */
    reset();
    t = cmd(XHCI_TRB_TYPE_EVALUATE_CONTEXT, 4, 0, 0);
    HcdStrictBefore(&Run, &t, &s);
    Notes = 0;
    HcdStrictAfter(&Run, &s, XHCI_CC_PARAMETER_ERROR, 0);
    t = cmd(XHCI_TRB_TYPE_RESET_DEVICE, 4, 0, 0);
    HcdStrictBefore(&Run, &t, &s);
    Notes = 0;
    HcdStrictAfter(&Run, &s, XHCI_CC_PARAMETER_ERROR, 0);
    CHECK(Notes == 2, "another command's refusal noted on its own");
}

/* Host test, single thread, no lock held. */
static void caseStart(void)
{
    XHCI_TRB t;
    HCD_STRICT_SNAP s;
    ULONG i;

    Case = "the start and the forgotten slots";
    reset();
    t = cmd(XHCI_TRB_TYPE_ADDRESS_DEVICE, 3, 0, 0);
    HcdStrictBefore(&Run, &t, &s);
    HcdStrictAfter(&Run, &s, XHCI_CC_SLOT_NOT_ENABLED, 0);
    CHECK(Notes == 3, "a violation and a refusal noted");
    HcdStrictBefore(&Run, &t, &s);
    HcdStrictAfter(&Run, &s, XHCI_CC_SLOT_NOT_ENABLED, 0);
    CHECK(Notes == 3, "repeat violation and refusal suppressed");
    enableSlot(9);
    CHECK(Run.StrictSlotEnabled[0] != 0, "a slot marked");
    HcdStrictForgetSlots(&Run);
    CHECK(Run.StrictSlotEnabled[0] == 0 && Run.StrictSlotEnabled[1] == 0, "forgetting clears every mark");
    CHECK(Run.Hc == &Ext && Run.Counters == &Counters, "the binding kept");
    Notes = 0;
    HcdStrictBefore(&Run, &t, &s);
    HcdStrictAfter(&Run, &s, XHCI_CC_SLOT_NOT_ENABLED, 0);
    CHECK(Notes == 3, "forgetting allows both notes again");
    HcdStrictBefore(&Run, &t, &s);
    HcdStrictAfter(&Run, &s, XHCI_CC_SLOT_NOT_ENABLED, 0);
    CHECK(Notes == 3, "repeat notes suppressed in the new lifetime");
    CHECK(Counters.StrictViolations == 4, "counted all the same");

    Run.StrictSlotEnabled[0] = 0xFFFFFFFFUL;
    Run.StrictSlotEnabled[1] = 0xFFFFFFFFUL;
    for (i = 0; i < 64; i++) {
        Run.StrictSeen[i][0] = 0xFFFFFFFFUL;
        Run.StrictSeen[i][1] = 0xFFFFFFFFUL;
        Run.StrictRefusalSeen[i] = 0xFFUL;
    }
    {
        XHCIHC_COUNTERS other;
        XHCI_EXTENSION otherExt;

        memset(&other, 0, sizeof(other));
        memset(&otherExt, 0, sizeof(otherExt));
        HcdStrictStart(&Run, &otherExt, &other);
        CHECK(Run.Hc == &otherExt && Run.Counters == &other, "the start binds the extension and the counters");
    }
    for (i = 0; i < 64; i++) {
        CHECK(Run.StrictSeen[i][0] == 0 && Run.StrictSeen[i][1] == 0 && Run.StrictRefusalSeen[i] == 0,
              "the start clears every row of the maps");
    }
    CHECK(Run.StrictSlotEnabled[0] == 0 && Run.StrictSlotEnabled[1] == 0, "and the marks");

    reset();
    t = cmd(XHCI_TRB_TYPE_ADDRESS_DEVICE, 3, 0, 0);
    HcdStrictBefore(&Run, &t, &s);
    HcdStrictAfter(&Run, &s, XHCI_CC_SLOT_NOT_ENABLED, 0);
    HcdStrictStart(&Run, &Ext, &Counters);
    Notes = 0;
    HcdStrictBefore(&Run, &t, &s);
    HcdStrictAfter(&Run, &s, XHCI_CC_SLOT_NOT_ENABLED, 0);
    CHECK(Notes == 3, "after a start the first violation of each pair is noted again");
}

int main(void)
{
    caseBefore();
    caseReport();
    caseConfigure();
    caseAfter();
    caseStart();
    printf("test_xhci_strictchk: %d checks, %d failure(s)\n", Checks, Fails);
    return Fails ? 1 : 0;
}
