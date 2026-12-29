/*
 * usbutil.c - small runtime helpers without C library dependencies.
 */

#include "usbnt.h"

ULONG UsbDebugLevel = LOG_INFO;

/* The text ring's feed (design record 0037, step 1; src/common/usblogx.h):
   0 until a host that set the ring up sets it to RdcuLogPut. Each line is
   put into the ring before it goes to the host's sink, which is
   unchanged. */
void (*UsbLogTap)(const char *Line) = 0;

void UsbMemCpy(void *Dst, const void *Src, ULONG Len)
{
    UCHAR *d = (UCHAR *)Dst;
    const UCHAR *s = (const UCHAR *)Src;

    if ((((ULONG)(USB_UPTR)d | (ULONG)(USB_UPTR)s) & 3) == 0) {
        while (Len >= 4) {
            *(ULONG *)d = *(const ULONG *)s;
            d += 4;
            s += 4;
            Len -= 4;
        }
    }
    while (Len--) {
        *d++ = *s++;
    }
}

/* usbnt.h (design records 0074, section 3, and 0125). The differences are
   taken modulo 2^32, so OsTimeMs's wrap is a difference like any other and
   a clock set back reads as a long gap */
BOOLEAN UsbFrameWatch(USB_FRAME_WATCH *W, BOOLEAN Counts, ULONG Frame, ULONG Now)
{
    ULONG gone;

    if (!Counts) {
        W->Synced = 0;
        return FALSE;
    }
    gone = (Now - W->Last) & 0xFFFFFFFFUL;
    if (!W->Synced || Frame != W->Frame) {
        W->Frame = Frame;
        W->Seen = 0;
        W->Proved = 0;
        W->Last = Now;
        W->Synced = 1;
        return FALSE;
    }
    W->Last = Now;
    if (gone <= USB_FRAME_GAP_MS) {
        W->Seen += gone < HS_SEEN_STEP_MS ? gone : HS_SEEN_STEP_MS;
    }
    return (BOOLEAN)(W->Seen >= USB_FRAME_STALL_MS);
}

/* usbnt.h (design record 0125) */
BOOLEAN UsbFrameProved(USB_FRAME_WATCH *W, BOOLEAN Moved)
{
    if (Moved) {
        W->Synced = 0;
        return FALSE;
    }
    W->Proved++;
    return (BOOLEAN)(W->Proved >= USB_FRAME_PROOFS);
}

void UsbMemSet(void *Dst, int Val, ULONG Len)
{
    UCHAR *d = (UCHAR *)Dst;

    while (Len--) {
        *d++ = (UCHAR)Val;
    }
}

int UsbMemCmp(const void *A, const void *B, ULONG Len)
{
    const UCHAR *a = (const UCHAR *)A;
    const UCHAR *b = (const UCHAR *)B;

    while (Len--) {
        if (*a != *b) {
            return (int)*a - (int)*b;
        }
        a++;
        b++;
    }
    return 0;
}

void PUT16(void *P, USHORT V)
{
    UCHAR *p = (UCHAR *)P;
    p[0] = (UCHAR)V;
    p[1] = (UCHAR)(V >> 8);
}

void PUT32(void *P, ULONG V)
{
    UCHAR *p = (UCHAR *)P;
    p[0] = (UCHAR)V;
    p[1] = (UCHAR)(V >> 8);
    p[2] = (UCHAR)(V >> 16);
    p[3] = (UCHAR)(V >> 24);
}

void PUTBE16(void *P, USHORT V)
{
    UCHAR *p = (UCHAR *)P;
    p[0] = (UCHAR)(V >> 8);
    p[1] = (UCHAR)V;
}

void PUTBE32(void *P, ULONG V)
{
    UCHAR *p = (UCHAR *)P;
    p[0] = (UCHAR)(V >> 24);
    p[1] = (UCHAR)(V >> 16);
    p[2] = (UCHAR)(V >> 8);
    p[3] = (UCHAR)V;
}

