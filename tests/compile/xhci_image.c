/*
 * xhci_image.c - the image's part of the xHCI core's link check on the
 * contract (design record 0061, section 7, step 5): the one definition an
 * image of the contract gives itself, RdcuCoreList, here listing the xHCI
 * core's table RdcuCoreXhci (src/xhci/xhci_adapt.c) alone.
 *
 * scripts/build-usb.ps1 links it with every object of src/xhci, the
 * adapter's three units among them, and the contract form of the units of
 * src/common the xHCI core and the front call, with no entry point and no
 * library; every name that link leaves unresolved is to be a service of
 * the contract (rdcuhost.h, RdcuSvc), so that no name of the xHCI core's
 * interim seam (scripts/rules/xhci-host-names.txt) is left to a host of
 * the contract.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include "rdcuhost.h"

const RDCU_CORE *const RdcuCoreList[] = { &RdcuCoreXhci, RDCU_NULL };
