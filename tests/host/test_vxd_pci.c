/* test_vxd_pci.c - the VxD helpers' PCI configuration: mechanism #1, a function the
   host keeps, the fence and the probe (design record 0035, section 3.5; its
   section 9, test_vxd_pci.c).

   Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.

   Written new. rdcvpci.c with the rest of hostlib/vxd on the fakes
   (vxdfake/all.h), ports 0CF8h and 0CFCh answered from the fake's model of
   configuration space: the address register put back and interrupts off across
   each address-and-data pair, interrupts left as the caller had them; byte, word
   and dword reads at each offset and writes at each byte lane, bus, device and
   function placed in the address; a function absent reading all ones; a function
   the host keeps (record 0014): its identity RDCV_PCI_ID_HIDDEN with no port
   touched, its header type its own, every other read all ones, a write changing
   nothing, pci_kept asked with the function's numbers, and a host with no
   pci_kept keeping nothing; rdcv_pci_raw reading a kept function as the bus has
   it; the fence: Bus Master Enable cleared by a two-byte write, the status
   register's write-one-to-clear bits untouched, read back and logged, a bit that
   does not clear answered 0, a command register reading all ones taken as gone
   with nothing written, a kept function answered 0 with nothing written; the
   probe: present, absent, made once. Exit 0 when every check holds. */
#include "vxdfake/all.h"

static u32 k_calls, k_bus, k_dev, k_fn;

static int kept_1d7(u32 bus, u32 dev, u32 fn)
{
    k_calls++;
    k_bus = bus;
    k_dev = dev;
    k_fn = fn;
    return bus == 0 && dev == 0x1D && fn == 7;
}

static void body(void)
{
    for (;;) rdcv_yield();
}

static u32 add_fn(u32 bus, u32 dev, u32 fn, u32 id)
{
    u32 i = fake_nfn++, j;
    fake_fn[i].bus = bus;
    fake_fn[i].dev = dev;
    fake_fn[i].fn = fn;
    for (j = 0; j < 64; j++) fake_fn[i].cfg[j] = (bus << 24) ^ (dev << 16) ^ (fn << 8) ^ (j * 0x01010101UL) ^ 0x5A00A55AUL;
    fake_fn[i].cfg[0] = id;
    return i;
}

static u32 f_uhci, f_ehci, f_far;

static void start(void)
{
    vxd_reset();
    t_host(body);
    th.pci_kept = kept_1d7;
    rdcv_init(&th);
    fake_nfn = 0;
    f_uhci = add_fn(0, 0x1D, 0, 0x24C28086UL);
    fake_fn[f_uhci].cfg[3] = 0x00800008UL;         /* header type 80h: several functions */
    fake_fn[f_uhci].cfg[1] = 0x02900005UL;         /* status 0290h, command 0005h */
    f_ehci = add_fn(0, 0x1D, 7, 0x24CD8086UL);
    fake_fn[f_ehci].cfg[3] = 0x00000008UL;         /* header type 00h */
    f_far = add_fn(0xA5, 0x1E, 5, 0x12345678UL);
    fake_cf8 = 0x8000A5A4UL;                       /* the address another user left */
    k_calls = 0;
}

static void test_pairs(void)
{
    u32 f, before;
    start();
    before = fake_cf8;
    fake_cf8_outs = 0;
    CHECK(rdcv_pci_read(0, 0x1D, 0, 0, 4) == 0x24C28086UL, "a dword read: the identity");
    CHECK(fake_cf8 == before, "the address register put back after a read");
    CHECK(fake_cf8_outs == 2, "two writes of it: the address, then the old value");
    CHECK(fake_cfg_if_on == 0, "interrupts off across the pair");
    CHECK((fake_eflags & 0x200) != 0, "interrupts back on after it");
    rdcv_pci_write(0, 0x1D, 0, 0x40, 0x11223344UL, 4);
    CHECK(fake_cf8 == before && fake_cfg_if_on == 0, "a write: the address put back, interrupts off across it");
    CHECK(fake_fn[f_uhci].cfg[0x10] == 0x11223344UL, "the dword written");
    CHECK(rdcv_pci_raw(0, 0x1D, 0, 0x40) == 0x11223344UL && fake_cf8 == before && fake_cfg_if_on == 0,
          "rdcv_pci_raw: the same rules");
    f = cpu_save_cli();
    rdcv_pci_read(0, 0x1D, 0, 8, 1);
    CHECK(!(fake_eflags & 0x200), "called with interrupts off: left off");
    cpu_restore(f);
    CHECK(rdcv_pci_read(0xA5, 0x1E, 5, 0, 4) == 0x12345678UL, "bus, device and function placed in the address");
    CHECK(rdcv_pci_read(0xA5, 0x1E, 4, 0, 4) == 0xFFFFFFFFUL, "a function absent reads all ones");
    CHECK(rdcv_pci_read(0x25, 0x1E, 5, 0, 4) == 0xFFFFFFFFUL, "a bus absent reads all ones");
    CHECK(rdcv_pci_read(0, 0x1D, 1, 0, 2) == 0xFFFFUL && rdcv_pci_read(0, 0x1D, 1, 3, 1) == 0xFFUL,
          "and so do its words and bytes");
}

