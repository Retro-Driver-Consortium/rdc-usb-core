/*
 * test_xhcicap.c - host-side unit tests for xhcicap.c: the DPMI helpers,
 * BAR0 mapping, Tier B capability reads and the companion-port pairing.
 *
 * Why this exists: no QEMU case reaches most of this. SeaBIOS always leaves
 * MSE set and the BAR assigned, so xhci_map() takes its success path and
 * none of its refusals run; qemu-xhci's HCSPARAMS1 names 8 ports, so the
 * MaxPorts clamp never fires; and its two protocol capabilities pair
 * cleanly, so the "USB3 without a companion" and "more USB3 than USB2"
 * shapes never execute. The DPMI register packing (map, unmap, the
 * conventional-memory allocator and its protect/free book-keeping) runs
 * first here, against the real functions with int386() captured.
 *
 * What is not reachable on a host: the actual DPMI interrupt (int386() is
 * stubbed, so nothing enters DOS), and the real BAR0 MMIO window, which a
 * checked 64 KB fake stands in for. Those are the tool's DOS/MMIO half and
 * are exercised on hardware and in QEMU, not here.
 *
 * Build and run:  test\run-host-tests.cmd
 * Exit code = number of failed checks (0 = pass).
 *
 * C89, no framework. qprintf is captured (mmiodiag.c's xcap_walk and
 * xhci_read_caps print through it).
 */

#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <i86.h>
#include "../qual.h"

static char out[8192];
static int failures;
static int checks;

void qprintf(const char *fmt, ...)
{
    va_list ap;
    size_t used;

    used = strlen(out);
    va_start(ap, fmt);
    vsprintf(out + used, fmt, ap);
    va_end(ap);
}

#define CHECK(cond, what) check_impl((cond), (what), __LINE__)

static void check_impl(int cond, const char *what, int line)
{
    checks++;
    if (!cond) {
        failures++;
        printf("FAIL line %d: %s\n", line, what);
        printf("  output was: %s", out[0] ? out : "(empty)\n");
    }
}

static int has(const char *needle)
{
    return strstr(out, needle) != 0;
}

/* ------------------------------------------------------------------ */
/* The fake DPMI and the fake BAR window                               */
/* ------------------------------------------------------------------ */

/* BAR_MAP_SIZE in xhcicap.c is 64 KB; the window is the tool's own size. */
static u32 fbar[0x4000];

/* int386() is the one DOS entry point xhcicap.c uses. The registers of the
 * last call are recorded, and the answers the tests want are set through
 * the flags below. */
static unsigned last_ax, last_bx, last_cx, last_dx, last_si, last_di;
static int int386_calls;
static int map_cflag;      /* carry out of DPMI 0800h (map physical)      */
static int alloc_cflag;    /* carry out of DPMI 0100h (alloc conventional)*/
static unsigned alloc_seg; /* the segment 0100h answers                   */
static unsigned alloc_sel; /* the selector 0100h answers                  */
static unsigned freed[32];
static int nfreed;

int int386(int intno, const union REGS *in, union REGS *out)
{
    (void)intno;
    int386_calls++;
    last_ax = in->w.ax;
    last_bx = in->w.bx;
    last_cx = in->w.cx;
    last_dx = in->w.dx;
    last_si = in->w.si;
    last_di = in->w.di;
    out->w.cflag = 0;
    out->w.ax = 0;
    out->w.bx = 0;
    out->w.cx = 0;
    out->w.dx = 0;
    out->w.si = 0;
    out->w.di = 0;
    if (last_ax == 0x0800) {
        if (map_cflag) {
            out->w.cflag = 1;
            return 0;
        }
        out->w.bx = (unsigned short)((u32)fbar >> 16);
        out->w.cx = (unsigned short)((u32)fbar & 0xFFFF);
    } else if (last_ax == 0x0100) {
        if (alloc_cflag) {
            out->w.cflag = 1;
            return 0;
        }
        out->w.ax = (unsigned short)alloc_seg;
        out->w.dx = (unsigned short)alloc_sel;
    } else if (last_ax == 0x0101) {
        if (nfreed < (int)(sizeof(freed) / sizeof(freed[0])))
            freed[nfreed++] = last_dx;
    }
    return 0;
}

static void fzero(void)
{
    memset(fbar, 0, sizeof(fbar));
}

