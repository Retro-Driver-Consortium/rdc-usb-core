@echo off
rem run-host-tests.cmd - build and run this driver's host-side unit tests.
rem
rem These run on the build host, not in a virtual machine: they cover the pure
rem hardware-logic core of src\xhci and the ABI declarations there, and the
rem connection manager's tiers A and P in src\usb4, compiled with
rem XHCI_HOST_TEST, with no header of the Windows driver kit.
rem
rem   test_membuf  - the controller common-buffer layout and context strides
rem                  (xhci_mem.c)
rem   test_packet  - the usbport miniport ABI (xhci_usbport.h) and the
rem                  extension structures usbport allocates for the miniport
rem   test_list    - the list link a host build takes from xhci_list.h
rem   test_ring    - TRB encoding, ring wrap/cycle, ring-full detection, and
rem                  the event-ring consumer (xhci_ring.c)
rem   test_cmd     - the command engine (xhci_cmd.c) with the controller
rem                  sequence's two command-ring rebuilds (xhci_init.c),
rem                  over a modelled controller: the abort's event orderings,
rem                  the kept aborted TRB's lifetime, the divergences, and the
rem                  restart after a rewrite, wrap included
rem   test_caps    - the extended-capability walk, port classification, and
rem                  PSI speed decoding (xhci_caps.c)
rem   test_port    - PORTSC write construction, the logical-port map and the
rem                  per-port shadow (xhci_port.c)
rem   test_xfer    - the transfer engine (xhci_xfer.c): Setup/Data/Status
rem                  and Normal TD construction, the scatter/gather walk and
rem                  its 64 KB splits, the pending-transfer queue, and what a
rem                  Transfer Event means to one transfer
rem   test_iso     - the isochronous engine (xhci_xfer.c): the Isoch TRB's
rem                  own fields including TBC/TLBPC, the Valid Frame Window
rem                  across both of its wraps, and the per-packet completion
rem                  write-back into the parameter block
rem   test_td      - the same builders over the bus driver's own mapping: a
rem                  model of hcd_io.c's chunk plan, hcd_dma.c's page-cut SG
rem                  list and hcdIsoFill's block, swept over buffer offsets,
rem                  lengths, packet sizes, map-register grants and physical
rem                  layouts, every TRB checked against the page table
rem   test_enum    - the enumeration state machine (xhci_enum.c) and the
rem                  first answer's settle rules
rem   test_link    - the SuperSpeed link of a USB3 root port and the hold
rem                  placed on it (xhci_link.c): PORTSC to link state, the
rem                  bounded warm-reset recovery and its give-up, the hot or
rem                  warm reset policy, U3 resume, and the hold's release
rem                  rules case by case
rem   test_pipe    - the URB-side computations (xhci_pipe.c): SETUP
rem                  building, interface and endpoint parsing, the configure
rem                  plan, the buffer split and the isochronous URB checks
rem   test_func    - the composite split with and without an IAD, the filtered
rem                  configuration descriptor, the function ids, and the
rem                  instance ids from the serial number or the location
rem                  (xhci_func.c)
rem   test_hub     - the hub class's pure half (xhci_hub.c): the hub
rem                  descriptor, the status-change bitmap, the port decision,
rem                  the reset progress and speed bits, the depth and multi-TT
rem                  rules and the instance key
rem   test_sshub   - the SuperSpeed hub class's pure half (xhci_sshub.c): the
rem                  0x2A descriptor, the link-state field, the port decision
rem                  over every SuperSpeed change bit, the hot or warm reset
rem                  over every link state, its progress and clears, the
rem                  extended port status, sublink rates, the downstream
rem                  Protocol Speed ID, the pairing rule, and a held U3 link's
rem                  resume and its progress
rem   test_stream  - bulk streams' pure half (xhci_stream.c): MaxPSASize, the
rem                  companion's MaxStreams, the grant and the array size, the
rem                  block layout, the Stream Context, the Endpoint Context's
rem                  stream fields, Set TR Dequeue with a Stream ID, the
rem                  doorbell value and the event's stream
rem   test_xport   - the mass-storage transport policy (xhci_xport.c):
rem                  Bulk-Only or UAS for an interface offering either, and
rem                  the hardware and compatible ids that follow
rem   test_bot     - the Bulk-Only transport machine of the resume keep
rem                  (xhci_bot.c): CBW, data and CSW framing, the fail-closed
rem                  transitions, SENSE, the reset recovery, the capacity
rem                  record and the parsers
rem   test_psw     - the Intel port switchover (xhci_psw.c): the device-id
rem                  gate, the board exemption, the RdcUsbIntelPortSwitch rule,
rem                  and the route and release over a modelled config space -
rem                  write order, values, refusals; value 2's bypass, the
rem                  accepted-write set and the lifetime that releases only it;
rem                  the hold while Windows Setup runs: each reading's
rem                  classification, the 1296 Setup combinations against a
rem                  rule stated apart, the PE tests, the image state, the
rem                  setting, the first-session guard over a modelled registry
rem                  through every failure and recovery, the held lifetime's
rem                  no access, the shutdown predicate and the record
rem   test_pirq    - the Intel PCH interrupt routing quirk (xhci_pirq.c): the
rem                  RdcUsbIntelIrqRoute rule, the reviewed pairs, the target
rem                  PIRQ in APIC and PIC mode, the delivery, and the run over
rem                  a modelled machine
rem   test_tol     - controller tolerance (xhci_tol.c): the three values, the
rem                  tolerance clock's ticks at each interval's boundary, the
rem                  interval cap with fast polling, the soft retry, cycle and
rem                  halt decisions, the backstop, location budgets, the
rem                  recovery window and the all-ones episode
rem   test_retry   - a controller stopped after repeated failures, tried
rem                  again (xhci_retry.c): the value, the waits and their
rem                  backing off, the clean run, the machine and its burst,
rem                  the port episodes and their continuity, the storm limit,
rem                  the admission, the leave flag's table, the latched
rem                  resume's phase, the sweep's holds, the status word and
rem                  the block's shape
rem   test_strict  - strict mode's command precondition table (xhci_strict.c):
rem                  every command type x DW3 bit 9 x slot state x EP State,
rem                  the Configure Endpoint flag rule and the refusal codes
rem   test_inj     - the qemu flavour's fault injection (xhci_inj.c): the
rem                  trigger value's fields and sequence rule, the ports a
rem                  fault may be aimed at, and every register answer - PEC,
rem                  the over-current's PP/OCA/OCC through release and
rem                  repower, all-ones USBSTS, the BME read-back
rem   test_susp    - selective suspend's pure half (xhci_susp.c): the switch
rem                  and capabilities, D-IRP admission, the device's decision
rem                  (composite last Dx, D0 during SUSPENDING, epoch-stamped
rem                  Dx, the latch, START's reopening), the suspend and resume
rem                  steps and every outcome, root and hub wake evidence, the
rem                  claim by stamp, WAIT_WAKE, the idle notification's claim
rem                  and settlement, and exhaustive interleavings of the
rem                  cancel handshake and the callback phases
rem   test_log     - the optional log ring (xhci_log.c): the record shape byte
rem                  for byte, the switch gating the append itself, the record
rem                  cap, the wrap and which byte it loses, the drain across a
rem                  wrap and into a short buffer, the three flush verdicts,
rem                  that a failed hand-over still empties the ring, and the
rem                  per-code error budget
rem   test_dbg     - the qemu flavour's trace line builder (xhci_dbg.c): every
rem                  line that fits byte for byte as the builder's reference
rem                  makes it, a longer one split into marked pieces of at
rem                  most 127 bytes that rebuild it, the word dump's lines
rem   test_desc    - the configuration-descriptor snoop (xhci_desc.c): which
rem                  EP0 setup packets are worth capturing, the descriptor
rem                  walk fed at every chunk size, the isochronous bInterval
rem                  table with its alternate-setting conflicts, and the
rem                  Table 6-12 conversion in xhci_ctx.c
rem   test_xpipe   - the TD planner (xhci_xpipe.c): TDs of at most 31
rem                  elements cut from one wide mapping of a URB,
rem                  packet-aligned but the last
rem   test_stage   - staging's pure half (xhci_stage.c): the shared pool from
rem                  RdcUsbStagePoolKiB, a run of staging cut at 64 KB lines, a
rem                  chunk from its room, an isochronous share and the boot
rem                  ledger's cap
rem   test_poll    - polled event delivery (xhci_poll.c): the three values,
rem                  the delivery and its reason, the deadlines, the poller's
rem                  ownership machine and roles, the watcher's verdict, the
rem                  period and the retirement, and the finer timer's request
rem                  machine, schedules and phase observer
rem   test_quirk   - Linux's xHCI controller quirks (xhci_quirk.c): each
rem                  value's reading, value 2, every listed id matched and its
rem                  neighbours refused, VIA vendor-wide, the packed word,
rem                  RdcUsbXhciMsiAvoid's decision
rem   test_own     - endpoint ring ownership (xhci_own.c): every step of an
rem                  interface switch under every command, SET_INTERFACE,
rem                  clear and rollback outcome, driven over a modelled
rem                  controller and ring pool - no ring free while a context
rem                  may name it, none leaked, the 64-context bound - and the
rem                  one-setting descriptor walk
rem
rem The connection manager's tiers A and P (src\usb4; xHCI98's cm\ and net\,
rem the folders named below), each suite over the files it names, the host
rem interface modelled in tbt_fake.h and the USB4 fabric in u4_fakefab.c:
rem
rem   test_cm      - the pure half of rdcucm.sys's start (cm\cm_vals.c): the
rem                  role a PDO's hardware ids name (NHI or tunnel-bridge
rem                  filter), the vendor, device and class parsed from them,
rem                  the NHI profile table, and the registry values'
rem                  defaults, refusals and bounds
rem   test_tbt_ring - the host interface's ring 0 (cm\tbt_ring.c): the USB4
rem                  2.0 Appendix A.2 CRC-32C vectors, start and stop,
rem                  transmit and receive across the wrap, both rings'
rem                  exhaustion, a frame over its buffer, bad trailers, the
rem                  control read's sequence numbers, stale answers,
rem                  timeouts, retries and notifications
rem   test_tbt_icm - the firmware connection manager client (cm\tbt_icm.c):
rem                  every Alpine Ridge frame ICM-PROTOCOL.md quotes as
rem                  observed, the bind, plug, approve, unplug, resume and
rem                  reconciliation sequences, a disconnect inside a 10 s
rem                  approve, timeouts, retries, the error flag, and the
rem                  uncaptured Falcon Ridge, Titan Ridge and Ice Lake rows;
rem                  and the host-to-host links: each row's 0x06, 0x07, 0x10
rem                  and teardown in Linux's layouts, a far host of
rem                  tbt_xdp.c's engine to the service up and down, the
rem                  unplug, the approve's failures, the keying, Lost and the
rem                  owed teardown, the rediscovery and RdcUsbCmNet 0
rem   test_tbt_xdp - the inter-domain discovery and the USB4NET service
rem                  (cm\tbt_xdp.c): the IDS 2.0 UUID examples, its Table
rem                  4-10 sample block word for word and the parser's
rem                  refusals, every packet's layout, the MAC and HopID rules,
rem                  two engines over a modelled link (bonding, the firmware
rem                  CM, a single lane, no answer) and packets shaped as
rem                  Linux's thunderbolt-net shapes them, against its
rem                  structure layouts
rem   test_tbt_hw  - the hardware profiles, the Ice Lake family's force-power
rem                  sequence and the connection manager's selection
rem                  (cm\tbt_hw.c), and its id table checked against
rem                  cm_vals.c's for every Intel and AMD id; every outcome
rem                  and inert reason
rem   test_tbt_topo - the Thunderbolt tunnel ports' pure half (cm\tbt_topo.c
rem                  and cm\tbt_chain.c): the discovery, the port readings
rem                  and the poll over a modelled machine whose P14s half is
rem                  a captured configuration space, and the chained
rem                  tunnels' bindings
rem   test_tbt_brnum - the bus numbers rdcucm.sys gives the bridges a tunnel
rem                  brought up below a tunnel port on 98 SE and ME
rem                  (cm\tbt_brnum.c)
rem   test_cm_osc  - the 98 SE and ME platform USB4 handover's pure half
rem                  (cm\cm_osc.c, cm\cm_oscc.c): the ACPI tables' checks,
rem                  MCFG and ECAM, the AML walk, the methods' hashes, the
rem                  second tier's canonical form and the match
rem   test_cm_live - the host interface's liveness monitor (cm\cm_live.c):
rem                  its states, cadence, recovery and gate
rem   test_tbt_select - the selection of a profile (cm\tbt_hw.c): every row
rem                  of its table, every NVM_AUTH_DONE/ICM_EN combination,
rem                  the interface and router versions, and each negative
rem                  case inert, never the other profile
rem   test_u4cm    - the USB4 software connection manager (cm\tbt_u4cm.c)
rem                  over the fake fabric of u4_fakefab.c: both emulator host
rem                  models, two domains, USB4 and Thunderbolt 3 device
rem                  routers, hot plug and unplug in every wait, quick
rem                  re-plugs, bonding and its fallback, the TMU, the Detect
rem                  gate, the USB3 handshake, router operations each
rem                  unsupported, failing or hanging, discovery, holding and
rem                  cleaning, quarantine, the statement's gating and anchor,
rem                  links below depth 1, eject, suspend and resume, and the
rem                  ASM2464 device router's captured quirks
rem   test_u4v2    - the same connection manager as a Ver. 2 Connection
rem                  Manager over the same fabric's USB4 version 2 routers:
rem                  CMUV by version and as found, Set Capabilities and its
rem                  read-back, two-DW path writes, the enhanced TMU, CV
rem                  found, Gen 4 Link Recovery, Extended Encapsulation, Gen
rem                  4 links symmetric and asymmetric, RdcUsbCmUsb4V2 0; Gen
rem                  4 Link Recovery enabled, its recovery check and its
rem                  clears
rem   test_u4xd    - the software connection manager's inter-domain links
rem                  (cm\tbt_u4cm.c with cm\tbt_xdp.c): a far host over the
rem                  fake fabric, both bonding roles and none, the two path
rem                  entries and their credits, the unplug, the stop's
rem                  Logout, no answer, a loop, one service per NHI and
rem                  RdcUsbCmNet 0
rem   test_cm_dsd  - the ACPI-named tunnel-port source's _DSD reader and
rem                  ACPI name normalisation (cm\cm_dsd.c)
rem   test_cm_rirq - the NHI's ring interrupt (cm\cm_rirq.c): the cause's
rem                  geometry, the service routine's outcomes, the storm
rem                  count, the mask by host contract, the watchdog, the
rem                  order down's end
rem   test_cm_net  - the Thunderbolt networking data rings' pure half
rem                  (cm\cm_netr.c): descriptors, completion, reaping, the
rem                  wrap, the reservation's tokens and the network PDO's
rem                  gate under the removals' interleavings
rem   test_net_frame - Thunderbolt networking's USB4NET framing core
rem                  (net\net_frame.c): the transmit split, the Frame ID
rem                  rule, every receive drop and the reassembly, and the
rem                  receive segmentation over IPv4 and IPv6 with its
rem                  refusals
rem
rem THE SECOND ARCHITECTURE. Two suites are compiled and run twice: once with
rem MSVC 6.0 for x86, and once with WDK 7.1's amd64 cross compiler, as
rem test_packet_amd64 and test_membuf_amd64.
rem
rem   test_packet_amd64  xhci_usbport.h declares three structures and a
rem                      registration packet that change shape under _WIN64 -
rem                      the packet by 0x114 bytes - and without this leg the
rem                      only thing that compiles that half is a driver build,
rem                      so an amd64 layout error would be caught by an amd64
rem                      driver build or not at all. It is a real second
rem                      measurement rather than a compile check: every
rem                      expectation in test_packet.c that differs between the
rem                      two architectures carries both numbers, read from the
rem                      amd64 usbport.sys and usbehci.sys.
rem   test_membuf_amd64  the controller common-buffer carve, whose numbers must
rem                      NOT move with the pointer width and are checked here
rem                      rather than argued: nothing in the layout is a sizeof.
rem                      A standing check, so the day a pointer-sized member
rem                      reaches the region map the suite says so instead of a
rem                      target doing it.
rem
rem The amd64 leg drops /Za, which the x86 leg keeps. The WDK's own CRT headers
rem are not C89-clean (stdio.h reaches specstrings.h and driverspecs.h, which
rem spells macro names with '$'), and nothing is lost: the x86 leg compiles the
rem same two files under /Za, so the dialect gate still sees every line of them.
rem Set WDK71 to override the WDK location.
rem
rem Neither of the two ways this leg can come up short is allowed to read as a
rem clean run, because the thing it checks is invisible everywhere else. With no
rem WDK 7.1 it is skipped by name and the verdict says "x86 only"; on a 32-bit
rem host the binaries are built but not run - which still fails on the header's
rem own _WIN64 asserts, and still is not the hand-typed offset table - and the
rem verdict says that instead.
rem
rem Uses MSVC 6.0, run in place out of the tools\MSVC600 folder at this
rem repository's root, found relative to this script, so a clone compiles
rem wherever it is unpacked. Set MSVC6 to override the location. Having no DDK
rem dependency in the core is the point, but "any C89 compiler" is not the
rem claim: dozens of the suites' identifiers run past C89's 31 significant
rem characters, so the compilers this runner is written for are MSVC 6.0 and
rem WDK 7.1's cl, both of which keep 247.
rem
rem Exit code 0 = all checks passed.