static void test_sizes(void)
{
    u32 off, v, want, ok = 1, d;
    start();
    for (off = 0; off < 256; off++) {
        d = fake_fn[f_far].cfg[off / 4];
        want = (d >> ((off & 3) * 8)) & 0xFF;
        if (rdcv_pci_read(0xA5, 0x1E, 5, off, 1) != want) ok = 0;
        if ((off & 1) == 0) {
            want = (d >> ((off & 3) * 8)) & 0xFFFF;
            if (rdcv_pci_read(0xA5, 0x1E, 5, off, 2) != want) ok = 0;
        }
        if ((off & 3) == 0 && rdcv_pci_read(0xA5, 0x1E, 5, off, 4) != d) ok = 0;
    }
    CHECK(ok, "every byte, word and dword of the function read at its offset");
    ok = 1;
    for (off = 0x40; off < 0x48; off++) {
        fake_fn[f_far].cfg[off / 4] = 0xA1B2C3D4UL;
        rdcv_pci_write(0xA5, 0x1E, 5, off, 0x5E, 1);
        v = fake_fn[f_far].cfg[off / 4];
        want = (0xA1B2C3D4UL & ~(0xFFUL << ((off & 3) * 8))) | (0x5EUL << ((off & 3) * 8));
        if (v != want) ok = 0;
    }
    CHECK(ok, "a byte written at each lane, its neighbours unchanged");
    fake_fn[f_far].cfg[0x12] = 0xA1B2C3D4UL;
    rdcv_pci_write(0xA5, 0x1E, 5, 0x48, 0x1234, 2);
    CHECK(fake_fn[f_far].cfg[0x12] == 0xA1B21234UL, "a word written at the low half");
    rdcv_pci_write(0xA5, 0x1E, 5, 0x4A, 0xFEDCBA98UL, 2);
    CHECK(fake_fn[f_far].cfg[0x12] == 0xBA981234UL, "a word written at the high half, its value cut to 16 bits");
    rdcv_pci_write(0xA5, 0x1E, 5, 0x4C, 0xCAFEF00DUL, 4);
    CHECK(fake_fn[f_far].cfg[0x13] == 0xCAFEF00DUL, "a dword written");
    rdcv_pci_write(0xA5, 0x1E, 5, 0x4B, 0x1FF, 1);
    CHECK(fake_fn[f_far].cfg[0x12] == 0xFF981234UL, "a byte's value cut to 8 bits");
}

static void test_kept(void)
{
    u32 outs, cfg[64], off, ok;
    start();
    outs = fake_cf8_outs;
    CHECK(rdcv_pci_read(0, 0x1D, 7, 0, 4) == RDCV_PCI_ID_HIDDEN, "a kept function's identity: RDCV_PCI_ID_HIDDEN");
    CHECK(fake_cf8_outs == outs, "answered with no port touched");
    CHECK(k_calls >= 1 && k_bus == 0 && k_dev == 0x1D && k_fn == 7, "pci_kept asked with the function's numbers");
    CHECK(rdcv_pci_read(0, 0x1D, 7, 0x0E, 1) == 0x00, "its header type its own, read from the bus");
    fake_fn[f_ehci].cfg[3] = 0x00800008UL;
    CHECK(rdcv_pci_read(0, 0x1D, 7, 0x0E, 1) == 0x80, "and as the bus has it now");
    CHECK(rdcv_pci_read(0, 0x1D, 7, 0, 2) == 0xFFFF && rdcv_pci_read(0, 0x1D, 7, 2, 2) == 0xFFFF,
          "its vendor and device words all ones");
    CHECK(rdcv_pci_read(0, 0x1D, 7, 0, 1) == 0xFF, "its identity's bytes all ones");
    CHECK(rdcv_pci_read(0, 0x1D, 7, 0x0C, 4) == 0xFFFFFFFFUL, "the dword holding its header type all ones");
    CHECK(rdcv_pci_read(0, 0x1D, 7, 0x0E, 2) == 0xFFFF, "its header type read as a word all ones");
    CHECK(rdcv_pci_read(0, 0x1D, 7, 0x0F, 1) == 0xFF && rdcv_pci_read(0, 0x1D, 7, 0x0D, 1) == 0xFF,
          "the bytes beside it all ones");
    ok = 1;
    for (off = 4; off < 256; off += 4)
        if (rdcv_pci_read(0, 0x1D, 7, off, 4) != 0xFFFFFFFFUL && off != 0x0C) ok = 0;
    CHECK(ok, "every other dword all ones");
    memcpy(cfg, fake_fn[f_ehci].cfg, sizeof(cfg));
    outs = fake_cfc_outs;
    rdcv_pci_write(0, 0x1D, 7, 4, 0, 2);
    rdcv_pci_write(0, 0x1D, 7, 0x10, 0xFFFFFFFFUL, 4);
    rdcv_pci_write(0, 0x1D, 7, 0x0C, 0x55, 1);
    CHECK(memcmp(cfg, fake_fn[f_ehci].cfg, sizeof(cfg)) == 0 && fake_cfc_outs == outs, "a write changes nothing");
    CHECK(rdcv_pci_raw(0, 0x1D, 7, 0) == 0x24CD8086UL, "rdcv_pci_raw reads a kept function as the bus has it");
    CHECK(rdcv_pci_raw(0, 0x1D, 7, 0x0F) == fake_fn[f_ehci].cfg[3], "rdcv_pci_raw reads the dword at the offset");
    /* the other functions of the device answer as themselves */
    CHECK(rdcv_pci_read(0, 0x1D, 0, 0, 4) == 0x24C28086UL, "a function beside it not kept");
    /* a host with no pci_kept keeps nothing */
    th.pci_kept = NULL;
    CHECK(rdcv_pci_read(0, 0x1D, 7, 0, 4) == 0x24CD8086UL, "no pci_kept: every function answers as itself");
    th.pci_kept = kept_1d7;
}

