/* Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng. */
#ifndef RDCU_TEST_NOPOPUP_H
#define RDCU_TEST_NOPOPUP_H

#if defined(_WIN32) || defined(__NT__)
/* The SDK headers use extensions rejected by the suites' C89 gate.
 * SetErrorMode's ABI and flags: Win32 Error Handling, SetErrorMode.
 */
__declspec(dllimport) unsigned int __stdcall SetErrorMode(unsigned int);
#define SEM_FAILCRITICALERRORS 0x0001
#define SEM_NOGPFAULTERRORBOX 0x0002
#define SEM_NOOPENFILEERRORBOX 0x8000
#include <stdlib.h>
#if defined(_MSC_VER) || defined(__WATCOMC__) || defined(__MINGW32__)
#include <crtdbg.h>
#endif
#endif

/* Host-test process startup, before any suite code or worker dispatch. */
static void RdcuTestNoPopup(void)
{
#if defined(_WIN32) || defined(__NT__)
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX |
                 SEM_NOOPENFILEERRORBOX);
    /* VC6 and Watcom do not expose the newer Microsoft abort controls. */
#if (defined(_MSC_VER) && _MSC_VER >= 1400) || defined(__MINGW32__)
#if defined(_WRITE_ABORT_MSG) && defined(_CALL_REPORTFAULT)
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
#endif
#if defined(_MSC_VER) || defined(__WATCOMC__) || defined(__MINGW32__)
    _CrtSetReportMode(_CRT_WARN, 0);
    _CrtSetReportMode(_CRT_ERROR, 0);
    _CrtSetReportMode(_CRT_ASSERT, 0);
#endif
#endif
}

#endif