setlocal DisableDelayedExpansion

set REPO=%~dp0..
if "%MSVC6%"=="" set MSVC6=%REPO%\..\tools\MSVC600
if "%WDK71%"=="" set WDK71=%REPO%\..\tools\WinDDK71
if not exist "%MSVC6%\VC98\BIN\cl.exe" goto nocompiler

set PATH=%MSVC6%\VC98\BIN;%MSVC6%\Common\MSDev98\Bin;%PATH%
set INCLUDE=%MSVC6%\VC98\INCLUDE;%REPO%\..\src\xhci;%REPO%\..\src\usb4;%REPO%\..\src\include;%REPO%\..\src\common
set LIB=%MSVC6%\VC98\LIB

cd /d "%~dp0"

rem Every file a suite makes - objects, binary, captured output - goes in a
rem directory of this run's own under test\out\ (ignored), never under %TEMP%
rem or beside the sources: two runs at once, from two worktrees or from an x86
rem and an amd64 build of one tree, would share one capture per suite under
rem %TEMP% and clobber each other's, and a suite read that way "died before
rem printing a result". mkdir is the claim, since it fails on a directory that
rem exists: two runs started in the same second draw the same %RANDOM%, and the
rem loser draws again. Relative, so the /Fo and /Fe arguments hold no space.
rem Only a name that exists is a collision: any other mkdir failure (no rights,
rem a full disk) fails at once, and twenty collisions in a row fail too.
if not exist out mkdir out
if not exist out\ goto nooutdir
set CLAIMTRIES=0
:claimrundir
set /a CLAIMTRIES+=1
if %CLAIMTRIES% GTR 20 goto norundirfree
set "RUNDIR=out\r%RANDOM%%RANDOM%"
mkdir "%RUNDIR%" 2>nul && goto claimedrundir
if exist "%RUNDIR%" goto claimrundir
set "RUNDIR="
goto norundir
:claimedrundir

