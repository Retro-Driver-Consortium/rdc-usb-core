# Record 0079 step 5: final Bulk-Only ownership audit

No function body or contract declaration moves in this pair. Contract 0.28
stays. The final provenance entries cover all eleven hcd_bot.c ranges:
734 pinned source lines in xhci_botctl.c, with 108 lines in seven host
ranges; all 842 original lines are partitioned once. The core's gathered
map keeps each range hash, adaptation and reason. Windows keeps only its
MDL diagnostic in rdcu_hcd_bot.c; boot-storage and PDO identity stay whole.

## Final lists

xhci-part-lists.py regenerates 443 entry rows and 777 state rows from the
final Windows x86 release/QEMU surfaces and full host state inventory.
The final lists use exactly those row keys and access modes, with
existing feature and lock annotations preserved. No unlisted row is added.

The entry list removes HcdCfgResumeReplay, HcdIoDeviceIdleLocked,
HcdIoPipeRelease, HcdIoPipeUnpauseLocked, XhciTdSizeFormOf and
XhciXferSubmitNormal. No Windows C caller remains. The unused declaration
of HcdIoDeviceIdleLocked in the Windows header is not a call. The state
list removes HCD_USB_DEVICE.Pipes.EndpointAddress and
XHCI_CORE.Hc.HcInfo.HciVersion, PortRepresent and ScratchPa. These no longer
occur in the host inventory. PortCycle narrows from rw to w and
ScratchTainted from rw to r. No additional off definition is removed.

The retained BOT entries are AdmitOutside (host-only rejected admission),
SlowEnd (the host slow queue until record 0080), SleepClass and Values
(resolved host inputs), and XhciBotKeepDefault (the Windows policy caller).
BotLatch remains w for the host slow-queue invalidation. ResumeKeepOn,
ResumeKeepBot and QemuBotDelayMs still have settings users; the two
XportBot counters still have host writers. Other retained fields remain
owned by their current host callers. No list removal hides a host use.

The raw link exposed a missed host-name reconciliation in steps 3 and 4:
RdcuXhciDevHandle was unlisted and five HcdBot names were stale. Those
steps' testing records now state that failure accurately. This pair
removes HcdBotFlags, HcdBotLatch, HcdBotReopen, HcdBotRestore and
HcdBotXferRetired from xhci-host-names.txt and lists RdcuXhciDevHandle.
That portable accessor is supplied by xhci_adapt.c, omitted by the raw
partial link and present in the complete contract-image link. No new
host implementation or exemption from the complete-image check is added.

## Checks

- Core arrival ranges: 16 sources, 437 ranges, 1799 edits, zero failures;
  every destination compares at zero differences. Whole-file comparison:
  107 files, 403156 code tokens, 88 permitted regions, zero differences;
  50 range-built files left to ranges.py. Comparator self-test: 96 checks,
  zero failures. Part-list self-test: zero failures.
- Full test-usb.ps1 -Compiler msvc6,ow -Rebuild: 141 suites, 282 passing
  legs, zero failed legs. Botctl release/QEMU: 2251/2264 checks;
  xadapt_bot: 513; xhci_adapt: 1517; xadapt_pipes: 541; each compiler
  reports zero failures. The protocol, configuration and retry suites
  are included. No altered copy is newly run for this list/document pair;
  steps 1 to 4 record their own altered-copy evidence.
- Final build-usb.ps1 exits zero on NT4, Windows 2000, WDK 7.1 amd64 and
  Open Watcom. Each partial link: 159 unresolved, 100 listed seam names,
  zero outside its allowed set and no stale name. Each complete xHCI
  contract-image link: 51 unresolved contract services, zero seam names,
  zero outside the contract. The header-only link has 33 contract services.
- Rules: 202 source files, zero violations. The existing stdarg.h pending
  allowance remains. The final generated rows equal the lists after
  ignoring comments and annotations; all retained state modes agree.
- Fragments: 27 of nine shared lists gather. Text: 788 ASCII/CRLF files,
  with 16 checker self-test cases.
- Windows: four images build; exact import sets match the saved baseline
  before step 2's observer cut (76/77/66/67 entries, zero differences).
  Release and QEMU surfaces have 375/468 names from 51 driver and 68 core
  objects, zero outside the contract and part list. Its paired testing
  record holds the full state, settings, IRQL, fragment and text counts.

The optional refresh-arrival-sha.ps1 -Check self-test cannot replace its
scratch manifest under the sandbox (access denied); it is not claimed as
passing. The required pinned-source comparisons pass. No arrived source
or manifest is changed by this audit.

No unresolved design deviation remains. The lane commits this core half
first and repins Windows, preserving the pin's comment header, before its
paired commit. The owner reserves every guest reading for the final split
regression set: none is run or claimed here. Record 0079's implementation
steps 1 to 5 are complete; the final guest evidence stays with that set.
No roadmap task is ticked by this audit. SlowEnd's later cut belongs to
record 0080 and the host-only admission entry remains until its boundary
moves.
