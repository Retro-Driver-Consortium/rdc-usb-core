/* vxdfake/all.h - the host tests: the VxD helpers' sources in the test's own
   translation unit, on the fakes (design record 0035, section 9).

   Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.

   Written new. RDCV_WIN3 on, so that the Windows 3.x paths are built and tested;
   the compile check (scripts/build-vxdh.ps1) builds every file with and without
   it. The fake processor header comes before the sources, whose own include of
   rdcvcpu.h it then stands in for by its guard; the helpers' statics are visible to
   the test, which reads them. The switch is the real one, rdcvswt.asm assembled
   for the build host and linked with the test. */
#ifndef VXDFAKE_ALL_H
#define VXDFAKE_ALL_H

#define RDCV_WIN3

#include "../../../hostlib/vxd/rdcvlib.h"
#include "rdcvcpu.h"
#include "fakevmm.c"
#include "../../../hostlib/vxd/rdcvexec.c"
#include "../../../hostlib/vxd/rdcvclk.c"
#include "../../../hostlib/vxd/rdcvheap.c"
#include "../../../hostlib/vxd/rdcvpci.c"
#include "../../../hostlib/vxd/rdcvlog.c"
#include "../../../hostlib/vxd/rdcvcom.c"
#include "../../../hostlib/vxd/rdcvvmm.c"
#include "reset.h"

#endif
