# Untested in release 2

This list records deferred readings and the evidence already available for the [release 2 roadmap](../roadmap-release-2.md).

## Windows 95

- Task 3.34-2. The Windows 95 guest reading still owes the switch to interrupts after the host connects its handler, and the watchdog falling back to polling (design record 0052, section 9.3).
- Task 8.5. The VxD helpers' waits and stalls across a held-off timer remain unread on Windows 95 OSR2 and retail (leg `s3-w95`, question 1221). Without a time-stamp counter, a wait can still end early by up to a timer period. The [sleep-service timing task](../roadmap-release-2.md#phase-8---the-vxd-helpers-shared-by-the-vxd-hosts) belongs to release 2.
- Task 3.7-2. The retired Windows 95 VxD image was not read with the OHCI OUT packet budget at the core pin of the [test record](ohci-out-packet-budget.md). The harness readings cover the core.
- Task 3.15-2. The retired Windows 95 VxD image was not read with the EHCI chipset changes. The [test record](ehci-chip-fixes.md) covers the AMD-8111, SB600/SB700 and VT6212 paths on host models.

## Windows NT 4.0 and WinWDM

- A single hosted Windows NT 4.0 emulator reading completed playback and capture on a physical Creative Sound Blaster X4 through `rdcuehci.sys` on emulated ICH9 EHCI (rdc-winwdm, `docs/testing/hosted-nt-real-usb-audio.md`). Capture completed slower than real time. The exact EHCI core pin is unverified. The release-pin isochronous cases remain unread.

## USB-disk boot and controller handoff

- Task 2.12. Release 2 carries Windows 95 and Windows 98 first edition USB-disk boot and the Windows 98 SE and Me handoff. Record 0075 preserves a single xHCI emulator reading that started the controller but presented no device in the boot window. The deferred readings follow rdc-usb-function-drivers record 0049.

## VxD sleep-service timing

- The VxD helpers' waits and stalls across a held-off timer were not tried on Windows 98 SE (leg `s4-w98se`). This is a release 2 sleep-service timing leg ([task 8.5](../roadmap-release-2.md#phase-8---the-vxd-helpers-shared-by-the-vxd-hosts)).
