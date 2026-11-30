# RDCUQUAL on real hardware: the field guide

RDCUQUAL is a DOS program that checks a machine's USB host controllers
(xHCI, EHCI and OHCI) before a driver is installed. This guide says how to
run it on a real machine, what each step reads and touches, how to read
what it prints, and what to send back. `README.md` beside it says what the
program is, how it is built and where it came from; the limits of the
program are listed in `docs/issues/rdcuqual-stated-limits.md` of
rdc-usb-core.

The guide is written to be read as plain text too: a download may carry it
beside `RDCUQUAL.EXE` under the name `RDCUQUAL.TXT`.

`RDCUQUAL --help` prints the short form of this guide from the program
itself (`-h` and `/?` are the same). It pauses at each screen; add
`--no-page`, or press ESC at a pause, to let it run on.


## 1. What is safe, and what is not

Read this section before running anything but the first step.

RDCUQUAL has read-only runs and active runs.

A read-only run makes no PCI configuration write and takes no controller
from the BIOS. It reads the PCI configuration space, the controller's
registers where the firmware has already turned them on, and the BIOS's
tables, and that is all. These are the read-only runs:

- `RDCUQUAL` with no arguments at all (the quick scan, one screen);
- `RDCUQUAL --quick` (the same scan, asked for by name);
- `RDCUQUAL --probe-only`, also spelled `--no-active` (the full report);
- `RDCUQUAL --edd` (the firmware's names for its disks; it stops before
  any USB controller is touched);
- `RDCUQUAL --help`;
- the batch files `QUALREP.BAT` and `1PROBE.BAT`, which run
  `--probe-only`.

A quick scan or `--probe-only` run that finds controllers to report ends
its report with `Probe safety: PASS - no PCI configuration writes.`, a
count of this run's writes and so the proof that it kept to that. `--help`
and a run that ends early (no controller found, a refusal) print no such
line.

Every other run is active. An active run takes each selected controller
from the BIOS, stops and resets it, turns on bus mastering, lets the
controller read and write memory, and resets its USB ports, which drops
whatever device is on them. A full run also hooks the controller's
interrupt for a moment.

Two things about this catch people out:

- **Any argument at all turns the quick scan off.** `RDCUQUAL --log X.LOG`
  or `RDCUQUAL --no-page` alone is a full active run of every controller,
  not a read-only one. To keep a run read-only, always name `--quick` or
  `--probe-only` with the other options.
- **`--poll-only` is active.** It leaves out the interrupt handler and
  nothing else: it still takes the controller, resets it, uses DMA and
  resets the ports.

An active run does not put a controller back as the firmware had it
running: at the end it stops and resets the controller and hands it back
to the BIOS, but the firmware's own schedules and the addresses it gave the
devices are gone. Cold boot before using the machine normally again, even
after a run that passed. One option leaves more behind:
`--set-intel-ports` writes the Intel chipset register that moves USB 2.0
ports from the EHCI controller to the xHCI controller, and leaves it
written when the program ends. Do not use it unless a report asks for it
(section 11). A cold boot puts the firmware's setting back.

On the devices plugged in: an active run resets the ports, and on an xHCI
controller a full run then asks each device that answered for its
descriptors (its identity, its configuration and its name strings). It
never configures a device, so a storage device is never read or written
by it. A reset in the middle of a device's own work can still lose that
work, which is why section 2 says to unplug what matters.

If anything goes wrong, power the machine off and cold boot. Never start
another active run on a controller that a failed run has left behind, and
never run active steps over and over in quick succession: one run, then
read the log.


## 2. Before you start

