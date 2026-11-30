# 0049: the harness with real interrupt delivery, and what a host asks of the cores' interrupt mode (roadmap tasks 2.9 and 3.9)

Agreed under the maintainers' decision on proposed records relied on by shipped code (roadmap, "Decided"). An independent review agreed with questions 330 to 338. The shipped follow-up to question 339 is the independently agreed design in record 0052 (roadmap questions 410 to 419). Its questions 330 to 339 decided under the maintainers' standing instruction, each by its recommended option ("Decided" below). Not by the maintainers' own choice. Sections 1 to 4 are built with this record, in `tests/harness` only; section 5 is design only: nothing of it is built, and nothing under `src/` changes with this record. Sections 5.2 and 5.3 are built since by design record 0052's branch, `wt/irqbuild` (its question 419), the two operations of section 5.2 folded into that record's one, `IrqStep`; section 5.1 stays designed and not built (record 0052, section 6.4).

**Its number.** No branch or worktree holds 0049 or questions 330 to 339. Requests 1 to 3 of section 5 change `src/include/usbnt.h`, `src/include/usbos.h` and the four cores, which branch `wt/mtt` (record 0046) is editing; they are built by a later branch once that one is merged.

## Decided

Under the maintainers' standing instruction (maintainers: "If agent raises a question or you need to make a decision, you may take the recommended option and consult [an independent review] with it."): for each of questions 330 to 339 the recommended option was taken; [an independent review] agreed with 330 to 338, and found two defects in 339's first form (sections 5.2 and 5.3 since revised) and asked for the stub's stack alignment (section 3.2) and the host requirement of section 5.3; Record 0052, agreed independently, is the follow-up that shipped. The words in brackets stand in for a name in the instruction as given.

- Question 330, where the harness kernel takes interrupts: (a), from just before `UsbInit` to the end of the run, the cores' own code included (section 3.1).
- Question 331, what runs the deferred poll: (a), the harness's existing poll points, only after a claimed interrupt; no timer poll (section 3.5).
- Question 332, the dispatch of a line: (a), each running controller on the line in table order, stopping at the first that claims, then the end of interrupt (section 3.4).
- Question 333, how the harness reaches the arrived `os.c` and `main.c`: (a), their references renamed in their objects by `objcopy --redefine-sym`, in the interrupt images only (section 3.3).
- Question 334, the new assembly: (a), one GNU assembler file of the harness's own, `irqstub.S` (section 3.2).
- Question 335, which configurations and checks: (a), eight interrupt configurations beside the polled ones, the same machines, with the checks of section 4.2; MSI and MSI-X read and checked off, not written (section 4).
- Question 336, the storm guard: (a), 1,000 unclaimed interrupts in a row on one line mask it, and the configuration fails (section 3.6).
- Question 337, the planted faults: (a), `--plant-irq masked` and `--plant-irq noack` (section 4.3).
- Question 338, request 1 (the mode per controller at start): (a), a seam service that answers a setting for one function (section 5.1).
- Question 339, requests 2 and 3 (a started controller moved to polling, and the contract's sentences): (a), one lifecycle entry with an appended controller operation whose register step runs inside a new seam service that excludes the controller's interrupt handler, one already running included, OHCI's done queue left for the poll, and the two sentences of section 5.3 (sections 5.2 and 5.3). Revised after [an independent review] found that the first form's lock did not exclude a running handler and that its OHCI step acknowledged the done queue's cause before the queue was walked; Record 0052, agreed independently, is the follow-up that shipped.

## What this record is

Roadmap task 2.9 left the harness with "Not read: ... interrupts", and task 3.9 (record 0012) left "Not yet: interrupt mode on a host (the harness has no interrupt)". rdc-usb-dos's design record 0004, section 10, asks four things of this repository before its stage 4 (a controller's interrupt under DOS); its request 4 is this harness: "`RdcUsbUseInterrupts` 1, the harness kernel taking the controller's interrupt through the PIC on its vector, for each of the four cores. Accepted when its configurations pass as the polled ones do." Its requests 1 to 3 are designed here (section 5) and not built.

