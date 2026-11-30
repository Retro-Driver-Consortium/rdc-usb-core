# Record 0080 step 3 configuration queue switch

The Windows driver submits slow configuration requests to the core
queue. XhciCfgService runs XhciCfgQueueRun after the owed releases.
XhciCfgQueueRetryContended uses ready tokens, and BOT idle observes
both ready and deferred work. The host's admission uses the IRP's
existing list storage. The host still owns cancellation arbitration,
request formatting, parking and completion.

## Moved code

Fifteen ranges of pinned xHCI98 src/hcd_cfg.c, 234 source lines in
all, now map to src/xhci/xhci_cfgqueue.c. They cover admission's
BOT latch reset and pending observation (217-219, 228-245), withdrawal
and deferral order (297-301, 375-381), device and shutdown flush
(483-506, 573-604), retry contention (7296-7337), and the worker's
failure and scratch guards, release ordering, link deferral and
normalized dispatch (7592-7623, 7627-7666, 7703-7708, 7729-7742,
7744-7751, 7757-7759). The range map holds the adaptations to those
lines. The former Windows scheduler, retry predicate and pending
traversal are removed from src/wdm/rdcu_hcd_cfg.c.

Windows supplies RdcuSvcXhciCfgDescribe over a two-word queue link
and reads the current composite descriptor during PREPARE. Pipe
identity lookup follows the claimed releases. The core preserves the
order of restored requests, counts deferral even when publication
loses to cancellation, and returns the count of shutdown completions.
Binding close and a winning cancel routine withdraw their own entries
before completing them. Whole-device selection retains the Windows
pre-walk refusal. Interface selection rechecks the active descriptor
before opening endpoints. Private stream opens return the negotiated
flags. The core returns remaining release debt and opens the device
gate before Done.

The contract remains 0.32. List (a) removes HcdCfgSlowRun and
hcdCfgRetryContended and adds RdcuSvcXhciCfgDescribe. List (b) adds
RdcuXhciCfgClaimBindingLocked and removes hcdCfgReleaseOne,
hcdCfgReleaseAgain, hcdCfgReleaseSettled, hcdCfgStreamsOpen,
hcdCfgStreamsClose, hcdCfgEndpointOf, hcdCfgReset, hcdCfgSelectAnswer,
hcdCfgSelectFunction and RdcuXhciBotSlowEnd. List (c) removes
BotLatch, FuncRelease and Counters.SuspSlowDeferred. The door still
reads ScratchHeld. HcdCfgFlushDevice forwards to the core queue until
step 4.

## Core readings

- build-usb.ps1 passes with four kits and all three link checks per kit.
  Each check reports zero names outside its contract or partial-link
  inputs. The four kits report the existing xhci_hubctl.c warning.
- tests/compile/build-contract.ps1 passes 22 compile legs.
- test-usb.ps1 passes all 308 host legs, 154 each with MSVC 6.0
  and Open Watcom. The queue suite passes 434 checks per compiler
  and its host model 341. The adapter suite passes 1660 per compiler.
  The BOT suite passes 2258 release and 2271 qemu checks per compiler.
- Nine altered copies fail the queue suites by assertion. They omit
  the admission latch reset, exclude deferred pending work, restore
  work behind the ready tail, match retries by stream, skip Windows
  pipe identities, drop the negotiated flags, claim a different
  binding, steal a cancellation, or complete before opening the gate.
- The range comparison covers 23 sources, 571 ranges and 1996 edits
  with zero failures. The three strip comparisons cover 105 source,
  60 host-suite and 37 RDCUQUAL files with zero differences.
- The rules check covers 215 source files. The xHCI part check covers
  415 entries and 576 state rows. Regenerating from the inventories
  produces 410 observed entries and 574 observed state rows. Every
  observed row is listed, and none of the retired rows is observed.
  The fragment check covers 53 fragments. The text check covers
  877 files.

## Windows readings

- The arrival comparison covers 153 files, 1719 permitted regions,
  143 line rules and 1054 field-move sites, with zero differences.
  The manifest check covers 300 rows.
- build-wdm.ps1 passes for x86 release, x86 qemu, amd64 release and
  amd64 qemu. The warning line counts for rdcuxhci.sys are 272, 274,
  0 and 12 in that order. Imports match the integration baseline
  for 13 binaries per flavour.
- Each surface scan reads 52 driver objects and 74 core objects.
  Release takes 335 names and qemu takes 430 on each architecture,
  with zero outside the part. The amd64 scans use native objects.
  The state check scans 5589 accesses and 1185 distinct items, with
  zero outside the part. IRQL statements cover 1146 functions in
  34 files with zero gaps. The fragment check covers 82 fragments.
  The text check covers 1738 files.
- The Windows host run passes 118 of 119 legs. test_csvc passes 92
  checks on x86 and 95 on amd64. test_cfgpure passes 383 on each.
  test_platxhci repeats the staging NT-rule failure of the integration
  baseline. check-settings.ps1 repeats its three boot conversion
  findings for RdcUsbLendKeyboard, RdcUsbBootLateWaitS and
  RdcUsbBootKeysPending.

The Windows host suites cover the pure walk and reply code. They do not
run Describe, Prepare or Done with an IRP/PDO. Their kind mapping,
deferred cancellation, binding-close completion, gate interaction and
request writeback are compiled and linked by the Windows production
build. The core's fake host exercises the transaction inputs and results.

Guest readings are deferred to the final split regression set.
