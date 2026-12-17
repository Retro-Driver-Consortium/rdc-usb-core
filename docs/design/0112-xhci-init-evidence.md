# 0112 - xHCI initialization evidence

The maintainers directed the core to leave register evidence at every
initialization refusal. That is a refusal by the engine's initialization
sequence, from its resource check on. A start the adapter refuses before
the sequence begins leaves the record empty (record 0113, section 4). rdc-usb-windows copies the evidence into its own
start-failure record and presents it in Tree. rdc-usb-dos keeps its own
record if it wants one. Its next core re-pin owes an x86 pool-size update
as described in record 0111. The init evidence needs no host contract
minor-version bump.

The extension holds one 60-byte XHCI_INIT_EVIDENCE. Eight ULONGs hold the
raw capability identity in register order. Four ULONGs hold StepWord,
followed by WaitedUs, Valid and Step. Valid has a bit per identity DWORD,
a bit per step word, and a bit for WaitedUs. Reserved and unavailable
words are zero with their bits clear. A completed all-ones read is an
observation and carries a valid bit. Step identifies the initialization
step even if that step supplied no words. At init entry clear the
record, carrying only the identity from the immediately preceding
successful quiet decode when init consumes that decode. A caller that
runs init on the same extension gets that. RdcuCtlStart clears the
extension first, so a start through the contract after the quiet entry
decodes again and carries nothing over. Each step
clears the step-dependent words and validity. The post-reset decode
replaces the identity values it reads.

| Step | Word 0 | Word 1 | Word 2 | Word 3 |
| --- | --- | --- | --- | --- |
| HANDOFF | USBLEGSUP before | USBLEGSUP after | USBLEGCTLSTS before | USBLEGCTLSTS after |
| HALT, RESET, RUN | Last USBCMD read | Deciding USBSTS read | Wait condition | Reserved |
| PAGESIZE, LAYOUT, DCBAA | PAGESIZE | Scratchpad count | Layout flags | Common buffer bytes |
| INTERRUPT, BUS_MASTER, BUS_MASTER_RESTORE | PCI Command | Interrupt Pin | Reserved | Reserved |
| NOOP | Submit status | Reserved | Command enqueue and cycle | Event dequeue and cycle |
| PORT_MAP, PORT_MAP_RECHECK | Parser status | ProtocolCount | SkippedProtocolCount | TrimmedProtocolCount |

Other steps have no words. Ring indices occupy bits 30:0 and the cycle
bit occupies bit 31. Layout flags give AC64 in bit 0, a scratchpad range
above 4 GB in bit 1, the common buffer or DCBAA extending above 4 GB
in bit 2, and a size refusal in bit 3. The buffer size is the host's
grant where available in the extension at entry. The word stays
unset when the caller supplies no grant length. Record 0113 allows
the full 10-bit scratchpad count and a grant up to 4,345,856 bytes.
Each fits in its own ULONG. The range flags use the established DMA
base, grant and computed layout. The layout fixture uses a maximum-size
grant crossing 4 GB to exercise the range and size refusal flags.
The port maps retain the capability list.

The USBSTS word is the sample that refused the step. A halt or reset
refusal reads USBSTS once more for its status. That later read goes into
the word only where the step took no USBSTS sample or ended on USBCMD,
its reset bit stuck or the register unreadable.
InitStatus always holds the later read, so a register that changed in
between shows as a difference.

Capture data at existing read sites and use the wait's own accounted
stall and sleep intervals, in microseconds. WaitedUs is the time the step
asked to wait, not a clock reading. An interval counts in full when the
host ends its sleep early because the stop was requested, so the word can
then exceed the time that passed. Multiple waits in the same
step accumulate. Include the reset's fixed stall and the halt's
firmware settle delay where taken. A condition code identifies the
poll reached, or the firmware settle check. Preserve the hardware
access sequence, including reads that exist only in debug builds and
reads that already occur on the refusal path.

HCSPARAMS3 is never read. HCCPARAMS2 is read only when mapped. An
early layout grant refusal precedes the PAGESIZE read. A refused
layout can leave scratchpad addresses unformed. The address flags
report only the ranges the core can form from its 32-bit DMA base.

The quiet entry that interrupt mode 4 uses before its message delivery
checks USBCMD and IMAN after masking them, under the INTERRUPT step. Its
status carries the enable bits as read, so a register that reads all ones
shows its enable set too. The two raw values are not kept.

INTERRUPT leaves PCI Command unset. BUS_MASTER and BUS_MASTER_RESTORE
use the Interrupt Pin from the same init's earlier gate if read.
Skipped or failed config reads do not supply a value. The ownership
poll supplies USBLEGSUP after ownership when the poll runs. The
post-mask USBLEGCTLSTS read supplies the control word after the mask
write. If the USBLEGCTLSTS read just before that write is all ones, the
step stops there and the same word holds that read. The debug trace may make its own reads. Both builds use the
same reads for evidence.

A halt, reset or run that exits before reading USBCMD leaves it
unset. Evidence records operational readings from the step itself,
before cleanup. The No Op submit neither reads USBSTS nor waits for
completion. Snapshot the ring state before cleanup. A halt, reset,
run or handoff exit before any wait leaves WaitedUs unset.

Use the existing host fixtures to check init refusal steps, validity,
raw identity, the step words and elapsed waits. Compare the fake's
read counts against the same fixture with the baseline implementation.
Run the Windows and WSL host suites and repository checks.
Record 0111 defines the separate raw port capability words and outcomes
that accompany the port-map step words in a host record.

See [the host test record](../testing/xhci-init-evidence.md).
