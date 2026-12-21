/*
 * xhci_adapt_work.h - the adapter work entry, shared with the host register model.
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */
/*
 * RdcuCtlWork's core part: the hardware parts the request-form cancels owe,
 * each pipe's run once for every cancel it owes (step 2); then, as
 * rdc-usb-windows's controller thread makes its pass inside its power gate
 * (step 3): the core's pre-pass (XhciCtlPrePass: the health poll, the
 * recovery, the containment) and the enumeration's service (HcdEnumService),
 * told powered while the controller's started flag is set (the power
 * entries, which add a suspended state, are the second part's), and only
 * from a start that answered RDCU_OK, as that thread runs. The host
 * holds its power gate across the call (rdcuhost.h, RdcuCtlWork). With the
 * cancel word set nothing is run or sent: RDCU_CANCEL_GONE latched under
 * the controller lock (xhciAdaptGoneLocked), the enumeration's command waits
 * told the stop (HCD_LEAVE_STOP, as the bus driver's stop tells them)
 * and the entry answering idle at once; what a request-form cancel still owes
 * the stop's drain of the devices drops (hcdWaitingFlush). Every pass ends
 * idle: the core's own waits are inside it. Context: work; no lock held.
 * May wait.
 */
static RDCU_U32 xhciAdaptCtlWork(RDCU_CTL *ctl, RDCU_U32 *not_before)
{
    PXHCI_ADAPT_CTL obj;
    PHCD_PIPE_HOST ph;
    PLIST_ENTRY entry;
    XHCI_LOCK_WORD w;
    ULONG count;
    RDCU_U32 cancel;

    (void)not_before;
    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    cancel = RdcuSvcWaitCancelled(obj->Host);
#if defined(XHCI_FLAVOUR_QEMU)
    if (cancel == RDCU_CANCEL_NONE && obj->Started) {
        XhciTestPrePass(obj->Core, obj->Mapped && !obj->Suspended &&
                        obj->Core->QuirkPowerAllowed);
        /* A route can arrive while the rendezvous holds the gate. */
        cancel = RdcuSvcWaitCancelled(obj->Host);
    }
#endif
    if (cancel != RDCU_CANCEL_NONE) {
        if (cancel == RDCU_CANCEL_GONE) {
            xhciAdaptLock(obj, &w);
            xhciAdaptGoneLocked(obj);
            xhciAdaptUnlock(obj, w);
        }
        HcdEnumLeaveRaise(obj->Core, HCD_LEAVE_STOP);
        return RDCU_WORK_IDLE;
    }
    if (obj->Core->IsoQueueMs != 0) {
        HcdCfgIsoReap(obj->Core, 0);
    }
    for (;;) {
        xhciAdaptLock(obj, &w);
        if (IsListEmpty(&obj->HwOwed)) {
            xhciAdaptUnlock(obj, w);
            break;
        }
        entry = RemoveHeadList(&obj->HwOwed);
        ph = CONTAINING_RECORD(entry, HCD_PIPE_HOST, Owed);
        ph->OwedLinked = 0;
        count = ph->HwCount;
        ph->HwCount = 0;
        ph->Users++;
        xhciAdaptUnlock(obj, w);
        (VOID)xhciAdaptHardware(obj, ph, count);
        xhciAdaptLock(obj, &w);
        ph->Users--;
        xhciAdaptUnlock(obj, w);
    }
    if (!obj->Started) {
        return RDCU_WORK_IDLE;
    }
    XhciCtlPrePass(obj->Core);
    /* Powered as the bus driver's thread tells it: started, and not
     * suspended (step 3's second part, HcdCtlPowered). */
    HcdEnumService(obj->Core,
                   ((obj->Core->Hc.Flags & XHCI_EXT_FLAG_STARTED) != 0 &&
                    !obj->Suspended)
                       ? 1UL
                       : 0UL);
    return RDCU_WORK_IDLE;
}

