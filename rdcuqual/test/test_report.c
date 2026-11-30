/*
 * test_report.c - host-side unit tests for report.c: the Tier D
 * per-controller fact sheet (report_controller), the output plumbing it
 * routes through, and the LF->CRLF conversion of the raw-handle log path.
 *
 * Why this exists: report_controller composes quirks.c, route.c, mmiodiag.c
 * and verdict.c into the one sheet a reader studies, and none of its own
 * branches run in the QEMU matrix - the emulated controller is always
 * mapped, its HCIVERSION is 1.00, its CAPLENGTH reaches HCCPARAMS2, its
 * port map pairs cleanly and its devices identify. The below-0.96 and
 * accept-096 lines, the "MMIO not accessible" cut, the unreadable and
 * absent HCCPARAMS2 forms, the unclassified port and the unidentified
 * device have never executed anywhere before this runner.
 *
 * What is not reachable on a host: the DOS console and serial paths. The
 * COM1 UART writes (outp/inp in serial_init/serial_putc), the console
 * pager's getch(), and the real INT 21h handle write (_dos_write) are
 * stubbed; report_controller itself reads no register and calls no DOS
 * service, so it runs whole through report.c's own qprintf into the log the
 * runner opens. The raw-handle path is still exercised: report_open_handle
 * plus the _dos_write stub drives handle_out()'s LF->CRLF conversion.
 *
 * Build and run:  test\run-host-tests.cmd
 * Exit code = number of failed checks (0 = pass).
 *
 * C89, no framework. The DOS entry points above are provided here; the
 * screen, serial and pager themselves are the tool's, not this runner's.
 */

#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "../qual.h"

static char lout[32768];
static int failures;
static int checks;

#define CHECK(cond, what) check_impl((cond), (what), __LINE__)

static void check_impl(int cond, const char *what, int line)
{
    checks++;
    if (!cond) {
        failures++;
        printf("FAIL line %d: %s\n", line, what);
        printf("  output was: %s", lout[0] ? lout : "(empty)\n");
    }
}

static int has(const char *needle)
{
    return strstr(lout, needle) != 0;
}

/* ------------------------------------------------------------------ */
/* The DOS entry points report.c uses, captured on the host             */
/* ------------------------------------------------------------------ */

void outp(int port, int value)
{
    (void)port;
    (void)value;
}

int inp(int port)
{
    (void)port;
    return 0;
}

int getch(void)
{
    return 0;
}

/* The raw-handle write: the bytes handle_out() sends, so the LF->CRLF
 * conversion can be checked. dw_mode 0 answers success, 1 a short write,
 * 2 a DOS error. */
static char dw_buf[256];
static unsigned dw_len;
static unsigned dw_calls;
static int dw_mode;

unsigned _dos_write(int handle, const void *buf, unsigned count,
                    unsigned *written)
{
    (void)handle;
    dw_calls++;
    if (dw_len + count < sizeof(dw_buf)) {
        memcpy(dw_buf + dw_len, buf, count);
        dw_len += count;
    }
    if (dw_mode == 1 && count > 0)
        *written = count - 1;
    else
        *written = count;
    return (dw_mode == 2) ? 1U : 0U;
}

unsigned _dos_close(int handle)
{
    (void)handle;
    return 0U;
}

/* report_controller names a device's speed and class through these two;
 * the runner supplies fixed words so the line's shape is what is checked. */
const char *speed_name_port(CTRL *c, int port, u32 psiv)
{
    (void)c;
    (void)port;
    (void)psiv;
    return "High-Speed (480 Mb/s)";
}

const char *usb_class_name(u8 cls)
{
    (void)cls;
    return "per-interface";
}

/* ------------------------------------------------------------------ */
/* The log the report is read back from                                 */
/* ------------------------------------------------------------------ */

static void read_log(void)
{
    FILE *f = fopen("qrep.log", "rb");
    size_t n;

    lout[0] = '\0';
    if (f != 0) {
        n = fread(lout, 1, sizeof(lout) - 1, f);
        lout[n] = '\0';
        fclose(f);
    }
}

/* Run one controller's report with a fresh log, and read it back. */
static int run_report(CTRL *c, int active)
{
    int opened;

    opened = report_open("qrep.log", 0, 0);
    lout[0] = '\0';
    report_controller(c, active);
    report_close();
    read_log();
    return opened;
}

/* A controller with nothing wrong and nothing to report: no quirks, no PM
 * capability, no routing read, no protocols, no devices, and no active
 * gate. Each test turns on the field it is about. */
static CTRL tc;

