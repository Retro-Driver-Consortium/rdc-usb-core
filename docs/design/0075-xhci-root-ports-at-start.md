# 0075: the xHCI core enumerating its root ports from its start for a host without the xHCI part's root hub

Agreed under the maintainers' decision on proposed records relied on by shipped code (roadmap, "Decided"). Written with its code on the same branch; its questions 1504 to 1506 are decided under the maintainers' standing instruction, each by its recommended option, not the maintainers' own choice; [an independent review] agreeing with each. The words in brackets stand in for a name in the instruction as given.

**What asks for it.** rdc-usb-function-drivers's design record 0049 (Windows 95, 98, 98 SE and ME started from a USB disk): its static VxD runs these cores through the contract alone. Read in QEMU with `qemu-xhci` and a SuperSpeed stick (an emulator reading, single), the xHCI controller started and ran (`USBCMD` 1, `USBSTS` 0), port 1 read `PORTSC` `00021203h` (connected, enabled, SuperSpeed, Connect Status Change pending), and no device was presented in the boot window: the work entry answered idle throughout. rdc-usb-dos's DOS driver runs the same core the same way since its record 0037 (its pin at contract 0.24) and has not yet been read on an xHCI in a guest; it has the same gap.

**Its numbers.** Record 0075 and questions 1504 to 1511 (the next free after record 0074's 1496 to 1503); 1507 to 1511 are not used. No contract minor (question 1505).

**Its base.** rdc-usb-core `dev` at `a8ff0f37`, contract 0.25. Line numbers are that commit's unless said.

**What was read.** `src/xhci/xhci_enumctl.c`: `HcdEnumService` (8181-8452), whose port loop is skipped while `RootHubStarted` is clear (8422-8427); `HcdEnumDetach` (8462-8495) and `HcdEnumAttach` (8502-8520), the only writer of `RootHubStarted` = 1, which also marks every `PortChange` word and asks a settle generation (`hcdSettleAskLocked`, 8540-8550); the settle's waiter and the thread's check (`hcdSettleCheck`, 7177-7250; the fairness deferral, 4235-4256); `HcdEnumInit` (8668-8700), which keeps `RootHubStarted` over a restart. `src/xhci/xhci_adapt.c`: the start (`xhciAdaptCtlStart`, 1379-1534), the work entry (`xhciAdaptCtlWork`, 1250-1301), which runs `HcdEnumService` on every call once started, and the presentation (`HcdDevicePdoCreate`, 1939-1961, through `RdcuSvcDevPresent`). `src/xhci/xhci_adapt_off.c`: its head (1-39) and `HcdCtlStartSettings` (627-700). `src/include/rdcuxhc.h`: the part's lists (1-60) and `HcdCtlStartSettings`'s declaration (137-146); `scripts/rules/xhci-part-entries.txt` (`HcdEnumAttach` at 45). `src/common/rdcuctl.c`: the shared layer's work entry (`UsbCtlWork`, 273-290), which polls the root ports (`UsbPortPoll`) on every call once running. rdc-usb-windows `dev` `24d3cc6e`: `src/wdm/rdcu_hcd_rh.c` 705-718 (the root hub's start calling `HcdEnumAttach`), 673-681 (its removal calling `HcdEnumDetach`), `src/wdm/rdcu_hcd_ctl.c` 4366 (its own `HcdCtlStartSettings`) and 5169-5176 (its start's `Caps`), `src/wdm/rdcu_hcd_pdo.c` 2325-2370 (`HcdPdoPresent`, which fails a presentation while its root hub PDO is absent or not started), and its `sources` (no `xhci_adapt_off.c`). rdc-usb-dos `dev` `688d700c`: `scripts/build.ps1` 621-641 (every `src/xhci/*.c` in its image), `docs/design/0037-xhci-core-swap.md`. rdc-usb-function-drivers `wt/w9xboot-2b`: `scripts/build-msbv-own.ps1` 122 (every `src/xhci/*.c`).

## 1. What changes, in short

### 1.1 Today

The shared layer's cores (UHCI, OHCI, EHCI) poll their root ports from the first work call after a start (`UsbCtlWork` calls `UsbPortPoll` while the controller runs), whatever the host. The xHCI core enumerates nothing until its root hub is started: `HcdEnumService` returns before its port loop while `RootHubStarted` is clear, and only `HcdEnumAttach` sets it. `HcdEnumAttach` is an entry of the xHCI part's list (b) (`rdcuxhc.h`), called by rdc-usb-windows's WDM root hub when Plug and Play starts it. A host that reaches the core through `RDCU_CORE` alone has no such call to make, so its xHCI devices are never presented, though every transfer path behind the presentation is there.

### 1.2 The change

A host without the xHCI part's root hub has the root ports enumerated from the start (question 1504):
- `XHCI_ADAPT_CTL` gains `RootPortsAtStart`, which the adapter's start clears before it asks the start's settings (`HcdCtlStartSettings`), a service of the part's list (a).
- `xhci_adapt_off.c`'s `HcdCtlStartSettings`, which only a host without the part links, sets it.
- The start, once the controller runs (after `Started` is set and the poller granted), calls `xhciAdaptRootPortsStart` where it is set: under the controller lock, `RootHubStarted` set and every `PortChange` word marked, as `HcdEnumAttach` marks them, then `RdcuSvcWakeWork`. The work entry's next pass (`HcdEnumService`) then looks at every root port, a device connected before the start among them, and presents what it enumerates through `RdcuSvcDevPresent`, as for any other device.
- No settle generation is asked (question 1505): the settle exists so that a root hub's first `BusRelations` answer waits for the first look; no host of the contract alone waits on one, and an asked generation would let the thread defer a slow port for fairness to an answer nobody gives.
- Why the marks again: the start's `HcdEnumInit` already sets every `PortChange` word (8728-8730), but `HcdEnumService` takes and clears those words before its `RootHubStarted` test (8362-8370, 8422), so a pass between the two would spend them; the marks made with `RootHubStarted` in one hold, as `HcdEnumAttach` makes them, leave the next pass every port.
- A start that fails does not reach `xhciAdaptRootPortsStart`: `RootHubStarted` is not set by it and no wake is asked (the `PortChange` words its `HcdEnumInit` set stay as they were). `RootHubStarted` stays set over a stop, as `HcdEnumInit` keeps it over a restart; the next start marks every port again.

What stays: a host of the part (rdc-usb-windows's `rdcuxhci.sys`) defines its own `HcdCtlStartSettings`, which never writes `RootPortsAtStart`, links no `xhci_adapt_off.c`, and starts its root hub through `HcdEnumAttach` as now, with its settle; it needs no change of its code, at its present pin or a later one. The contract's layout, its names and its version are unchanged; only `rdcuxhc.h`'s comment on `HcdCtlStartSettings` says what the off unit's settings now also mean. No file of `src/uhci`, `src/ohci`, `src/ehci` or `src/common` changes, and none of xHCI98's arrived files: the three changed files of `src/xhci` are written here (`scripts/arrival/src-xhci98.json`, `written_new`).

## 2. How a contract host starts the xHCI root ports (question 1504)

**(a) Recommended:** the off unit's start settings state it, and the adapter's start marks the ports (section 1.2). The choice is tied to the one thing that already tells the two kinds of host apart, whether the host links `xhci_adapt_off.c`, so neither kind of host is asked to state anything, the WDM path is unchanged without an edit there, and every host of the contract alone, today's DOS driver and VxD and any later one, is served without a change of its own. Its cost: the meaning rides on a settings service, which `rdcuxhc.h` and the off unit now say.

**(b)** A capability bit in `RDCU_START.Caps` (`RDCU_CAP_*`), stated by the host that drives its own root hub (or, inverted, by a host that wants the ports enumerated at its start). Either polarity asks a host to change: the first rdc-usb-windows, whose WDM presentation (`HcdPdoPresent`) refuses a device while its root hub PDO is absent and would fail each port's machine if its pin moved without the bit; the second every contract host, which leaves the gap open in silence for any host that forgets it.

**(c)** A new service of the part's list (a) asked by the start, answered by the off unit as "the core starts the ports" and by a host of the part as it chooses. Explicit and checked at link time, but rdc-usb-windows must define it before it can move its pin; a change the WDM path does not otherwise need.

**(d)** A new contract call the host makes after `RdcuCtlStart` (a root hub start in `rdcuhost.h` or `rdcucore.h`). A contract minor, a member of every core's table, and the shared layer's cores, which need no such call, given one that does nothing.

**(e)** The adapter's start always marking the ports, whatever the host. rdc-usb-windows's devices would be presented before its root hub exists (section 2, (b)).

## 3. No settle, and no contract minor (question 1505)

**(a) Recommended:** the start's marking asks no settle generation, and the contract's version stays 0.25: no layout, name or rule of `rdcuhost.h` changes; `RdcuCtlWork` already says it does the port service and enumeration, which the xHCI core now does for every host as the shared layer's cores do; the change is the xHCI core meeting it, and `rdcuxhc.h`'s comment says how. **(b)** The settle asked as `HcdEnumAttach` asks it, retired by nobody but the thread's own settling (section 1.2 says what that costs). **(c)** A contract minor 0.26 for the behaviour: hosts would be asked to accept a version for a change none of them must make.

## 4. Who uses it

rdc-usb-function-drivers's record 0049 VxD (`RDCUMSBV.VXD`) and rdc-usb-dos's DOS driver, each when it moves its pin to a core with this change; neither changes its own code for it. rdc-usb-windows is unchanged.

## 5. How it is checked (question 1506)

**(a) Recommended:** host tests in `tests/host`:
- on the adapter's suite (`test_xhci_adapt`, which links the off unit and the lifecycle model `xadapt_life.c`): a host without the part, after a start that succeeds, has `RootHubStarted` set, every `PortChange` word marked, no settle asked, one more wake of the work entry, the controller lock released, and the mark made after the controller started; a start refused for its parameters, for its DMA block and by the core's start each leaves `RootHubStarted` clear and asks no wake; a stop and a second start mark again; a host of the part, modelled by settings that do not write the word, keeps `RootHubStarted` clear, nothing marked, no extra wake;
- on a suite that builds the real `xhci_enumctl.c` on a scripted `PORTSC`: a connected root port is not looked at by `HcdEnumService` while `RootHubStarted` is clear, and is looked at once the start's marks are made;
- altered copies of each rule (the off unit not setting the word, the start not clearing it, the mark before the controller runs or on a failed start, `RootHubStarted` not set, a word not marked, no wake, a settle asked, the enumeration's guard removed) each caught;
- the whole host run with MSVC 6.0 and Open Watcom 2, and the repository's checks.

The Windows USB-boot guest readings belong to release 2 (roadmap questions 1569 and 1570, task 2.12). The guest readings are rdc-usb-function-drivers record 0049's xHCI legs (its `-Own` image on `qemu-xhci`) and rdc-usb-dos record 0037's final round legs, made in those repositories once their pins move; none is made here. **(b)** The guest readings alone.

## 6. Questions

Roadmap questions 1504 to 1506, in `docs/roadmap.md` (by this branch's fragment): 1504 (section 2), 1505 (section 3), 1506 (section 5).
