/* Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng. */
/* Configuration paths outside the fence fixture fail if reached. */
#include <stdio.h>
#include <stdlib.h>

#define UNUSED_PATH(name) \
    unsigned long name() \
    { \
        puts("Unexpected configuration call: " #name); \
        exit(1); \
        return 0; \
    }

UNUSED_PATH(HcdCfgReleaseEnter)
UNUSED_PATH(HcdCfgReleaseLeave)
UNUSED_PATH(HcdDevicePipeSpeed)
UNUSED_PATH(HcdDeviceSpeedClass)
UNUSED_PATH(HcdDmaStreamAlloc)
UNUSED_PATH(HcdDmaStreamKeep)
UNUSED_PATH(HcdEnumCycle)
UNUSED_PATH(HcdEnumFailAlone)
UNUSED_PATH(HcdHubClearTt)
UNUSED_PATH(HcdHubPathPresent)
UNUSED_PATH(HcdHubPortStatus)
UNUSED_PATH(HcdPipeHostBytes)
UNUSED_PATH(HcdPipeHostInit)
UNUSED_PATH(HcdStagePipeOpen)
UNUSED_PATH(HcdStageStreamsClose)
UNUSED_PATH(HcdStageStreamsOpen)
UNUSED_PATH(HcdThreadCommandRaw)
UNUSED_PATH(HcdThreadControlEx)
UNUSED_PATH(HcdThreadControlOutcome)
UNUSED_PATH(HcdThreadReaddress)
UNUSED_PATH(HcdThreadSameIdentity)
UNUSED_PATH(HcdTolCycleResolve)
UNUSED_PATH(HcdTolLocCharge)
UNUSED_PATH(RdcuSvcDmaAlloc)
UNUSED_PATH(RdcuSvcSerialHold)
UNUSED_PATH(RdcuSvcSerialUnhold)
UNUSED_PATH(XhciCfgQueueRetryContended)
UNUSED_PATH(XhciCfgQueueRun)
UNUSED_PATH(XhciIsoTimingGapLagNote)
UNUSED_PATH(XhciQuirkStreamsHcc1)
UNUSED_PATH(XhciStageIsoSharePacked)
UNUSED_PATH(XhciSuspCfgEnter)
UNUSED_PATH(XhciSuspCfgExit)