1. **Boot plain MS-DOS 7.1** (the DOS of Windows 98), from the machine's
   own disk or a floppy. Load no EMM386, no V86 monitor and no memory
   manager that pages: the program's DMA buffers need conventional memory
   whose addresses are the real ones.

   `HIMEM.SYS` is not what that rule excludes, and some machines need it.
   RDCUQUAL is a 32-bit program carried by the DOS/32A extender, and it
   needs extended memory to run in. If it will not start on a boot that
   loads nothing, put this line in `CONFIG.SYS` first and try again:

   ```text
   DEVICE=C:\WINDOWS\HIMEM.SYS /M:1 /V
   ```

   Point the path at wherever `HIMEM.SYS` is: `C:\WINDOWS\` on a Windows 98
   machine's own disk, the root of a boot floppy. `/M:1` sets the A20
   method to the AT keyboard controller's instead of letting HIMEM guess,
   and `/V` makes HIMEM say at boot what it did. A machine where HIMEM's
   own choice works needs only the `DEVICE=` line. If you meet a machine
   that needs this, write down what the screen said without it.

   Do not run RDCUQUAL in a window or prompt of Windows: start the
   computer to DOS itself. Run `--edd` from "Command prompt only" of the
   Windows 98 Startup Menu, never from "Restart in MS-DOS mode" (section
   12).

2. **Use a PS/2 keyboard.** A USB keyboard on a controller under test can
   stop working the moment RDCUQUAL takes the controller from the BIOS. Turn
   the BIOS's "Legacy USB" support off where you can.

3. **Do not boot from, or write the log through, a controller under
   test.** Use an IDE or SATA disk, a floppy, or a USB controller that is
   not selected for the run. Copy the files there first.

4. **Unplug every USB device you care about**: storage with data on it, a
   phone, an external disk. Use an inexpensive, expendable device for the
   steps that want one (section 3).

5. **Write down** the machine's make and model, its BIOS version, and its
   BIOS settings for Legacy USB, the xHCI (USB 3.0) mode, EHCI hand-off and
   xHCI hand-off. A photograph of each USB page of the BIOS setup is
   quicker than copying it out.

6. **If the machine stops responding**, power it off completely and cold
   boot. Do not carry on from what a failed run left behind.

### The files

Put these in one directory you can write to, on storage that is not
served by a controller under test, and not the root of `C:\`:

- `RDCUQUAL.EXE`, the program, the one file every run needs;
- `RDCUQUAL.MAP`, the linker map from the same build, where you have it
  (a build makes it beside the program). After a DOS/32A fault the
  address printed on the screen can be turned into a function name only
  with the map of that exact build;
- the batch files, where you have them: `QUALREP.BAT` for a field report,
  and `1PROBE.BAT`, `2XPOLL.BAT`, `3XIRQ.BAT`, `4XEMPTY.BAT` and
  `5XDEV.BAT` for the staged xHCI procedure. They are in `rdcuqual/` of
  rdc-usb-core.

Where you have only `RDCUQUAL.EXE` and this guide, type the command given
with each step instead. Each batch file runs exactly that command. What
it adds: each of the five staged batch files checks first that it can
write its log, and `1PROBE.BAT` and `2XPOLL.BAT` then only check that the
log was written; `3XIRQ.BAT`, `4XEMPTY.BAT` and `5XDEV.BAT` also read the
exit code and the completion flag for you and say what they mean.
`QUALREP.BAT` leaves the log check to `RDCUQUAL.EXE` (`--log-stamp`
refuses with exit 4) and reads the exit code and the completion flag.
Without them, read the log's last lines yourself (section 9).

The batch files use only what `COMMAND.COM` has built in (`IF EXIST`,
`IF ERRORLEVEL`), so a bare Windows 98 boot floppy runs them.

Each run prints a header naming the version and the build stamp
(`RDCUQUAL <version> (build <stamp>)`), so a log or a photograph of a
fault says which program made it.


## 3. Which devices to use

Start with direct ports, with nothing between the device and the
machine. Add a hub, or an unusual device, only after the direct-port runs
have completed normally. Do not use an external SSD, a phone, anything
holding data you need, an audio interface or a wireless receiver for the
first runs.

- **xHCI:** an inexpensive USB 2.0 flash drive or an empty USB 2.0 card
  reader first; then a plain wired mouse or keyboard; then a USB 2.0 hub.
  RDCUQUAL's port and device steps (C6 and C8) use an xHCI controller's
  USB 2.0 ports only. A USB 3 device plugged in may sit on a SuperSpeed
  port, which RDCUQUAL does not reset or read, and then reads as no device
  (C6 SKIP); a USB 2.0 device is the plain case.
- **EHCI:** a High-Speed (USB 2.0) flash drive or card reader. EHCI owns
  High-Speed devices only: a mouse or keyboard is usually handed to the
  OHCI or UHCI controller beside it, so a C6 WARN or SKIP on EHCI with such
  a device is correct, not a fault.
- **OHCI:** a plain wired mouse or keyboard (Full or Low Speed); then an old
  Full-Speed flash drive or card reader.
- **Several controllers:** one device you can tell apart per controller,
  and a USB 2.0 hub only after the direct ports pass. Which connector
  belongs to which controller differs from machine to machine; the
  single-controller runs of section 7 find out.


## 4. Step 0: the quick scan

Run it first on any machine, with no arguments:

```bat
RDCUQUAL
```

It is read-only (section 1), takes one screen and writes no log. It
answers whether the machine is worth the rest of this guide, and it cannot
disturb the machine while answering. A read-only pass cannot see the
reset, the DMA or the interrupt (C2, C3 and C4), so it has four
outcomes:

- `LOOKS QUALIFIED`: nothing a read-only pass can see rules the controller
  out; the active steps still decide.
- `LOOKS QUALIFIED WITH CAVEATS`: as above, but either the controller has
  no line interrupt (`Interrupt Pin = 0`), so a driver must poll it or
  take a message-signalled interrupt (the line says whether the controller
  offers one), or it has no USB 2.0 ports, which C6 and C8 need. Neither
  is a fault of the controller.
- `DISQUALIFIED`: something a read-only pass does see: no xHCI controller
  at all, no root ports, or its registers (BAR0) above 4 GB, not
  assigned, in I/O space, or not answering. Nothing in the later steps can
  overturn this; stop there for that controller.
- `CANNOT SAY`: something the read-only pass may not change is in the
  way: the controller is not powered up (not in D0), or the firmware left
  its memory decoding (Memory Space Enable) off; or registers RDCUQUAL
  needs lie outside the 64 KB window it maps, a limit of RDCUQUAL and not
  a fault of the controller.

To keep the scan's lines in a file, add a log and keep the scan:
`RDCUQUAL --quick --log QUICK.LOG`. The log then also holds each xHCI
controller's raw capabilities behind its line.


## 5. A field report: QUALREP.BAT

When a report asks for an RDCUQUAL reading, this is the one thing to run.
Copy `RDCUQUAL.EXE` and `QUALREP.BAT` to a directory you can write to
(section 2), start the machine to DOS, change to that directory and run:

```bat
QUALREP
```

It runs

```bat
RDCUQUAL --probe-only --no-page --log-stamp --done-flag QUALREP.FLG
```

which is the read-only inventory of section 6, step 1: no PCI
configuration write, no controller taken, so it needs none of the cold
boots or device handling of the staged steps, and it can be run again at
any time.

`--log-stamp` names the log from the DOS clock and writes it in the
current directory as `mDDhhmmS.LOG`: the month as one character (`1` to
`9`, then `A`, `B`, `C`), the day, the hour, the minute, and the first
letter from `A` to `Z` not yet taken. So `A131425A.LOG` reads month A (the
tenth), day 13, 14:25, the first free letter. It never overwrites a file.
Set the DOS clock first with `DATE` and `TIME` if it is wrong; the log's
second line carries the full date and time.

The last line before the batch's pause names the file to attach:

- A completed reading, or a machine with no USB controller (the log is
  still written), ends on RDCUQUAL's own line
  `Log written: <name> - attach this file`.
- A reading whose log could not be written to the end (a disk that filled
  during the run) ends on `Log NOT complete: writing <name> failed`.
  Photograph the screen and attach the photograph and the incomplete log;
  then make room on the disk, or move to another, and run `QUALREP` again.
- A run refused before anything was read (exit 4) ends on RDCUQUAL's
  reason and a line saying that no log was written: the clock is not a
  date and time, all 26 letters of that minute are taken, or it cannot
  write here. A write-protected or full disk makes DOS ask
  `Abort, Retry, Fail?` first: answer F (an A is turned into a Fail too),
  then copy the two files to a disk that can be written to and run
  `QUALREP` there.
- If DOS ended RDCUQUAL itself, QUALREP says it was stopped and asks for a
  cold boot before RDCUQUAL is run again.
- With no completion flag after any other ending, the run ended abnormally:
  the partial log is kept; photograph the screen and attach the photograph
  with the newest `.LOG` in the directory.

QUALREP deletes no log.


## 6. The staged xHCI procedure

Five steps, each a batch file, each one going a little further than the
last. They are for xHCI controllers; section 7 gives the commands for EHCI
and OHCI. Run them in order, on a plain MS-DOS 7.1 boot (section 2), from
the directory that holds the files. DOS takes the name with or without
`.BAT`.

The batch files do not restart the machine: do the cold boots yourself
(power off, then on). Each batch replaces a log of its own name, so copy a
log away before you repeat its step.

If a batch prints `ERROR`, or the machine faults, freezes or restarts:
stop the sequence, photograph the screen with the build stamp in view,
power off, and keep every log already written. Do not go on to the next
step.

### Step 1: the read-only inventory (1PROBE)

Unplug every external USB test device. Run `1PROBE`, which runs:

```bat
RDCUQUAL --probe-only --no-page --log PROBE.LOG
```

Read-only. It writes the full report of every USB controller to
`PROBE.LOG`; section 8 says what is in it. The quick scan of step 0
reaches its verdict from the same checks but prints one line per
controller; this step keeps the reasons.

A read-only run never qualifies a controller, so a completed reading
ends with exit 1 whatever it found (exit 2 if it found no controller at
all). Read the log's last lines: `Probe safety: PASS` and
`Done.`. Keep `PROBE.LOG`, then power off and cold boot.

### Step 2: the active run without an interrupt (2XPOLL)

External test devices still unplugged. Run `2XPOLL`, which runs:

```bat
RDCUQUAL xhci --poll-only --no-wait --no-devid --no-page --log XPOLL.LOG
```

**Active** (section 1). It takes each xHCI controller from the BIOS (C1),
stops and resets it (C2), sets up its rings and has it complete a
do-nothing command through memory (C3), and resets each USB 2.0 port that
already has something on it (C6), all by polling, with no interrupt handler
installed. On Intel 7-, 8- and 9-series chipsets it also reads the
routing of the USB 2.0 ports between EHCI and xHCI (C7, section 11). It
does not identify devices (`--no-devid`) and does not wait for one to be
plugged in (`--no-wait`).

Expect `C4 IRQ: SKIP`, the verdict `PROVISIONAL` (this step cannot
qualify a controller, since it never tests the interrupt), and `Done.`
with no DOS/32A fault. This is the first active step on purpose: if
something goes wrong here, with no interrupt handler in the way, the
fault lies in the reset, DMA or port path, not in the interrupt path.

The batch only checks that the log was written; read its `Done.` line
yourself. Keep `XPOLL.LOG`, then cold boot.

### Step 3: the interrupt alone (3XIRQ)

External test devices still unplugged. Run `3XIRQ`, which runs:

```bat
RDCUQUAL xhci --irq-selftest --no-page --log XIRQ.LOG --done-flag XIRQ.FLG
```

**Active.** C1, C2 and C3 as in step 2, then one interrupt from the
controller, under the tightest control the program has: the interrupt
line stays masked at the interrupt controller until the xHCI controller
has the interrupt pending, the handler counts one interrupt and masks the
line again, and the old handler is put back before the masks are. The
port and device steps (C6, C8) do not run.

What the batch says:

- `IRQ SELF-TEST PASS`: the interrupt arrived. Go on.
- `NO WORKING INTERRUPT` (exit 3): the controller completed the command,
  but no interrupt arrived, so it needs polling. Read the `CAVEAT` lines in
  the log (which polling the driver needs, and whether a message-signalled
  interrupt is offered), then go on.
- `FAILED`: keep the log, cold boot, and stop. Do not run step 4.
- `ERROR: RDCUQUAL ended abnormally`: it wrote no completion flag. The
  partial log is kept; cold boot.

On a machine that has faulted in an earlier run, repeat this step over
several cold boots before going further. Keep `XIRQ.LOG`, then cold boot.

### Step 4: the full run with nothing plugged in (4XEMPTY)

External test devices still unplugged. Run `4XEMPTY`, which runs:

```bat
RDCUQUAL xhci --no-wait --no-page --log XEMPTY.LOG --done-flag XEMPTY.FLG
```

**Active.** The first full run: C1 to C4 with the interrupt handler
installed for C4 and removed the moment C4 ends, so no port is reset with
a live handler; then C6 on the empty ports, without waiting for a plug.

Expect C4 `PASS`, C6 `SKIP` (no device: that is the expected result, not
a fault), and the verdict `QUALIFIED (with warnings)`, the warning being
the C6 that had nothing to reset. On a controller with no working
interrupt, expect C4 `POLL` and `QUALIFIED WITH CAVEATS` (exit 3) instead;
that goes on too. `NOT QUALIFIED` stops the sequence: keep the log and cold
boot. Keep `XEMPTY.LOG`, then cold boot.

### Step 5: the full run with a device (5XDEV)

Plug one expendable USB 2.0 device (section 3) straight into the connector
you are testing, then run `5XDEV`, which runs:

```bat
RDCUQUAL xhci --no-page --log XDEV.LOG --done-flag XDEV.FLG
```

**Active.** The full run with the device: C1 to C4, C6 resets the port and
reads its speed, and C8 identifies the device (section 1 says what it
asks the device). If no device is found at C6, the program waits 15
seconds for one to be plugged in; any key ends the wait.

Expect C2, C3, C4 and C6 `PASS`, a `DEV` line naming the device, and
`CONTROLLER QUALIFIED`. C8 is information only: a C8 WARN or FAIL does not
by itself rule out a controller that passed C1 to C4.

To find which controller owns each connector, move the device to the
next connector, cold boot and repeat this step, copying `XDEV.LOG` away
under a new name each time.

Keep all five logs together with the `RDCUQUAL.MAP` of the build that made
them.

### What the batch files read from the exit code

The three last batch files pass `--done-flag`, which makes RDCUQUAL create
the named file only when the run ends normally, and they read the exit code
with `IF ERRORLEVEL`. Together these tell four endings apart: a run that
passed, one that passed with the caveat that the controller needs polling
(exit 3), one that ended normally with a failed test, and one that never
ended normally at all (no flag, partial log kept). The flag is written on
any normal ending, a usage error included, so it tells a crash from a bad
verdict, not a pass from a fail; the verdict itself is in the log.


## 7. EHCI, OHCI and every controller at once

There are no batch files for these; type the commands. Run only the
families `PROBE.LOG` shows on the machine, each after a cold boot, and
keep every log.

With no device plugged in:

```bat
RDCUQUAL ehci --no-wait --no-page --log EEMPTY.LOG
RDCUQUAL ohci --no-wait --no-page --log OEMPTY.LOG
```

Expect `Done.` with no DOS/32A fault, C2 and C3 `PASS`, C4 `PASS` on EHCI
and `WARN` on OHCI (section 9 says why), and C6 `SKIP`.

With a device plugged in (or plug it in when C6 asks; leave out `--no-wait`
whenever you want that prompt):

```bat
RDCUQUAL ehci --no-page --log EDEV.LOG
RDCUQUAL ohci --no-page --log ODEV.LOG
```

Once the single-family runs have shown which connectors work, plug one
suitable device into a connector of each family and run every family in
one go:

```bat
RDCUQUAL --no-page --log ALLDEV.LOG
```

With no family named, RDCUQUAL takes xHCI, EHCI and OHCI; only the
controllers present are reported. `--scan` may be repeated to take a
chosen set, for example `--scan ehci --scan ohci`. The all-family run must
complete every controller's section and print `Done.`. A family named on
the command line that the machine does not have prints
`No selected USB host controller found on this machine.` and ends with
exit 2.


## 8. What the report holds

Numbers (identifiers, interrupt lines, port numbers, timings) differ from
machine to machine: judge the named checkpoints, not every figure.

**The header.** The version and build stamp, then the mode
(`PROBE-ONLY (read-only)`, `POLL-ONLY (active bring-up, no ISR)`,
`IRQ-SELFTEST (isolated locked one-shot C4)` or
`FULL (active bring-up tests)`), the families taken, and a description of
the system: the make, model and BIOS from the firmware's tables, the
processor, the memory map and the DOS. `--no-sysinfo` leaves that
description out, for a machine where reading it misbehaves; it changes no
verdict.

**The BIOS interrupt routing table.** Before any controller, the report
prints the BIOS's PCI IRQ routing table (`$PIR`): where it is, whether its
checksum holds, every entry, and then the PCI device `00:1C` by name,
`listed` or `NO ENTRY`, with each of its functions found. `none in
F0000h-FFFFFh` and `UNUSABLE` are results too. Record them: Windows 98's
interrupt steering reads this table, and a machine whose BIOS keeps none
gives it nothing to read from there. Only this table is read; ACPI's
routing is not.

**Each controller.** For each controller found, one report: its PCI
identity, BAR, interrupt pin and line, then:

- `PCI subsys:`, the board the controller is fitted to (the
  vendor and device identity name the chip);
- `PCI caps:`, which of four capabilities the controller has: power
  management, MSI (and whether it is on), MSI-X and PCI Express. It is not
  a list of every capability;
- `PCI PM:`, the power-management block: the capability's version, the
  power state (`state=D0` is what you want: in any other state the
  controller is powered down and answers no register reads until a driver
  powers it up, and RDCUQUAL does not do that for it), which states can
  signal a wake, whether the controller keeps its state across D3hot to D0
  (`NoSoftRst`), and a `raw:` line with the two words all of it is decoded
  from. Keep the `raw:` line: any later question about the decoding can be
  answered from it without the machine;
- for xHCI, the `quirks:` lines: what Linux's list of xHCI quirks says of
  this controller's vendor and device identity, and for each quirk the
  driver takes, the name of the driver's setting that covers it
  (`RdcUsbXhci...`) with the Linux flag beside it. A controller can print
  two `quirks:` lines, one for its own identity and one for its vendor's.
  `quirks: none known for this VID/DID` is the common case. A listed
  controller whose xHCI version is below 0.96 gets a last item saying the
  driver does not start it;
- for xHCI, the capability block: the xHCI version, context size, slots,
  interrupters, ports, and each USB protocol's ports with its speed table
  (`PSI` lines);
- in the log only, after the port map, the raw extended capabilities of an
  xHCI controller, every dword. Keep the log whole for them.

**PCI status lines.** Usually absent. When present:

```text
  PCI status: pre-existing errors - received master abort
    (sticky bits, set before this run - not attributed to it)
  PCI status: NEW error(s) during the active tests - received target abort
    caused by this run's traffic; read with the C3 result. Bits left set (RW1C).
