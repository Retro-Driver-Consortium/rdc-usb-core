/*
 * Fake PCI functions for the Intel port switchover helper (record 0106).
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/common/rdcupsw.h"

#define VENDOR   0x00UL
#define CLASS    0x08UL
#define SUBSYS   0x2CUL
#define USB3MASK 0xDCUL
#define USB2MASK 0xD4UL
#define USB3     0xD8UL
#define USB2     0xD0UL
#define ONES     0xFFFFFFFFUL

typedef struct _ACCESS {
    RDCU_U32 Offset, Value, Moved;
    RDCU_STATUS Status;
    int Write;
} ACCESS;

typedef struct _WRITE_FAULT {
    RDCU_STATUS Status;
    RDCU_U32 Moved;
    int Drop;
} WRITE_FAULT;

typedef struct _FUNCTION {
    RDCU_U32 Config[64];
    ACCESS Trace[192];
    unsigned Accesses, Writes;
    WRITE_FAULT WriteFault[8];
    RDCU_U32 ReadOffset, ReadCount;
    RDCU_STATUS ReadStatus;
    unsigned ReadAfterWrites;
    int ReadFault;
    unsigned LoseAfterWrites;
    unsigned ReplaceAfterAccess, LoseAfterAccess;
    int Gone, ExplicitGone;
} FUNCTION;

static void check(int pass, const char *what, int line)
{
    if (!pass) {
        fprintf(stderr, "line %d: %s\n", line, what);
        exit(1);
    }
}

#define CHECK(expr, what) check((expr), (what), __LINE__)
#define CFG(f, off) ((f).Config[(off) / 4])

/* Test callbacks run synchronously in the suite's work context. */
static void trace(FUNCTION *f, RDCU_U32 off, RDCU_U32 value, RDCU_STATUS status,
                  RDCU_U32 moved, int write)
{
    ACCESS *a;

    CHECK(f->Accesses < sizeof(f->Trace) / sizeof(f->Trace[0]), "bounded reads and writes");
    CHECK(off < sizeof(f->Config) && off % 4 == 0, "aligned PCI DWORD");
    a = &f->Trace[f->Accesses++];
    a->Offset = off;
    a->Value = value;
    a->Status = status;
    a->Moved = moved;
    a->Write = write;
}

static RDCU_STATUS fakeRead(void *context, RDCU_U32 off, RDCU_U32 *value,
                            RDCU_U32 *moved)
{
    FUNCTION *f;
    RDCU_STATUS status;

    f = (FUNCTION *)context;
    CHECK(off == VENDOR || off == CLASS || off == SUBSYS || off == USB3MASK ||
          off == USB2MASK || off == USB3 || off == USB2, "known PCI offset");
    status = RDCU_OK;
    *value = f->Gone ? ONES : CFG(*f, off);
    *moved = 4;
    if (f->Gone && f->ExplicitGone) {
        status = RDCU_E_GONE;
        *moved = 0;
    } else if (f->ReadFault && f->ReadOffset == off &&
               f->Writes >= f->ReadAfterWrites) {
        status = f->ReadStatus;
        *moved = f->ReadCount;
        f->ReadFault = 0;
    }
    trace(f, off, *value, status, *moved, 0);
    if (f->Accesses == f->LoseAfterAccess) {
        f->Gone = 1;
    }
    if (f->Accesses == f->ReplaceAfterAccess) {
        CFG(*f, SUBSYS) ^= 0x10000UL;
    }
    if (off == USB3 && f->LoseAfterWrites && f->Writes == f->LoseAfterWrites) {
        f->Gone = 1;
    }
    return status;
}