static void test_fence(void)
{
    u32 outs;
    start();
    fake_w1c_status = 1;
    fake_fn[f_uhci].cfg[1] = 0xF9000007UL;         /* status F900h, command 0007h */
    t_log_len = t_log_lines = 0;
    CHECK(rdcv_pci_bm_off(0, 0x1D, 0) == 1, "bus mastering off: answered 1");
    CHECK((fake_fn[f_uhci].cfg[1] & 0xFFFF) == 0x0003, "Bus Master Enable cleared, the other command bits kept");
    CHECK((fake_fn[f_uhci].cfg[1] >> 16) == 0xF900, "the status register's write-one-to-clear bits untouched");
    CHECK(strstr(t_log, "vxd: 00:1d.0: bus mastering off: PCI command 0007, now 0003\n") != NULL, "logged");
    /* already off: written again, answered 1 */
    CHECK(rdcv_pci_bm_off(0, 0x1D, 0) == 1 && (fake_fn[f_uhci].cfg[1] >> 16) == 0xF900, "already off: 1");
    /* a bit that does not clear: read back, answered 0 */
    fake_fn[f_uhci].cfg[1] = 0x00000006UL;
    fake_cfg_readonly = 1;
    CHECK(rdcv_pci_bm_off(0, 0x1D, 0) == 0, "Bus Master Enable still set when read back: answered 0");
    fake_cfg_readonly = 0;
    /* a function gone from the bus: all ones, nothing written */
    outs = fake_cfc_outs;
    CHECK(rdcv_pci_bm_off(0, 0x1D, 3) == 1, "a command register reading all ones: taken as gone, answered 1");
    CHECK(fake_cfc_outs == outs, "nothing written to a function gone");
    CHECK(strstr(t_log, "PCI command ffff, now ffff") != NULL, "logged");
    /* a kept function: answered 0, nothing written, nothing logged */
    outs = fake_cfc_outs;
    t_log_lines = 0;
    fake_fn[f_ehci].cfg[1] = 0x00000006UL;
    CHECK(rdcv_pci_bm_off(0, 0x1D, 7) == 0, "a kept function: answered 0");
    CHECK(fake_cfc_outs == outs && fake_fn[f_ehci].cfg[1] == 6, "nothing written to it");
    CHECK(t_log_lines == 0, "nothing logged for it");
    CHECK(fake_cfg_if_on == 0, "interrupts off across every pair of the fence");
}

static void test_probe(void)
{
    u32 outs, before;
    start();
    before = fake_cf8;
    CHECK(rdcv_pci_probe() == 1, "mechanism #1: the enable bit holds");
    CHECK(fake_cf8 == before && fake_cfg_if_on == 0, "the address register put back, interrupts off across");
    outs = fake_cf8_outs;
    fake_no_mech1 = 1;
    CHECK(rdcv_pci_probe() == 1 && fake_cf8_outs == outs, "made once: the answer kept, no port touched again");
    start();
    fake_no_mech1 = 1;
    CHECK(rdcv_pci_probe() == 0, "no mechanism #1: the address register does not hold");
    fake_no_mech1 = 0;
    outs = fake_cf8_outs;
    CHECK(rdcv_pci_probe() == 0 && fake_cf8_outs == outs, "the absence kept too");
    /* rdcv_prepare takes the answer made before it */
    start();
    fake_no_mech1 = 1;
    rdcv_pci_probe();
    fake_no_mech1 = 0;
    CHECK(rdcv_prepare() == RDCV_ERR_NOPCI, "rdcv_prepare takes the probe made before it");
}

int main(void)
{
    (void)fake_timers_of;       /* the fake's time-outs, not used here */
    (void)fake_run_ms;
    test_pairs();
    test_sizes();
    test_kept();
    test_fence();
    test_probe();
    printf("test_vxd_pci: %d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