```

The PCI error bits stay set until something clears them, so RDCUQUAL reads
them before and after its active steps and reports the two apart: a bit
already set was set by the firmware, an earlier system or an earlier run;
a bit that came on in between came from this run's own traffic. Neither
line changes a verdict, and RDCUQUAL never clears the bits, so the evidence
stays for the next reading.

**The USB 3 speed table warning.** A controller whose USB 3 speed table
lists entries but not ID 4 (the default SuperSpeed) gets:

```text
  WARNING: USB 3 PSI table does not list PSIV 4 (default SuperSpeed). If
    PORTSC reports ID 4 for a 5 Gb/s device, as Sunrise Point does, a driver
    that trusts the table strictly cannot decode it (not rdcuxhci.sys)
```

It changes no verdict and no exit code. The table may carry 5 Gb/s under
another ID, which is valid; only a controller that reports ID 4 anyway
defeats a driver that reads the table strictly, and `rdcuxhci.sys` reads
such an ID at its default meaning. Keep the log: its speed lines and raw
capabilities are the evidence.

**The checkpoints.** After the active steps, one line each:

```text
  C1 handoff:  the BIOS gave the controller up
  C2 reset:    the controller stopped and reset
  C3 DMA:      the controller read and wrote memory
  C4 IRQ:      the controller's interrupt reached the processor
  C6 ports:    a port with a device on it reset and came up
  C8 devices:  the device answered with its descriptors (xHCI only)
