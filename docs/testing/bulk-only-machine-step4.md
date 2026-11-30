# Record 0079 step 4: internal Bulk-Only transport and reopening

The internal transfer, command and medium check, Restore, Reopen and Retired
move from Windows into src/xhci/xhci_botctl.c. BudgetStart, BudgetSpent and
Sleep move with their callers, as does the remaining Windows port-cycle
helper. The original pinned hcd_bot.c ranges are 25-91, 435-459 and 502-842:
433 lines. The core unit grows from 343 to 794 lines; its header declares
the work-context entries and locked retirement. The three off definitions
leave xhci_adapt_off.c (41 lines), and enumctl, xferio and devev pass core
controllers. Windows rdcu_hcd_bot.c falls from 531 to 19 lines, retaining
only the host MDL unreadability diagnostic. Its boot-storage unit stays whole.

Sleep uses RdcuSvcSleep, aborts on cancellation and counts only completed
minimums, saturating each local budget. Reopen delays before either hold,
takes the serial hold before the controller lock, checks core and host idle,
latch, internal retirement and port cycle/re-presentation, then unpauses and
sets SYNC atomically. Pipe release follows both unlocks. A published transfer
that does not retire leaves scratch tainted and requests controller reset;
a refusal or a frozen device publishes nothing. Bounds keep a transfer in
the scratch control area and below the 32-bit physical-address limit.
The tag counter is controller-owned and survives start-value publication.
Restore requests replay with HCD_REPLAY_HOLD before checking the medium.

The final Windows completion route maps its live bounce through XbufMap,
so the internal observer copies bytes before callback and copy-back/unmap.
The temporary RdcuXhciBotEnd entry and its definition are removed. HostEnd
remains a reserved zero word in the carrier; the internal observer is the
only completion owner. The contract remains 0.28. No new host name is asked.
AdmitOutside, SlowEnd, sleep class and resolved values remain explicit inputs.

Regeneration from both native x86 surfaces and the complete state inventory
removes these list (b) rows: RdcuXhciBotEnd, XhciBotBuildCbw,
XhciBotParseCapacity, XhciBotParseCsw, XhciBotParseSense, XhciBotPortReset,
XhciBotSameMedium, XhciBotTurSense and XhciBotUsable. XhciBotKeepDefault
still has its Windows policy caller. List (c) loses eleven HCD_USB_DEVICE
rows: Bot, BotDciIn, BotDciOut, BotKeeping, BotRecorded, BotRecorded.Kind,
BotXfer, BotXfer.BytesTransferred, BotXfer.UsbdStatus, BotXferArmed and
BotXferDone. BotLatch remains for a host write and narrows from rw to w.
Other rows and annotations stay; no host use of a removed row remains.

## Checks

- ranges.py: 16 sources, 437 ranges, 1799 edits, zero failures; all
  destinations compare with zero differences. strip_compare.py: 107 files,
  403156 code tokens, 88 permitted regions, zero differences; 50 range-built
  files left to ranges.py.
- check-rules.py: 202 source files, zero violations; both part lists held
  to their definitions. The existing stdarg.h pending allowance stays.
- Targeted test-usb.ps1 machinery, MSVC 6 and Open Watcom: 24 suites,
  48 passing legs, zero failed legs. The selection is step 3's twelve suites
  plus test_xhci_claim, devev, done, fill, gone, iso, isopub, plan, promote,
  ringagain, wideopen and xfermark. A scratch runner selects the unchanged
  repository definitions and build/run machinery. Botctl has 2251 release
  and 2264 QEMU checks; xadapt_bot 513, xhci_adapt 1517, xadapt_pipes 541
  and devev 527, each compiler with zero failures. Counting stubs and the
  retirement controller expectation follow the new internal boundary.
- Botctl drives TUR success, no medium, four attention retries and refusal
  of a fifth, becoming-ready success and its bound, all three budgets,
  capacity 10 to 16, changed capacity/block size, malformed tag/residue,
  phase status and short CSW, usable length, held/tainted scratch, frozen
  admission, refusal, timeout and sleep cancellation. It checks serial then
  controller ordering, no sleep inside a hold, release after both holds,
  delayed host request arrival, uniqueness/latch/idle/cycle refusals, local
  tag continuity and keep-off retirement with the event signalled.
- Thirteen MSVC QEMU altered copies fail: missing transfer/check/ready
  budget (one failure each), frozen check (one), taint (six), reset (six),
  medium comparison (two), usable length (one), sleep cancellation (11),
  uniqueness (two), host idle (six), early unpause (eight) and release
  inside a hold (23). Baseline: 2264 checks, zero failures.
- build-usb.ps1: NT4, Windows 2000, WDK 7.1 amd64 and Open Watcom compile
  checks and the complete contract-image link pass. The partial link
  failed on RdcuXhciDevHandle and the five stale BOT host-name rows;
  step 5 reconciles that list and repeats the build.
- Fragments: 27 of nine shared lists gather. Text: 787 ASCII/CRLF files,
  16 self-test cases. The paired Windows record holds its four-image,
  exact import parity, arrival, settings, IRQL and state/surface readings.

No unresolved design deviation remains. The lane commits the core half,
then pins Windows to it, preserving the pin's comment header. No guest
reading was made under the owner's split regression instruction. Step 5
remains: the final integration, list, settings and provenance audit; guest
regressions are reserved for the lane's final set. SlowEnd's later cut is
record 0080's work, and the host-only admission boundary still needs
AdmitOutside.