/* Minimal formatter: %d %u %x %X %s %c %p %%, optional '0' flag, width, 'l' */
int UsbVFormat(char *Buf, int Size, const char *Fmt, va_list Ap)
{
    int pos = 0;
    char tmp[16];

    if (Size <= 0) {
        return 0;
    }
    while (*Fmt) {
        char c = *Fmt++;
        int width = 0;
        int zero = 0;
        int len;
        ULONG v;
        const char *s;

        if (c != '%') {
            if (pos < Size - 1) {
                Buf[pos++] = c;
            }
            continue;
        }
        if (*Fmt == '0') {
            zero = 1;
            Fmt++;
        }
        while (*Fmt >= '0' && *Fmt <= '9') {
            width = width * 10 + (*Fmt - '0');
            Fmt++;
        }
        if (*Fmt == 'l') {
            Fmt++;
        }
        c = *Fmt++;
        len = 0;
        s = tmp;
        switch (c) {
        case 'd':
        case 'u':
        case 'x':
        case 'X': {
            int neg = 0;
            ULONG base = (c == 'd' || c == 'u') ? 10 : 16;
            const char *digits = (c == 'X') ? "0123456789ABCDEF" : "0123456789abcdef";
            v = va_arg(Ap, ULONG);
            if (c == 'd' && (LONG)v < 0) {
                neg = 1;
                v = (ULONG)(-(LONG)v);
            }
            do {
                tmp[15 - len] = digits[v % base];
                v /= base;
                len++;
            } while (v && len < 15);
            if (neg) {
                if (zero) {
                    if (pos < Size - 1) {
                        Buf[pos++] = '-';
                    }
                    width--;
                } else {
                    tmp[15 - len] = '-';
                    len++;
                }
            }
            s = &tmp[16 - len];
            break;
        }
        case 'p': {
            /* a pointer is read as a pointer and printed at its full
               width, 8 digits or 16 on a 64-bit build: read as a ULONG,
               on amd64 it took half its own width and every argument
               after it in the line was misread */
            USB_UPTR pv = (USB_UPTR)va_arg(Ap, void *);
            width = (int)(sizeof(USB_UPTR) * 2);
            zero = 1;
            do {
                tmp[15 - len] = "0123456789abcdef"[(int)(pv & 0xF)];
                pv >>= 4;
                len++;
            } while (pv && len < 16);
            s = &tmp[16 - len];
            break;
        }
        case 's':
            s = va_arg(Ap, const char *);
            if (s == NULL) {
                s = "(null)";
            }
            while (s[len]) {
                len++;
            }
            zero = 0;
            break;
        case 'c':
            tmp[0] = (char)va_arg(Ap, int);
            len = 1;
            zero = 0;
            break;
        case '%':
            tmp[0] = '%';
            len = 1;
            break;
        default:
            tmp[0] = '?';
            len = 1;
            break;
        }
        while (width > len) {
            if (pos < Size - 1) {
                Buf[pos++] = zero ? '0' : ' ';
            }
            width--;
        }
        while (len-- > 0) {
            if (pos < Size - 1) {
                Buf[pos++] = *s;
            }
            s++;
        }
    }
    Buf[pos] = 0;
    return pos;
}

int UsbFormat(char *Buf, int Size, const char *Fmt, ...)
{
    va_list ap;
    int r;

    va_start(ap, Fmt);
    r = UsbVFormat(Buf, Size, Fmt, ap);
    va_end(ap);
    return r;
}

void UsbLog(ULONG Level, const char *Fmt, ...)
{
    char buf[256];
    va_list ap;
    int n;

    if (Level > UsbDebugLevel) {
        return;
    }
    n = UsbFormat(buf, sizeof(buf), "usbnt: ");
    va_start(ap, Fmt);
    UsbVFormat(buf + n, sizeof(buf) - n, Fmt, ap);
    va_end(ap);
    if (UsbLogTap != 0) {
        UsbLogTap(buf);
    }
    OsLogStr(buf);
}

void UsbHexDump(ULONG Level, const char *Title, const void *Data, ULONG Len)
{
    const UCHAR *p = (const UCHAR *)Data;
    char line[80];
    ULONG i;
    int n;

    if (Level > UsbDebugLevel) {
        return;
    }
    UsbLog(Level, "%s (%u bytes)\n", Title, Len);
    for (i = 0; i < Len; i += 16) {
        ULONG j;
        n = UsbFormat(line, sizeof(line), "  %04x:", i);
        for (j = i; j < i + 16 && j < Len; j++) {
            n += UsbFormat(line + n, sizeof(line) - n, " %02x", p[j]);
        }
        UsbFormat(line + n, sizeof(line) - n, "\n");
        if (UsbLogTap != 0) {
            UsbLogTap(line);
        }
        OsLogStr(line);
    }
}
