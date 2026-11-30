/*
 * test_cm_oscs.c - the SMBIOS half of the ASM4242 handover's known-board
 * route (src/usb4/cm_oscs.c): the SMBIOS identity, its checks and the
 * profiles' match. Its lines are xHCI98's test_cm_oscp.c's, placed here by
 * scripts/arrival/oscp-ranges.json (design record 0064, section 4); that
 * suite's other cases are rdc-usb-windows's. Made-up strings alone
 * (TESTVND, TESTBRD ...), and the profiles by their hashes.
 */

#include <stdio.h>
#include <string.h>
#include "cm_oscs.h"
#include "test_harness.h"

/* Appends a structure of `type`, formatted length `fl` (its bytes 4 on
 * given by `f`), and the strings (NULL-ended list) at `t` + *at. */
static void add(UCHAR *t, ULONG *at, UCHAR type, UCHAR fl, const UCHAR *f,
                const char *const *str)
{
    ULONG n;

    t[*at] = type;
    t[*at + 1] = fl;
    t[*at + 2] = 0;
    t[*at + 3] = 0;
    if (fl > 4) {
        memcpy(t + *at + 4, f, (size_t)(fl - 4));
    }
    *at += fl;
    if (str == NULL || str[0] == NULL) {
        t[(*at)++] = 0;
        t[(*at)++] = 0;
        return;
    }
    for (; *str != NULL; str++) {
        n = (ULONG)strlen(*str);
        memcpy(t + *at, *str, n + 1);
        *at += n + 1;
    }
    t[(*at)++] = 0;
}

static const char *const s0[] = { "TESTVND", "1.0", "TEST-DATE!", NULL };
static const char *const s2[] = { " TESTMKR ", "TESTBRD", NULL };
static const UCHAR f0[] = { 1, 2, 0, 0, 3 };     /* 04h..08h */
static const UCHAR f2[] = { 1, 2 };              /* 04h..05h */

static ULONG build(UCHAR *t, int variant)
{
    ULONG at;
    UCHAR g[8];

    at = 0;
    add(t, &at, 1, 4, NULL, NULL);
    if (variant == 1) {                 /* a type 0 short of 08h */
        add(t, &at, 0, 8, f0, s0);
    } else {
        add(t, &at, 0, 9, f0, s0);
    }
    if (variant == 2) {                 /* a type 2 short of 05h */
        add(t, &at, 2, 5, f2, s2);
    } else if (variant == 3) {          /* a bad string index */
        g[0] = 1;
        g[1] = 3;
        add(t, &at, 2, 6, g, s2);
    } else if (variant != 4) {          /* 4: no type 2 */
        add(t, &at, 2, 6, f2, s2);
    }
    if (variant == 5) {                 /* a second type 2 */
        add(t, &at, 2, 6, f2, s2);
    }
    add(t, &at, 127, 4, NULL, NULL);
    return at;
}