rem Every suite runs even after one fails: the whole point of the host suite is
rem that a second failure costs milliseconds, not another build.
set "SUITEFAILED="
set "SUITEBLOCKED="
set "SUITESKIPPED="
set "SUITEPARTIAL="

call :run test_membuf "test_membuf.c ..\..\src\xhci\xhci_mem.c"
call :run test_packet "test_packet.c" & call :run test_list "test_list.c"
call :run test_ring "test_ring.c ..\..\src\xhci\xhci_ring.c"
rem test_cmd compiles xhci_cmd.c and xhci_init.c into its own file by
rem #include, unchanged, and answers their outward calls itself - the
rem registers of xhci_pci.c, the timer and reset services of hcd_svc.h, the
rem slot layer - with a modelled controller that executes the command ring.
rem It links the pure files the two reach.
call :run test_cmd "test_cmd.c ..\..\src\xhci\xhci_ring.c ..\..\src\xhci\xhci_xfer.c ..\..\src\xhci\xhci_tol.c ..\..\src\xhci\xhci_log.c ..\..\src\xhci\xhci_xpipe.c ..\..\src\xhci\xhci_caps.c ..\..\src\xhci\xhci_mem.c ..\..\src\xhci\xhci_port.c ..\..\src\xhci\xhci_quirk.c ..\..\src\xhci\xhci_stage.c ..\..\src\xhci\xhci_cmdtimer.c ..\..\src\xhci\xhci_frameax.c ..\host\xhci_cmdreset_fake.c"
call :run test_caps "test_caps.c ..\..\src\xhci\xhci_caps.c"
rem test_port links xhci_caps.c too: the root-hub map is derived from the
rem port classification, so XhciRootHubBuild asks XhciPortIsManaged and
rem XhciPortIsUsb3 which ports it may present rather than re-deciding it from
rem the class codes. Every protocol port is managed and only a USB 2.0 one
rem gets a hub port, so the refusal pinned is "no USB 2.0 port".
call :run test_port "test_port.c ..\..\src\xhci\xhci_port.c ..\..\src\xhci\xhci_caps.c"
rem test_ctx links xhci_mem.c: the context *encoders* are its subject, but where
rem one context ends and the next begins is the carve's answer, and pairing them
rem is what makes "eight DWORDs whatever the stride" checkable at both strides.
call :run test_ctx "test_ctx.c ..\..\src\xhci\xhci_ctx.c ..\..\src\xhci\xhci_mem.c"
call :run test_topo "test_topo.c ..\..\src\xhci\xhci_topo.c"
rem test_xfer links xhci_ring.c: the transfer engine's whole job is to
rem produce TRBs and then read completion events back off the ring it wrote
rem them to, so testing it against a stub ring would test neither half.
rem It links xhci_tol.c as well, whose soft-retry decision the engine's
rem interception asks; so do the two suites below.
call :run test_xfer "test_xfer.c ..\..\src\xhci\xhci_xfer.c ..\..\src\xhci\xhci_ring.c ..\..\src\xhci\xhci_tol.c ..\..\src\xhci\xhci_xpipe.c"
rem test_iso links the same three files and for the same reason.
call :run test_iso "test_iso.c ..\..\src\xhci\xhci_xfer.c ..\..\src\xhci\xhci_ring.c ..\..\src\xhci\xhci_tol.c"
rem test_td links xhci_pipe.c as well: hcd_io.c fills the isochronous block
rem with its packet-length and fragment helpers, so the block the engine is
rem given here is built by the same code that builds it in the driver.
call :run test_td "test_td.c ..\..\src\xhci\xhci_xfer.c ..\..\src\xhci\xhci_ring.c ..\..\src\xhci\xhci_pipe.c ..\..\src\xhci\xhci_tol.c ..\..\src\xhci\xhci_xpipe.c"
rem test_enum links nothing else: the enumeration machine is a pure
rem transition function, driven here with no controller.
call :run test_enum "test_enum.c ..\..\src\xhci\xhci_enum.c"
rem test_link links xhci_port.c for the PORTSC writes its actions become, and
rem xhci_caps.c because xhci_port.c's root-hub map asks it which ports exist,
rem and xhci_enum.c so the port-change feed is checked against a real machine;
rem xhci_ctx.c and xhci_mem.c so that a vector reads the Slot Context's speed
rem from the real encoder.
call :run test_link "test_link.c ..\..\src\xhci\xhci_link.c ..\..\src\xhci\xhci_port.c ..\..\src\xhci\xhci_caps.c ..\..\src\xhci\xhci_enum.c ..\..\src\xhci\xhci_ctx.c ..\..\src\xhci\xhci_mem.c"
call :run test_pipe "test_pipe.c ..\..\src\xhci\xhci_pipe.c"
rem test_func links nothing else: the composite split, the filtered
rem configuration descriptor, the function ids and the instance ids are pure
rem computations over descriptor bytes.
call :run test_func "test_func.c ..\..\src\xhci\xhci_func.c"
rem test_hub links the pipe policy beside the hub class: the hub class's
rem decisions are pure computations over descriptor and status bytes, and the
rem Low-Speed mouse's interval behind a hub needs both.
call :run test_hub "test_hub.c ..\..\src\xhci\xhci_hub.c ..\..\src\xhci\xhci_pipe.c"
rem test_sshub links xhci_hub.c for the shape and limits the SuperSpeed half
rem shares with a USB 2.0 hub, and xhci_caps.c for the PSI table a downstream
rem SuperSpeedPlus rate is looked up in.
call :run test_sshub "test_sshub.c ..\..\src\xhci\xhci_sshub.c ..\..\src\xhci\xhci_hub.c ..\..\src\xhci\xhci_caps.c"
rem test_stream links nothing else: the stream plan, the block layout and
rem the encoders are pure computations over registers' and descriptors'
rem values.
call :run test_stream "test_stream.c ..\..\src\xhci\xhci_stream.c ..\..\src\xhci\xhci_quirk.c"
rem test_xport links nothing else: the transport choice and its ids are pure
rem computations over descriptor bytes and three flags.
call :run test_xport "test_xport.c ..\..\src\xhci\xhci_xport.c"
rem test_bot links nothing else: the Bulk-Only machine and its parsers are
rem pure computations over transfer events and bytes.
call :run test_bot "test_bot.c ..\..\src\xhci\xhci_bot.c"
rem test_psw links nothing else: the gate, the value rule, the two
rem sequences and the lifetime are pure, driven over a modelled
rem configuration space.
call :run test_psw "test_psw.c ..\..\src\xhci\xhci_psw.c"
rem test_pirq links nothing else: the value rule, the pair table, the
rem target PIRQ and the run are pure, driven over a modelled PCH.
call :run test_pirq "test_pirq.c ..\..\src\xhci\xhci_pirq.c"
rem test_msi links nothing else: the capability read, the requirements
rem list's walk, class and strip, the binding and both halves of the x86
rem helper's channel are pure.
rem test_tol links xhci_pipe.c for fast polling's composition with the
rem interval cap, and xhci_enum.c for a deferred enumeration served after a
rem debt's clearing; the rest of controller tolerance's decisions, the clock's
rem arithmetic and the budgets are pure.
call :run test_tol "test_tol.c ..\..\src\xhci\xhci_tol.c ..\..\src\xhci\xhci_pipe.c ..\..\src\xhci\xhci_enum.c"
rem test_retry links xhci_tol.c for the tolerance clock's comparison; the
rem retry's decisions are pure.
call :run test_retry "test_retry.c ..\..\src\xhci\xhci_retry.c ..\..\src\xhci\xhci_tol.c ..\..\src\xhci\xhci_pipe.c"
rem test_strict links nothing else: strict mode's command precondition table
rem (xHCI 1.2 section 4.6) is a pure function, checked here at every cell -
rem each command type, DW3 bit 9, slot state and EP State.
call :run test_strict "test_strict.c ..\..\src\xhci\xhci_strict.c"
rem test_inj links xhci_caps.c for the port map a PED or over-current is
rem aimed by; the trigger and every register answer of the qemu flavour's
rem fault injection are pure.
call :run test_inj "test_inj.c ..\..\src\xhci\xhci_inj.c ..\..\src\xhci\xhci_caps.c"
rem test_susp links nothing else: selective suspend's decisions - the
rem device's want, the sequences as steps, wake evidence, the idle
rem notification's claim and settlement, the callback context's phases -
rem are pure, and its interleavings are explored over small models.
call :run test_susp "test_susp.c ..\..\src\xhci\xhci_susp.c"
rem test_log links nothing else: the ring is deliberately pure, so every
rem decision it makes - the wrap, the record cap, the flush verdict, the
rem drain's ordering - is drivable with no file system, no registry and no
rem IRQL. The DDK half (the KeGetCurrentIrql guard, the two registry reads and
rem the DbgPrint emission) is the bus driver's suites' to cover.
call :run test_log "test_log.c ..\..\src\xhci\xhci_log.c"
rem test_dbg includes xhci_dbg.c itself, with DBG and XHCI_DBG_LIVE
rem defined first, as the qemu flavour builds it but without XHCI_DBG_E9:
rem the line builders and the split of a long line are pure, and their
rem port writes under the line flag are the guest's to show.
call :run test_dbg "test_dbg.c"
rem test_desc links xhci_ctx.c: the walk recovers a bInterval and the context
rem encoder is what turns it into an Interval, so the two halves are one
rem subject and a vector that stopped at the table would not have tested the
rem number the hardware sees.
call :run test_desc "test_desc.c ..\..\src\xhci\xhci_desc.c ..\..\src\xhci\xhci_ctx.c ..\..\src\xhci\xhci_mem.c"
rem test_xpipe links nothing else: the TD planner over a URB's wide mapping
rem is pure.
call :run test_xpipe "test_xpipe.c ..\..\src\xhci\xhci_xpipe.c"
rem test_stage links nothing else: staging's arithmetic is pure.
call :run test_stage "test_stage.c ..\..\src\xhci\xhci_stage.c"
call :run test_poll "test_poll.c ..\..\src\xhci\xhci_poll.c"
rem test_quirk links nothing else: Linux's xHCI controller quirks' values,
rem lists, match and packed word are pure, as is the bounded wait for the
rem ASMedia control byte; the other executors' vectors are in the suites of
rem the files they act in.
call :run test_quirk "test_quirk.c ..\..\src\xhci\xhci_quirk.c"
rem test_own links nothing else: who holds an endpoint's ring across an
rem interface switch - each step's decision, the one-setting walk - is pure,
rem and the suite drives it over a modelled controller and pool.
call :run test_own "test_own.c ..\..\src\xhci\xhci_own.c"
rem test_cm links nothing else: rdcucm.sys's role choice, its NHI profile
rem table and its registry values' rules are pure.
call :run test_cm "test_cm.c ..\..\src\usb4\cm_vals.c"
rem test_tbt_ring, test_tbt_icm and test_tbt_hw are rdcucm.sys's pure core,
rem driven over the modelled host interface in tbt_fake.h: the ring alone;
rem the ICM client over the ring it drives; the hardware profiles and the
rem selection over both, since each profile names its ICM message row.
call :run test_tbt_ring "test_tbt_ring.c ..\..\src\usb4\tbt_ring.c"
call :run test_tbt_icm "test_tbt_icm.c ..\..\src\usb4\tbt_icm.c ..\..\src\usb4\tbt_xdp.c ..\..\src\usb4\tbt_ring.c"
call :run test_tbt_xdp "test_tbt_xdp.c ..\..\src\usb4\tbt_xdp.c ..\..\src\usb4\tbt_ring.c"
call :run test_tbt_hw "test_tbt_hw.c ..\..\src\usb4\cm_vals.c ..\..\src\usb4\tbt_hw.c ..\..\src\usb4\tbt_icm.c ..\..\src\usb4\tbt_xdp.c ..\..\src\usb4\tbt_ring.c"
rem test_tbt_topo links only tbt_chain.c beside it: the tunnel ports'
rem discovery, the port readings and the poll are pure, driven over a
rem modelled machine whose P14s half is the captured configuration space;
rem so are the chained tunnels' bindings, tbt_chain.c.
call :run test_tbt_topo "test_tbt_topo.c ..\..\src\usb4\tbt_topo.c ..\..\src\usb4\tbt_chain.c"
rem test_tbt_brnum links tbt_topo.c beside it: the Windows 98 SE and ME bus
rem numbering of the bridges below a tunnel port is pure.
call :run test_tbt_brnum "test_tbt_brnum.c ..\..\src\usb4\tbt_brnum.c ..\..\src\usb4\tbt_topo.c"
rem test_cm_osc links cm_oscc.c beside cm_osc.c: the platform USB4
rem handover's pure half: the ACPI tables' checks, MCFG and ECAM, the AML
rem walk, the methods' hashes, the second tier's canonical form and the
rem match.
call :run test_cm_osc "test_cm_osc.c ..\..\src\usb4\cm_osc.c ..\..\src\usb4\cm_oscc.c"
rem test_cm_oscp and test_cm_oscp_rel, the connection manager's
rem known-board route built twice, left with cm_oscp.c for rdc-usb-windows,
rem which runs them (design record 0051, step 4).
rem XHCI_HOST_TEST_DEFINES (see :suite) is cleared here, so the suites and
rem the amd64 legs below compile with none.
set "XHCI_HOST_TEST_DEFINES="
rem test_cm_live links nothing else: the host-interface liveness monitor's
rem states, cadence, recovery and gate are pure.
call :run test_cm_live "test_cm_live.c ..\..\src\usb4\cm_live.c"
rem test_tbt_select links the hardware profiles' selection (cm\tbt_hw.c)
rem and the ICM client and ring tbt_hw.c links against, without cm_vals.c.
call :run test_tbt_select "test_tbt_select.c ..\..\src\usb4\tbt_hw.c ..\..\src\usb4\tbt_icm.c ..\..\src\usb4\tbt_xdp.c ..\..\src\usb4\tbt_ring.c"
rem test_u4cm links the USB4 software connection manager (cm\tbt_u4cm.c)
rem over the fake fabric of u4_fakefab.c, with the router-version helper of
rem tbt_hw.c and the ring it drives (and tbt_icm.c, which tbt_hw.c links
rem against).
call :run test_u4cm "test_u4cm.c u4_fakefab.c ..\..\src\usb4\tbt_u4cm.c ..\..\src\usb4\tbt_xdp.c ..\..\src\usb4\tbt_hw.c ..\..\src\usb4\tbt_icm.c ..\..\src\usb4\tbt_ring.c"
rem test_u4v2 links the same files: the version 2 vectors, a second suite
rem over the same fabric.
call :run test_u4v2 "test_u4v2.c u4_fakefab.c ..\..\src\usb4\tbt_u4cm.c ..\..\src\usb4\tbt_xdp.c ..\..\src\usb4\tbt_hw.c ..\..\src\usb4\tbt_icm.c ..\..\src\usb4\tbt_ring.c"
rem test_u4xd links the same files: the inter-domain links, the far host an
rem engine of tbt_xdp.c's own over the same fabric.
call :run test_u4xd "test_u4xd.c u4_fakefab.c ..\..\src\usb4\tbt_u4cm.c ..\..\src\usb4\tbt_xdp.c ..\..\src\usb4\tbt_hw.c ..\..\src\usb4\tbt_icm.c ..\..\src\usb4\tbt_ring.c"
rem test_cm_dsd links nothing else: the ACPI-named tunnel-port source's
rem _DSD reader and its name normalisation are pure.
call :run test_cm_dsd "test_cm_dsd.c ..\..\src\usb4\cm_dsd.c"
rem test_cm_rirq links the pure half of the NHI's ring interrupt: the cause
rem for every Total Paths, the service routine's outcomes, the storm count,
rem the mask by host contract and its proof, the watchdog's suspicion and
rem slower storm, the order down's end and latch, the waits.
call :run test_cm_rirq "test_cm_rirq.c ..\..\src\usb4\cm_rirq.c"
rem test_cm_net links the Thunderbolt networking data rings' pure half
rem (cm\cm_netr.c).
call :run test_cm_net "test_cm_net.c ..\..\src\usb4\cm_netr.c"
rem test_net_frame links the USB4NET framing core of Thunderbolt networking
rem (net\net_frame.c): the transmit split, the Frame ID rule, every receive
rem drop and the reassembly, a short frame whose SOF PDF reads 0, and the
rem receive segmentation over IPv4 and IPv6 with its refusals.
call :run test_net_frame "test_net_frame.c ..\..\src\usb4\net_frame.c"

