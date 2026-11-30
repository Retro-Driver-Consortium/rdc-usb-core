/*
 * test_format.c - host test of the shared layer's log formatter
 * (src/common/usbutil.c, UsbVFormat and UsbFormat): %p read as a pointer
 * and printed at the pointer's full width, and the arguments after it read
 * as they were passed. On a 32-bit build a pointer and a ULONG are the
 * same width, so the argument after %p is read right whether %p reads a
 * pointer or a ULONG; what this build checks there is the width (8
 * digits). On a 64-bit build (WDK 7.1's amd64 compiler, by hand,
 * docs/testing/review-fixes-core.md) a %p read as a ULONG took half the
 * pointer and the next argument was misread; that build reads 16 digits,
 * the pointer's high half, and the next argument. The other conversions
 * are read as before.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <string.h>
#include "usbnt.h"

static int Fails;

#define CHECK(cond, what) \
    do { if (!(cond)) { printf("FAIL %s (line %d)\n", what, __LINE__); Fails++; } } while (0)

int main(void)
{
    char buf[128];
    char want[64];
    int n;
    ULONG digits = (ULONG)(sizeof(void *) * 2);

    n = UsbFormat(buf, sizeof(buf), "%p|%u|%s", (void *)(USB_UPTR)0x1234, 77UL, "end");
    if (digits == 16) {
        strcpy(want, "0000000000001234|77|end");
    } else {
        strcpy(want, "00001234|77|end");
    }
    CHECK(strcmp(buf, want) == 0, "a pointer at its full width, the arguments after it read right");
    CHECK(n == (int)strlen(want), "the length returned");
    CHECK(strchr(buf, '|') - buf == (int)digits, "as many digits as the pointer has nibbles");

    if (digits == 16) {
        /* two shifts of 16: one of 32 is too large for a 32-bit build's
           USB_UPTR, where this branch is not taken */
        UsbFormat(buf, sizeof(buf), "%p %x", (void *)(USB_UPTR)((((USB_UPTR)0x12345678UL << 16) << 16) | 0x9ABCDEF0UL), 0x55UL);
        CHECK(strcmp(buf, "123456789abcdef0 55") == 0, "a pointer's high half printed, the next argument read right");
    }
    UsbFormat(buf, sizeof(buf), "%p", (void *)0);
    CHECK(strlen(buf) == digits && strspn(buf, "0") == digits, "a null pointer: zeros at the full width");

    UsbFormat(buf, sizeof(buf), "%d %u %04x %X %c %% %-", -5L, 7UL, 0xABUL, 0xABUL, 'q');
    CHECK(strcmp(buf, "-5 7 00ab AB q % ?") == 0, "the other conversions as before");
    UsbFormat(buf, sizeof(buf), "%08x|%5u|%s", 0x1FUL, 42UL, (const char *)NULL);
    CHECK(strcmp(buf, "0000001f|   42|(null)") == 0, "width, the zero flag and a null string as before");

    printf("test_format: %d failure(s)\n", Fails);
    return Fails ? 1 : 0;
}
