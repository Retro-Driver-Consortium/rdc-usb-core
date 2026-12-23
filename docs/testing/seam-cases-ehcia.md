# The interim seam's EHCI cases on the fake host of the contract: chip fixes, take-over, companion mode, hand-back, interrupt path, stop and doorbell

Release 2's task 2.3-2, one of EHCI's two parts. Record 0056's step 11
deleted the interim seam's fake (`tests/host/fakeseam.c`) and the suites
over it; section 13.4 named, for EHCI, `test_ehci_chip` (the chip fixes),
`test_ehci_handoff` (the take-over), `test_ehci_mode` (the companion mode),
`test_bios_ehci` (its EHCI firmware model; the walk and the order across the
types are the shared layer's part of the task), `test_irq_ehci` (the
interrupt path) and `test_ehci_stop` (the stop and the doorbell) as having
cases `test_ehci_ct` did not cover. EHCI's schedule, zero-length packet,
control split and sleep (`test_sched_ehci`, `test_zlp_ehci`,
`test_ehci_ctlsplit`, `test_ehci_sleep`) are the other part. Each old suite
was read as it stood before that step
(`git show 3180b982^:tests/host/<suite>.c`, with `fakeseam.c` and
`fakeseam.h`), and every case was checked against today's contract suites
of the core: `test_ehci_ct.c` with `irq_watch_cases.h`,
`firmware_record_cases.h` and `qfake_ehci.h`, and `test_x98_ehci.c`.

The cases are in two new suites, both including `test_ehci_ct.c` for its
register model, its fake host's configuration space, its runner and its
helpers, as `test_x98_ehci.c` does, and driving the core through its table
`RdcuCoreEhci`:

- `tests/host/test_ehci_ctchip.c`: the chip fixes (`EhciChipFixes`, called
  on a created controller as `test_ehci_ct.c`'s `CasePciWriteResults`
  calls it, and their place in the start), the take-over, the companion
  mode through the work entry's port poll, and the hand-back
  (`RdcuCtlBiosReturn`). Its models: other functions' configuration space
  through the host's read of another function (`RdcuSvcPciReadAt`, led
  through the suite's own function before `test_ehci_ct.c` is included;
  the fake's own is called first for its checks); the USB Legacy Support
  capability at 68h and its firmware in the fake's configuration space,
  kept by the fake's write hook (EHCI 1.0, sections 2.1.7, 2.1.8 and 5.1);
  three ports with Port Owner and CONFIGFLAG's routing (sections 2.3.9,
  4.2.1 and 4.2.2); a log of every write of configuration space and of a
  register in order.
- `tests/host/test_ehci_ctirq.c`: the handler (`RdcuCtlInterrupt`) on a
  shared line, the poll (`RdcuCtlDeferred`), a controller reading all ones
  or failing, the interrupt switch (`RdcuCtlDelivery`), the doorbell not
  answered at a close and at a cancel, a controller marked removed with
  the host's fence made or refused (the core's `RdcuSvcBusMasterOff` led
  through the suite's own function, which notes what it finds), the start's
  halt and bus mastering, CONFIGFLAG at the stop, the halt at the host's
  request (`RdcuCtlHalt`) and a second controller with a window and a host
  of its own. Its wrappers of the model's register hooks count reads,
  writes, the handler's writes, each USBSTS cause a write acknowledges, and
  writes made once the controller reads all ones.

Both suites print each check as `FAIL [case] check` and the altered
copies' judge matches the whole case name. Neither `src/` nor
`tests/host/fakehost.c` nor `fakehost.h` was changed; no existing suite was
edited.

## Readings

Host readings, on this machine, of `6e082825`:

| Suite | MSVC 6.0 | Open Watcom 2 |
|---|---|---|
| `test_ehci_ctchip` | 402 checks passed, exit 0, 0 build warnings | 402 checks passed, exit 0, 0 build warnings |
| `test_ehci_ctirq` | 664 checks passed, exit 0, 0 build warnings | 664 checks passed, exit 0, 0 build warnings |

