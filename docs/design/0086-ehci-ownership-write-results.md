# 0086. EHCI ownership write results

This revises EHCI takeover and hand-back in record 0043, sections 3 and
5.3. EhciStartUp and EhciHandoff in src/ehci/hcehci.c report Acquired
for a completed takeover. Owed is set before attempting to assert OS
Owned, since a failed or late write can still reach the controller.
A live OS Owned bit or a write that may still set it keeps the
obligation until hand-back can settle it.

EhciHandoff checks writes to OS Owned and USBLEGCTLSTS. On a bus that
reports RDCU_E_PCI_UNCOUNTED (contract 0.37, src/include/rdcuhost.h),
the core checks the bits after the write. USBLEGCTLSTS uses the SMI
enable and write-one-to-clear masks in EHCI 1.0, Table 2-4. Verify only
the enable bits because status can latch again after the write. The forced
BIOS Owned clear following the 1 s wait logs an unconfirmed uncounted
clear and continues, since firmware can reassert that semaphore.

Failed takeover PCI writes leave the operational registers alone during
start and resume unwind. EhciRelease checks halt before releasing start
resources. After a resume takeover write fails, EhciCtlResume retires
the run conservatively and keeps the DMA because it cannot prove halt
without acting on the controller.

EhciBiosReturn checks OS Owned before any operational access or PCI
Command write (EHCI 1.0, sections 2.1.7 and 5.1). If it reads clear,
report NOT_ACQUIRED for an unproven acquisition and clear Owed. A
timed-out assertion may still reach the controller. While OS Owned reads
clear after a timeout, refuse without writes and retain Owed for a retry.
BUSY means the host did not submit this assertion. It leaves any earlier
pending assertion tracked. If this attempt already read OS Owned clear,
the blocked write cannot renew evidence from an earlier assertion. Drop
that evidence so hand-back with OS Owned still clear and no assertion
pending reports NOT_ACQUIRED with no writes and Returned clear.
After an unverified hand-back clear, the same NOT_ACQUIRED rule applies
if a later start reads OS Owned clear and its assertion gets BUSY.
If evidence of proven ownership still stands, a clear bit reports
SILENT without writes. The read cannot establish whether an earlier
attempt raised an SMI.

With OS Owned set, a late or unconfirmed assertion or a BIOS Owned bit
still set permits only relinquishing the semaphore. Firmware may still
be running its schedule, so the core leaves the operational registers and
PCI Command untouched. Otherwise the existing halt check, reset and PCI
Command restore precede the semaphore clear. A failed write reports
refusal and keeps Owed. NOTIFIED requires a verified clear with SMI on OS
Ownership enabled. The Windows PDO route serializes writes, so a
relinquish attempted while the assertion is still outstanding returns
BUSY and leaves Owed set for a retry.

On Windows 2000 and XP, if firmware reasserts BIOS Owned after the forced
clear and both semaphores are set at hand-back, the core clears OS Owned
only. The earlier hand-back could reset the controller and drop CONFIGFLAG
before clearing OS Owned. Leaving both alone protects the firmware's
controller state. Record this case in the 18.6-R reading if observed.

The AMD and VIA chip fixes (record 0020) and PCI Command bus-master
updates also check the returned status. An uncounted write is verified
against the quirk bit or Bus Master Enable, as applicable. The core
treats an all-ones read-back as unconfirmed because HsPciRead also
returns all ones on a failed read. A failed or unverified write is logged. The chip fixes and ordinary bus-master
updates remain best effort. The reset-failure hand-back still reports
RESET_FAILED, and logs an unconfirmed emergency bus-master clear.
The host suite checks applied and dropped uncounted writes, failed
read-back, and reported errors on these paths.

The EHCI host suite (tests/host/test_ehci_ct.c) covers failed, short and
uncounted writes, an ambiguous takeover, resume failure, and hand-back
retry when OS Owned is already clear. It checks that failed acquisition
leaves the running and halted firmware's registers and BME alone, that a
timed-out assertion leaves Owed set and can be relinquished without
reset or BME changes with firmware still running or BIOS Owned still set.
A timed-out chip fix followed by BUSY on OS Owned reports NOT_ACQUIRED
even after an earlier takeover and firmware reclaim. The test checks that
hand-back clears Owed, leaves Returned clear and writes nothing.
Successful relinquish clears both the seen and pending assertion flags.
A relatched R/WC status bit permits takeover.