```

with `PASS`, `WARN`, `FAIL`, `SKIP` or, for C4 on xHCI, `POLL`. C5 is part
of C4 (the interrupt against polling); C7 is the Intel routing (section
11).

**The fact lines.** One `FACT` line per controller, machine-readable: on
xHCI `FACT id=... rev=... hciver=... csz=... slots=... ports=...`, with no
`type=` field, and on EHCI and OHCI `FACT type=EHCI id=...`; and one `DEV`
line per device identified.

**The verdict.** A line beginning `==>`, then `Done.`.


## 9. What a verdict means

**QUALIFIED**: C2, C3 and C4 passed, C1 passed or ended in a recorded
firmware warning, and the controller has ports. `QUALIFIED (with warnings)`
is the same with a warning beside it: C1 timed out (some firmware never
answers the hand-off but leaves the controller alone anyway), C3 completed
with something it names, or C6 did not pass (no device, or a port that did
not come up). A warning is never a disqualification.

**QUALIFIED WITH CAVEATS** (xHCI, exit 3): everything QUALIFIED asks except
a working interrupt; the controller completed C4's command when polled
(C4 `POLL`). That covers no interrupt pin, an interrupt line DOS cannot
use, a PCI interrupt-disable bit stuck on, and a command that completed
with no interrupt arriving. C6 and C8 still run, with RDCUQUAL's handler
already removed. The verdict's `CAVEAT` lines say how the driver is to
handle such a controller (polling, by its setting `RdcUsbInterruptMode`)
and whether a message-signalled interrupt is offered, which a system that
takes such interrupts could use instead. An xHCI controller with no USB 2.0
ports is also QUALIFIED WITH CAVEATS at best: C6 and C8 cannot exercise it.
That is a limit of RDCUQUAL, not a fault of the controller.

**PROVISIONAL**: a `--poll-only` run (step 2). It shows the reset, DMA and
ports work with no interrupt handler; only a run with C4 can qualify.

**NOT QUALIFIED** and **DISQUALIFIED**: C2 failed, C3 never completed, C4
failed, the controller has no ports, its registers cannot be reached, or
the cleanup at the end could not quiet it. The line says which. A C3 that
could not run at all (C3 `SKIP`: not enough conventional memory, or no 4 KB
page support) is NOT QUALIFIED with that reason and says nothing against
the controller.

**What C4 proves.** It proves the controller raises its PCI interrupt and
that the 8259 interrupt controller's path delivers it to the processor.
That is the path Windows 98 and the PIC HALs of the NT line use. A system
that routes interrupts through an I/O APIC (the APIC HALs, on most
machines with more than one core) takes a path DOS does not exercise, so
read every QUALIFIED with that in mind. The verdict lines name the targets
RDCUQUAL was first written for (Windows 98 SE and Windows 2000); the
proof is about the path, as above. A failed C4 prints
`Win2000 APIC-HAL routing remains inconclusive`: a PIC-path failure does
not rule out a system on an I/O APIC.

**OHCI's C4 is always a WARN.** RDCUQUAL watches the controller's
start-of-frame and its PCI interrupt status and installs no handler for
OHCI, so it proves the controller raises the interrupt, not that the
processor receives it:

```text
  C4 IRQ:      WARN  SOF and PCI INTx asserted on IRQ ...; ISR hook skipped
