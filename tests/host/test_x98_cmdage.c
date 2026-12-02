/*
 * test_x98_cmdage.c - host regression test of the fix xHCI98 made to its
 * command-age backstop after the bare-metal wedge of its issue 2 (five hot
 * plugs at one root port of an Intel controller, the last a periodic
 * endpoint's teardown whose Stop Endpoint did not complete), as it stands in
 * the xHCI core's health poll (src/xhci/xhci_cmd.c, XhciControllerHealthPoll):
 *
 * - an outstanding command past the age budget (XhciCommandAgeMs, 32 s by
 *   default) is first aborted with CRCR.CA, the specification's first remedy
 *   (xHCI 4.6.1.2), and the controller reset is asked for only when the
 *   aborted command is still outstanding one more budget later, once; the
 *   wedged form asked for the reset at the first crossing, without the abort
 *   ever written (case age_ladder);
 * - the budget is measured on the driver's own clock in milliseconds
 *   (PollClockMs), not counted in polls, so a host polling every 50 ms does
 *   not reach it early (case age_fast_polls);
 * - a clock that steps over a deadline still takes each rung at the first
 *   poll past it (case age_skip);
 * - a different command restarts the measure (case age_generation).
 *
 * xhci_cmd.c is built in this unit (X98_CMD_C_PATH, so that an altered copy
 * can be built in its place) with the tolerance rules (xhci_tol.c); the
 * operational registers, the abort's write, the clock and the lock are faked
 * here, and every other call is a counting stub in
 * tests/host/x98_cmdage_rest.c, which the last case checks was never made.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <string.h>

#if defined(__WATCOMC__)
#pragma disable_message(202, 300)
#endif

#ifndef X98_CMD_C_PATH
#define X98_CMD_C_PATH "../../src/xhci/xhci_cmd.c"
#endif
#include X98_CMD_C_PATH

static int Fails;
static int Checks;
static const char *Case = "";
extern unsigned long RestStrayCalls;
extern const char *RestStrayLast;

#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

static XHCI_CORE Core;
static ULONG AbortsWritten, Usbsts, LockDepth, LockFaults;

static PXHCI_EXTENSION reset_fake(void)
{
    PXHCI_EXTENSION ext;

    memset(&Core, 0, sizeof(Core));
    ext = &Core.Hc;
    ext->Signature = XHCI_EXTENSION_SIGNATURE;
    ext->HcInfoStatus = XHCI_HC_OK;
    ext->TrailingSignature = XHCI_EXTENSION_TRAILING;
    ext->StartEpoch = 1;
    ext->PollClockSynced = 1;
    ext->Flags = XHCI_EXT_FLAG_INITIALIZED | XHCI_EXT_FLAG_STARTED |
                 XHCI_EXT_FLAG_RUNNING;
    AbortsWritten = 0;
    Usbsts = 0;
    LockDepth = LockFaults = 0;
    return ext;
}

ULONG XhciReadOp(PXHCI_EXTENSION ext, ULONG opOffset)
{
    (void)ext;
    (void)opOffset;
    return Usbsts;
}

ULONG XhciWriteCrcrAbort(PXHCI_EXTENSION ext, ULONG *crcrRead)
{
    (void)ext;
    *crcrRead = 0;
    AbortsWritten++;
    return 1;
}

/* The clock is the test's: PollClockMs is set before each poll. */
VOID XhciFrameSample(PXHCI_EXTENSION ext)
{
    (void)ext;
}

VOID XhciPollClockAdvance(PXHCI_EXTENSION ext)
{
    (void)ext;
}

RDCU_TOKEN RdcuSvcCtlLock(RDCU_HOST *host)
{
    (void)host;
    if (LockDepth++ != 0)
        LockFaults++;
    return 0;
}

RDCU_U32 RdcuSvcAtomicAdd(volatile RDCU_U32 *p, RDCU_I32 delta)
{
    if (LockDepth != 1)
        LockFaults++;
    *p += delta;
    return *p;
}

void RdcuSvcCtlUnlock(RDCU_HOST *host, RDCU_TOKEN token)
{
    (void)host;
    (void)token;
    if (LockDepth-- != 1 || Core.Hc.CommandUsers != 0)
        LockFaults++;
}

VOID XhciLogAppend(PXHCI_LOG log, const char *label, ULONG value,
                   ULONG hasValue)
{
    (void)log;
    (void)label;
    (void)value;
    (void)hasValue;
}

RDCU_U32 RdcuSvcClockMs(void)
{
    return Core.Hc.PollClockMs;
}

VOID HcdSvcRequestResetWhy(PXHCI_EXTENSION ext, ULONG reason, ULONG slot,
                           ULONG port, ULONG extra)
{
    (void)ext;
    (void)slot;
    (void)port;
    (void)extra;
    CHECK(reason == XHCI_WHY_HEALTH && LockDepth == 0,
          "age requests reset after dropping the controller lock");
}

static ULONG poll_at(PXHCI_EXTENSION ext, ULONG ms)
{
    ext->CommandKey.Epoch = ext->StartEpoch;
    ext->CommandKey.Generation = ext->CommandGeneration;
    ext->CommandKey.PA = 0x1000;
    ext->CommandTrbPA = ext->CommandKey.PA;
    ext->PollClockMs = ms;
    return XhciControllerHealthPoll(ext);
}

/* One command outstanding with no watchdog: the abort at the first crossing,
 * the reset one budget later, then nothing more. */
