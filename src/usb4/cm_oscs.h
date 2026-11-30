/*
 * cm_oscs.h - the SMBIOS half of the ASM4242 handover's known-board route:
 * the SMBIOS identity decoded from a system's raw SMBIOS tables (however
 * its host found them: rdc-usb-windows by WMI or the firmware table
 * interface, rdc-usb-dos from memory), the hash of its strings and the
 * match against the profiles of boards read on a bench. Its lines are
 * xHCI98's cm_oscp.h's, placed here by scripts/arrival/oscp-ranges.json
 * (design record 0064, section 4); the NT route's half, the WMI node
 * reader among it, is rdc-usb-windows's cm_oscp.h. Host-tested in
 * tests/xhci98/test_cm_oscs.c.
 *
 * No kit or system header. C89, no allocation, no lock. Context: any.
 */

#ifndef CM_OSCS_H
#define CM_OSCS_H

#include "rdcutypes.h"

/* Reasons, the first refusal (logged as they are; 1 to 5 are the WMI node
 * reader's, rdc-usb-windows's). */
#define CM_OSCP_OK              0UL
#define CM_OSCP_WNODE_SHORT     1UL   /* a node's header or size outside   */
#define CM_OSCP_WNODE_LINK      2UL   /* a next offset backward or outside */
#define CM_OSCP_WNODE_COUNT     3UL   /* not exactly one instance          */
#define CM_OSCP_WNODE_DATA      4UL   /* the instance's data outside       */
#define CM_OSCP_RAW_LENGTH      5UL   /* the raw block's length outside    */
#define CM_OSCP_SM_STRUCT       6UL   /* a structure outside the tables    */
#define CM_OSCP_SM_FIELD        7UL   /* a field read past its length      */
#define CM_OSCP_SM_STRINGS      8UL   /* a string set not ended inside     */
#define CM_OSCP_SM_INDEX        9UL   /* a string index 0 or past the set  */
#define CM_OSCP_SM_LONG         10UL  /* a string longer than 64 bytes     */
#define CM_OSCP_SM_TWICE        11UL  /* type 0 or type 2 twice            */
#define CM_OSCP_SM_MISSING      12UL  /* type 0 or type 2 absent           */

/* The identity's SMBIOS part: each string as CmOscpHash gives it. */
typedef struct _CM_OSCP_SMBIOS {
    ULONG BiosVendor;       /* type 0, offset 04h: matched              */
    ULONG BiosVersion;      /* type 0, offset 05h: logged only          */
    ULONG BiosDate;         /* type 0, offset 08h: logged only          */
    ULONG BoardMaker;       /* type 2, offset 04h: matched              */
    ULONG BoardProduct;     /* type 2, offset 05h: matched              */
} CM_OSCP_SMBIOS;

/* The identity's PCI part: vendor in bits 15:0, device in 31:16. */
typedef struct _CM_OSCP_PCI {
    ULONG RootId;           /* the root port above the switch           */
    ULONG UspId;            /* the switch's upstream port               */
    ULONG DspId;            /* the downstream port above the NHI        */
    ULONG NhiId;            /* the NHI                                  */
    ULONG NhiSubsystem;     /* the NHI's dword 2Ch                      */
} CM_OSCP_PCI;

typedef struct _CM_OSCP_PROFILE {
    CM_OSCP_PCI Pci;
    ULONG BiosVendor;
    ULONG BoardMaker;
    ULONG BoardProduct;
    ULONG Data;             /* the handover's data byte                 */
} CM_OSCP_PROFILE;

/* FNV-1a, 32 bits, of `n` bytes with leading and trailing spaces left
 * out (case kept). */
ULONG CmOscpHash(const UCHAR *s, ULONG n);

/*
 * The identity in the raw SMBIOS tables (`t`, `len` bytes, the structures
 * alone): type 0 and type 2 each exactly once, every field read inside
 * its structure's formatted length, every string index inside its set,
 * every string at most 64 bytes.
 */
ULONG CmOscpSmbios(const UCHAR *t, ULONG len, CM_OSCP_SMBIOS *out);

/* The profiles read on a bench (cm_oscs.c); the qemu flavour and a host
 * test without CM_OSCP_RELEASE add the emulator's. */
extern const CM_OSCP_PROFILE CmOscpProfiles[];
extern const ULONG CmOscpProfileCount;

/* The index + 1 of the profile both parts equal, or 0 (unknown); the
 * profile's data byte in *data. */
ULONG CmOscpMatch(const CM_OSCP_PCI *pci, const CM_OSCP_SMBIOS *sm,
                  PULONG data);

#endif /* CM_OSCS_H */