static CTRL *base(void)
{
    memset(&tc, 0, sizeof(tc));
    tc.pci.bus = 0;
    tc.pci.dev = 0x14;
    tc.pci.fn = 0;
    tc.pci.vid = 0x1234;
    tc.pci.did = 0x5678;
    tc.pci.rev = 0x21;
    tc.pci.cmd_orig = PCI_CMD_MSE | PCI_CMD_BME;
    tc.pci.ipin = 1;
    tc.pci.iline = 11;
    tc.pci.subsys_vid = 0x17AA;
    tc.pci.subsys_did = 0x5050;
    tc.pci.has_msi = 1;
    tc.pci.has_pcie = 1;
    tc.pci.bar_lo = 0xFEBF0000UL;
    tc.pci.bar_phys = 0xFEBF0000UL;
    tc.mmio_ok = 1;
    tc.hciversion = 0x0110;
    tc.caplength = 0x20;
    tc.csz = 32;
    tc.ac64 = 1;
    tc.ppc = 0;
    tc.maxslots = 64;
    tc.maxintrs = 16;
    tc.maxports = 14;
    tc.spbufs = 0;
    tc.pagesize = 0x1000UL;
    tc.hcc2_ok = 1;
    tc.hcc2 = 0x00000005UL;
    tc.fsc = 1;
    tc.u3c = 1;
    tc.cmc = 0;
    tc.legsup_off = 0x600;
    tc.route_gsi = -1;
    return &tc;
}

/* ------------------------------------------------------------------ */
/* The plumbing                                                         */
/* ------------------------------------------------------------------ */

static void test_plumbing(void)
{
    CHECK(report_open("qrep.log", 0, 0) == 1, "the log opens");
    CHECK(report_logging() == 1, "a log is a durable sink");
    CHECK(report_log_ok() == 1, "no write failed yet");
    report_flush();
    report_close();
    CHECK(report_logging() == 0, "after the close there is no sink");
}

/* The raw-handle path: report_open_handle, handle_out's LF->CRLF, and the
 * failure flag report_log_ok reports. */
static void test_handle_path(void)
{
    dw_len = 0;
    dw_calls = 0;
    dw_mode = 0;
    report_open_handle(7, 0, 0);
    CHECK(report_log_ok() == 1, "a fresh handle starts healthy");

    qlogprintf("a\nb\n");
    CHECK(dw_len == 6 && memcmp(dw_buf, "a\r\nb\r\n", 6) == 0,
          "a bare LF becomes CRLF for the raw handle");

    dw_len = 0;
    qlogprintf("abc");
    CHECK(dw_len == 3 && memcmp(dw_buf, "abc", 3) == 0,
          "a line with no LF is sent whole");

    dw_mode = 1;
    qlogprintf("x\n");
    CHECK(report_log_ok() == 0, "a short write is reported");
    dw_calls = 0;
    qlogprintf("y\n");
    CHECK(dw_calls == 0, "and nothing more is written after it");

    report_close();
    dw_mode = 0;
}

/* ------------------------------------------------------------------ */
/* The header and the fact sheet's fixed lines                          */
/* ------------------------------------------------------------------ */

static void test_header(void)
{
    CHECK(run_report(base(), 0) == 1, "the report runs");
    CHECK(has("==== Controller 00:14.0 - 1234:5678 rev 21 ===="),
          "the controller is named");
    CHECK(has("quirks: none known for this VID/DID"), "an unknown id says so");
    CHECK(has("  PCI: cmd=0006 (MSE=1 BME=1 INTxDis=0)  pin=INTA#  "
              "line=IRQ 11"), "the PCI command line, pin A");
    CHECK(has("  PCI subsys: 17AA:5050"), "the subsystem ids");
    CHECK(has("  PCI caps: PM=0 MSI=1(en=0) MSI-X=0 PCIe=1"), "the caps line");
    CHECK(has("  BAR0: FEBF0000 32-bit (raw lo=FEBF0000 hi=00000000)"),
          "the BAR, 32-bit and not prefetchable");
    CHECK(has("  HCIVERSION 1.10  CAPLENGTH 32  ContextSize 32  AC64=1  "
              "PPC=0"), "the version and capability summary");
    CHECK(has("  MaxSlots 64  MaxIntrs 16  MaxPorts 14  Scratchpad 0  "
              "PAGESIZE 00001000"), "the operational summary");
}

