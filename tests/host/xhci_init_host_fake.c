/*
 * Host services for isolated xHCI init fixtures that use static memory.
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */
#include <string.h>
#include "xhci.h"
#include "rdcuhost.h"

ULONG InitHostLogLines;
const char *InitHostLogFilter;

/* Context: work, no lock. These fixtures provide their own storage. */
void *RdcuSvcMemAlloc(RDCU_SIZE bytes)
{
    (void)bytes;
    return NULL;
}

/* Context: work or deferred, no lock. The fixture owns its storage. */
void RdcuSvcMemFree(void *p)
{
    (void)p;
}

/* Context: any. Count the selected trace when the fixture requests it. */
RDCU_BOOL RdcuSvcLogLine(const char *line)
{
    if (InitHostLogFilter && !strcmp(InitHostLogFilter, line))
        InitHostLogLines++;
    return RDCU_TRUE;
}

/* Context: any. These isolated init fixtures have no work entry. */
void RdcuSvcWakeWork(RDCU_HOST *host)
{
    (void)host;
}