static void fput(u32 off, u32 v)
{
    fbar[off >> 2] = v;
}

/* ------------------------------------------------------------------ */
/* The DPMI helpers                                                     */
/* ------------------------------------------------------------------ */

static void test_dpmi_map_phys(void)
{
    void *lin;

    int386_calls = 0;
    map_cflag = 0;
    lin = dpmi_map_phys(0xFEBF0000UL, 0x10000UL);
    CHECK(int386_calls == 1, "map: one DPMI call");
    CHECK(last_ax == 0x0800, "map: AX=0800h");
    CHECK(last_bx == 0xFEBF, "map: physical high word in BX");
    CHECK(last_cx == 0x0000, "map: physical low word in CX");
    CHECK(last_si == 0x0001, "map: size high word in SI");
    CHECK(last_di == 0x0000, "map: size low word in DI");
    CHECK(lin == (void *)fbar, "map: the flat linear address returned");

    int386_calls = 0;
    map_cflag = 1;
    CHECK(dpmi_map_phys(0xFEBF0000UL, 0x10000UL) == 0, "map: carry -> 0");
    CHECK(int386_calls == 1, "map: one call even when refused");
    map_cflag = 0;
}

static void test_dpmi_unmap_phys(void)
{
    int386_calls = 0;
    dpmi_unmap_phys(0);
    CHECK(int386_calls == 0, "unmap: a NULL linear is a no-op");

    dpmi_unmap_phys((void *)0x12345678UL);
    CHECK(int386_calls == 1 && last_ax == 0x0801, "unmap: AX=0801h");
    CHECK(last_bx == 0x1234 && last_cx == 0x5678,
          "unmap: the linear packed in BX:CX");
}

static void test_dos_blocks(void)
{
    u32 phys;
    int i;
    int base;

    alloc_cflag = 0;
    nfreed = 0;

    /* The paragraph count is (bytes + 15) >> 4. */
    alloc_seg = 0x7000;
    alloc_sel = 0x0001;
    (void)dos_alloc(1, &phys);
    CHECK(last_bx == 1, "1 byte allocates 1 paragraph");
    (void)dos_alloc(16, &phys);
    CHECK(last_bx == 1, "16 bytes allocate 1 paragraph");
    (void)dos_alloc(17, &phys);
    CHECK(last_bx == 2, "17 bytes round up to 2 paragraphs");
    dos_free_all();
    CHECK(nfreed == 3, "free_all gave the three blocks back");
    base = nfreed;

    /* Conventional memory is identity-mapped: linear == physical. */
    alloc_seg = 0x8123;
    alloc_sel = 0x00A0;
    {
        void *p = dos_alloc(0x1000, &phys);

        CHECK(p == (void *)0x81230UL && phys == 0x81230UL,
              "linear address is the physical address");
        dos_free_last();
        CHECK(nfreed == base + 1 && freed[base] == 0x00A0,
              "free_last gives back the most recent selector");
    }

    /* A refused allocation returns 0 and keeps no selector. */
    alloc_cflag = 1;
    CHECK(dos_alloc(0x1000, &phys) == 0, "a refused allocation returns 0");
    dos_free_last();
    CHECK(nfreed == base + 1, "the refused block was never kept");
    alloc_cflag = 0;

    /* The 24-block cap, and the protected mark free_all honours. */
    {
        int ok = 0;

        for (i = 0; i < 24; i++) {
            alloc_seg = 0x2000 + (unsigned)i;
            alloc_sel = 0x0100 + (unsigned)i;
            if (dos_alloc(16, &phys) == 0)
                break;
            ok++;
        }
        CHECK(ok == 24, "24 conventional blocks can be held at once");
        CHECK(dos_alloc(16, &phys) == 0, "the 25th is refused");
        dos_protect_all();
        dos_free_all();
        CHECK(nfreed == base + 1, "free_all keeps the protected blocks");
        dos_free_last();
        CHECK(nfreed == base + 1, "and free_last keeps them too");
    }
}

/* ------------------------------------------------------------------ */
/* Companion-port pairing (xhci_classify_ports)                        */
/* ------------------------------------------------------------------ */

static CTRL xc;

static void xreset(void)
{
    memset(&xc, 0, sizeof(xc));
}