The roadmap's question 13 (maintainers: "Interrupts, host picks (Recommended)") makes interrupts the default and lets each host choose polling at start; record 0012 made each core's handler claim and acknowledge exactly what raises its line. Until this record, the handlers were read only on register models (`tests/host/test_irq_*.c`), never on an emulated controller.

## 1. What the harness had

`tests/harness` (record 0008, step 7) boots by QEMU's multiboot loader with interrupts off (`boot.S`: `cli` first), loads no descriptor table of its own and never enables interrupts. Its host of the seam polls: `main.c`'s loop calls `UsbPollAll` at every pass, and `os.c`'s waits (`OsSleepMs`, `OsEventWait`) call it through `PollOnce`. `RdcUsbUseInterrupts` was never passed, so every core ran with its controller's enables off.

## 2. What it rests on

Not fetched for this record; the harness uses each as cited, and what QEMU does with it is read in the log (section 6):

- **Multiboot 0.6.96, section 3.2, "Machine state":** at entry CS and DS are flat 4 GB segments, but "GDTR: Even though the segment registers are set up as described above, the GDTR may be invalid, so the OS image must not load any segment registers ... until it sets up its own GDT." An interrupt gate loads CS from its selector through the GDT, so the harness loads its own before its IDT.
- **Intel 64 and IA-32 Architectures Software Developer's Manual, volume 3A, chapter 6:** the IDT and its 32-bit interrupt gates (section 6.11), IF cleared on entry through an interrupt gate (section 6.12.1), the exceptions that push an error code (vectors 8, 10 to 14 and 17; table 6-1 and section 6.13).
- **The 8259A programmable interrupt controller** as the PC/AT pairs two (master at 20h, slave at A0h, cascade on master line 2): ICW1 to ICW4 (ICW1 11h, edge-sensitive bit ignored where the chipset's edge/level register rules), OCW1 the mask, OCW2 20h the non-specific end of interrupt, OCW3 0Bh to read the in-service register; a spurious interrupt shows on line 7 (or 15) with its in-service bit clear.
- **The edge/level control registers** at 4D0h and 4D1h (Intel's PIIX family; one bit per line, 1 level), which the BIOS sets for the lines it routes PCI interrupts to; QEMU's `pc` machine has them, and SeaBIOS routes PIRQA to D to lines 10, 10, 11, 11 and marks 10 and 11 level (read: `elcr 0c00`, section 6).
- **PCI Local Bus Specification 3.0:** the capability list (status bit 4, pointer at 34h; section 6.7), MSI (capability 05h, Message Control bit 0 enable; section 6.8.1), MSI-X (capability 11h, Message Control bit 15 enable; section 6.8.2), the interrupt line and pin registers 3Ch and 3Dh (section 6.2.4).
- **rdc-usb-core record 0012, A.1:** what a handler owes a level-triggered shared line, and the NT host's dispatch, which for a level-sensitive shared vector stops at the first handler that claims.

## 3. The design

### 3.1 Where interrupts are on

With `RdcUsbUseInterrupts=1` on the kernel's command line, the set-up runs once, just before `UsbInit`, with interrupts still off, and ends with `sti`; from then to the end of the run interrupts stay on, through the cores' own code, the waits, the log and the commands (question 330 (a)). That is the context the contract names for the interrupt entries ("Interrupt context; takes no lock, never waits", `usbnt.h`, `UsbInterruptController`), and the NT host's on one processor: its handler may run inside any code at a lower level, the lock (a spin lock at DISPATCH_LEVEL there, a no-op here) not excluding it (record 0012, A.1). The other options: (b) interrupts only inside the harness's waits and its loop, as rdc-usb-dos's host serializes every core call with interrupts off (its record 0004, section 5.3), which reads less of the handlers' context; (c) only in an idle `hlt`, which reads less still.

### 3.2 The tables and the stubs (new assembly)

`tests/harness/irqstub.S`, written new (question 334 (a); `AGENTS.md`, "Coding style": new assembly needs a design record, and this is it): `HarnessLoadGdt` loads a flat GDT of three entries (null, 08h code, 10h data, base 0, limit 4 GB, ring 0), reloads CS by a far jump and the data segments; `HarnessLoadIdt` loads the IDT; 48 stubs, one for each of vectors 00h to 2Fh, push a dummy error code where the processor pushes none, then their vector, and join one path: `pushal`, `cld`, the frame's address kept in EBX (which the C convention preserves) and ESP aligned down to 16, `HarnessIrqEntry(vector, error, eip)` called by the C convention with ESP a multiple of 16 at the call, as the i386 System V ABI that GCC assumes requires (an interrupt arrives at any alignment), ESP restored from EBX, `popal`, the two words dropped, `iret`. `irq.c` fills the 48 interrupt gates (selector 08h, present, ring 0, type 32-bit interrupt gate) from the stubs' table. A vector above 2Fh is beyond the IDT's limit and raises a general protection fault, which the exception path reports.

The other options: (b) GCC's `interrupt` function attribute, which needs GCC 7 or later and `-mgeneral-regs-only` for the function and still leaves the GDT to load; (c) every stub as inline assembly in C, the same instructions less readable. `irq.c`'s `outb`, `inb`, `sti` and `cli; hlt` are GCC extended `asm` as `os.c`'s are.

### 3.3 The arrived files kept as they came

The harness's `os.c` and `main.c` arrived from WINUSB 1.4 with their reductions held by `scripts/arrival-usbnt/permitted-harness.json`. The interrupt images reach them without a change (question 333 (a)): after compiling, the runner renames, in `os.o` only, the reference to `UsbPollAll` to `HarnessIrqPoll`, and in `main.o` only the references to `UsbPollAll`, `UsbInit` and `TClassCommand` to `HarnessIrqPoll`, `HarnessIrqInit` and `HarnessIrqCommand` (`objcopy --redefine-sym`), and links `irq.c` and `irqstub.S`, which define those three and call the real ones. The polled images are built exactly as before (their kernels byte for byte the same, section 6).

The other options: (b) regions of `permitted-harness.json` editing `os.c` and `main.c`, which would change the polled images too; (c) GNU ld's `--wrap`, as `--timing` uses (record 0010), which redirects every object's reference, the cores' own calls of `UsbPollAll` among them (a stop's drain in `usbdisc.c`, a hub's waits in `usbhub.c`, the cancels in `usbxfer.c`, the interim xHCI core): gating those would change what the cores do, not only how the harness delivers interrupts. For the same reason `--timing`, which wraps `UsbPollAll`, `UsbInit` and `TClassCommand` itself, is not combined with the interrupt configurations; the runner records them "not read" when it is given.

### 3.4 The dispatch of a line

`HarnessIrqEntry` for vector 20h + n (question 332 (a)):

1. **Spurious:** line 7 with the master's in-service bit 7 clear is counted and returned with no end of interrupt; line 15 with the slave's bit 7 clear is counted and ended at the master only, for the cascade.
2. Each controller of the core's table whose `IrqLine` (3Ch, as discovery read it) is n is asked in table order through `UsbInterruptController`, which calls the core's `Interrupt` for a running, awake controller; the first that claims ends the walk and is counted for its controller. That is the NT host's dispatch of a level-sensitive shared vector (record 0012, A.1): a second controller still asserting the same line raises it again after the end of interrupt and is served on the next entry. With `RdcUsbHarnessIrqPlant=2` no controller is asked (section 4.3).
3. A claim marks a deferred run pending (section 3.5) and clears the line's count of unclaimed interrupts in a row; no claim counts one (section 3.6).
4. The end of interrupt: for lines 8 to 15 the slave first, then the master.

The handler takes no lock and reads only the controller table and its counts; it never logs. The other option, (b), asking every controller on the line at each entry (as `UsbInterruptAll` asks every controller), would hide a core that claimed and left its line asserted behind a second controller's claim on the same entry.

### 3.5 The deferred run, and no timer

The harness's poll points are `main.c`'s loop and `os.c`'s waits. In the interrupt images they call `HarnessIrqPoll`, which runs `UsbPollAll` only when a claim is pending, clearing the mark first so that a claim during the run asks for another, and otherwise counts a poll point passed (question 331 (a)). There is no timer poll: a transfer whose completion raises no interrupt, or an interrupt that is not delivered, leaves its waiter waiting to its time-out. What happens then is the shared layer's: `UsbTransfer` cancels the pipe at its time-out (`UsbCancelPipe`), and the core's cancel and the cancel's own `UsbPollAll`, which is not gated (below), may still collect a transfer the controller had finished, so a run with no interrupt delivered does not stop at the first transfer; it goes on by time-outs, some requests failing (the planted reading, section 6). The checks that read delivery directly are those of section 4.2: no claim, no deferred run. Those polls of the shared layer's are what every host must permit with interrupts on, timer or none (section 5.3, the second sentence). This reads the interrupt path alone, as the NT host with `RdcUsbNoPollTimer` 1 runs (rdc-usb-windows `src/nt/ntmain.c`: its poll timer armed unless that setting is set); the NT host's default keeps its timer beside the interrupt, and rdc-usb-dos keeps every poll (its record 0004, section 5.3), so a host never depends on this strictness. The cores' own calls of `UsbPollAll` are not gated (section 3.3).

The other options: (b) as (a) with a slow fallback poll, the NT host's default, which would let a lost interrupt pass as a slow transfer; (c) `UsbPollAll` from the handler, which the contract does not allow (`UsbPollAll` takes the lock; interrupt context takes none).

### 3.6 What fails loudly

- **The storm guard** (question 336 (a)): 1,000 unclaimed interrupts in a row on one line mask that line at the 8259 and mark it; the end-of-run check fails on any mark. A level-triggered line that nobody quiets re-enters as soon as it is ended, so the count is reached within milliseconds; a line used only by this harness's controllers has no reason to see even one unclaimed interrupt, and none was read (section 6). Without the guard such a storm would hang the kernel with no line logged. The other options: (b) no guard, the hang read as a time-out; (c) a guard by rate (unclaimed interrupts per millisecond), which needs a figure for "too many" that the readings do not yet give.
- **A processor exception:** vectors 00h to 1Fh log `harness: exception <vector> error <code> eip <address>` and halt; a check fails on such a line.

### 3.7 MSI and MSI-X

The harness connects the pin. The interim xHCI core claims on Interrupt Pending with Interrupt Enable, which with MSI or MSI-X the controller clears itself (record 0012, A.5). The set-up walks each controller function's capability list and logs its MSI and MSI-X enables; it writes neither (question 335 (a)), and a check fails if either is on. SeaBIOS leaves them off on every QEMU model read.

### 3.8 What stays

`src/` whole; the arrived harness files (`boot.S`, `link.ld`, `harness.h`, `os.c`, `main.c`, `stubhc.c`) and their arrival plan; `tclass.c`, `stubxhci.c`, `osfence.c`, `ttime.c`; every polled configuration and its kernel; the runner's checks of the polled configurations.

## 4. The configurations and their checks

### 4.1 The configurations

Eight, each the polled configuration of the same name with `RdcUsbUseInterrupts=1` added to its command line and its image built with `irq.c` and `irqstub.S` (`all-irq`, `xhci-irq`): `uhci-irq`, `ohci-irq`, `ehci-irq` (EHCI alone), `ehci-uhci-irq` (an ICH9 EHCI with three UHCI companions: QEMU puts the EHCI and one companion on line 11 and the other two companions on line 10, so two lines each shared by two controllers), `ehci-ohci-irq`, `xhci-irq`, `xhci-nec-irq` and `xhci-ehci-uhci-irq` (an xHCI on line 10 shared with two UHCI companions) (question 335 (a)). Every check of the polled configuration runs as before: enumeration, descriptors, control, bulk up to 8 MB, interrupt reports, the periodic tree, UAS through streams, hot plug, unplug, the accounting, no error line, no guest error. The other options: (b) every polled configuration doubled, `ohci-parts` and `ohci-out-unlimited` among them, whose cancel "with no poll" reads the OHCI budget, not delivery; (c) one configuration per core, which would not read a shared line.

### 4.2 The checks added

After the boot:

- `harness: irq: on` logged: the 8259s at 20h to 2Fh, interrupts on before the start.
- One line for each controller function of the machine (`harness: irq: 00:dd.f class ... pin X line n level|edge msi on|off msix on|off`), each level-triggered with MSI and MSI-X off.

At the end, after every device's removal, from the command `tirq`:

- **Delivered and claimed:** each controller that served a device in the run claimed at least one interrupt.
- **No line masked by the storm guard.**
- **The harness's polls ran only after a claim:** interrupt mode on, at least one deferred run, no more deferred runs than claims, and poll points passed with none pending (the gate was there and used).
- **No processor exception.**

### 4.3 The planted faults

`run_harness.py --plant-irq masked` passes `RdcUsbHarnessIrqPlant=1` to the interrupt configurations: the set-up leaves every line masked; nothing is delivered, nothing is claimed, no deferred run is made. `--plant-irq noack` passes `RdcUsbHarnessIrqPlant=2`: the lines are unmasked but no core is asked, so the first cause a controller raises holds its line and the storm guard masks it. Each must make the configurations fail (question 337 (a)). The planted runs are readings of the checks, not configurations of their own. The other option, (b), planting only the mask, would leave the storm guard unread.

## 5. What a host asks of the cores' interrupt mode: requests 1 to 3 (design only)

rdc-usb-dos's record 0004, section 10, requests 1 to 3, each with what would make it accepted there. Each changes the contract (`AGENTS.md`: "A change to `src/include` is a change to the contract with rdc-usb-windows ... it needs a design record, and rdc-usb-windows is updated with it") and the four cores; built by a later branch, after `wt/mtt`, with the host tests below. The interim seam is meant (`usbnt.h`, `usbos.h`); the contract of record 0006 carries the same as its choices 10 and 14.

### 5.1 Request 1: the mode per controller at start

Today each core's `Start` reads `OsGetConfig("RdcUsbUseInterrupts", 0)`, a name with no controller (record 0004 of rdc-usb-dos, section 2), and latches it in its private state (`UseIrq`).

**The change** (question 338 (a)): one seam service, `ULONG OsGetControllerConfig(UCHAR Bus, UCHAR Dev, UCHAR Fn, const char *Name, ULONG Default)`, the setting `Name` for the function at `Bus`, `Dev`, `Fn`; work context, may be called with no lock held only, as `OsGetConfig`. Each core's `Start` asks it for `RdcUsbUseInterrupts` in place of `OsGetConfig` and latches the answer as today, so nothing else in the cores changes. A host with one setting for all answers `OsGetConfig(Name, Default)`; the DOS host answers 0 for a controller its table did not admit. A controller answered 0 sets none of its own enables, UHCI's legacy support register written `8F00h` (PIRQ enable off) as with the setting 0 today, and its poll acknowledges, as each core's poll already does with interrupts off. The start's log line names the mode it took. Every host of the seam adds the service: the harness, the NT and WDM hosts of rdc-usb-windows, the DOS host, `tests/host/fakeseam.c`.

**Accepted when** (rdc-usb-dos's words): a host test with two controllers of one type started in the two modes, each's enables and, for UHCI, its legacy support register read from the register model; the harness with a configuration giving one controller of a machine interrupts and its companion polling.

The other options: (b) a field of `USB_HC` the host sets between `UsbAddController` and `UsbStartController` (record 0041), which a host that starts its controllers by `UsbInit` cannot set; (c) a convention of names (`RdcUsbUseInterrupts` followed by the function's address) read through `OsGetConfig`, which puts an encoding in every host's settings.

### 5.2 Request 2: a started controller moved to polling

**The change** (question 339 (a), revised): `int UsbControllerPolled(USB_HC *Hc)`, a lifecycle entry of record 0041's kind: work context, no lock held, serialized as `UsbAddController`. It calls a new controller operation appended to `HCD_OPS`, `ToPolled` (a table without it reads NULL and the entry answers `USB_ERR_PARAM`).

**Why the lock is not enough.** The lock excludes the controller's poll, not its handler: the contract lets the interrupt entries run at the same time as the lifecycle entries, on another processor (`usbnt.h`, the comment above `UsbAddController`), and on NT the lock, a spin lock at DISPATCH_LEVEL, does not exclude the handler on the same processor either (record 0012, A.1). A handler already running when the move begins can undo it: the interim xHCI handler reads `IMAN` (3: `IP` and `IE` set) and later writes the value it read back to clear `IP` (`hcxhci.c`, `XhciInterrupt`); if the move cleared `IE` between the two, that write sets `IE` again. The same holds for any handler that writes back a register it read. So the step that clears the enables and changes the mode must be excluded from the handler, a handler already running included.

**The exclusion: a seam service.** `void OsInterruptSync(USB_HC *Hc, void (*Fn)(void *Ctx), void *Ctx)` calls `Fn(Ctx)` excluded from every run of that controller's interrupt handler on every processor, a run already in progress having returned first; `Fn` takes no lock, never waits and calls no service but register access, and may run at the handler's level. Each host implements it with what it has: NT, `KeSynchronizeExecution` on the controller's interrupt object (the routine runs at the device's level holding the interrupt's spin lock, which a running handler holds until it returns); the DOS host, a direct call, since every call into its image runs with interrupts off (rdc-usb-dos record 0004, section 5.3); the harness, the call between `cli` and the flags restored; a host that connected no handler for the controller, a direct call. The interim seam has no such service today; record 0006's contract names the same need as its gap G5, `irq_sync`, and this service is that gap's interim form.

The entry's order, each step for its reason. `ToPolled` is split in two operations appended to `HCD_OPS`, `ToPolled` (step 1) and `ToPolledPci` (step 2, NULL for every core but UHCI); the entry, still serialized as a lifecycle entry throughout, makes:

1. **With the lock held, inside `OsInterruptSync`** (the lock excludes the controller's poll; the service, its handler): the controller's own interrupt enables cleared, then its latched mode set to polled, so that from the section's end no cause it raises reaches its line and its `Interrupt` answers as for a controller started polled (record 0012, question 6 (a)): EHCI `USBINTR` 0; UHCI `USBINTR` 0; OHCI `MasterInterruptEnable` and every cause's enable cleared through `HcInterruptDisable`; xHCI `USBCMD.INTE` cleared and `IMAN` written with `IE` 0 and the `IP` bit 0 (writing 0 leaves a pending `IP` as it is), then read back. No status is acknowledged in the section: in polled mode the poll owns that.
2. **For UHCI, after the lock is released:** its legacy support register written `8F00h` (PIRQ enable off) through `OsPciWrite`, in work context with no lock held. The order is forced by the seam's hosts: on NT the lock is a spin lock (rdc-usb-windows `src/nt/ntos.c`, `OsLock`), `OsInterruptSync` returns to the level the lock raised, and PCI configuration access is made at PASSIVE_LEVEL with no lock held (the same file, `OsPciWrite`); so the write can be made neither inside the section nor under the lock. Nothing else touches the register meanwhile: the entry is serialized with every other lifecycle entry and the worker, and the start, the only other writer, is one of them. Between step 1 and this write a fatal cause, which `USBINTR` cannot mask (UHCI 1.1, section 2.1.3), can still reach the line; the UHCI handler claims and acknowledges exactly the two fatal causes when interrupts are off (`hcuhci.c`, `UhciInterrupt`; record 0012, A.3), so the line falls, and the poll logs the fatal cause the handler kept.
3. **The causes still set, acknowledged by the poll as in polled mode.** The entry then runs one `UsbPollAll`, last, with no lock held (it takes the lock itself); each core's poll with interrupts off acknowledges what it acknowledges today, and walks the schedule or the event ring in both modes, so every completion a pending cause signalled is found. **OHCI's done queue:** `ToPolled` does not acknowledge `WritebackDoneHead`. The poll's `DoneWalk` runs only while `WritebackDoneHead` is set (`hcohci.c`: it returns at once when the bit is clear), gives back each TD on the queue as it walks it, and only then acknowledges the bit; `CheckEd` refuses a TD the done queue still holds. An early acknowledgement would let the next walk skip the queue, its TDs staying owned. So the bit is left set for the poll, which drains the queue through `DoneWalk` before acknowledging it, as today; `DoneWalk`'s re-enable of the cause is made only with interrupts on, and so not after the move.

A handler that begins after the section reads the mode polled and answers as for a polled controller (EHCI's and xHCI's read nothing; OHCI's reads its enables, all clear, and claims nothing; UHCI's claims only a fatal cause). One that was running when the move began has returned before step 1's writes. Moving a controller back to interrupts is not asked and not designed.
**Accepted when:** register-model host tests for each core, the fake seam's `OsInterruptSync` excluding a handler run on a second thread: the move with causes pending and an interrupt from another device on the line during it (no storm, nothing lost, every completion found by the next poll); a handler that read its register before the move and writes it back after, held across the move's start (the move waits for it, and the enables read clear after the move); after the move the enables read clear, the handler reads or claims nothing, the poll acknowledges; for OHCI a done queue pending at the move walked by the poll before `WritebackDoneHead` is acknowledged, every TD of it given back; for UHCI the legacy support register read `8F00h` and a fatal cause raised between the section and that write claimed by the handler.

### 5.3 Request 3: the contract's sentence

Beside `UsbInterruptController` in `usbnt.h`, and in record 0006 at its next change (question 339 (a)):

"A host may call a controller's interrupt entry (`UsbInterruptController`, or `UsbInterruptAll`) from its poll path when that controller's line is not being delivered, immediately before the deferred entry (`UsbPollAll`) and in that order, provided no other entry of the same controller runs at the same time; on a host where the cores run with interrupts enabled, or on a second processor, the call is made under the same exclusion as the interrupt handler itself. The cores' polls do not depend on whether the interrupt entry was called from the handler or from the poll path."

And a host requirement, stated beside `UsbTransfer` and in the hosts' own notes:

"With interrupts on, the cores still poll from work context with no interrupt claimed, and a host permits it whether or not it runs a timer poll: `UsbTransfer`'s time-out cancels its pipe (`UsbCancelPipe`), whose own `UsbPollAll` runs after the core's cancel, and then polls until the transfer's last callback has been made; a stop, a suspend, a resume and a hub's Clear TT Buffer each run one `UsbPollAll`. A host's interrupt mode bounds only its own deferred runs, never these."

The harness's interrupt configurations meet it: they gate only the harness's own poll points (section 3.3), and the planted readings show these polls at work (section 3.5).

The other options for 5.2 and 5.3: (b) a core-side drain with no new service: a count of the controller's handler runs, raised by `UsbInterruptController` before the core's `Interrupt` and lowered after, the move clearing the enables, waiting under the lock for the count to reach 0, clearing them again to undo a stale write-back, then setting the mode; it needs an atomic count and memory ordering the interim seam does not provide, and counts nothing for a host that calls `UsbInterruptAll`; (c) no entry of the core's: the host masks or disconnects the line and keeps calling the interrupt entry from its poll path (section 5.3 alone), which leaves the controller's enables set, on a shared level-triggered line lets the controller hold the line with no handler of its own connected (a storm for the device sharing it), and for UHCI leaves its fatal causes on a line the host may later give to another device; (d) the move made by stopping and restarting the controller in the other mode, which loses every device on it.

## 6. How it was tested

Emulator readings in QEMU 11.1.0, `qemu-system-i386 -machine pc`, TCG; the record is `docs/testing/harness-interrupt-delivery.md`.

- The five polled kernels built on this branch compared byte for byte with those of its parent: the same.
- The eight interrupt configurations, every check passing; the counts per controller and per line in the testing record.
- Both planted faults on `uhci-irq`, `ehci-irq` and `xhci-irq`: each configuration fails, on the checks the fault should fail.
- Every configuration, polled and interrupt, in one run.
- After the stub's stack alignment and the merge of dev: the eight interrupt configurations and both planted faults again, with the same results.

**Not read:** a physical controller; another device's interrupt on a controller's line (QEMU's `pc` machine with `-nodefaults` puts nothing else on lines 10 and 11); an edge-triggered line; MSI or MSI-X; a spurious interrupt (none counted); the I/O APIC; `--timing` with interrupts; requests 1 to 3, not built.

## Questions for the maintainers

330. **Where the harness takes interrupts** (section 3.1): (a) from just before `UsbInit` to the end of the run, the cores' code included (recommended: the interrupt entries' own context, as the NT host has it on one processor); (b) only in the harness's waits and its loop; (c) only in an idle `hlt`.
331. **What runs the deferred poll** (section 3.5): (a) the harness's poll points, only after a claimed interrupt, no timer poll (recommended: a lost or missing interrupt fails the configuration); (b) as (a) with a slow fallback poll; (c) `UsbPollAll` from the handler.
332. **The dispatch of a line** (section 3.4): (a) each running controller on the line in table order, stopping at the first claim, then the end of interrupt (recommended: the NT host's level-sensitive dispatch; a line left asserted re-enters); (b) every controller on the line asked at each entry.
333. **How the harness reaches its arrived files** (section 3.3): (a) `objcopy --redefine-sym` on `os.o` and `main.o` in the interrupt images only (recommended: no arrived file and no polled kernel changes, and the cores' own polls are not gated); (b) regions of `permitted-harness.json`; (c) GNU ld's `--wrap`.
334. **The new assembly** (section 3.2): (a) `irqstub.S`, a GNU assembler file of the harness's own (recommended); (b) GCC's `interrupt` attribute; (c) inline assembly in C.
335. **Which configurations and checks** (section 4): (a) eight interrupt configurations, the same machines as the polled ones of the same name, with the checks of section 4.2, MSI and MSI-X read and checked off and not written (recommended: every core, two shared lines); (b) every polled configuration doubled; (c) one per core.
336. **The storm guard** (section 3.6): (a) 1,000 unclaimed interrupts in a row on a line mask it and fail the configuration (recommended); (b) no guard; (c) a guard by rate.
337. **The planted faults** (section 4.3): (a) `--plant-irq masked` and `--plant-irq noack` (recommended: one reads delivery, the other the storm guard); (b) the mask only.
338. **Request 1, the mode per controller at start** (section 5.1): (a) a seam service `OsGetControllerConfig(Bus, Dev, Fn, Name, Default)` asked by each core's start (recommended: one change per core, both start paths, a host with one setting answers in one line); (b) a field of `USB_HC` set between add and start; (c) a convention of names through `OsGetConfig`.
339. **Requests 2 and 3, the move to polling and the contract's sentences** (sections 5.2 and 5.3): (a) `UsbControllerPolled`, a lifecycle entry calling an appended operation `ToPolled` with the lock held, whose clearing of the enables and change of mode run inside a new seam service `OsInterruptSync` that excludes the controller's handler, one already running included; UHCI's PIRQ enable written after the lock is released, by a second appended operation `ToPolledPci`, the entry still serialized; the pending causes, OHCI's done queue among them, left for one poll, which drains the done queue through `DoneWalk` before acknowledging `WritebackDoneHead`; and the two sentences of section 5.3, the interrupt entry from a poll path and the cores' own polls in work context with no claim (recommended); (b) a core-side drain by a count of handler runs, no new service; (c) the sentence alone, the host masking or disconnecting the line; (d) a stop and restart in the other mode. Revised after [an independent review] found that the first form's lock did not exclude a running handler and that its OHCI step acknowledged `WritebackDoneHead` before the done queue was walked, and again after its second reading found UHCI's PCI write placed under the lock.