Run as `scripts\test-usb.ps1 -Compiler msvc6 -Suite test_ehci_ctchip -Out out\q-ehcia`,
the same for `test_ehci_ctirq`, and the same with `-Compiler ow`. Both
suites are registered with `RDCU_ON_CONTRACT` and `FH_DMA_MAX=256`, as
`test_ehci_ct` is.

## The altered copies

`tests/test-ehcia-seam-mutations.py` makes 70 altered copies of
`src/ehci/hcehci.c`, each in a temporary copy of the tree, and requires
each to fail its suite with both kits in the case or cases it names, after
the unaltered tree passes both suites with both kits; one copy is altered
in two places (the refusal of the line for a controller started polled is
made by the table's mode check and by the PCI step's, either alone
refusing). Groups: the chip fixes 11, the take-over 7, the companion mode
4, the hand-back 12, the handler 4, the unlink's wait 5, all ones and the
failure 5, the interrupt switch 3, the stop and the doorbell 8, the start's
halt and bus mastering 5, CONFIGFLAG at the stop 2, the halt at the host's
request 4. Read on the second build machine at `6e082825`, single reading:
the unaltered tree passes both suites in both host builds, and all 70
altered copies are rejected in both host builds, each in its named case or
cases (`70 altered copies, 0 not rejected as required`, 334 s).

After them the script makes 60 more, 130 in all: the copies the interim
seam's own records name, made again against the suites that took their
cases ([seam-altered-copies.md](seam-altered-copies.md) sets each old
copy beside its successor). A copy is rejected only when both kits built
it without a warning and its named case failed
(`tests/seam_mutations.py`).

Readings, on the second build machine: of `7099bbb6`, 117 of the 120
copies there were then rejected in both host builds; the other three
were not built without a warning, no reading. Their alterations written
again, the three, and the seven copies added after them, are rejected in
both host builds at `832c1a80`, and the last three at `81981f80`. Single
readings.

## The cases

(a) covered already, where; (b) moved, the new suite and case; (c) not
moved, why. A case of an old suite is one block of its `main` (a `Begin`,
a helper call, or a `Case =` within one) unless a row splits it. Where a
moved case asserts what the contract changed, the row says so.

### test_ehci_chip

| Case | | Where, or why |
|---|---|---|
| SB600 1002:4386 | b | `test_ehci_ctchip`, "SB600 1002:4386": the byte's bits kept, one read and one write of it, no other function read, the log line |
| SB600, bit 3 already set | b | "SB600 1002:4386, bit 3 already set" |
| SB700, SMBus revision 3Bh, 3Ah, 10h, 1Fh (fixed) and 39h, 3Ch, 0Fh, 20h, 30h, 40h, 00h (not), eleven cases | b | "SB700 1002:4396, SMBus revision ..." each: 53h, one write or none, the log, the scan stopping at 00:14.0 with the function read at its identity and revision. "The SMBus function never written": the contract's read of another function is read only, and the only write is the EHCI's own 53h, counted |
| SB700, no SMBus function, RdcUsbMaxPciBus at its default | b | the same name: 8,192 identity reads, nothing else, nothing written or logged |
| SB700, 3Bh given by the host | b | the same name: fixed, no scan, logged once. Its "asked once" is (c): on the contract the setting is latched at the start (`HsGetConfig` reads `USB_HC.Set`), never asked, so there is no ask to count |
| SB700, 40h given | b | the same name |
| SB700, no SMBus function, as the host says | b | the same name: no read of any function |
| SB700, 10h given, the function kept | b | the same name |
| SB700, an answer above FFh | b | the same name |
| SB600 and VT6212: the name never asked | b | "SB600 1002:4386 and VT6212: the given revision not used" and "VT6212 revision 60h, the given revision not used": with 3Bh latched, no other function read and nothing logged of it; the ask itself is (c), as above |
| SB700, SMBus on bus 3; on bus 3 with RdcUsbMaxPciBus 2 | b | the same names |
| SB700, SMBus function kept by the host | b | the same name. The contract names no identity for a kept function; the model answers the seam's FFFFh:0001h, an identity that is not the SMBus function's, with the header type true, which the scan's code still passes over |
| SB700, SMBus at function 3 beside a kept function 0; an alias at function 3 of a single-function device | b | the same names |
| VT6212 revisions 60h, 65h, 6Fh; bit 5 already set; revisions 5Fh, 70h, 00h, seven cases | b | "VT6212 ..." each |
| Beside: 1002:4387, 1106:3038, 8086:293A, 1106:4386 | b | the same names: no configuration access, nothing logged |
| Beside: 1022:7463 | c | the AMD-8111's EHCI is refused at `RdcuCtlCreate` with nothing allocated (`test_ehci_ct`, `CaseCreate`), so no fix is reached for it |
| EhciStart on an SB600 | b | "EhciStart on an SB600": the fix's write before the take-over's first write, with only the take-over's read of USBLEGSUP between them in the fake's count of configuration reads, and before the first register write |
| EhciStart on a VT6212, started again | b | the same name |
| EhciStart on an SB600 reading all ones | b | the same name: refused, no configuration access, no fix logged. The failed start's stop logs its own line (its halt cannot be read), so "nothing logged" is read as no fix logged |
| `FakeUnexpected == 0` | c | the seam fake's counter of services reached past the models; the contract's fake records each call the contract forbids, read by `NoViolation` at the end of every case |

