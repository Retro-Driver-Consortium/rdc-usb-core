/*
 * xhci_dbg.c - the `qemu` flavour's trace channel (see xhci_dbg.h for the
 * contract and for the three imports this file adds to a qemu binary; it adds
 * none to either published one).
 *
 * Formatting is done by hand rather than by DbgPrint's own %-expansion for one
 * reason: the same finished line has to go to two sinks, and only one of them
 * takes a format string. Doing it this way also keeps the file free of any
 * CRT dependency, which kernel mode has none of anyway.
 *
 * Each line reaches the debug console whole: it is built on the caller's
 * stack and written under one flag with interrupts held off (xhciDbgPortLine
 * below).
 *
 * C89 only. IRQL: any.
 */

#include "xhci_dbg.h"

/*
 * `XHCI_DBG_E9` without `XHCI_DBG_LIVE` would compile this whole file away and
 * take the import with it, which is the one outcome a binary built to tell the
 * E460 failure's two possible causes apart (see below) must not have: an
 * absent WRITE_PORT_UCHAR means the build, not the machine, decided the
 * outcome. `src/sources` defines the two together for the qemu flavour, so
 * this only fires for a hand-built file.
 */
#if defined(XHCI_DBG_E9) && !defined(XHCI_DBG_LIVE)
#error XHCI_DBG_E9 without XHCI_DBG_LIVE compiles this file away and drops the WRITE_PORT_UCHAR import with it, so the define would silently do nothing. They are set together by wdm/sources for the qemu flavour.
#endif

/*
 * The header's own condition under its own name: this file is the `qemu`
 * flavour's live trace, and `release` must carry neither its port write nor
 * its per-line `DbgPrint`.
 */
#ifdef XHCI_DBG_TRACE

/*
 * One physical line is built on the stack: the prefix, then at most
 * XHCI_DBG_TEXT_MAX characters in all (the prefix counted), then the
 * newline and a terminator. A longer line is not cut short: the builder
 * emits all but its last character with XHCI_DBG_CONT and a newline, and
 * carries on in a new line that begins with the prefix and XHCI_DBG_CONT,
 * so no physical line is longer than 127 characters with its newline, as
 * before, and nothing is dropped. A line that fits comes out byte for byte
 * as it did before the builder existed.
 */
#define XHCI_DBG_LINE_MAX 128
#define XHCI_DBG_TEXT_MAX (XHCI_DBG_LINE_MAX - 2)
#define XHCI_DBG_CONT     '\\'

static const char xhciDbgHexDigits[] = "0123456789ABCDEF";
static const char xhciDbgPrefixText[] = "rdcuxhci: ";

typedef struct _XHCI_DBG_LINE {
    ULONG Len;
    char Text[XHCI_DBG_LINE_MAX];
} XHCI_DBG_LINE;

/*
 * The port-0xE9 write is opt-IN and only the `qemu` flavour asks for it. It is
 * a QEMU/Bochs debug console. That on real hardware nothing decodes that port
 * and the byte is discarded, so that the write is safe to leave in every debug
 * build, **was never measured, and a published debug flavour disproved the
 * conclusion drawn from it**: the import it needs - HAL.dll!WRITE_PORT_UCHAR -
 * is the sole delta against the release flavour, and that binary gives the
 * ThinkPad E460 a Code 2 and loads nothing under Windows 98 SE, while a build
 * without the pair loads clean and drives real devices. The control that was
 * taken - restoring the previous binary, which cleared the bang - implicates
 * the BUILD and not the import; and the build that loaded was itself a
 * diagnostic one, so it carried the do-not-deploy marker too. The matched
 * control built for this comparison has never been booted.
 *
 * Whether the cause is the import failing to resolve or the port being decoded
 * is **still open**, and XHCI_DBG_E9_NOEXEC below is the discriminator that
 * answers it. What the polarity change settles is only which configuration is
 * the default: the flavours that ship, whose defining requirement is that they
 * load on real Windows 98 and Windows 2000 metal, carry no such import at all.
 */
#if defined(XHCI_DBG_E9_NOEXEC) && !defined(XHCI_DBG_E9)
#error XHCI_DBG_E9_NOEXEC exists to keep the WRITE_PORT_UCHAR import while never executing the write, so it is meaningless without XHCI_DBG_E9. Build port 0xE9's control binary from the qemu flavour, which is the one that defines XHCI_DBG_E9.
#endif

/*
 * The port 0xE9 machinery that was here (the gate of XHCI_DBG_E9_NOEXEC, the
 * line flag with interrupts held off, the port writers) is the host's: a
 * finished line goes to HcdDbgEmit, and the Windows host writes it to the
 * port under XHCI_DBG_E9 and then to the debugger, as this file did.
 */

#ifdef XHCI_HOST_TEST
/* The host suite's sink (test/test_dbg.c): each finished physical line. */
VOID XhciDbgHostSink(const char *line, ULONG len);
#endif

/* Emit one finished physical line, NUL-terminated, `len` bytes with its
 * newline. */