```

A second form, `SOF asserted on IRQ ...; PCI 2.3 INTx status unsupported`,
comes from older hardware whose PCI interface cannot show the interrupt
status; start-of-frame alone then counts as part of the proof. A
controller that can show it but did not prints C4 FAIL,
`SOF set but PCI INTx did not assert (PCI 2.3)`. OHCI's best verdict is
`CONTROLLER QUALIFIED (with warnings)`.

**Exit codes**, for a batch file:

- 0: every controller actively tested met its criteria (OHCI with its C4
  warning), or `--help`;
- 1: at least one controller not qualified, or a completed quick scan or
  `--probe-only` reading (which never qualifies);
- 2: a usage error, no controller of the families asked for, or a refusal
  (as `--edd` under Windows);
- 3: no controller failed and at least one is QUALIFIED WITH CAVEATS (or,
  for `--irq-selftest`, NO WORKING INTERRUPT);
- 4: `--log-stamp` refused before anything was read because its log could
  not be named or created (a fixed `--log` file that cannot be opened
  gives a warning, and the run goes on without that log);
- 255: the DOS/32A extender stopped the program on a fault.


## 10. When something fails

- **No controller found:** check that `PROBE.LOG` shows that family, that
  it is turned on in the BIOS, and that the family named on the command
  line is right.
- **BAR unusable or above 4 GB:** the firmware has placed the controller's
  registers where a 32-bit driver cannot reach them.
- **`MMIO: NOT ACCESSIBLE`:** the next line names the cause it can prove:
  not in D0, Memory Space Enable off, the BAR above 4 GB, or the BAR not
  assigned. `cause: undetermined` means all four were fine and the
  controller itself is silent; keep the whole log.
- **`PCI PM: state=D1`, `D2` or `D3hot`:** the controller is powered down.
  Not a fault and not a disqualification (a driver powers it up), but it
  explains a `MMIO: NOT ACCESSIBLE` on the same controller.
- **`PCI status: NEW error(s)`:** this run's traffic set a bus error bit.
  Not a disqualification alone, since a neighbour on the bus could be the
  cause, but read it with C3: a new abort beside a C3 failure says much
  more than either alone.
- **C1 WARN:** record the BIOS version and settings. Try once more after a
  cold boot, and once with Legacy USB off.
- **C2 FAIL:** cold boot and try once more. A reset that fails every time
  rules the controller out.
- **C3 FAIL:** the controller did not complete the command through memory.
  Cold boot, check that no memory manager is loaded (section 2), keep the
  log.
- **C3 SKIP:** RDCUQUAL could not run the test: not enough conventional
  memory, or no 4 KB page support. Free more conventional memory, or test
  one family at a time.
- **xHCI C4 POLL:** see QUALIFIED WITH CAVEATS (section 9). Keep the C4
  note and the `PCI caps:` line.
- **xHCI or EHCI C4 FAIL:** read the reason C4 gives first. A failure of
  the tool's own step (its DPMI calls), or a command that never completed
  even polled, is not evidence about the interrupt path. Only where the
  reason is that no interrupt arrived, and it does so on every cold boot,
  is the controller ruled out on the PIC path; on an I/O APIC system it is
  suspect, not proven (section 9).
- **OHCI C4 FAIL:** the controller never raised start-of-frame, or its PCI
  interrupt status never came on though the interface can show it.
- **C6 SKIP with no device:** expected for the empty runs.
- **C6 WARN or SKIP with a device:** try a direct port and a device of the
  recommended speed (section 3); the connector may belong to another
  controller, or, on Intel 7- to 9-series chipsets, the BIOS may route it
  to EHCI (section 11).
- **C6 FAIL:** a port saw a device but did not come up after its reset.
  Not a disqualification alone; try another port with a known USB 2.0
  device.
- **C8 WARN or FAIL:** keep the `DEV` lines; try a plain USB 2.0 device, or
  run with `--no-devid`. C8 is information only.
- **C8 `PSIV n has no USB2 speed-class mapping`:** the speed ID the port
  reported is not in the controller's own speed table, so C8 did not guess
  the device's first packet size. Not a failure of the controller; keep
  the log with its `Protocol USB x.y` and C6 speed lines.
- **C6 speed reads `PSIV n not advertised` or `PSIV n, X Kb/s per protocol
  cap`:** the table gave no known USB speed. The port still reset; keep
  the whole log.
- **`C4 hook: FAIL`:** RDCUQUAL could not take its interrupt hook out
  again, so it skipped C6. Power off and cold boot.
- **`Cleanup: FAIL`:** RDCUQUAL could not quiet the controller at the end.
  Power off at once and cold boot.
- **A fault in step 2 (no interrupt handler installed):** the port or DMA
  path is at fault, not the interrupt. Keep `XPOLL.LOG` and the map, cold
  boot, and report the last checkpoint printed.
- **A fault in a full run at C6, when step 2's C6 was clean:** the
  difference makes the interrupt path a suspect; it does not establish the
  cause. Report both logs and the map.
- **A DOS/32A fault, a freeze or a restart:** photograph the screen,
  power off, keep every completed log and the map, and report the last
  checkpoint printed and the build stamp. Do not start another active
  run straight away.

If the screen itself is lost, `--serial` copies everything printed to the
first serial port (COM1, 115200 baud, 8N1), where another machine can
record it.


## 11. Intel 7-, 8- and 9-series chipsets: the USB 2.0 port routing

On these chipsets, and on the C610/X99 chipsets, each USB 2.0 connector
can be wired either to the EHCI controller or to the xHCI controller, by a
chipset register (`XUSB2PR`) that the firmware sets. Later Intel chipsets
have no EHCI and nothing to route. A firmware setting of the "Auto" kind
often leaves every port on EHCI and the switch to the operating system's
driver: the xHCI controller is then perfect and never sees a device.

RDCUQUAL reads the routing (four PCI configuration reads, C7) on the
chipsets its table lists, in step 2 and in the full runs; step 1 and step
3 do not show it. Look for `all switchable USB2 ports already routed to
xHCI` or `USB2 ports NOT routed to xHCI`. On an Intel xHCI controller not
in its table, C7 says it was not attempted.

To read a machine of this kind:

1. Photograph every USB page of the BIOS setup before changing anything,
   and write down the xHCI (USB 3.0) mode setting as found.
2. Run the procedure once for each value of that setting the firmware
   offers, setting each yourself. With the value that turns xHCI off, step
   1 alone (is the xHCI controller there at all?). With the value that
   routes the ports to xHCI, all five steps, then one step 5 per
   connector to map each connector to its controller. With each other
   value (often `Auto`), steps 2 and 5, for the other routing reading.
   Leave Legacy USB and both hand-off settings alone.
3. Name the logs for the value they were taken with (for example
   `PROBEDIS.LOG`, `XPOLLEN.LOG`, `XDEV1.LOG`, `XPOLLAU.LOG`); the `C7:`
   lines inside each also say which routing it was taken under.
4. Set the firmware back as you found it.

DOS may see the internal disk only with the disk controller in its
compatibility (IDE) mode. If a newer Windows is installed on that disk,
changing that setting will likely stop it starting until it is set back.

`--set-intel-ports` makes RDCUQUAL write the routing itself (every
switchable port to xHCI) and does not put it back at the end; only a cold
boot restores the firmware's routing, and until then the EHCI path a DOS
or Windows 98 machine may rely on is gone. Prefer the firmware's setting.
If a report does ask for it, read the line after the write: it says the
routing was confirmed, or the read back still shows ports on EHCI (the
write did not take), or the read back cannot say; in the last case put the
C6 result down to neither the routing nor the ports, and run again.


## 12. The firmware's names for its disks (--edd)

When a report asks whether the firmware names a USB stick by its device
path, read it while the firmware still owns the controller, before Windows
starts:

1. Copy `RDCUQUAL.EXE` to the internal disk, never to the stick.
2. Shut the machine down and plug the stick into the port named in the
   report.
3. Power on. As Windows 98 starts, hold Ctrl (or press F8) for the Startup
   Menu and choose "Command prompt only". Not "Restart in MS-DOS mode": by
   then Windows has run and its driver has taken the controller, so the
   firmware's answer means nothing. No EMM386 (HIMEM is fine).
4. At the prompt, in the directory holding the program:

   ```bat
   RDCUQUAL --edd --log EDD.LOG
   ```

   Press a key at each `-- More --`. The last block, `EDD device path, per
   unit:`, holds the answer: for the stick's unit, a line saying it is
   `named as USB on the xHCI at` a PCI address is a yes; `no device path` is
   a no. Any other line says which check failed, and the log has every
   field.
5. If the machine stops, the last line on the screen names the unit and
   function it stopped in: photograph it, then power off.
6. If asked, run the same again with no stick, to `EDD0.LOG`.

`--edd` reads only: no disk write but its log, and it stops before any USB
controller is touched. The log names the machine and never the stick: the
bytes of the device path, which can hold its serial number, print as `xx`.
In a Windows MS-DOS Prompt it refuses (exit 2).

`--gsi N` is read-only too, and only with `--quick` or `--probe-only`: it
compares an Intel chipset's routing of the xHCI interrupt with N, the
interrupt Windows reports for the controller. Use it when a report asks.


## 13. What to send back

For a field report, the file `QUALREP` names (section 5). For the staged
procedure:

- every `.LOG` the runs wrote (`PROBE.LOG`, `XPOLL.LOG`, `XIRQ.LOG`,
  `XEMPTY.LOG`, `XDEV.LOG`, and the EHCI, OHCI and all-family logs where
  run), whole and unedited;
- the `RDCUQUAL.MAP` from the same build, where you have it;
- a photograph of any fault screen, with the build stamp in view;
- the make and model of each test device and the USB speed it is sold as;
- the record below, filled in.

```text
Machine make and model:
Chipset and processor:
BIOS version:
Legacy USB setting:
xHCI and EHCI hand-off settings:
xHCI (USB 3.0) mode setting:
DOS version and what it was booted from:
PS/2 keyboard: yes / no

