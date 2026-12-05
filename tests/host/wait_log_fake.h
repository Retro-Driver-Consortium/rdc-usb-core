/*
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

/* Context: any, including with the controller lock held. */
RDCU_BOOL RdcuSvcLogLine(const char *text)
{
    (void)text;
    return RDCU_TRUE;
}