static void xadd(u8 major, u8 portoff, u8 portcnt)
{
    PROTOCAP *pr = &xc.proto[xc.nproto++];

    pr->major = major;
    pr->minor = 0;
    pr->portoff = portoff;
    pr->portcnt = portcnt;
}

static void test_classify_none(void)
{
    xreset();
    xhci_classify_ports(&xc);
    CHECK(xc.usb2_ports == 0, "no protocol: no USB2 ports");
    CHECK(xc.portclass[1] == PC_NONE, "no protocol: every port unclassified");
}

static void test_classify_usb2_only(void)
{
    xreset();
    xadd(2, 1, 4);
    xhci_classify_ports(&xc);
    CHECK(xc.usb2_ports == 4, "USB2-only: four ports counted");
    CHECK(xc.portclass[1] == PC_USB2_ONLY &&
          xc.portclass[4] == PC_USB2_ONLY, "USB2-only: ports 1-4 named");
    CHECK(xc.portclass[5] == PC_NONE, "USB2-only: nothing past the range");
}

static void test_classify_usb3_only(void)
{
    xreset();
    xadd(3, 5, 2);
    xhci_classify_ports(&xc);
    CHECK(xc.usb2_ports == 0, "USB3-only: no USB2 ports");
    CHECK(xc.portclass[5] == PC_USB3_ORPHAN &&
          xc.portclass[6] == PC_USB3_ORPHAN, "USB3-only: the ports are orphans");
}

static void test_classify_pairing(void)
{
    /* P >= Q: the last Q USB2 ports pair with the Q USB3 ports in order. */
    xreset();
    xadd(2, 1, 4);
    xadd(3, 5, 2);
    xhci_classify_ports(&xc);
    CHECK(xc.usb2_ports == 4, "pairing: all four USB2 ports still counted");
    CHECK(xc.portclass[1] == PC_USB2_ONLY &&
          xc.portclass[2] == PC_USB2_ONLY, "pairing: the first two stay USB2-only");
    CHECK(xc.portclass[3] == PC_USB2_PAIRED &&
          xc.portclass[4] == PC_USB2_PAIRED, "pairing: the last two pair");
    CHECK(xc.portclass[5] == PC_USB3_PAIRED &&
          xc.portclass[6] == PC_USB3_PAIRED, "pairing: the USB3 ports pair");

    /* P < Q: no pairing, the extra USB3 ports stay orphans. */
    xreset();
    xadd(2, 1, 2);
    xadd(3, 5, 4);
    xhci_classify_ports(&xc);
    CHECK(xc.usb2_ports == 2, "P<Q: only the USB2 ports counted");
    CHECK(xc.portclass[1] == PC_USB2_ONLY &&
          xc.portclass[2] == PC_USB2_ONLY, "P<Q: the USB2 ports stay USB2-only");
    CHECK(xc.portclass[5] == PC_USB3_ORPHAN &&
          xc.portclass[8] == PC_USB3_ORPHAN, "P<Q: the USB3 ports are orphans");
}

static void test_classify_edges(void)
{
    /* A portoff of 0 names no port; the range is clamped at MAX_PORTS. */
    xreset();
    xadd(2, 0, 2);
    xhci_classify_ports(&xc);
    CHECK(xc.portclass[0] == PC_NONE, "port 0 is never classified");
    CHECK(xc.portclass[1] == PC_USB2_ONLY, "but port 1 still is");

    xreset();
    xadd(2, 63, 4);
    xhci_classify_ports(&xc);
    CHECK(xc.portclass[63] == PC_USB2_ONLY &&
          xc.portclass[64] == PC_USB2_ONLY, "ports 63-64 classified");
    CHECK(xc.portclass[62] == PC_NONE, "port 62 is not");
    CHECK(xc.usb2_ports == 2, "only the two ports inside the range counted");
}

/* ------------------------------------------------------------------ */
/* BAR0 mapping (xhci_map)                                             */
/* ------------------------------------------------------------------ */

static void mreset(void)
{
    xreset();
    xc.pci.bar_lo = 0xFEBF0000UL;
    xc.pci.bar_phys = 0xFEBF0000UL;
    xc.pci.bar_hi = 0;
}

