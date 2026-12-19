/* Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng. */

#include <stdio.h>
#include <string.h>
#include "fakehost.h"
#include "usbhsvc.h"
#include "qfake_uhci.h"
#include "qfake_ohci.h"
#include "qfake_ehci.h"

static RDCU_U32 Td[4][8];
static int Fail;

#define CHECK(c) do { if (!(c)) { puts("FAIL: " #c); Fail = 1; } } while (0)

static volatile RDCU_U32 *Map(void *context, RDCU_U32 phys)
{
    (void)context;
    if (phys < 0x20 || phys > 0x80 || (phys & 31))
        return 0;
    return Td[(phys >> 5) - 1];
}

static void Uhci(void)
{
    QFAKE_UHCI u;
    RDCU_U32 qh[2] = { 1, 0x20 };

    memset(&u, 0, sizeof(u));
    memset(Td, 0, sizeof(Td));
    u.Map = Map;
    u.Qh = qh;
    u.Linked = 1;
    Td[0][0] = 0x40;
    Td[0][1] = 0x20800000UL;
    Td[0][2] = (7UL << 21) | 0x69;
    Td[1][0] = 1;
    Td[1][1] = 0x00800000UL;
    CHECK(QfakeUhciFetch(&u));
    QfakeUhciStatus(&u, 3, 0);
    CHECK(!QfakeUhciElement(&u) && qh[1] == 0x20);
    Td[0][1] = 0x00800000UL;
    CHECK(QfakeUhciFetch(&u));
    QfakeUhciStatus(&u, 8, 0);
    CHECK(qh[1] == 0x20 && (Td[0][1] & 0x00800000UL) == 0);
    qh[1] = 1;
    CHECK(!QfakeUhciElement(&u) && qh[1] == 0x40);
    CHECK(Td[1][1] & 0x00800000UL);
    if (QfakeUhciFetch(&u)) {
        QfakeUhciStatus(&u, 1, 0);
        CHECK(!QfakeUhciElement(&u) && qh[1] == 1);
    } else {
        CHECK(0 && "the next TD must be reachable after write-back");
    }
    qh[1] = 0x20;
    Td[0][1] = Td[1][1] = 0x00800000UL;
    CHECK(QfakeUhciVisit(&u, 2) == 1 && qh[1] == 0x40);
    CHECK(Td[1][1] & 0x00800000UL);
}

static void Ohci(void)
{
    QFAKE_OHCI o;
    RDCU_U32 ed[4] = { (8UL << 16) | (1UL << 11), 0x80, 0x20, 0 };

    memset(&o, 0, sizeof(o));
    memset(Td, 0, sizeof(Td));
    o.Map = Map;
    o.Ed = ed;
    Td[0][1] = 0x1000;
    Td[0][2] = 0x40;
    Td[0][3] = 0x100f;
    Td[1][2] = 0x60;
    Td[2][2] = 0x80;
    CHECK(QfakeOhciPass(&o, 8) == 0);
    QfakeOhciCommand(&o, 4);
    CHECK(QfakeOhciPass(&o, 3) == 3);
    CHECK((ed[2] & ~15UL) == 0x60 && Td[0][2] == 0 && Td[1][2] == 0x20);
    CHECK(QfakeOhciPass(&o, 1) == 1 && (ed[2] & ~15UL) == 0x80);
    CHECK(Td[2][2] == 0x40 && QfakeOhciDone(&o) == 0x60);
    CHECK(QfakeOhciDone(&o) == 0);
    CHECK(QfakeOhciPass(&o, 1) == 0 && !o.BulkFilled);
    ed[2] = 0x60;
    CHECK(QfakeOhciPass(&o, 1) == 0);
    QfakeOhciCommand(&o, 4);
    CHECK(QfakeOhciPass(&o, 1) == 1);

    ed[0] = (8UL << 16) | (2UL << 11);
    ed[2] = 0x20;
    Td[0][1] = 0x1000;
    Td[0][2] = 0x40;
    Td[0][3] = 0x1007;
    o.Condition = 9;
    o.Remaining = 4;
    CHECK(QfakeOhciEdPass(&o, 1) == 1 && (ed[2] & 1));
    CHECK(Td[0][1] == 0x1004 && Td[0][0] >> 28 == 9);
    ed[2] = 0x20;
    Td[0][0] = 0x40000;
    Td[0][1] = 0x1000;
    Td[0][2] = 0x40;
    o.Condition = 9;
    o.Remaining = 4;
    CHECK(QfakeOhciEdPass(&o, 1) == 1 && !(ed[2] & 1));
    CHECK(Td[0][1] == 0x1004 && Td[0][0] >> 28 == 0);
}