static RDCU_STATUS fakeWrite(void *context, RDCU_U32 off, RDCU_U32 value,
                             RDCU_U32 *moved)
{
    FUNCTION *f;
    WRITE_FAULT *fault;

    f = (FUNCTION *)context;
    CHECK(off == USB3 || off == USB2, "only route DWORDs are writable");
    CHECK(!f->Gone, "no write after PCI function disappears");
    CHECK(f->Writes < sizeof(f->WriteFault) / sizeof(f->WriteFault[0]), "bounded write attempts");
    fault = &f->WriteFault[f->Writes++];
    /* A short transfer updates the low two bytes. A reported error can
     * still follow a complete dispatch. */
    if (!fault->Drop) {
        if (fault->Moved == 2) {
            CFG(*f, off) = (CFG(*f, off) & 0xFFFF0000UL) | (value & 0xFFFFUL);
        } else {
            CFG(*f, off) = value;
        }
    }
    *moved = fault->Moved;
    trace(f, off, value, fault->Status, *moved, 1);
    return fault->Status;
}

/* Test setup and inspections run on the same thread as the helper. */
static void init(FUNCTION *f, RDCU_PSW_IO *io, RDCU_PSW_STATE *s)
{
    unsigned i;

    memset(f, 0, sizeof(*f));
    memset(s, 0, sizeof(*s));
    CFG(*f, VENDOR) = 0x1E318086UL;
    CFG(*f, CLASS) = 0x0C033002UL;
    CFG(*f, SUBSYS) = 0x00118086UL;
    CFG(*f, USB3MASK) = 0x0FUL;
    CFG(*f, USB2MASK) = 0xF0UL;
    CFG(*f, USB3) = 0x40000005UL;
    CFG(*f, USB2) = 0x200000A0UL;
    for (i = 0; i < sizeof(f->WriteFault) / sizeof(f->WriteFault[0]); i++) {
        f->WriteFault[i].Moved = 4;
    }
    io->Context = f;
    io->Read = fakeRead;
    io->Write = fakeWrite;
    io->HaltedOrFenced = RDCU_TRUE;
}

static void readFault(FUNCTION *f, RDCU_U32 off, unsigned writes,
                      RDCU_STATUS status, RDCU_U32 count)
{
    f->ReadFault = 1;
    f->ReadOffset = off;
    f->ReadAfterWrites = writes;
    f->ReadStatus = status;
    f->ReadCount = count;
}

static const ACCESS *writeAt(const FUNCTION *f, unsigned index)
{
    unsigned i;

    for (i = 0; i < f->Accesses; i++) {
        if (f->Trace[i].Write && index-- == 0) {
            return &f->Trace[i];
        }
    }
    CHECK(0, "expected write is in the trace");
    return NULL;
}