static void test_map_refusals(void)
{
    /* Above 4 GB, or unassigned: refused before anything is touched. */
    mreset();
    xc.pci.bar_hi = 1;
    CHECK(xhci_map(&xc) == 0 && xc.mmio_ok == 0, "a BAR above 4 GB is refused");

    mreset();
    xc.pci.bar_phys = 0;
    CHECK(xhci_map(&xc) == 0, "an unassigned BAR is refused");

    /* Bit 0 set: an I/O BAR, never mapped as memory. */
    mreset();
    xc.pci.bar_lo = 0x0000E001UL;
    xc.pci.bar_phys = 0x0000E000UL;
    CHECK(xhci_map(&xc) == 0, "an I/O-space BAR is refused");
    CHECK(xc.pci.mmio_reason != 0 &&
          strstr(xc.pci.mmio_reason, "I/O space") != 0,
          "and named as such");

    /* DPMI would not map: refused with no window. */
    mreset();
    map_cflag = 1;
    CHECK(xhci_map(&xc) == 0, "a refused mapping is refused");
    map_cflag = 0;
}

static void test_map_bad_registers(void)
{
    /* The first dword reads all ones: not decoding. */
    mreset();
    fzero();
    fput(0x00, 0xFFFFFFFFUL);
    int386_calls = 0;
    CHECK(xhci_map(&xc) == 0, "an all-ones CAPLENGTH word is refused");
    CHECK(int386_calls == 2, "the failed window is unmapped");
    CHECK(xc.base == 0, "and the base is cleared");

    /* CAPLENGTH 0, or HCIVERSION below 0.90: not an xHCI register block. */
    mreset();
    fzero();
    fput(0x00, 0x01100000UL);   /* CAPLENGTH 0, HCIVERSION 1.10 */
    CHECK(xhci_map(&xc) == 0, "CAPLENGTH 0 is refused");
    CHECK(xc.pci.mmio_reason != 0 &&
          strstr(xc.pci.mmio_reason, "CAPLENGTH") != 0, "and named");

    mreset();
    fzero();
    fput(0x00, 0x00800020UL);   /* CAPLENGTH 20h, HCIVERSION 0.80 */
    CHECK(xhci_map(&xc) == 0, "HCIVERSION below 0.90 is refused");
    CHECK(xc.pci.mmio_reason != 0 &&
          strstr(xc.pci.mmio_reason, "below 0.90") != 0, "and named");

    /* Each of the structural dwords reads all ones. */
    mreset();
    fzero();
    fput(0x00, 0x01100020UL);
    fput(0x04, 0xFFFFFFFFUL);
    CHECK(xhci_map(&xc) == 0, "an all-ones HCSPARAMS1 is refused");

    mreset();
    fzero();
    fput(0x00, 0x01100020UL);
    fput(0x08, 0xFFFFFFFFUL);
    CHECK(xhci_map(&xc) == 0, "an all-ones HCSPARAMS2 is refused");

    mreset();
    fzero();
    fput(0x00, 0x01100020UL);
    fput(0x0C, 0xFFFFFFFFUL);
    CHECK(xhci_map(&xc) == 0, "an all-ones HCSPARAMS3 is refused");

    mreset();
    fzero();
    fput(0x00, 0x01100020UL);
    fput(0x10, 0xFFFFFFFFUL);
    CHECK(xhci_map(&xc) == 0, "an all-ones HCCPARAMS1 is refused");

    mreset();
    fzero();
    fput(0x00, 0x01100020UL);
    fput(0x14, 0xFFFFFFFFUL);
    CHECK(xhci_map(&xc) == 0, "an all-ones DBOFF is refused");

    mreset();
    fzero();
    fput(0x00, 0x01100020UL);
    fput(0x18, 0xFFFFFFFFUL);
    CHECK(xhci_map(&xc) == 0, "an all-ones RTSOFF is refused");
}

