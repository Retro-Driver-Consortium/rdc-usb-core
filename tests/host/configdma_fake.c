/*
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */
#include "rdcuhost.h"

/* Work context. These models have room only for their ordinary scratch. */
void *RdcuSvcDmaAlloc(RDCU_HOST *host, RDCU_SIZE size, RDCU_SIZE align,
                      RDCU_SIZE boundary, RDCU_DEVADDR *devaddr)
{
    (void)host;
    (void)size;
    (void)align;
    (void)boundary;
    *devaddr = 0;
    return RDCU_NULL;
}