### test_ehci_handoff

| Case | | Where, or why |
|---|---|---|
| the BIOS's enables with bit 13 set | b | `test_ehci_ctchip`, the same name, through the start: the exchange made, one 4-byte write of USBLEGCTLSTS after it, E0002000h written, only bit 13 left, the status bits cleared |
| bit 13 clear | b | the same name |
| a BIOS that never releases | b | the same name: forced, logged, BIOS Owned written clear, the same rule |
| a capability of another ID before the legacy one | b | the same name: the other capability not written |
| no extended capability | b | the same name: nothing read or written at 40h or above of configuration space (the reads counted by `test_ehci_ct.c`), the BIOS's enables as they were |

### test_ehci_mode

| Case | | Where, or why |
|---|---|---|
| an EHCI with companions another driver serves | b | `test_ehci_ctchip`, the same name: the start (CONFIGFLAG 1 once, port 3 routed back, no port written), the first poll through `RdcuCtlWork` (port 1 owner only, ports 2 and 3 reset, ended, then owner, in order 1, 2, 3, no device, no retry, no configuration access), every port reported `PS_OTHER_OWNER`, a second poll writing nothing, the device on port 1 leaving and a second one handed over, no read of another function at any time, CONFIGFLAG 0 at the stop after the halt. Its assertions on `UsbHcs` and `UsbHcCount` are (c): the seam's table of controllers is gone with step 11, and on the contract the companions are the host's |
| an AMD 1002:4396, the host answering the SMBus revision; no answer | b | the same names: no other function read, or the scan's reads; none at the stop or the release |
| `FakeUnexpected == 0` | c | as for `test_ehci_chip` |

### test_bios_ehci