static VOID xhciDbgEmit(const char *line, ULONG len)
{
#ifdef XHCI_HOST_TEST
    XhciDbgHostSink(line, len);
#else
    HcdDbgEmit(line, len);
#endif
}

static VOID xhciDbgPut(XHCI_DBG_LINE *l, char c)
{
    ULONG i;
    char carry;

    if (l->Len == XHCI_DBG_TEXT_MAX) {
        carry = l->Text[XHCI_DBG_TEXT_MAX - 1];
        l->Text[XHCI_DBG_TEXT_MAX - 1] = XHCI_DBG_CONT;
        l->Text[XHCI_DBG_TEXT_MAX] = '\n';
        l->Text[XHCI_DBG_TEXT_MAX + 1] = '\0';
        xhciDbgEmit(l->Text, XHCI_DBG_TEXT_MAX + 1);
        l->Len = 0;
        for (i = 0; xhciDbgPrefixText[i] != '\0'; i++) {
            l->Text[l->Len++] = xhciDbgPrefixText[i];
        }
        l->Text[l->Len++] = XHCI_DBG_CONT;
        l->Text[l->Len++] = carry;
    }
    l->Text[l->Len++] = c;
}

static VOID xhciDbgAppend(XHCI_DBG_LINE *l, const char *s)
{
    while (*s != '\0') {
        xhciDbgPut(l, *s);
        s++;
    }
}

/* Append `digits` hex digits of `value`, most significant first. */
static VOID xhciDbgAppendHex(XHCI_DBG_LINE *l, ULONG value, ULONG digits)
{
    ULONG shift;

    shift = digits * 4;
    while (shift > 0) {
        shift -= 4;
        xhciDbgPut(l, xhciDbgHexDigits[(value >> shift) & 0xF]);
    }
}

static VOID xhciDbgStart(XHCI_DBG_LINE *l)
{
    l->Len = 0;
    xhciDbgAppend(l, xhciDbgPrefixText);
}

/* After any put Len is at most XHCI_DBG_TEXT_MAX, so the newline and the
 * terminator fit. */
static VOID xhciDbgFinish(XHCI_DBG_LINE *l)
{
    l->Text[l->Len++] = '\n';
    l->Text[l->Len] = '\0';
    xhciDbgEmit(l->Text, l->Len);
}

static ULONG xhciDbgIrql(VOID)
{
#if defined(XHCI_DBG_NO_IRQL) || defined(XHCI_HOST_TEST)
    return 0xFF;
#else
    return HcdDbgContext();
#endif
}

VOID XhciDbgText(const char *msg)
{
    XHCI_DBG_LINE line;

    xhciDbgStart(&line);
    xhciDbgAppend(&line, msg);
    xhciDbgFinish(&line);
}

VOID XhciDbgValue(const char *msg, ULONG value)
{
    XHCI_DBG_LINE line;

    xhciDbgStart(&line);
    xhciDbgAppend(&line, msg);
    xhciDbgAppend(&line, "=");
    xhciDbgAppendHex(&line, value, 8);
    xhciDbgFinish(&line);
}

VOID XhciDbgCallback(const char *name, ULONG a, ULONG b, ULONG c)
{
    XHCI_DBG_LINE line;

    xhciDbgStart(&line);
    xhciDbgAppend(&line, "cb ");
    xhciDbgAppend(&line, name);
    xhciDbgAppend(&line, " irql=");
    xhciDbgAppendHex(&line, xhciDbgIrql(), 2);
    xhciDbgAppend(&line, " a=");
    xhciDbgAppendHex(&line, a, 8);
    xhciDbgAppend(&line, " b=");
    xhciDbgAppendHex(&line, b, 8);
    xhciDbgAppend(&line, " c=");
    xhciDbgAppendHex(&line, c, 8);
    xhciDbgFinish(&line);
}

/*
 * Dump `count` ULONGs, four per line, each line labelled with the word index
 * so a structure can be reassembled from the log without counting columns -
 * which is also why each line goes out on its own under the line flag rather
 * than the whole dump under one hold: a line of another context may fall
 * between two of them, and the label still places each.
 * The caller is responsible for the pointer being readable - this is used for
 * usbport-owned structures whose size the ABI record pins.
 */
VOID XhciDbgWords(const char *msg, const ULONG *words, ULONG count)
{
    XHCI_DBG_LINE line;
    ULONG i;

    if (words == NULL) {
        XhciDbgText("(null word dump)");
        return;
    }

    i = 0;
    while (i < count) {
        ULONG n;

        xhciDbgStart(&line);
        xhciDbgAppend(&line, msg);
        xhciDbgAppend(&line, "+");
        xhciDbgAppendHex(&line, i * 4, 2);
        xhciDbgAppend(&line, ":");

        for (n = 0; n < 4 && i < count; n++) {
            xhciDbgAppend(&line, " ");
            xhciDbgAppendHex(&line, words[i], 8);
            i++;
        }

        xhciDbgFinish(&line);
    }
}

#else /* release build: keep the translation unit non-empty */

typedef int xhciDbgFreeBuildPlaceholder;

#endif /* XHCI_DBG_TRACE */