static void test_pin_letter(void)
{
    CTRL *c;

    c = base();
    c->pci.ipin = 4;
    (void)run_report(c, 0);
    CHECK(has("pin=INTD#"), "pin 4 is INTD");

    c = base();
    c->pci.ipin = 0;
    (void)run_report(c, 0);
    CHECK(has("pin=INT?#"), "pin 0 prints a question mark");

    c = base();
    c->pci.ipin = 5;
    (void)run_report(c, 0);
    CHECK(has("pin=INT?#"), "a pin outside 1-4 prints a question mark");
}

static void test_bar_variants(void)
{
    CTRL *c;

    c = base();
    c->pci.bar_is64 = 1;
    c->pci.bar_pref = 1;
    c->pci.bar_hi = 0x00000001UL;
    (void)run_report(c, 0);
    CHECK(has("  BAR0: FEBF0000 64-bit prefetchable (raw lo=FEBF0000 "
              "hi=00000001)"), "a 64-bit prefetchable BAR");
}

/* ------------------------------------------------------------------ */
/* The MMIO-not-accessible cut                                           */
/* ------------------------------------------------------------------ */

static void test_mmio_dead(void)
{
    CTRL *c = base();

    c->mmio_ok = 0;
    c->pci.bar_hi = 1;
    (void)run_report(c, 0);
    CHECK(has("  MMIO: NOT ACCESSIBLE - Tier B/C skipped"),
          "a dead window says so");
    CHECK(has("    cause: BAR0 is above 4 GB"), "and names the cause");
    CHECK(!has("  HCIVERSION"), "no capability lines after the cut");
}

/* ------------------------------------------------------------------ */
/* The HCIVERSION floor and the HCCPARAMS2 forms                        */
/* ------------------------------------------------------------------ */

static void test_hciver_accept096(void)
{
    CTRL *c = base();

    c->hciversion = 0x0096;
    (void)run_report(c, 0);
    CHECK(has("HCIVERSION 0.96"), "0.96 is shown");
    CHECK(has("rdcuxhci drives it with RdcUsbXhciAccept096 at its default 1"),
          "between the floor and 1.0, the accept value is named");

    c = base();
    c->hciversion = 0x00FF;
    (void)run_report(c, 0);
    CHECK(has("rdcuxhci drives it with RdcUsbXhciAccept096"),
          "0.99 gets the same line");

    c = base();
    c->hciversion = 0x0100;
    (void)run_report(c, 0);
    CHECK(!has("RdcUsbXhciAccept096"), "1.00 is above the band: nothing");
}

static void test_hciver_refuse(void)
{
    CTRL *c = base();

    c->hciversion = 0x0095;
    (void)run_report(c, 0);
    CHECK(has("rdcuxhci refuses to start it (Code 10): below xHCI 0.96"),
          "below the floor, the refusal is named");
}

static void test_hcc2_forms(void)
{
    CTRL *c;

    c = base();
    c->hciversion = 0x0096;
    c->hcc2_ok = 1;
    c->hcc2 = 0xDEADBEEFUL;
    (void)run_report(c, 0);
    CHECK(has("HCCPARAMS2 DEADBEEF (raw; below 1.0 its meaning is not "
              "established"), "below 1.0 the raw word is shown undecoded");

    c = base();
    c->hcc2_ok = 1;
    c->hcc2 = 0x00000004UL;
    c->fsc = 1;
    c->u3c = 0;
    c->cmc = 0;
    (void)run_report(c, 0);
    CHECK(has("HCCPARAMS2 00000004  FSC=1 U3C=0 CMC=0"),
          "at 1.0 or later the bits are decoded");

    c = base();
    c->hcc2_ok = 1;
    c->hcc2 = 0;
    c->fsc = 0;
    (void)run_report(c, 0);
    CHECK(has("(FSC=0: suspend/resume re-enumerates)"),
          "FSC 0 is called out");

    c = base();
    c->hcc2_ok = 0;
    c->caplength = 0x10;
    (void)run_report(c, 0);
    CHECK(has("HCCPARAMS2: absent - CAPLENGTH 16 ends before it"),
          "a short CAPLENGTH means absent");

    c = base();
    c->hcc2_ok = 0;
    c->caplength = 0x20;
    (void)run_report(c, 0);
    CHECK(has("HCCPARAMS2: unreadable - all ones"),
          "with room for it but all ones, it is unreadable");
}

static void test_legsup(void)
{
    CTRL *c = base();

    c->legsup_off = 0x600;
    (void)run_report(c, 0);
    CHECK(has("  USBLEGSUP: present"), "a present capability says so");

    c = base();
    c->legsup_off = 0;
    (void)run_report(c, 0);
    CHECK(has("  USBLEGSUP: absent (no BIOS handoff needed)"),
          "an absent one says so");
}