| Case | | Where, or why |
|---|---|---|
| the lifecycle: the take-over | b | `test_ehci_ctchip`, the same name, through the start: Noted, Saved, Acquired and Owed, the BIOS released it |
| the lifecycle: a restart's take-over | b | the same name: a second start after the stop and the release |
| the lifecycle: a restart that fails before its take-over | b | the same name: a start ended by the cancel word before the take-over (the seam's failed allocation has no place before it on the contract, where the state is the create's): nothing written, Acquired and Returned cleared, Owed kept |
| the lifecycle: the hand-back, bit 13 set | b | the same name: HCRESET first with HCHalted read set, then the Command register's one write, then OS Owned written 0, the last write; the firmware's SMI, its bus mastering found set; CONFIGFLAG 0; no sleep |
| the lifecycle: a second hand-back | b | the same name: `RDCU_OK`, nothing written. Its outcome is `RDCU_BIOS_NOT_ACQUIRED` on the contract (nothing owed is answered so), where the seam left `USB_BIOS_NOTIFIED` |
| a first take-over ended in the release's wait, with its hand-back | b | the same names: Noted and Saved, owed, OS Owned written; relinquished with no take-over between. On the contract `Acquired` is set only when the take-over ends, so the case reads it clear and `OsOwnedSeen` set, where the seam read `Acquired` set |
| a first take-over ended in the release's wait, then a take-over | b | the same names: Saved kept by the next |
| a first take-over ended at USBLEGCTLSTS, then the next | b | the same names |
| bit 13 clear | b | the same name: silent, OS Owned cleared all the same, the last write, no SMI |
| not owned by the BIOS when found | b | the same name |
| no capability | b | the same name: nothing taken; `RDCU_OK` with `RDCU_BIOS_NO_CAPABILITY`, nothing written |
| the capability, never started | b | "the capability, never taken": a start ended by the cancel word before its take-over, since a controller never started has no register window on the contract: `RDCU_BIOS_NOT_ACQUIRED`, nothing written |
| HCRESET that never clears, with its second call | b | the same names: reset failed, OS Owned still set, bus mastering off, owed; the second from the reset, the Command register already right, only the offer after it |
| running at the hand-back | b | the same name |
| HCRESET that never clears, the Command register all ones; running at the hand-back, the Command register all ones | b | the same names |
| its halt not seen at its stop | b | the same name: `RDCU_E_FAILED`, refused, nothing written, still owed |
| the Command register as the firmware had it | b | the same name |
| all ones at the hand-back; from the operational registers only; from CAPLENGTH alone; from the Command register alone; from USBLEGCTLSTS alone; in the reset's wait | b | the same names (six cases) |

### test_irq_ehci

| Case | | Where, or why |
|---|---|---|
| another device, nothing of ours pending, on the line and polled | b | `test_ehci_ctirq`, "another device, nothing of ours pending, on the line" and "..., polled" |
| status bits USBINTR does not enable, on the line and polled | b | the same names |
| USB interrupt alone; USB error interrupt alone; host system error alone; the three enabled causes together | b | the same names: each cause acknowledged once in one write, no other, the line deasserted, Port Change Detect and Frame List Rollover left, a second call not ours writing nothing |
| unlink wait, another device interrupts after the answer, on the line and polled | b | the same names, the doorbell answered at the wait's third stall |
| a host system error taken by the handler, on the line | b | the same name: logged by the poll, once |
| all ones, on the line and polled | b | the same names |
| all ones once, then the registers back, on the line and polled | b | the same names. On the contract the removal tells the host the controller is gone (the cancel word, `UsbCtlTell`), so the work entry's port poll does nothing more and the device behind it is detached by the host's stop, gone, and the close: read there, with its absence told, its transfer ended as aborted and its default pipe closed (`Opened` clear; the core's state of the pipe kept with the controller's memory, as the halt cannot be read) |
| a fatal error, on the line and polled, the halt seen and never seen (four cases) | b | the same names. The seam's `UsbXferRetained` is the core's `HCD_OPS.Retained`, asked with the lock held; the seam's `UsbHaltController` is `RdcuCtlHalt` |
| the switch refused: the setting 0 | b | "the switch refused: polled at the start": a start in polled mode, the line refused `RDCU_E_PARAM` |
| the switch off with causes pending; on with a cause pending; refused, all ones inside the section | b | the same names; the pending look through `HsIrqSync` as `test_ehci_ct.c` makes it; the causes acknowledged by the deferred run's poll after the switch off; the fault placed just before the switch's synchronized step (`FhBeforeIrqSync`) |

### test_ehci_stop