rem The same two suites, the second compiler - see "THE SECOND ARCHITECTURE".
if not exist "%WDK71%\bin\x86\amd64\cl.exe" goto noamd64
if /i "%PROCESSOR_ARCHITECTURE%"=="x86" if not defined PROCESSOR_ARCHITEW6432 set "NORUN=1"
call :run test_packet_amd64 "test_packet.c" amd64
call :run test_membuf_amd64 "test_membuf.c ..\..\src\xhci\xhci_mem.c" amd64
set "NORUN="
goto amd64done

:noamd64
rem A gated build's run sets RDCU_HOST_AMD64_REQUIRED to 1 and needs the
rem amd64 legs: there a missing compiler fails the run.
if "%RDCU_HOST_AMD64_REQUIRED%"=="1" goto noamd64gated
set "SUITESKIPPED=1"
echo.
echo === test_packet_amd64, test_membuf_amd64 === SKIPPED
echo WDK 7.1 was not found at %WDK71%, and its amd64 compiler is the only thing
echo here that compiles the _WIN64 half of xhci_usbport.h and runs the common
echo buffer carve of xhci_mem.c at the amd64 pointer width. Those are
echo therefore unchecked in this run. Set WDK71 to a WDK 7.1 root, or read the verdict below as covering
echo x86 alone.