static void gates(void)
{
    static const RDCU_U32 devices[] = {0x1E31, 0x8C31, 0x9C31, 0x8CB1, 0x9CB1, 0x8D31};
    static const RDCU_U32 offsets[] = {VENDOR, CLASS, SUBSYS, USB3MASK, USB2MASK, USB3, USB2};
    static const struct {
        RDCU_U32 Offset, Value;
        const char *Message;
    } refused[] = {
        {VENDOR, 0x1E311234UL, "non-Intel vendor gate"},
        {VENDOR, 0x1E328086UL, "unlisted Intel device gate"},
        {CLASS, 0x0C032001UL, "wrong class gate"},
        {SUBSYS, 0x90A8104DUL, "refused subsystem gate"}
    };
    FUNCTION f;
    RDCU_PSW_IO io;
    RDCU_PSW_STATE s;
    RDCU_U32 why;
    unsigned i;

    CHECK(!RdcuPswEligible(NULL), "null identity");
    CHECK(RdcuPswApply(NULL, &s, &why) == RDCU_E_PARAM &&
          why == RDCU_PSW_ARGUMENT, "invalid PCI callbacks");
    for (i = 0; i < sizeof(devices) / sizeof(devices[0]); i++) {
        init(&f, &io, &s);
        CFG(f, VENDOR) = (devices[i] << 16) | 0x8086UL;
        CHECK(RdcuPswApply(&io, &s, &why) == RDCU_OK && s.Active && f.Writes == 2,
              "each listed Intel controller routes");
    }
    for (i = 0; i < sizeof(refused) / sizeof(refused[0]); i++) {
        init(&f, &io, &s);
        CFG(f, refused[i].Offset) = refused[i].Value;
        CHECK(RdcuPswApply(&io, &s, &why) == RDCU_OK &&
              why == RDCU_PSW_INELIGIBLE && !s.Active && f.Writes == 0,
              refused[i].Message);
        CHECK(RdcuPswReapply(&io, &s, NULL) == RDCU_OK && f.Writes == 0,
              "skipped run stays skipped");
    }
    for (i = 0; i < sizeof(offsets) / sizeof(offsets[0]); i++) {
        init(&f, &io, &s);
        CFG(f, offsets[i]) = ONES;
        CHECK(RdcuPswApply(&io, &s, &why) ==
                  (offsets[i] == VENDOR ? RDCU_E_GONE : RDCU_OK) &&
              why == (offsets[i] == VENDOR ? RDCU_PSW_GONE : RDCU_PSW_PREFLIGHT) &&
              !s.Active && f.Writes == 0,
              "all-ones vendor proves loss while other preflight reads skip");
        init(&f, &io, &s);
        readFault(&f, offsets[i], 0, RDCU_E_GONE, 0);
        CHECK(RdcuPswApply(&io, &s, &why) == RDCU_E_GONE &&
              why == RDCU_PSW_GONE && !s.Pending && !s.Active && f.Writes == 0,
              "explicit loss during any preflight read is returned");
        init(&f, &io, &s);
        readFault(&f, offsets[i], 0, RDCU_OK, 2);
        CHECK(RdcuPswApply(&io, &s, NULL) == RDCU_OK && !s.Active && f.Writes == 0,
              "short preflight read suppresses writes");
        readFault(&f, offsets[i], 0, RDCU_E_IO, 0);
        CHECK(RdcuPswApply(&io, &s, NULL) == RDCU_OK && !s.Active && f.Writes == 0,
              "failed preflight read suppresses writes");
    }
}

static void orderAndMerge(void)
{
    FUNCTION f;
    RDCU_PSW_IO io;
    RDCU_PSW_STATE s;
    RDCU_U32 why;
    unsigned i, before;

    init(&f, &io, &s);
    CHECK(RdcuPswApply(&io, &s, &why) == RDCU_OK && why == RDCU_PSW_CHANGED,
          "apply verifies");
    CHECK(f.Writes == 2 && writeAt(&f, 0)->Offset == USB3 &&
          writeAt(&f, 1)->Offset == USB2, "D8h precedes D0h on apply");
    CHECK(writeAt(&f, 0)->Value == 0x4000000FUL && writeAt(&f, 1)->Value == 0x200000F0UL,
          "apply preserves bits outside both masks");
    CHECK(!f.Trace[3].Write && f.Trace[3].Offset == USB3MASK &&
          f.Trace[4].Offset == USB2MASK && f.Trace[5].Offset == USB3 &&
          f.Trace[6].Offset == USB2, "both masks and baselines preflight before writes");
    for (i = 0; i < f.Accesses; i++) {
        if (f.Trace[i].Write) {
            CHECK(i + 1 < f.Accesses && !f.Trace[i + 1].Write &&
                  f.Trace[i + 1].Offset == f.Trace[i].Offset &&
                  f.Trace[i + 1].Value == f.Trace[i].Value, "each write is read back");
        }
    }
    CFG(f, USB3) = 0x1000000FUL;
    CFG(f, USB2) = 0x080000F0UL;
    io.HaltedOrFenced = RDCU_FALSE;
    before = f.Accesses;
    CHECK(RdcuPswRestore(&io, &s, &why) == RDCU_E_FAILED &&
          why == RDCU_PSW_UNSAFE && s.Pending && f.Accesses == before,
          "unproved halt keeps both obligations without PCI access");
    io.HaltedOrFenced = RDCU_TRUE;
    CHECK(RdcuPswRestore(&io, &s, NULL) == RDCU_OK && !s.Pending && !s.Active,
          "proven restore ends run");
    CHECK(writeAt(&f, 2)->Offset == USB3 && writeAt(&f, 3)->Offset == USB2,
          "D8h precedes D0h on restore");
    CHECK(CFG(f, USB3) == 0x10000005UL && CFG(f, USB2) == 0x080000A0UL,
          "restore merges nonzero baseline into fresh unrelated bits");
    before = f.Accesses;
    CHECK(RdcuPswRestore(&io, &s, NULL) == RDCU_OK && f.Accesses == before,
          "restore is idempotent");

    init(&f, &io, &s);
    CFG(f, USB3MASK) = 0;
    CFG(f, USB2) |= CFG(f, USB2MASK);
    CHECK(RdcuPswApply(&io, &s, &why) == RDCU_OK && why == RDCU_PSW_MATCHED &&
          s.Active && f.Writes == 0, "zero mask and matching route do not write");
    CHECK(RdcuPswRestore(&io, &s, NULL) == RDCU_OK && f.Writes == 0,
          "untouched routes have no restore obligation");
}

