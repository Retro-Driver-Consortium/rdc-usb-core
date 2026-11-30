
/*
 * cm_oscs.c - the SMBIOS half of the ASM4242 handover's known-board route:
 * the SMBIOS identity decoded from a system's raw SMBIOS tables, its hash
 * and the match against the profiles of boards read on a bench. See
 * cm_oscs.h. Its lines are xHCI98's cm_oscp.c's, placed here by
 * scripts/arrival/oscp-ranges.json (design record 0064, section 4); the
 * rest of that file is rdc-usb-windows's, the NT route's half.
 *
 * No kit or system header. C89, no allocation, no lock. Context: any.
 */

#include "cm_oscs.h"

#define CM_OSCP_STR_MAX     64UL

/*
 * The boards read on a bench. Each string is held as its hash
 * (CmOscpHash), so no board is named here.
 *
 * 1. A bench board with an ASM4242: its identity as read by a test image
 *    on Windows 10 x64, the data byte as read on the same board under
 *    98 SE.
 */
const CM_OSCP_PROFILE CmOscpProfiles[] = {
    { { 0x14DB1022UL, 0x24211B21UL, 0x24231B21UL, 0x24251B21UL,
        0x24211B21UL },
      0xE1ADF17FUL, 0xD09C239EUL, 0x1EA8C1BBUL, 0x00UL },
/* An installer compiles this file (rdc-usb-windows's after its pair
 * change, record 0064, section 7; its cm_oscp.c until then) under
 * XHCI_HOST_TEST for its types and with CM_OSCP_RELEASE, so it holds the
 * release driver's profiles alone. */
#if defined(XHCI_FLAVOUR_QEMU) || \
    (defined(XHCI_HOST_TEST) && !defined(CM_OSCP_RELEASE))
    /* The usb4-emu model under q35 (its root port 1B36:000C), given
     * -smbios type=2,manufacturer=usb4-emu,product=asm4242-model, SeaBIOS
     * its BIOS vendor. */
    { { 0x000C1B36UL, 0x24211B21UL, 0x24231B21UL, 0x24251B21UL,
        0x24211B21UL },
      0x107BA1E3UL, 0x3247844BUL, 0xA79C5F6CUL, 0x00UL },
#endif
};
const ULONG CmOscpProfileCount =
    sizeof(CmOscpProfiles) / sizeof(CmOscpProfiles[0]);

/* Context: any; pure, no lock: touches only its arguments. */
ULONG CmOscpHash(const UCHAR *s, ULONG n)
{
    ULONG h;
    ULONG a;
    ULONG b;

    a = 0;
    b = n;
    while (a < b && s[a] == ' ') {
        a++;
    }
    while (b > a && s[b - 1] == ' ') {
        b--;
    }
    h = 0x811C9DC5UL;
    for (; a < b; a++) {
        h ^= s[a];
        h *= 0x01000193UL;
    }
    return h;
}

/* `n` bytes at `off` inside `len`, without wrapping. */
/* Context: any; pure, no lock: touches only its arguments. */
static BOOLEAN cmOscpIn(ULONG off, ULONG n, ULONG len)
{
    return (BOOLEAN)(off <= len && n <= len - off);
}

/*
 * String `index` of the structure at `s` (formatted length `fl`), its
 * string set `setLen` bytes after it: its hash in *h, CM_OSCP_OK.
 */
/* Context: any; pure, no lock: touches only its arguments. */
static ULONG cmOscpString(const UCHAR *s, ULONG fl, ULONG setLen,
                          UCHAR index, PULONG h)
{
    ULONG at;
    ULONG n;
    ULONG k;

    if (index == 0) {
        return CM_OSCP_SM_INDEX;
    }
    at = fl;
    for (k = 1; ; k++) {
        if (at >= fl + setLen || s[at] == 0) {
            return CM_OSCP_SM_INDEX;
        }
        n = 0;
        while (at + n < fl + setLen && s[at + n] != 0) {
            n++;
        }
        if (k == index) {
            *h = CmOscpHash(s + at, n);
            return CM_OSCP_OK;
        }
        at += n + 1UL;
    }
}

/* Every string of the set (`setLen` bytes after the formatted area) at
 * most CM_OSCP_STR_MAX bytes. */
