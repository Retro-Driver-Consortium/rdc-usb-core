/*
 * xadapt_devrest.c - stubs for the calls of the adapter's device layer
 * (src/xhci/xhci_adapt_dev.c, design record 0061, step 4) that
 * test_xhci_adapt.c links and does not drive: the core's thread control
 * transfers and its speed decoding, and the configuration's functions and
 * the cycle that design record 0071's members call, whose units that suite
 * does not link; test_xadapt_dev.c and test_xadapt_pipes.c drive them
 * through their own fakes. Each counts a stray
 * call in xadapt_rest.c's count and answers 0, and the suite checks the
 * count. A unit of its own, with no header: each stub is an old-style
 * definition taking whatever it is passed.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

extern unsigned long RestStrayCalls;
extern const char *RestStrayLast;

#define DEVREST_STUB(n)                                                      \
    unsigned long n()                                                        \
    {                                                                        \
        RestStrayCalls++;                                                    \
        RestStrayLast = #n;                                                  \
        return 0;                                                            \
    }

DEVREST_STUB(HcdDeviceSpeedClass)
DEVREST_STUB(HcdThreadControlSoft)
DEVREST_STUB(HcdThreadControlOutcome)
DEVREST_STUB(HcdCfgCycle)

/* Counted, not refused: the presentation asks it of a marked device
   (record 0123). */
int DevrestCycleAlones;

void HcdCfgCycleAlone()
{
    DevrestCycleAlones++;
}
DEVREST_STUB(HcdEnumCycle)
DEVREST_STUB(hcdCfgReset)
DEVREST_STUB(hcdCfgResetPort)
DEVREST_STUB(hcdCfgSelectAnswer)
DEVREST_STUB(hcdCfgSelectInterface)
DEVREST_STUB(hcdCfgSelectOnce)
DEVREST_STUB(hcdCfgStreamsClose)
DEVREST_STUB(hcdCfgStreamsCount)
DEVREST_STUB(hcdCfgStreamsOpen)