/* ------------------------------------------------------------------ */
/* The port map (class_name through it)                                 */
/* ------------------------------------------------------------------ */

static void test_port_map(void)
{
    CTRL *c = base();
    int i;

    c->maxports = 5;
    c->portclass[1] = PC_USB2_ONLY;
    c->portclass[2] = PC_USB2_PAIRED;
    c->portclass[3] = PC_USB3_PAIRED;
    c->portclass[4] = PC_USB3_ORPHAN;
    c->portclass[5] = 99;   /* no such class */
    (void)run_report(c, 0);
    CHECK(has("    port  1: USB2-only (tested)"), "USB2-only named");
    CHECK(has("    port  2: USB2 companion (tested)"), "the paired USB2 named");
    CHECK(has("    port  3: USB3 companion (not tested here)"),
          "the paired USB3 named");
    CHECK(has("    port  4: USB3 orphan (not tested here)"), "the orphan named");
    CHECK(has("    port  5: unclassified"), "an unknown class is unclassified");

    /* The port loop is clamped at MAX_PORTS, not at maxports. */
    c = base();
    c->maxports = MAX_PORTS + 3;
    for (i = 1; i <= MAX_PORTS; i++)
        c->portclass[i] = PC_USB2_ONLY;
    (void)run_report(c, 0);
    CHECK(has("    port 64: USB2-only (tested)"), "the 64th port still prints");
    CHECK(!has("    port 65:"), "nothing past MAX_PORTS prints");
}

/* ------------------------------------------------------------------ */
/* The routing report is composed in                                    */
/* ------------------------------------------------------------------ */

static void test_route_composed(void)
{
    CTRL *c = base();

    c->route.state = ROUTE_NA_XHCI;
    (void)run_report(c, 0);
    CHECK(has("  Routing: registers not applicable"), "route.c's line is in");
}

static void test_quirk_composed(void)
{
    CTRL *c = base();

    /* A listed part below the floor: quirks.c's lines and its floor note,
     * reached through report_controller's call. */
    c->pci.vid = 0x1B21;
    c->pci.did = 0x1042;
    c->hciversion = 0x0095;
    (void)run_report(c, 0);
    CHECK(has("quirks: ASMedia ASM1042"), "the exact row is named");
    CHECK(has("HCIVERSION 0.95 is below rdcuxhci's floor 0.96"),
          "and the floor note follows");
}

/* ------------------------------------------------------------------ */
/* The active-gate block                                                */
/* ------------------------------------------------------------------ */

static void test_tier_c(void)
{
    CTRL *c = base();

    c->v_handoff = V_PASS;
    strcpy(c->handoff_note, "no USBLEGSUP cap");
    c->v_reset = V_PASS;
    c->reset_ms = 3;
    c->v_dma = V_PASS;
    strcpy(c->dma_note, "No-Op completion in 0 ms");
    c->v_irq = V_PASS;
    strcpy(c->irq_note, "one-shot ISR fired on IRQ 11");
    c->irq_isr_count = 1;
    c->v_port = V_PASS;
    strcpy(c->port_note, "1 connect(s), 1 reset(s) ok");
    c->v_dev = V_PASS;
    strcpy(c->dev_note, "1 of 1 device(s) identified");
    (void)run_report(c, 1);
    CHECK(has("  --- Tier C results ---"), "the gate header");
    CHECK(has("  C1 handoff:  PASS  no USBLEGSUP cap"), "C1");
    CHECK(has("  C2 reset:    PASS  HCRST+CNR in 3 ms"), "C2 with its time");
    CHECK(has("  C3 DMA:      PASS  No-Op completion in 0 ms"), "C3");
    CHECK(has("  C4 IRQ:      PASS  one-shot ISR fired on IRQ 11 "
              "(ISR count 1)"), "C4 with its count");
    CHECK(has("  C6 ports:    PASS  1 connect(s), 1 reset(s) ok"), "C6");
    CHECK(has("  C8 devices:  PASS  1 of 1 device(s) identified "
              "(informational)"), "C8");
}

static void test_tier_c_notes(void)
{
    CTRL *c = base();

    c->v_handoff = V_PASS;
    c->v_reset = V_PASS;
    c->v_dma = V_PASS;
    c->v_irq = V_PASS;
    strcpy(c->irq_note, "fired");
    c->v_port = V_PASS;
    c->v_dev = V_PASS;
    c->irq_teardown_failed = 1;
    strcpy(c->irq_teardown_note, "DPMI set vector failed (AX=8022)");
    c->irq_foreign_count = 2;
    c->cleanup_failed = 1;
    strcpy(c->cleanup_note, "HCH never set");
    (void)run_report(c, 1);
    CHECK(has("  C4 hook:     FAIL  DPMI set vector failed (AX=8022)"),
          "a teardown failure is its own line");
    CHECK(has("(2 foreign interrupt(s) on this vector"),
          "foreign interrupts are counted");
    CHECK(has("  Cleanup:     FAIL  HCH never set"), "a cleanup failure is named");
}

