/*
 * hsvc_use.h - every name of src/include/usbhsvc.h used once, the same text
 * in both its forms (design record 0056, section 9, step 1): included by
 * hsvc_seam.c and hsvc_contract.c after usbnt.h. Compiled, never run.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

extern ULONG HsUseSink;

static RDCU_U32 HsUseSync(void *Ctx)
{
    *(ULONG *)Ctx = 1;
    return 1;
}

int HsUseAll(USB_HC *Hc, USB_DEV *Dev, UCHAR *Window)
{
    OS_IRQL irql;
    ULONG phys = 0;
    ULONG v = 0;
    UCHAR *p;

    /* the names that carry the controller */
    irql = HsLock(Dev->Hc);
    HsEventSet(Dev->Hc, &Dev->CtlEvent);
    HsEventReset(Dev->Hc, &Dev->CtlEvent);
    HsIrqSync(Hc, HsUseSync, &v);
    HsKick(Hc);
    HsUnlock(Dev->Hc, irql);
    HsEventInit(Dev->Hc, &Dev->CtlEvent);
    if (!HsSignalled(HsEventWait(Dev->Hc, &Dev->CtlEvent, 10))) {
        v++;
    }
    HsSleep(Hc, 1);
    HsSleepWhole(Hc, 2);
    HsWake(Hc);
    v += HsPciRead(Hc, 4, 2);
    HsPciWrite(Hc, 4, v, 2);
    v += HsPciReadAt(Hc, 0, 20, 0, 8, 1);
    if (!HsBusMasterOff(Hc)) {
        v++;
    }
    v += HsDev(Hc, 3)->Address;
    p = (UCHAR *)HsPageAlloc(Hc, USB_PAGE_SIZE, &phys);
    if (p != NULL) {
        HsPageFree(Hc, p, USB_PAGE_SIZE);
    }

    /* the names with no handle to add */
    p = (UCHAR *)OsAlloc(16);
    OsFree(p);
    OsStallUs(10);
    v += OsTimeMs();
    v += OsIn8(Hc->IoBase) + OsIn16(Hc->IoBase) + OsIn32(Hc->IoBase);
    OsOut8(Hc->IoBase, 1);
    OsOut16(Hc->IoBase, 1);
    OsOut32(Hc->IoBase, 1);
    v += MmioRd8(Window) + MmioRd16(Window) + MmioRd32(Window);
    MmioWr8(Window, 1);
    MmioWr16(Window, 1);
    MmioWr32(Window, 1);
    OsLogStr("x");
    HsUseSink = v + phys;
    return USB_OK;
}

OS_ASSERT(HsUseUptr, sizeof(USB_UPTR) == sizeof(void *));
OS_ASSERT(HsUseEvent, sizeof(OS_EVENT) == OS_EVENT_SIZE);
/* the contract build's head first (design record 0056, step 5b) */
OS_ASSERT(HsUseHead, OS_OFFSET(USB_HC, Head) == 0);
OS_ASSERT(HsUseOffset, OS_OFFSET(USB_HC, Ops) == sizeof(RDCU_CTL_HEAD));