static void test_map_zero_offsets(void)
{
    mreset();
    fzero();
    fput(0x00, 0x01100020UL);
    fput(0x04, 0x00000003UL);   /* 3 slots: doorbell array is 16 bytes */
    fput(0x14, 0x00001000UL);   /* DBOFF valid */
    fput(0x18, 0x00000000UL);   /* RTSOFF 0 */
    CHECK(xhci_map(&xc) == 0, "RTSOFF 0 is refused");
    CHECK(xc.pci.mmio_reason != 0 &&
          strstr(xc.pci.mmio_reason, "RTSOFF or DBOFF is zero") != 0,
          "and named as the controller's own fault");

    mreset();
    fzero();
    fput(0x00, 0x01100020UL);
    fput(0x04, 0x00000003UL);
    fput(0x14, 0x00000000UL);   /* DBOFF 0 */
    fput(0x18, 0x00001000UL);
    CHECK(xhci_map(&xc) == 0, "DBOFF 0 is refused");
    CHECK(xc.pci.mmio_reason != 0 &&
          strstr(xc.pci.mmio_reason, "RTSOFF or DBOFF is zero") != 0,
          "and named as such");
}

static void test_map_tool_limit(void)
{
    /* Runtime past the fixed window is a tool limit, not dead silicon. */
    mreset();
    fzero();
    fput(0x00, 0x01100020UL);
    fput(0x04, 0x00000003UL);
    fput(0x14, 0x00001000UL);   /* DBOFF inside the window */
    fput(0x18, 0x0000FFE0UL);   /* RTSOFF outside it */
    CHECK(xhci_map(&xc) == 0, "a runtime outside the window is refused");
    CHECK(xc.pci.mmio_tool_limit == 1, "and marked a tool limit");
    CHECK(xc.pci.mmio_reason != 0 &&
          strstr(xc.pci.mmio_reason, "tool limit") != 0, "and named one");

    /* Doorbells past the window: the same tool limit. */
    mreset();
    fzero();
    fput(0x00, 0x01100020UL);
    fput(0x04, 0x00000003UL);   /* 3 slots: 16 bytes of doorbells */
    fput(0x14, 0x0000FFF4UL);   /* DBOFF past BAR_MAP_SIZE - 16 */
    fput(0x18, 0x00001000UL);
    CHECK(xhci_map(&xc) == 0, "doorbells outside the window are refused");
    CHECK(xc.pci.mmio_tool_limit == 1, "and marked a tool limit");
}

static void test_map_success(void)
{
    mreset();
    fzero();
    fput(0x00, 0x01100020UL);   /* CAPLENGTH 20h, HCIVERSION 1.10 */
    fput(0x04, 0x00000003UL);   /* 3 slots */
    fput(0x14, 0x00002000UL);   /* DBOFF */
    fput(0x18, 0x00001000UL);   /* RTSOFF */
    CHECK(xhci_map(&xc) == 1, "a sound block maps");
    CHECK(xc.mmio_ok == 1, "mmio_ok set");
    CHECK(xc.caplength == 0x20 && xc.hciversion == 0x0110,
          "CAPLENGTH and HCIVERSION decoded");
    CHECK(xc.dboff == 0x2000 && xc.rtsoff == 0x1000,
          "DBOFF and RTSOFF kept");
    CHECK(xc.op == (volatile u8 *)fbar + 0x20, "the operational base");
    CHECK(xc.rt == (volatile u8 *)fbar + 0x1000, "the runtime base");
    CHECK(xc.db == (volatile u8 *)fbar + 0x2000, "the doorbell base");
}

/* ------------------------------------------------------------------ */
/* Tier B reads (xhci_read_caps)                                       */
/* ------------------------------------------------------------------ */

static void rsetup(void)
{
    xreset();
    xc.base = (volatile u8 *)fbar;
    xc.op = (volatile u8 *)fbar + 0x20;
    xc.mmio_ok = 1;
    xc.caplength = 0x20;
}

/* xhci_read_caps decodes the fields xhci_map stored (hcs1, hcs2, hcc1),
 * and reads only HCCPARAMS2, PAGESIZE and the extended-capability chain
 * from the window. The fields are set directly here; the window holds the
 * registers it does read. */
static void test_read_caps_decode(void)
{
    rsetup();
    fzero();
    xc.hcs1 = 0x0E001040UL;   /* MaxSlots 64, MaxIntrs 16, MaxPorts 14 */
    xc.hcs2 = 0x10600000UL;   /* sp_hi 3, sp_lo 2 -> Scratchpad 98     */
    xc.hcc1 = 0x0000000DUL;   /* AC64, CSZ 64, PPC, no xECP            */
    fput(0x28, 0x00001000UL); /* PAGESIZE (op + 8)                     */
    CHECK(xhci_read_caps(&xc) == 1, "the reads succeed");
    CHECK(xc.maxslots == 64 && xc.maxintrs == 16 && xc.maxports == 14,
          "MaxSlots, MaxIntrs and MaxPorts decoded");
    CHECK(xc.spbufs == 98, "Max Scratchpad Buffers decoded from both halves");
    CHECK(xc.ac64 == 1 && xc.csz == 64 && xc.ppc == 1, "AC64, CSZ and PPC");
    CHECK(xc.pagesize == 0x1000UL, "PAGESIZE read from the operational base");
    CHECK(xc.xecp_off == 0 && xc.nproto == 0, "no xECP: no capabilities");
}

