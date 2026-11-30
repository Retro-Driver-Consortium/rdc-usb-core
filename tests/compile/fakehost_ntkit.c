/*
 * fakehost_ntkit.c - the fake host of the host contract
 * (tests/host/fakehost.c) compiled after an NT kit's ntddk.h, with the kit's
 * driver flags (tests/compile/build-contract.ps1; roadmap task 1.6, question
 * 490). Compiled only: the fake is a host test and is run as one.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <ntddk.h>
#include "fakehost.c"