| Case | | Where, or why |
|---|---|---|
| the doorbell answered at a pipe's close | b | `test_ehci_ctirq`, the same name: rung for each, both queue heads' descriptors freed, nothing kept, the stop proven, released |
| the doorbell not answered at a pipe's close | b | the same name |
| the doorbell not answered at a cancel, the halt seen and never seen | b | the same names. Callbacks on the contract are run by the deferred run the shared layer asks (`HsPollAfter`), so each is read after one; the seam's "only the halt written" is read as no register written but USBCMD and the stop's mask of USBINTR (record 0109) |
| the same, a query at each free of the release (record 0036) | c | the state the query reads (`EHC`) is made at the create and freed only at the destroy on the contract (record 0056, section 5.6); the release frees no state block a query could still hold |
| the doorbell not answered at a synchronous transfer's cancel, a contiguous buffer | b | the same name. The seam's synchronous `UsbTransfer` is gone; a synchronous request on the contract is the control transfer (`UsbControl`), its wait bounded by the suite: timed out, nothing moved, nothing left on its pipe, its queue head kept, nothing held. `test_ehci_ct`'s `CaseConfigDmaKept` reads the same on a bounced read |
| the doorbell not answered at a cancel, a contiguous buffer and client pages | b | the same name: ended before the cancel returned, its callback asked of the deferred run and run by it |
| a controller halted on its own before the doorbell; one that halts during the doorbell's wait | b | the same names |
| a controller that reads all ones during the doorbell's wait | b | the same name |
| a controller marked removed | b | the same name: the transfer still busy at the fence and ended after it. "Fenced once only" is read of the core's fences: the shared stop of a removed controller makes its own (record 0056, section 5.5) |
| a controller marked removed, the host unable to fence it | b | the same name |
| a controller marked removed, a transfer on client pages on an interrupt pipe, fenced and not fenced | b | the same names |
| a removal marked during an interrupt pipe's unlink | b | the same name, the removal marked at the first virtual millisecond of the wait |
| a controller that does not start; one that goes as the start times out | b | the same names. The second's log line is the failed start's stop's on the contract ("did not halt at the stop") |
| CONFIGFLAG at the stop, no companion controller; one companion controller | b | the same names. `test_ehci_ct`'s `CaseLife` reads CONFIGFLAG 0 after the stop with one companion too |
| CONFIGFLAG at a stop whose halt is not seen, with and without companions | b | "CONFIGFLAG at a stop whose halt is not seen, no companion" and "..., one companion" |
| CONFIGFLAG at the stop of a controller marked removed | b | the same name |
| a controller found running that halts; that never halts; that goes during the halt's wait | b | the same names |
| a controller that reads all ones at the start's read of USBSTS | b | the same name: refused, not reset, nothing written after it went, logged. The seam read it not kept; on the contract the failed start's stop cannot read its halt, so it is kept, and the case reads that |
| halted at the host's request, a transfer on client pages outstanding | b | the same name |
| halted at the host's request, Run/Stop set again by a concurrent write | b | the same name: Run/Stop written clear at each pass that reads it set |
| halted at the host's request between the doorbell's read and write of USBCMD | b | the same name, the halt on `test_ehci_ct.c`'s second thread at the doorbell's USBCMD read: Run/Stop and both schedule enables clear after. `test_ehci_ct`'s `CaseDoorbellHalt` reads Run/Stop alone |
| halted at the host's request, the halt never seen; with transfers outstanding | b | the same names |
| halted at the host's request, marked removed; never started | b | the same names (`test_ehci_ct`'s `CaseHalt` reads no write of the removed one; this case reads no access at all and the memory kept) |
| two controllers, one removed while the other runs | b | the same name: the second created on a host of its own, started, stopped, released and destroyed through the table while the first runs, no register of the first written, the first polled after. The seam's `UsbRemoveController` is the destroy |

Counts: 127 cases moved (b), none left to the contract suites alone (a),
four not moved (c): `test_ehci_chip`'s 1022:7463 and its `FakeUnexpected`
check, `test_ehci_mode`'s `FakeUnexpected` check, and `test_ehci_stop`'s
query at each free of the release; and the parts of moved cases the rows
mark (c): the SMBus setting's ask and `UsbHcs`.