static void exactOnesAndIdentity(void)
{
    FUNCTION f;
    RDCU_PSW_IO io;
    RDCU_PSW_STATE s;
    RDCU_U32 why;

    init(&f, &io, &s);
    CFG(f, USB3) = 0xFFFFFFF0UL;
    CHECK(RdcuPswApply(&io, &s, &why) == RDCU_OK &&
          why == RDCU_PSW_CHANGED && CFG(f, USB3) == ONES,
          "exact all-ones route readback verifies");
    CHECK(RdcuPswRestore(&io, &s, NULL) == RDCU_OK &&
          CFG(f, USB3) == 0xFFFFFFF0UL,
          "restore can merge a live all-ones route");

    init(&f, &io, &s);
    f.ReplaceAfterAccess = 7; /* after Apply's route preflight */
    CHECK(RdcuPswApply(&io, &s, &why) == RDCU_OK &&
          why == RDCU_PSW_IDENTITY && f.Writes == 0,
          "unconfirmed identity before first write skips");
    init(&f, &io, &s);
    f.LoseAfterAccess = 7;
    CHECK(RdcuPswApply(&io, &s, &why) == RDCU_E_GONE &&
          why == RDCU_PSW_GONE && f.Writes == 0,
          "proven loss immediately before first dispatch is returned");

    init(&f, &io, &s);
    CHECK(RdcuPswApply(&io, &s, NULL) == RDCU_OK, "apply before identity loss");
    CFG(f, USB3) = 0;
    f.ReplaceAfterAccess = f.Accesses + 7;
    CHECK(RdcuPswReapply(&io, &s, &why) == RDCU_E_IO &&
          why == RDCU_PSW_IDENTITY && f.Writes == 2 && s.Pending,
          "pre-dispatch Reapply reports identity failure");

    init(&f, &io, &s);
    CHECK(RdcuPswApply(&io, &s, NULL) == RDCU_OK, "apply before restore");
    f.ReplaceAfterAccess = f.Accesses + 4; /* during D8h restore read */
    CHECK(RdcuPswRestore(&io, &s, NULL) == RDCU_E_IO &&
          f.Writes == 2 && s.Pending,
          "identity change during fresh restore read prevents all writes");
}