static void test_devices(void)
{
    CTRL *c = base();
    DEVINFO *d;

    c->v_handoff = V_PASS;
    c->v_reset = V_PASS;
    c->v_dma = V_PASS;
    c->v_irq = V_PASS;
    c->v_port = V_PASS;
    c->v_dev = V_PASS;
    c->ndevs = 2;
    d = &c->devs[0];
    d->ok = 0;
    d->port = 2;
    strcpy(d->note, "no descriptor");
    d = &c->devs[1];
    d->ok = 1;
    d->port = 3;
    d->vid = 0x0627;
    d->pid = 0x0001;
    d->bcddev = 0x0000;
    d->bcdusb = 0x0200;
    d->speed = 3;
    d->addr = 1;
    d->mps0 = 64;
    d->cls = 0;
    d->sub = 0;
    d->protocol = 0;
    d->nifc = 1;
    d->icls = 3;
    d->isub = 1;
    d->iproto = 2;
    strcpy(d->manuf, "QEMU");
    strcpy(d->product, "USB Mouse");
    (void)run_report(c, 1);
    CHECK(has("    port  2: NOT IDENTIFIED - no descriptor"),
          "a device that failed to identify says so");
    CHECK(has("    port  3: 0627:0001 rev 0.00  USB 2.00  High-Speed "
              "(480 Mb/s)  addr 1  MPS0 64"), "a device's full line");
    CHECK(has("class 00/00/00 (per-interface)  1 iface(s), first "
              "03/01/02 (per-interface)"), "its class and first interface");
    CHECK(has("\"QEMU\" \"USB Mouse\""), "its strings");
}

/* ------------------------------------------------------------------ */
/* The machine-readable seed lines                                      */
/* ------------------------------------------------------------------ */

static void test_fact_line(void)
{
    CTRL *c = base();

    c->hcc2_ok = 1;
    c->hcc2 = 0x00000005UL;
    c->fsc = 1;
    (void)run_report(c, 0);
    CHECK(has("  FACT id=1234:5678 rev=21 bar=FEBF0000 irq=11 pin=1 "
              "hciver=0110"), "the FACT line's identity fields");
    CHECK(has("hcc2=00000005 fsc=1"), "a readable HCCPARAMS2 in hex, FSC as read");

    c = base();
    c->hcc2_ok = 0;
    (void)run_report(c, 0);
    CHECK(has("hcc2=unread fsc=-1"),
          "an unreadable HCCPARAMS2 is 'unread', FSC -1");

    c = base();
    c->legsup_off = 0;
    (void)run_report(c, 0);
    CHECK(has("legsup=0"), "no USBLEGSUP is a 0 in the FACT line");
}

static void test_dev_line(void)
{
    CTRL *c = base();
    DEVINFO *d;

    c->ndevs = 1;
    d = &c->devs[0];
    d->ok = 1;
    d->port = 3;
    d->speed = 4;
    d->vid = 0x0627;
    d->pid = 0x0001;
    d->cls = 0;
    d->sub = 0;
    d->protocol = 0;
    d->icls = 3;
    d->isub = 1;
    d->iproto = 2;
    d->mps0 = 64;
    (void)run_report(c, 0);
    CHECK(has("  DEV port=3 speed=4 vid=0627 pid=0001 class=00.00.00 "
              "iface=03.01.02 mps0=64"), "the DEV line's fields");

    c = base();
    c->ndevs = 1;
    d = &c->devs[0];
    d->ok = 0;
    (void)run_report(c, 0);
    CHECK(!has("  DEV port="), "a device that did not identify has no DEV line");
}

int main(void)
{
    remove("qrep.log");
    test_plumbing();
    test_header();
    test_pin_letter();
    test_bar_variants();
    test_mmio_dead();
    test_hciver_accept096();
    test_hciver_refuse();
    test_hcc2_forms();
    test_legsup();
    test_port_map();
    test_route_composed();
    test_quirk_composed();
    test_tier_c();
    test_tier_c_notes();
    test_devices();
    test_fact_line();
    test_dev_line();
    test_handle_path();
    remove("qrep.log");
    printf("test_report: %d checks, %d failed\n", checks, failures);
    return failures;
}