:amd64done
call :cleanrun
if defined SUITEFAILED goto testfail
if defined SUITEBLOCKED goto blocked

echo.
if defined SUITESKIPPED echo Host tests PASSED - x86 only; see the SKIPPED notice above.
if defined SUITEPARTIAL echo Host tests PASSED - the amd64 legs were built, not run; see above.
if not defined SUITESKIPPED if not defined SUITEPARTIAL echo Host tests PASSED.
endlocal
exit /b 0

rem ------------------------------------------------------------------
rem :run <name> "<source list>" [amd64] - run one suite and record its verdict.
rem A blocked launch is not a failure, so the two are tracked separately.
rem ------------------------------------------------------------------
:run
call :suite %1 %2 %3
rem Descending, because `if errorlevel N` is "N or higher".
if errorlevel 3 goto runpartial
if errorlevel 2 goto runblocked
if errorlevel 1 goto runfailed
goto :eof

:runpartial
set "SUITEPARTIAL=1"
goto :eof

:runfailed
set "SUITEFAILED=1"
goto :eof

:runblocked
set "SUITEBLOCKED=1"
goto :eof

rem ------------------------------------------------------------------
rem :suite <name> "<source list>" [amd64]
rem   0 = passed
rem   1 = build failure, check failure, or a binary that ran and crashed
rem   2 = the launch was blocked before the binary ran (see :blocked)
rem   3 = built, deliberately not run (NORUN: an amd64 binary on a 32-bit host)
rem ------------------------------------------------------------------
:suite
setlocal
set NAME=%~1
set SRC=%~2
set ARCH=%~3
echo.
echo === %NAME% ===
set "EXE=%RUNDIR%\%NAME%.exe"
set "OUT=%RUNDIR%\%NAME%.out"
if exist "%EXE%" del "%EXE%"

