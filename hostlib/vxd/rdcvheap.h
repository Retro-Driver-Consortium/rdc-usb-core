/* Internal split-pool lifecycle shared by the VxD helpers.
   Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng. */
#ifndef RDCVHEAP_H
#define RDCVHEAP_H

#include "rdcvlib.h"
#include "rdcvtime.h"

/* Serialized prepare control. Call only after the qualified host size check. */
int rdcv_dma_shape(void);
int rdcv_dma_overlaps(u32 lin, u32 bytes);
u32 rdcv_dma_metadata(void);
int rdcv_dma_init(u32 lin, u32 bytes);
void rdcv_dma_publish(void);

/* IF-enabled pump tail, outside IRQ and contract locks. */
u32 rdcv_dma_scrub_room(void);
u32 rdcv_clock_dma_tail_budget(u32 slice);
u32 rdcv_clock_dma_us(u32 ticks);
u32 rdcv_clock_dma_overhead(u32 span, u32 words);
int rdcv_reserve_scrub(u32 owner, u32 maximum, const u32 origin[2], RDCV_RESERVATION *r);
void rdcv_clock_scrub_check(const u32 origin[2], u32 maximum);
/* Serialized IF-enabled arm control, before timer registration. */
void rdcv_dma_scrub_arm(void);
void rdcv_dma_scrub_arm_log(void);
u32 rdcv_dma_scrub_tail(u32 *charged);
int rdcv_dma_needs_scrub(void);

#endif