static void transferFailures(void)
{
    FUNCTION f;
    RDCU_PSW_IO io;
    RDCU_PSW_STATE s;
    RDCU_U32 why;
    unsigned i;

    for (i = 0; i < 6; i++) {
        init(&f, &io, &s);
        switch (i) {
        case 0: f.WriteFault[0].Moved = 2; break;
        case 1: f.WriteFault[0].Status = RDCU_E_IO; break;
        case 2: f.WriteFault[0].Drop = 1; break;
        case 3: readFault(&f, USB3, 1, RDCU_E_IO, 0); break;
        case 4: f.WriteFault[0].Moved = 0; break;
        case 5: f.WriteFault[0].Status = RDCU_E_PCI_UNCOUNTED; break;
        }
        CHECK(RdcuPswApply(&io, &s, &why) == RDCU_E_IO &&
              why == RDCU_PSW_MUTATION && !s.Active && !s.Pending,
              "bad write count, status or readback fails apply");
        CHECK(CFG(f, USB3) == 0x40000005UL && CFG(f, USB2) == 0x200000A0UL,
              "failed write or verification preserves original routes");
        CHECK(!f.Trace[11].Write && f.Trace[11].Offset == USB3,
              "readback follows even a failed or short dispatch");
        if (f.Writes > 1) {
            CHECK(writeAt(&f, 1)->Offset == USB3, "no second route after failed first write");
        }
    }

    init(&f, &io, &s);
    f.WriteFault[0].Moved = 2;
    readFault(&f, USB3, 1, RDCU_E_GONE, 0);
    CHECK(RdcuPswApply(&io, &s, &why) == RDCU_E_GONE &&
          why == RDCU_PSW_GONE && f.Writes == 1 && f.Accesses == 12 &&
          !s.Pending && !s.Active, "loss on failed dispatch readback ends PCI access");

    init(&f, &io, &s);
    f.WriteFault[0].Status = RDCU_E_PCI_UNCOUNTED;
    f.WriteFault[0].Moved = 0;
    CHECK(RdcuPswApply(&io, &s, NULL) == RDCU_OK && s.Active && f.Writes == 2,
          "verified explicitly uncounted write is accepted");

    init(&f, &io, &s);
    f.WriteFault[1].Status = RDCU_E_IO;
    f.WriteFault[1].Drop = 1;
    CHECK(RdcuPswApply(&io, &s, NULL) == RDCU_E_IO && !s.Pending &&
          f.Writes == 3 && writeAt(&f, 2)->Offset == USB3 &&
          CFG(f, USB3) == 0x40000005UL, "partial apply rolls back its first write");

    init(&f, &io, &s);
    f.WriteFault[1].Status = RDCU_E_IO;
    f.WriteFault[1].Drop = 1;
    f.WriteFault[2].Drop = 1;
    CHECK(RdcuPswApply(&io, &s, &why) == RDCU_E_FAILED &&
          why == RDCU_PSW_RESTORE && s.Pending, "failed rollback retains obligation");
    i = f.Accesses;
    CHECK(RdcuPswApply(&io, &s, NULL) == RDCU_E_FAILED && f.Accesses == i,
          "fresh apply refused while rollback pending");
    CHECK(RdcuPswRestore(&io, &s, NULL) == RDCU_OK && !s.Pending &&
          CFG(f, USB3) == 0x40000005UL, "safe rollback retry discharges obligation");
}

static void restoreFailuresAndLoss(void)
{
    FUNCTION f;
    RDCU_PSW_IO io;
    RDCU_PSW_STATE s;
    unsigned i;

    init(&f, &io, &s);
    CHECK(RdcuPswApply(&io, &s, NULL) == RDCU_OK, "prepare restore");
    f.WriteFault[2].Drop = 1;
    CHECK(RdcuPswRestore(&io, &s, NULL) == RDCU_E_IO && s.Pending &&
          f.Writes == 4 && writeAt(&f, 3)->Offset == USB2 &&
          CFG(f, USB2) == 0x200000A0UL, "D0h restore attempted after D8h fails");
    CHECK(RdcuPswRestore(&io, &s, NULL) == RDCU_OK && f.Writes == 5 &&
          writeAt(&f, 4)->Offset == USB3, "retry touches only unresolved register");

    for (i = 0; i < 2; i++) {
        init(&f, &io, &s);
        f.LoseAfterWrites = 1;
        f.ExplicitGone = (int)i;
        CHECK(RdcuPswApply(&io, &s, NULL) == RDCU_E_GONE && f.Writes == 1 &&
              !s.Pending && !s.Active, "loss between route registers ends writes");
        CHECK(RdcuPswRestore(&io, &s, NULL) == RDCU_OK && f.Writes == 1,
              "gone instance has no retry writes");
    }

    init(&f, &io, &s);
    CHECK(RdcuPswApply(&io, &s, NULL) == RDCU_OK, "prepare identity error");
    CFG(f, SUBSYS) = ONES;
    CHECK(RdcuPswRestore(&io, &s, NULL) == RDCU_E_IO && s.Pending && f.Writes == 2,
          "all-ones subsystem is uncertainty, not disappearance");
    CFG(f, SUBSYS) = 0x00128086UL;
    CHECK(RdcuPswRestore(&io, &s, NULL) == RDCU_E_IO && s.Pending && f.Writes == 2,
          "changed identity cannot receive restoration writes");
    CFG(f, SUBSYS) = 0x00118086UL;
    readFault(&f, USB3, 2, RDCU_E_IO, 0);
    CHECK(RdcuPswRestore(&io, &s, NULL) == RDCU_E_IO && s.Pending &&
          f.Writes == 3 && writeAt(&f, 2)->Offset == USB2,
          "failed route read is not gone and stops only its register");
    f.Gone = 1;
    CHECK(RdcuPswRestore(&io, &s, NULL) == RDCU_E_GONE && !s.Pending && f.Writes == 3,
          "all-ones vendor read discards unresolved obligation without writing");
}