static void test_smbios(void)
{
    UCHAR t[512];
    CM_OSCP_SMBIOS sm;
    ULONG n;

    n = build(t, 0);
    CHECK_EQ(CmOscpSmbios(t, n, &sm), CM_OSCP_OK, "a whole identity");
    CHECK_EQ(sm.BiosVendor, CmOscpHash((const UCHAR *)"TESTVND", 7), "BIOS vendor");
    CHECK_EQ(sm.BoardMaker, CmOscpHash((const UCHAR *)"TESTMKR", 7), "board maker, spaces trimmed");
    CHECK_EQ(sm.BoardProduct, CmOscpHash((const UCHAR *)"TESTBRD", 7), "board product");
    CHECK_EQ(sm.BiosDate, CmOscpHash((const UCHAR *)"TEST-DATE!", 10), "BIOS date (logged)");
    n = build(t, 1);
    CHECK_EQ(CmOscpSmbios(t, n, &sm), CM_OSCP_SM_FIELD, "type 0 short of the date field");
    n = build(t, 2);
    CHECK_EQ(CmOscpSmbios(t, n, &sm), CM_OSCP_SM_FIELD, "type 2 short of the product field");
    n = build(t, 3);
    CHECK_EQ(CmOscpSmbios(t, n, &sm), CM_OSCP_SM_INDEX, "a string index past the set");
    n = build(t, 4);
    CHECK_EQ(CmOscpSmbios(t, n, &sm), CM_OSCP_SM_MISSING, "no type 2");
    n = build(t, 5);
    CHECK_EQ(CmOscpSmbios(t, n, &sm), CM_OSCP_SM_TWICE, "a second type 2");
    n = build(t, 0);
    CHECK_EQ(CmOscpSmbios(t, n - 7, &sm), CM_OSCP_SM_STRINGS, "a set cut before its end");
    t[1] = 200;
    CHECK_EQ(CmOscpSmbios(t, n, &sm), CM_OSCP_SM_STRUCT, "a length past the end");
    t[1] = 3;
    CHECK_EQ(CmOscpSmbios(t, n, &sm), CM_OSCP_SM_STRUCT, "a length below 4");
    {
        char longs[80];
        const char *ls[2];
        ULONG at;

        memset(longs, 'A', 70);
        longs[70] = 0;
        ls[0] = longs;
        ls[1] = NULL;
        {
            static const char *const one[] = { "TESTMKR", NULL };

            at = 0;
            add(t, &at, 0, 9, f0, s0);
            add(t, &at, 2, 6, f2, one);
            CHECK_EQ(CmOscpSmbios(t, at, &sm), CM_OSCP_SM_INDEX, "the product index past a one-string set");
        }
        {
            UCHAR g[2];

            g[0] = 1;
            g[1] = 1;
            at = 0;
            add(t, &at, 0, 9, f0, s0);
            add(t, &at, 2, 6, g, ls);
            CHECK_EQ(CmOscpSmbios(t, at, &sm), CM_OSCP_SM_LONG, "a string over 64 bytes");
        }
    }
}

/* More vectors: zero indexes, string lengths, type 0's count. */
static void test_smbios2(void)
{
    UCHAR t[512];
    CM_OSCP_SMBIOS sm;
    ULONG at;
    UCHAR g0[5];
    UCHAR g2[2];
    char s64[65];
    char s65[66];
    const char *l2[4];
    int k;

    for (k = 0; k < 5; k++) {
        memcpy(g0, f0, 5);
        memcpy(g2, f2, 2);
        if (k < 3) {
            g0[k == 2 ? 4 : k] = 0;     /* 04h, 05h, 08h */
        } else {
            g2[k - 3] = 0;              /* 04h, 05h */
        }
        at = 0;
        add(t, &at, 0, 9, g0, s0);
        add(t, &at, 2, 6, g2, s2);
        CHECK_EQ(CmOscpSmbios(t, at, &sm), CM_OSCP_SM_INDEX, "a zero string index refused");
    }
    memset(s64, 'B', 64);
    s64[64] = 0;
    memset(s65, 'C', 65);
    s65[65] = 0;
    l2[0] = s64;
    l2[1] = "TESTBRD";
    l2[2] = NULL;
    at = 0;
    add(t, &at, 0, 9, f0, s0);
    add(t, &at, 2, 6, f2, l2);
    CHECK_EQ(CmOscpSmbios(t, at, &sm), CM_OSCP_OK, "a 64-byte string taken");
    l2[0] = s65;
    at = 0;
    add(t, &at, 0, 9, f0, s0);
    add(t, &at, 2, 6, f2, l2);
    CHECK_EQ(CmOscpSmbios(t, at, &sm), CM_OSCP_SM_LONG, "a 65-byte string refused");
    l2[0] = "TESTMKR";
    l2[1] = "TESTBRD";
    l2[2] = s65;
    l2[3] = NULL;
    at = 0;
    add(t, &at, 0, 9, f0, s0);
    add(t, &at, 2, 6, f2, l2);
    CHECK_EQ(CmOscpSmbios(t, at, &sm), CM_OSCP_SM_LONG, "an unread long string refused");
    at = 0;
    add(t, &at, 0, 9, f0, s0);
    add(t, &at, 0, 9, f0, s0);
    add(t, &at, 2, 6, f2, s2);
    CHECK_EQ(CmOscpSmbios(t, at, &sm), CM_OSCP_SM_TWICE, "a second type 0");
    at = 0;
    add(t, &at, 2, 6, f2, s2);
    CHECK_EQ(CmOscpSmbios(t, at, &sm), CM_OSCP_SM_MISSING, "no type 0");
}

