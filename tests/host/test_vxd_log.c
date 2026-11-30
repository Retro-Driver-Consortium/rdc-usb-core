/* test_vxd_log.c - the VxD helpers' log: port E9h byte by byte, COM1 when the host
   gives its base, and the figures (design record 0035, sections 3.2 and 7;
   question 78; its section 9, test_vxd_log.c).

   Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.

   Written new. rdcvlog.c and rdcvcom.c with the rest of hostlib/vxd on the fakes
   (vxdfake/all.h), E9h and COM1 buffers of the fake ports: every byte to E9h in
   order, a newline a line feed alone there, as rdc-usb-windows's host writes it;
   COM1 written only when the host gives its base, through rdcv_init, each byte
   after the transmitter holding register reads empty (line status bit 5), a
   newline a carriage return then a line feed, as WINUSB's plat_putc writes it;
   the wait bounded at 10,000 reads on a transmitter that never empties, the byte
   written all the same; interrupts as the caller had them; and rdcv_figures's four
   lines through the host's logf with the counters they print. Exit 0 when every
   check holds. */
#include "vxdfake/all.h"

static void body(void)
{
    for (;;) rdcv_yield();
}

static void start(u32 com)
{
    vxd_reset();
    t_host(body);
    th.com_port = com;
    rdcv_init(&th);
}

static void test_e9(void)
{
    static const char text[] = "vxd: one\nand two\n\tthree\x7f";
    u32 f;
    start(0);
    /* the fake's COM port at base 0, so that a write meant for COM1 made with the
       base 0 would show */
    fake_com_base = 0;
    rdcv_log(text);
    CHECK(fake_e9_len == sizeof(text) - 1 && memcmp(fake_e9, text, sizeof(text) - 1) == 0,
          "every byte to E9h, in order, a newline a line feed alone");
    CHECK(fake_com_len == 0 && fake_com_polls == 0, "COM1 off: nothing written, its status not read");
    fake_com_base = 0x3F8;
    rdcv_log("");
    CHECK(fake_e9_len == sizeof(text) - 1, "an empty string writes nothing");
    rdcv_log("a");
    rdcv_log("b\n");
    CHECK(strcmp(fake_e9 + sizeof(text) - 1, "ab\n") == 0, "lines follow one another unbroken");
    /* interrupts: as the caller had them, off or on */
    f = cpu_save_cli();
    rdcv_log("x\n");
    CHECK(!(fake_eflags & 0x200), "with interrupts off: left off");
    cpu_restore(f);
    rdcv_log("y\n");
    CHECK((fake_eflags & 0x200) != 0, "with interrupts on: left on");
}

static void test_com(void)
{
    start(0x3F8);
    CHECK(rdcv_com_port == 0x3F8, "the host's base taken at rdcv_init");
    rdcv_log("ab\ncd\n");
    CHECK(strcmp(fake_e9, "ab\ncd\n") == 0, "E9h as without COM1: the line feed alone");
    CHECK(fake_com_len == 8 && memcmp(fake_com, "ab\r\ncd\r\n", 8) == 0,
          "COM1: each newline a carriage return then a line feed");
    CHECK(fake_com_polls == 8, "the line status read once a byte while the transmitter is empty");
    rdcv_com_putc('z');
    CHECK(fake_com_len == 9 && fake_com[8] == 'z' && fake_e9_len == 6, "rdcv_com_putc writes COM1 alone");
    /* a base other than COM1's */
    start(0x2F8);
    fake_com_base = 0x2F8;
    rdcv_log("q\n");
    CHECK(fake_com_len == 3 && memcmp(fake_com, "q\r\n", 3) == 0, "the host's base used, not a fixed one");
    fake_com_base = 0x3F8;
}

/* a port with nothing behind it: each byte's wait ends after 10,000 reads of the
   line status, and the byte is written all the same */
static void test_stuck(void)
{
    start(0x3F8);
    fake_com_stuck = 1;
    fake_port80_limit = fake_port80 + 1;   /* the wait reads no port 80h: it is not a stall */
    rdcv_log("k\n");
    CHECK(fake_com_polls == 3UL * 10000, "each byte's wait bounded at 10,000 reads");
    CHECK(fake_com_len == 3 && memcmp(fake_com, "k\r\n", 3) == 0, "each byte written after its wait");
    CHECK(strcmp(fake_e9, "k\n") == 0, "E9h written whatever COM1 does");
    fake_port80_limit = 0;
}

/* the figures: four lines through the host's logf, the counters in them */
static void test_figures(void)
{
    start(0);
    rdcv_stats.heap_used = 1234;
    rdcv_stats.heap_size = 65536;
    rdcv_stats.heap_peak = 4321;
    rdcv_stats.allocs = 17;
    rdcv_stats.frees = 9;
    rdcv_stats.dma_used = 5;
    rdcv_stats.dma_pages = 48;
    rdcv_stats.stalls = 77;
    rdcv_stats.breaches = 3;
    rdcv_stats.devices = 2;
    rdcv_stats.tsc_held = 6;
    rdcv_figures("at the stop");
    CHECK(t_log_lines == 4, "four lines");
    CHECK(strstr(t_log, "vxd: figures at the stop: events ") != NULL, "the first: the events");
    CHECK(strstr(t_log, "vxd: figures at the stop: starts ") != NULL, "the second: the worker");
    CHECK(strstr(t_log, "inline stall steps 77,") != NULL && strstr(t_log, "breaches 3,") != NULL &&
          strstr(t_log, "devices 2, waits held by the counter 6\n") != NULL,
          "the third: the waits, the host's devices and the waits the counter held (question 1258)");
    CHECK(strstr(t_log, "heap 1234 of 65536 bytes (peak 4321, 17 allocations, 9 frees), DMA pages 5 of 48\n") != NULL,
          "the fourth: the heap and the DMA pages");
    CHECK(fake_e9_len == 0, "the figures go through logf, not straight to E9h");
}

int main(void)
{
    (void)fake_timers_of;       /* the fake's time-outs, not used here */
    (void)fake_run_ms;
    test_e9();
    test_com();
    test_stuck();
    test_figures();
    printf("test_vxd_log: %d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