static void instancesAndResume(void)
{
    FUNCTION a, b;
    RDCU_PSW_IO aIo, bIo;
    RDCU_PSW_STATE aState, bState;
    RDCU_U32 why;

    init(&a, &aIo, &aState);
    init(&b, &bIo, &bState);
    CFG(b, USB3) = 0x20000003UL;
    CFG(b, USB2) = 0x40000050UL;
    CHECK(RdcuPswApply(&aIo, &aState, NULL) == RDCU_OK &&
          RdcuPswApply(&bIo, &bState, NULL) == RDCU_OK, "two active functions");
    CFG(a, USB3) = 0x10000002UL;
    CFG(a, USB2) = 0x08000000UL;
    CHECK(RdcuPswReapply(&aIo, &aState, NULL) == RDCU_OK && a.Writes == 4 &&
          CFG(a, USB3) == 0x1000000FUL && CFG(a, USB2) == 0x080000F0UL,
          "reapply uses current routes and latched masks");
    CFG(a, USB2MASK) = 0x70UL;
    CHECK(RdcuPswReapply(&aIo, &aState, &why) == RDCU_E_IO &&
          why == RDCU_PSW_MASK_CHANGED && a.Writes == 4 && aState.Pending,
          "changed mask refuses reapply without losing original obligation");
    CHECK(RdcuPswRestore(&aIo, &aState, NULL) == RDCU_OK &&
          RdcuPswRestore(&bIo, &bState, NULL) == RDCU_OK &&
          CFG(a, USB3) == 0x10000005UL && CFG(a, USB2) == 0x080000A0UL &&
          CFG(b, USB3) == 0x20000003UL && CFG(b, USB2) == 0x40000050UL,
          "independent baselines survive resume and restore");
    CHECK(RdcuPswApply(&aIo, &aState, NULL) == RDCU_OK && aState.Usb2Mask == 0x70UL,
          "next apply takes a new baseline");

    init(&a, &aIo, &aState);
    CFG(a, USB3) |= CFG(a, USB3MASK);
    CHECK(RdcuPswApply(&aIo, &aState, NULL) == RDCU_OK && a.Writes == 1,
          "only USB2 dispatches on first apply");
    CFG(a, USB3) = 0;
    CHECK(RdcuPswReapply(&aIo, &aState, NULL) == RDCU_OK && a.Writes == 2 &&
          writeAt(&a, 1)->Offset == USB3, "resume can add a restoration obligation");
    CHECK(RdcuPswRestore(&aIo, &aState, NULL) == RDCU_OK && a.Writes == 3 &&
          writeAt(&a, 2)->Offset == USB2, "matching restore discharges without writing");
}

int main(void)
{
    gates();
    orderAndMerge();
    exactOnesAndIdentity();
    transferFailures();
    restoreFailuresAndLoss();
    instancesAndResume();
    puts("rdcupsw: PASS");
    return 0;
}