/* Context: any; pure, no lock: touches only its arguments. */
static BOOLEAN cmOscpSetShort(const UCHAR *s, ULONG fl, ULONG setLen)
{
    ULONG at;
    ULONG n;

    at = fl;
    n = 0;
    while (at < fl + setLen) {
        if (s[at] == 0) {
            n = 0;
        } else if (++n > CM_OSCP_STR_MAX) {
            return FALSE;
        }
        at++;
    }
    return TRUE;
}

/* Context: any; pure, no lock: touches only its arguments. */
ULONG CmOscpSmbios(const UCHAR *t, ULONG len, CM_OSCP_SMBIOS *out)
{
    ULONG at;
    ULONG fl;
    ULONG set;
    ULONG seen0;
    ULONG seen2;
    ULONG r;
    UCHAR type;
    const UCHAR *s;

    at = 0;
    seen0 = 0;
    seen2 = 0;
    out->BiosVendor = 0;
    out->BiosVersion = 0;
    out->BiosDate = 0;
    out->BoardMaker = 0;
    out->BoardProduct = 0;
    while (at < len) {
        if (!cmOscpIn(at, 4UL, len)) {
            return CM_OSCP_SM_STRUCT;
        }
        s = t + at;
        type = s[0];
        fl = s[1];
        if (fl < 4UL || !cmOscpIn(at, fl, len)) {
            return CM_OSCP_SM_STRUCT;
        }
        /* The string set: up to and including the double NUL. */
        set = 0;
        for (;;) {
            if (!cmOscpIn(at + fl, set + 2UL, len)) {
                return CM_OSCP_SM_STRINGS;
            }
            if (s[fl + set] == 0 && s[fl + set + 1] == 0) {
                break;
            }
            set++;
        }
        if (type == 0) {
            if (seen0++ != 0) {
                return CM_OSCP_SM_TWICE;
            }
            if (fl < 9UL) {
                return CM_OSCP_SM_FIELD;
            }
            if (!cmOscpSetShort(s, fl, set + 1UL)) {
                return CM_OSCP_SM_LONG;
            }
            r = cmOscpString(s, fl, set + 1UL, s[4], &out->BiosVendor);
            if (r == CM_OSCP_OK) {
                r = cmOscpString(s, fl, set + 1UL, s[5], &out->BiosVersion);
            }
            if (r == CM_OSCP_OK) {
                r = cmOscpString(s, fl, set + 1UL, s[8], &out->BiosDate);
            }
            if (r != CM_OSCP_OK) {
                return r;
            }
        } else if (type == 2) {
            if (seen2++ != 0) {
                return CM_OSCP_SM_TWICE;
            }
            if (fl < 6UL) {
                return CM_OSCP_SM_FIELD;
            }
            if (!cmOscpSetShort(s, fl, set + 1UL)) {
                return CM_OSCP_SM_LONG;
            }
            r = cmOscpString(s, fl, set + 1UL, s[4], &out->BoardMaker);
            if (r == CM_OSCP_OK) {
                r = cmOscpString(s, fl, set + 1UL, s[5], &out->BoardProduct);
            }
            if (r != CM_OSCP_OK) {
                return r;
            }
        } else if (type == 127) {
            break;
        }
        at += fl + set + 2UL;
    }
    if (seen0 != 1 || seen2 != 1) {
        return CM_OSCP_SM_MISSING;
    }
    return CM_OSCP_OK;
}

/* Context: any; pure, no lock: touches only its arguments and the
 * constant profiles. */
ULONG CmOscpMatch(const CM_OSCP_PCI *pci, const CM_OSCP_SMBIOS *sm,
                  PULONG data)
{
    ULONG i;
    const CM_OSCP_PROFILE *p;

    for (i = 0; i < CmOscpProfileCount; i++) {
        p = &CmOscpProfiles[i];
        if (p->Pci.RootId == pci->RootId && p->Pci.UspId == pci->UspId &&
            p->Pci.DspId == pci->DspId && p->Pci.NhiId == pci->NhiId &&
            p->Pci.NhiSubsystem == pci->NhiSubsystem &&
            p->BiosVendor == sm->BiosVendor &&
            p->BoardMaker == sm->BoardMaker &&
            p->BoardProduct == sm->BoardProduct) {
            *data = p->Data;
            return i + 1UL;
        }
    }
    return 0;
}