static void Ehci(void)
{
    QFAKE_EHCI e;
    RDCU_U32 qh[12] = { 0, 0, 0, 0, 0x20, 1, 0 };

    memset(&e, 0, sizeof(e));
    memset(Td, 0, sizeof(Td));
    e.Map = Map;
    e.Qh = qh;
    e.Linked = 1;
    Td[0][0] = 0x40;
    Td[0][1] = 0x60;
    Td[0][2] = (8UL << 16) | 0x80;
    CHECK(QfakeEhciFetch(&e));
    Td[0][0] = 1;
    Td[0][1] = 1;
    CHECK(QfakeEhciProgress(&e, 2) == 2);
    CHECK(qh[4] == 0x40 && qh[5] == 0x60 &&
          (qh[6] >> 16) == 6 && (Td[0][2] >> 16) == 8);
    QfakeEhciRetire(&e, 1, 0);
    CHECK(qh[4] == 0x60 && (Td[0][2] >> 16) == 6);
    Td[2][2] = 0x40;
    CHECK(!QfakeEhciFetch(&e) && qh[3] == 0x20);
    qh[6] |= 0x40;
    Td[2][2] = 0xc80;
    CHECK(!QfakeEhciFetch(&e) && (Td[2][2] & 0x80));
    qh[6] &= ~0x40UL;
    Td[2][2] = 0x40;
    e.Quirks = QFAKE_EHCI_INACTIVE_COPY | QFAKE_EHCI_HALTED_WRITEBACK;
    CHECK(QfakeEhciFetch(&e) && qh[3] == 0x60 && qh[6] == 0x40);
    Td[2][2] = 0xc80;
    CHECK(!QfakeEhciFetch(&e) && Td[2][2] == 0x40);
    qh[4] = 0x20;
    qh[6] = 0;
    Td[0][0] = 0x40;
    Td[0][1] = 0x61;
    Td[0][2] = (8UL << 16) | 0x80;
    Td[1][2] = 0x80;
    CHECK(QfakeEhciFetch(&e));
    CHECK(QfakeEhciProgress(&e, 2) == 2);
    QfakeEhciRetire(&e, 1, 0);
    CHECK(qh[4] == 0x40 && QfakeEhciFetch(&e) && qh[3] == 0x40);
    QfakeEhciRing(&e);
    CHECK(!QfakeEhciAdvance(&e));
    e.Linked = 0;
    CHECK(QfakeEhciAdvance(&e) && !QfakeEhciAdvance(&e));
}

static void Order(void)
{
    RDCU_HOST host;
    RDCU_TOKEN lock;
    volatile RDCU_U32 words[2] = { 0, 0x40 };
    RDCU_U32 before[2];
    FH_ORDER_SNAPSHOT capture;
    int svc, why;

    FhReset();
    FhHostInit(&host);
    FhSetContext(FH_CTX_WORK);
    CHECK(FhUnlinkUnlocked());
    lock = RdcuSvcCtlLock(&host);
    CHECK(!FhUnlinkUnlocked());
    CHECK(RdcuSvcSleep(&host, 1) == RDCU_WAIT_CANCELLED && host.Sleeps == 0);
    CHECK(FhViolationAt(0, &svc, &why) && svc == FH_SVC_SLEEP && why == FH_WHY_CTL_HELD);

    capture.Words = words;
    capture.Before = before;
    capture.Count = 2;
    capture.Hits = 0;
    FhXchgHook = FhOrderSnapshot;
    FhXchgHookContext = &capture;
    words[0] = 0x60;
    HsOrder();
    words[1] = 0x80;
    CHECK(capture.Hits == 1 && before[0] == 0x60 && before[1] == 0x40);
    FhXchgHook = NULL;
    FhXchgHookContext = NULL;
    RdcuSvcCtlUnlock(&host, lock);
    CHECK(FhUnlinkUnlocked());
}

int main(void)
{
    Uhci();
    Ohci();
    Ehci();
    Order();
    return Fail;
}