rem /Za enforces C89 (no // comments, no mid-block declarations) - the same
rem dialect gate the DDK build applies, caught here first.
rem
rem /WX makes a warning a build failure. This runner exists to catch the DDK
rem dialect gate early, and a warning that sails through here is one the DDK
rem build is left to find - or does not, since the two compilers do not warn
rem about the same things. There is no allowance for "just a warning" in a
rem driver whose C89 conformance is a target constraint.
rem XHCI_HOST_TEST_DEFINES lets a suite be compiled a second time with a
rem candidate's define set, so an #ifdef'd repair can carry its own regression
rem rather than being verified only by a bench plug. It is empty in every
rem ordinary run and is NOT a way to ship behaviour: the DDK build's own
rem XHCI_EXTRA_DEFINES is the one that decides what a binary contains.
if /i "%ARCH%"=="amd64" goto suitebuild64
call :manifestobj IX86 || goto suitebuilderr
"%HOSTTEST_CL%" /nologo /W3 /WX /Za /DXHCI_HOST_TEST /Dmain=RdcuTestMain %XHCI_HOST_TEST_DEFINES% /Fe%EXE% /Fo%RUNDIR%\ %SRC% ..\host\testmain.c "%EXE%.res.obj"
goto suitebuilt

rem WDK 7.1's x86-hosted amd64 cross compiler, against the WDK's own CRT headers
rem and import libraries, so nothing outside tools\ is needed for it either. No
rem /Za: those headers are not C89-clean and the x86 leg is what gates the
rem dialect.
:suitebuild64
set PATH=%WDK71%\bin\x86\amd64;%WDK71%\bin\x86;%PATH%
set INCLUDE=%WDK71%\inc\crt;%WDK71%\inc\api;%REPO%\..\src\xhci;%REPO%\..\src\usb4;%REPO%\..\src\include;%REPO%\..\src\common
set LIB=%WDK71%\lib\Crt\amd64;%WDK71%\lib\wnet\amd64
call :manifestobj X64 || goto suitebuilderr
"%HOSTTEST_CL%" /nologo /W3 /WX /DXHCI_HOST_TEST /Dmain=RdcuTestMain %XHCI_HOST_TEST_DEFINES% /Fe%EXE% /Fo%RUNDIR%\ %SRC% ..\host\testmain.c "%EXE%.res.obj" /link /MANIFEST:NO

:suitebuilt
if errorlevel 1 goto suitebuilderr
if not exist "%EXE%" goto suitebuilderr
if defined NORUN goto suitenotrun

rem Absolute path: a host that sets NoDefaultCurrentDirectoryInExePath does not
rem find a bare exe name in the working directory.
rem
rem The output is tee'd through a file so a launch that never ran can be told
rem apart from a launch that ran and failed. On a host with Smart App Control
rem enabled, a freshly linked unsigned exe is blocked roughly one launch in
rem three with "blocked by your organization's Device Guard policy" and a
rem nonzero exit - which is indistinguishable from a failed assertion by exit
rem code alone. Never report that as a test failure; re-run instead.
rem
rem BUT "no result line" is two different things, and calling both of them
rem blocked is how a real defect reads as inconclusive on every run. A binary
rem that starts and then dies - a wild pointer in a vector, a stack overflow,
rem an assert that aborts - also prints no `checks, N failures` line, and
rem re-running it just reproduces the crash. The discriminator is the
rem reputation block's own message, which the redirection above captures:
rem only that is "run this again". Anything else that ran and produced no
rem verdict is a FAILURE, because a suite that cannot finish is not a suite
rem that passed.
rem
rem An antivirus product that takes the freshly linked exe for malware is the
rem other launch that never ran (Microsoft Defender has called a suite's build
rem "Trojan:Win32/Killav!pz", a heuristic false positive). It blocks the file
rem as soon as the link closes it, so the exe can no longer even be read, and
rem its launch prints "The system cannot execute the specified program." with
rem exit 9020. Neither is a crash: the suite never started. A read of the exe
rem before the launch, that exit, that message, and a second read after a
rem launch that left nothing else (below) are what tell it apart, and unlike
rem Smart App Control it does not go away on a re-run.
set "RC=none: the read before the launch failed"
copy /b "%EXE%" nul >nul 2>&1
if errorlevel 1 goto suiteavblocked
call "%~dp0..\..\scripts\run-host-image.cmd" "%~dp0%EXE%" > "%OUT%" 2>&1
set RC=%ERRORLEVEL%
type "%OUT%"
findstr /c:"checks, " "%OUT%" >nul 2>&1
if not errorlevel 1 goto suiteresult
findstr /i /c:"Device Guard" /c:"blocked by" "%OUT%" >nul 2>&1
if not errorlevel 1 goto suiteblocked
if "%RC%"=="9020" goto suiteavblocked
findstr /i /c:"cannot execute the specified program" "%OUT%" >nul 2>&1
if not errorlevel 1 goto suiteavblocked
rem An exe that cannot be read after the launch is a blocked launch only with
rem nothing else said: the suite printed nothing, and the exit is one a launch
rem refused for the file's sake gives (5, access denied; 225, a virus found),
rem never a crash status or any other exit. A suite that started and died,
rem then had its exe taken away, is still a crash.
if not "%RC%"=="5" if not "%RC%"=="225" goto suitecrashed
for %%F in ("%OUT%") do if not "%%~zF"=="0" goto suitecrashed
copy /b "%EXE%" nul >nul 2>&1
if errorlevel 1 goto suiteavblocked
goto suitecrashed

:suiteresult
rem A suite that ran **zero checks** printed `0 checks, 0 failures` and exited 0,
rem which both tests above accept. That is the one result no runner may pass: a
rem vector file whose registrations were removed, a `main` that returned before
rem its first call, a suite that built against a stub - all of them look
rem exactly like a green run. A verdict line is evidence only when something
rem was measured.
rem
rem The pattern is anchored on a WORD boundary, not the line start: most suites
rem print `N checks, N failures` at column 0 but test_ctx prints
rem `test_ctx: N checks, N failures`, and a `^0 checks` pattern could never
rem match it. `\<0 checks,` still cannot match `20 checks,` (the 0 there
rem follows a word character), and the trailing comma keeps it on the verdict
rem line.
findstr /r /c:"\<0 checks," "%OUT%" >nul 2>&1
if not errorlevel 1 goto suitenochecks
if not "%RC%"=="0" goto suitefailed
call :cleanup %NAME%
endlocal
exit /b 0

:suitenotrun
echo %NAME% was built but not run: this host cannot execute an amd64 binary.
echo The compile checked the _WIN64 asserts in the headers it included, which
echo fail a build; the suite's own hand-typed expectations were not checked.
call :cleanup %NAME%
endlocal
exit /b 3

:suitebuilderr
echo ERROR: could not build %NAME%.
call :cleanup %NAME%
endlocal
exit /b 1

:suitefailed
echo %NAME% FAILED - see the FAIL lines above.
call :cleanup %NAME%
endlocal
exit /b 1

:suitenochecks
echo %NAME% FAILED - it printed a result line but ran 0 checks.
echo A suite that measured nothing has not passed. Look for vectors that are
echo built but never registered, or a main that returned before calling them.
call :cleanup %NAME%
endlocal
exit /b 1

:suitecrashed
echo %NAME% FAILED - it ran and died before printing a result line (exit %RC%).
echo This is a crashing vector, not a launch that was blocked: the output above
echo is the suite's own, up to the point it stopped. Re-running will reproduce
echo it. Build %NAME% again and run it under a debugger, or bisect the vectors.
call :cleanup %NAME%
endlocal
exit /b 1

:suiteblocked
echo %NAME% never started - the launch was blocked (exit %RC%).
call :cleanup %NAME%
endlocal
exit /b 2

:suiteavblocked
echo %NAME% never started - the freshly linked exe could not be read or run.
echo Exit code: %RC%.
echo An antivirus product most likely took it for malware and blocked it.
echo That is not a crash and not a test failure, and re-running will not help
echo while the detection stands. Read-only check, in PowerShell:
echo   Get-MpThreatDetection ^| Sort-Object InitialDetectionTime -Descending
echo (a Resources entry naming %NAME%.exe confirms it). Clearing a false
echo positive is the host owner's decision; this runner changes no host setting.
call :cleanup %NAME%
endlocal
exit /b 2

:blocked
echo.
echo INCONCLUSIVE: a test binary never started. Where the output above names
echo "Device Guard policy", that is Smart App Control's reputation check on a
echo freshly linked unsigned exe - not a test failure and not a policy rule:
echo just run this again. Where it says the exe could not be read or run, an
echo antivirus product blocked it; see that suite's note (Get-MpThreatDetection),
echo since a re-run meets the same detection. (A binary that started and then
echo died is reported as FAILED instead, and re-running that one changes nothing.)
endlocal
exit /b 2

rem VC6's linker converts .res through temporary filenames shared by parallel
rem children. Convert it here into a resource object unique to this image.
:manifestobj
set "HOSTTEST_CL="
for %%I in (cl.exe) do set "HOSTTEST_CL=%%~$PATH:I"
if not defined HOSTTEST_CL exit /b 1
rc /i"%~dp0..\..\scripts" /fo"%EXE%.res" "%~dp0..\..\scripts\host-test.rc" > "%EXE%.rc.log" 2>&1
set "RESOURCE_EXIT=%ERRORLEVEL%"
type "%EXE%.rc.log"
findstr /i /r /c:"\<warning:" /c:"\<warning[!]*[ 	][ 	]*RC[0-9][0-9]*[ 	]*:" /c:"\<warning[!]*[ 	][ 	]*[CDW][0-9][0-9]*[ 	]*:" /c:"\<warning[!]*[ 	][ 	]*LNK[0-9][0-9]*[ 	]*:" "%EXE%.rc.log" >nul
if not "%ERRORLEVEL%"=="1" exit /b 1
if not "%RESOURCE_EXIT%"=="0" exit /b 1
for %%I in ("%HOSTTEST_CL%") do "%%~dpICVTRES.EXE" /nologo /machine:%~1 /out:"%EXE%.res.obj" "%EXE%.res" > "%EXE%.cvtres.log" 2>&1
set "RESOURCE_EXIT=%ERRORLEVEL%"
type "%EXE%.cvtres.log"
findstr /i /r /c:"\<warning:" /c:"\<warning[!]*[ 	][ 	]*RC[0-9][0-9]*[ 	]*:" /c:"\<warning[!]*[ 	][ 	]*[CDW][0-9][0-9]*[ 	]*:" /c:"\<warning[!]*[ 	][ 	]*LNK[0-9][0-9]*[ 	]*:" /c:"\<warning[!]*[ 	][ 	]*CVT[0-9][0-9]*[ 	]*:" "%EXE%.cvtres.log" >nul
if not "%ERRORLEVEL%"=="1" exit /b 1
exit /b %RESOURCE_EXIT%

rem The run's directory, and test\out\ with it once no other run holds one
rem (rd refuses a directory that is not empty).
:cleanrun
if defined RUNDIR if exist "%RUNDIR%" rd /s /q "%RUNDIR%"
rd out 2>nul
goto :eof

:nooutdir
echo.
echo ERROR: could not create %~dp0out, where each run keeps its files.
endlocal
exit /b 1

:norundir
echo.
echo ERROR: could not create a run directory under %~dp0out (not a name
echo collision: check the directory's permissions and free space).
endlocal
exit /b 1

:norundirfree
echo.
echo ERROR: 20 run directory names under %~dp0out were already taken.
endlocal
exit /b 1

:noamd64gated
call :cleanrun
echo.
echo ERROR: WDK 7.1's amd64 compiler was not found at %WDK71%\bin\x86\amd64\cl.exe,
echo so test_packet_amd64 and test_membuf_amd64 cannot be built.
echo A gated build needs them: set WDK71 to
echo a WDK 7.1 root ^(default tools\WinDDK71^) and run again.
echo Host tests FAILED.
endlocal
exit /b 1

:nocompiler
echo.
echo ERROR: cl.exe not found under %MSVC6%.
echo Set MSVC6 to the MSVC 6.0 root, or place it in this repository's tools\MSVC600.
endlocal
exit /b 1

:testfail
echo.
echo Host tests FAILED - see the FAIL lines above.
endlocal
exit /b 1

:cleanup
if exist "%RUNDIR%\%~1.exe.rc.log" del "%RUNDIR%\%~1.exe.rc.log"
if exist "%RUNDIR%\%~1.exe.res" del "%RUNDIR%\%~1.exe.res" & if exist "%RUNDIR%\%~1.exe" del "%RUNDIR%\%~1.exe"
if exist "%RUNDIR%\%~1.out" del "%RUNDIR%\%~1.out"
if exist "%RUNDIR%\*.obj" del "%RUNDIR%\*.obj"
goto :eof