static void test_read_caps_hcc2(void)
{
    /* The reach of offset 1Ch is CAPLENGTH's, not the version's. */
    rsetup();
    fzero();
    fput(0x1C, 0x00000005UL);   /* FSC 1, CMC 0, U3C 1 */
    (void)xhci_read_caps(&xc);
    CHECK(xc.hcc2_ok == 1 && xc.hcc2 == 0x00000005UL,
          "HCCPARAMS2 read when CAPLENGTH reaches it");
    CHECK(xc.u3c == 1 && xc.cmc == 0 && xc.fsc == 1, "and its bits decoded");

    /* CAPLENGTH short of 20h: not read, and the fields stay cleared. */
    rsetup();
    xc.caplength = 0x10;
    fzero();
    fput(0x1C, 0x00000005UL);
    (void)xhci_read_caps(&xc);
    CHECK(xc.hcc2_ok == 0, "CAPLENGTH short: HCCPARAMS2 not read");

    /* All ones is what an undecoding window answers: not a value. */
    rsetup();
    fzero();
    fput(0x1C, 0xFFFFFFFFUL);
    (void)xhci_read_caps(&xc);
    CHECK(xc.hcc2_ok == 0, "an all-ones HCCPARAMS2 is not a value");
}

static void test_read_caps_clamp(void)
{
    rsetup();
    fzero();
    xc.hcs1 = 0xC8001004UL;   /* MaxSlots 4, MaxIntrs 16, MaxPorts 200 */
    out[0] = '\0';
    (void)xhci_read_caps(&xc);
    CHECK(xc.maxports == MAX_PORTS, "MaxPorts above the array is clamped");
    CHECK(has("NOTE: controller reports 200 ports"), "and said loudly");
}

static void test_read_caps_walk(void)
{
    /* The production walk, through xcap_mmio_rd over the fake window: a
     * legacy-support capability then a USB 2 protocol. */
    rsetup();
    fzero();
    xc.hcc1 = 0x0080000DUL;   /* xECP at 80h dwords = 200h bytes */
    fput(0x200, 0x00000401UL);  /* USB Legacy Support, next 4 dwords */
    fput(0x210, 0x02000002UL);  /* Supported Protocol, USB 2, terminal */
    fput(0x218, 0x00000401UL);  /* ports 1-4, PSIC 0 */
    fput(0x21C, 0x00000000UL);  /* slot type 0 */
    (void)xhci_read_caps(&xc);
    CHECK(xc.legsup_off == 0x200, "USBLEGSUP found in the walk");
    CHECK(xc.nproto == 1 && xc.proto[0].major == 2 &&
          xc.proto[0].portoff == 1 && xc.proto[0].portcnt == 4,
          "the USB 2 protocol decoded");
    CHECK(xc.usb2_ports == 4 && xc.portclass[1] == PC_USB2_ONLY,
          "and classified");

    /* Not reachable before its reads: a dead window returns 0. */
    xreset();
    xc.mmio_ok = 0;
    CHECK(xhci_read_caps(&xc) == 0, "a dead window reads nothing");
}

int main(void)
{
    test_dpmi_map_phys();
    test_dpmi_unmap_phys();
    test_dos_blocks();
    test_classify_none();
    test_classify_usb2_only();
    test_classify_usb3_only();
    test_classify_pairing();
    test_classify_edges();
    test_map_refusals();
    test_map_bad_registers();
    test_map_zero_offsets();
    test_map_tool_limit();
    test_map_success();
    test_read_caps_decode();
    test_read_caps_hcc2();
    test_read_caps_clamp();
    test_read_caps_walk();

    printf("test_xhcicap: %d checks, %d failed\n", checks, failures);
    return failures;
}