static void case_age_ladder(void)
{
    PXHCI_EXTENSION ext;
    ULONG age;
    ULONG r;

    Case = "age_ladder";
    ext = reset_fake();
    age = XhciCommandAgeMs(ext);
    CHECK(age == XHCI_COMMAND_AGE_MS, "the default budget");
    ext->CommandState = XHCI_CMD_STATE_PENDING;
    ext->CommandGeneration = 5;
    r = poll_at(ext, 1000);
    CHECK(r == 0 && ext->CommandAgeStamp == 1000, "the command stamped");
    r = poll_at(ext, 1000 + age - 1);
    CHECK(r == 0 && AbortsWritten == 0 &&
              ext->CommandState == XHCI_CMD_STATE_PENDING,
          "under the budget nothing");
    r = poll_at(ext, 1000 + age);
    CHECK(r == 0, "the first crossing asks for no reset");
    CHECK(AbortsWritten == 1 && ext->CommandAgeAborts == 1,
          "the first crossing writes the abort (CRCR.CA)");
    CHECK(ext->CommandState == XHCI_CMD_STATE_ABORTING, "the command aborting");
    CHECK(ext->CommandAgeResets == 0, "no reset counted");
    r = poll_at(ext, 1000 + 2 * age - 1);
    CHECK(r == 0 && ext->CommandAgeResets == 0,
          "the aborted command given its own budget");
    r = poll_at(ext, 1000 + 2 * age);
    CHECK(r == 0 && ext->CommandAgeResets == 1,
          "still outstanding a budget after the abort: the reset asked for");
    r = poll_at(ext, 1000 + 3 * age);
    CHECK(r == 0 && ext->CommandAgeResets == 1 && AbortsWritten == 1,
          "asked once");
    CHECK(LockDepth == 0 && LockFaults == 0, "the lock balanced");
}

/* A host that polls every 50 ms (the E460 polled the miniport at 36-80 ms):
 * 1,000 polls are 50 s, past the budget once, and the abort comes at the
 * budget's millisecond, not at a poll count. */
static void case_age_fast_polls(void)
{
    PXHCI_EXTENSION ext;
    ULONG ms;
    ULONG firstAbort;

    Case = "age_fast_polls";
    ext = reset_fake();
    ext->CommandState = XHCI_CMD_STATE_PENDING;
    ext->CommandGeneration = 1;
    firstAbort = 0;
    for (ms = 0; ms <= 50000UL; ms += 50) {
        (VOID)poll_at(ext, ms);
        if (AbortsWritten != 0 && firstAbort == 0)
            firstAbort = ms;
    }
    CHECK(firstAbort == XHCI_COMMAND_AGE_MS, "the abort at the budget's millisecond");
    CHECK(AbortsWritten == 1 && ext->CommandAgeResets == 0,
          "one abort, no reset inside 50 s");
}

/* A clock that steps straight over each deadline: the abort at the first
 * poll past the budget, the second budget measured from that poll, and the
 * reset at the first poll past it. An equality test would miss both. */
static void case_age_skip(void)
{
    PXHCI_EXTENSION ext;
    ULONG age;
    ULONG abortAt;
    ULONG r;

    Case = "age_skip";
    ext = reset_fake();
    age = XhciCommandAgeMs(ext);
    ext->CommandState = XHCI_CMD_STATE_PENDING;
    ext->CommandGeneration = 3;
    (VOID)poll_at(ext, 500);
    r = poll_at(ext, 500 + age - 7);
    CHECK(r == 0 && AbortsWritten == 0, "just under the budget nothing");
    abortAt = 500 + age + 733;
    r = poll_at(ext, abortAt);
    CHECK(r == 0 && AbortsWritten == 1, "the first poll past the budget aborts");
    CHECK(ext->CommandAgeStamp == abortAt, "the second budget from the abort's poll");
    r = poll_at(ext, abortAt + age - 1);
    CHECK(r == 0 && ext->CommandAgeResets == 0, "under the second budget nothing");
    r = poll_at(ext, abortAt + age + 911);
    CHECK(r == 0 && ext->CommandAgeResets == 1,
          "the first poll past the second budget asks for the reset");
}

/* A second command issued between polls inherits nothing of the first's
 * age; an idle engine restamps. */
static void case_age_generation(void)
{
    PXHCI_EXTENSION ext;
    ULONG age;

    Case = "age_generation";
    ext = reset_fake();
    age = XhciCommandAgeMs(ext);
    ext->CommandState = XHCI_CMD_STATE_PENDING;
    ext->CommandGeneration = 1;
    (VOID)poll_at(ext, 100);
    ext->CommandGeneration = 2;
    (VOID)poll_at(ext, 100 + age - 10);
    (VOID)poll_at(ext, 100 + age);
    CHECK(AbortsWritten == 0, "a new command's age measured from its own stamp");
    (VOID)poll_at(ext, 100 + 2 * age - 10);
    CHECK(AbortsWritten == 1, "and aborted at its own crossing");
    ext->CommandState = XHCI_CMD_STATE_IDLE;
    (VOID)poll_at(ext, 100 + 5 * age);
    CHECK(ext->CommandAgeStamp == 100 + 5 * age && ext->CommandAgeEscalated == 0,
          "an idle engine restamps");
}

int main(void)
{
    case_age_ladder();
    case_age_fast_polls();
    case_age_skip();
    case_age_generation();
    Case = "stray";
    CHECK(RestStrayCalls == 0, "no call the suite does not drive");
    if (RestStrayCalls != 0)
        printf("  stray calls %lu, last %s\n", RestStrayCalls, RestStrayLast);
    printf("test_x98_cmdage: %d checks, %d failures\n", Checks, Fails);
    return Fails == 0 ? 0 : 1;
}