Build stamp (from the first line of a log):
FACT lines:
USB 3 speed table warning: yes / no; PSIC of each protocol:
Which connector belongs to which controller:
$PIR: at <address> / none / UNUSABLE; 00:1C listed / NO ENTRY

XPOLL:  completed / fault; C2, C3, C6 (C4 SKIP); PROVISIONAL
XIRQ:   PASS / NO WORKING INTERRUPT / FAILED / ended abnormally
XEMPTY: completed / fault; C2, C3, C4, C6; verdict
XDEV:   device, connector; C2, C3, C4, C6, C8; verdict
EEMPTY: completed / fault; C2, C3, C4, C6
EDEV:   device, connector; C2, C3, C4, C6; verdict
OEMPTY: completed / fault; C2, C3, C4, C6
ODEV:   device, connector; C2, C3, C4, C6; verdict
ALLDEV: devices and connectors; verdicts; completed normally or not

Anything unexpected, and the last line printed:
What a cold boot and a second try gave:
```

The logs name the machine (its make, model and BIOS); RDCUQUAL leaves the
serial numbers in the firmware's tables out of them. Look through them
before you send them if that matters to you.


## Where this guide came from

Carried, rewritten, from the XHCIQUAL field guide
(`xhciqual/hardware-testing.md` in the xHCI98 3.6.0.0 snapshot),
under rdc-usb-core's roadmap question 54. The record is
`docs/legal-provenance.md` of rdc-usb-core.