static void test_match(void)
{
    CM_OSCP_PCI pci;
    CM_OSCP_SMBIOS sm;
    ULONG data;
    const CM_OSCP_PROFILE *p;

#ifdef CM_OSCP_RELEASE
    CHECK(CmOscpProfileCount == 1, "the bench board alone in the installer's build");
#else
    CHECK(CmOscpProfileCount >= 2, "the bench board and the emulator in the host build");
#endif
    p = &CmOscpProfiles[0];
    pci = p->Pci;
    memset(&sm, 0, sizeof(sm));
    sm.BiosVendor = p->BiosVendor;
    sm.BoardMaker = p->BoardMaker;
    sm.BoardProduct = p->BoardProduct;
    data = 0xFF;
    CHECK_EQ(CmOscpMatch(&pci, &sm, &data), 1UL, "the bench board known");
    CHECK_EQ(data, 0UL, "its data byte");
    sm.BiosVersion = 0x1234;
    CHECK_EQ(CmOscpMatch(&pci, &sm, &data), 1UL, "a BIOS update keeps it known");
    sm.BoardProduct ^= 1;
    CHECK_EQ(CmOscpMatch(&pci, &sm, &data), 0UL, "another product unknown");
    sm.BoardProduct ^= 1;
    sm.BiosVendor ^= 1;
    CHECK_EQ(CmOscpMatch(&pci, &sm, &data), 0UL, "another BIOS vendor unknown");
    sm.BiosVendor ^= 1;
    pci.RootId ^= 0x10000;
    CHECK_EQ(CmOscpMatch(&pci, &sm, &data), 0UL, "another root port unknown");
    pci.RootId ^= 0x10000;
    pci.NhiSubsystem = 0;
    CHECK_EQ(CmOscpMatch(&pci, &sm, &data), 0UL, "another subsystem unknown");
    pci = p->Pci;
    pci.UspId ^= 1;
    CHECK_EQ(CmOscpMatch(&pci, &sm, &data), 0UL, "another upstream port unknown");
    pci = p->Pci;
    pci.DspId ^= 1;
    CHECK_EQ(CmOscpMatch(&pci, &sm, &data), 0UL, "another downstream port unknown");
    pci = p->Pci;
    pci.NhiId ^= 1;
    CHECK_EQ(CmOscpMatch(&pci, &sm, &data), 0UL, "another NHI unknown");
    pci = p->Pci;
    sm.BoardMaker ^= 1;
    CHECK_EQ(CmOscpMatch(&pci, &sm, &data), 0UL, "another board maker unknown");
    sm.BoardMaker ^= 1;
    /* The emulator's identity: its root port 1B36:000C, the ASM4242's
     * three functions, its strings. */
    pci = p->Pci;
    pci.RootId = 0x000C1B36UL;
    sm.BiosVendor = CmOscpHash((const UCHAR *)"SeaBIOS", 7);
    sm.BoardMaker = CmOscpHash((const UCHAR *)"usb4-emu", 8);
    sm.BoardProduct = CmOscpHash((const UCHAR *)"asm4242-model", 13);
#ifdef CM_OSCP_RELEASE
    CHECK_EQ(CmOscpMatch(&pci, &sm, &data), 0UL, "the emulator unknown in the installer's build");
#else
    CHECK_EQ(CmOscpMatch(&pci, &sm, &data), 2UL, "the emulator's identity, by its strings");
#endif
}

int main(void)
{
    test_smbios();
    test_smbios2();
    test_match();
    printf("\n%d checks, %d failures\n", checks, failures);
    return failures;
}
