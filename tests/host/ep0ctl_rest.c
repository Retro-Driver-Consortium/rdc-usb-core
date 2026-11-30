/*
 * ep0ctl_rest.c - counting stubs for the calls of the xHCI core's moved
 * enumeration (src/xhci/xhci_enumctl.c, design record 0050, pair 4) that
 * the suites building that file do not drive: the machines, the port
 * registers, the hub classes and the host's interim calls. Each counts a
 * stray call and answers 0; the suite checks the count. A unit of its
 * own, with no header: each stub is an old-style definition taking
 * whatever it is passed. Made by a script from the link's undefined names.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

unsigned long RestStrayCalls;
const char *RestStrayLast;

#define REST_STUB(n)                                                         \
    unsigned long n()                                                        \
    {                                                                        \
        RestStrayCalls++;                                                    \
        RestStrayLast = #n;                                                  \
        return 0;                                                            \
    }

REST_STUB(XhciBotFlags)
REST_STUB(XhciBotLatch)
REST_STUB(XhciBotReopen)
REST_STUB(XhciBotRestore)
REST_STUB(HcdCfgCancelService)
REST_STUB(HcdCfgFaultMarked)
REST_STUB(HcdCfgLinkKeep)
REST_STUB(HcdCfgResumeQuiet)
REST_STUB(HcdCfgResumeSettle)
REST_STUB(HcdCfgRetryService)
REST_STUB(HcdCtlProveDmaStopped)
REST_STUB(HcdDevicePdoCreate)
REST_STUB(HcdDevicePdoDormantAll)
REST_STUB(HcdDevicePdoRepresentFunctions)
REST_STUB(HcdDoorService)
REST_STUB(HcdEnumSettleClock)
REST_STUB(HcdHubCollect)
REST_STUB(HcdHubForget)
REST_STUB(HcdHubFree)
REST_STUB(HcdHubPlace)
REST_STUB(HcdHubPortDebounce)
REST_STUB(HcdHubPortDisable)
REST_STUB(HcdHubPortLook)
REST_STUB(HcdHubPortReset)
REST_STUB(HcdHubPortStatus)
REST_STUB(HcdHubRearm)
REST_STUB(HcdHubStart)
REST_STUB(RdcuSvcDevClientState)
REST_STUB(HcdPollPortsBusy)
REST_STUB(HcdPollPromoteLocked)
REST_STUB(HcdRetryReleaseProved)
REST_STUB(HcdSsHubPortRecover)
REST_STUB(HcdStrictForgetSlots)
REST_STUB(XhciSuspControllerUp)
REST_STUB(XhciSuspService)
REST_STUB(HcdSvcDmaNotStopped)
REST_STUB(HcdSvcRequestResetPlaced)
REST_STUB(RdcuSvcAtomicAdd)
REST_STUB(RdcuSvcAtomicXchg)
REST_STUB(RdcuSvcSerialHold)
REST_STUB(RdcuSvcSerialUnhold)
REST_STUB(RdcuSvcWakeWork)
REST_STUB(XhciCfgService)
REST_STUB(XhciDescMaxPowerMa)
REST_STUB(XhciHubEnumSpeed)
REST_STUB(XhciHubInstanceKey)
REST_STUB(XhciHubPortGone)
REST_STUB(XhciHubReleaseOrder)
REST_STUB(XhciMaskInterrupts)
REST_STUB(XhciPipeParseBos)
REST_STUB(XhciPoolClaim)
REST_STUB(XhciPortIsManaged)
REST_STUB(XhciPortRate)
REST_STUB(XhciPortSpeedClass)
REST_STUB(XhciPortSpeedSource)
REST_STUB(XhciQuirkOutcome)
REST_STUB(XhciSsHubChildRank)
REST_STUB(XhciTopoChildOf)
REST_STUB(XhciTopoReset)
REST_STUB(XhciXferRetryHeadIs)
REST_STUB(XhciXferRetryPending)
