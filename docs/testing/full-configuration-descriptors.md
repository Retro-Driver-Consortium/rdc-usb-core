# Full configuration descriptor reads

Design record [0089](../design/0089-full-configuration-descriptors.md).
The host tests run on the Windows build host with MSVC 6.0 and Open
Watcom 2. The controller models and descriptor replay are host readings.

- test_ctdev drives the shared enumeration and synchronous EP0 path.
  The Logitech Brio 100 capture, with its SHA-256 and retrieval path in
  record 0089, produces a 9-byte probe and a 2,453-byte request. The
  cached bytes reach XhciFuncSplit and yield video interfaces 0-1 and
  audio interfaces 2-3. The suite also covers synthetic 8,192- and
  65,535-byte reads, a 2,453-byte reply to an 8,192-byte request with
  the expected and actual lengths in the log, a single complete
  nine-byte probe, and separate CPU and DMA allocation refusals. The
  refusals log -6, present no device, and leave no cache or bounce.
  An 8,192-byte vendor alternate is selected when available. Refusing
  either of its allocations logs the refusal and retains configuration
  index zero. An aborted or removed-device reply for index one
  ends enumeration before SET_CONFIGURATION with -4 or -5, respectively.
  A short vendor alternate is selected at its actual length, with the
  short-read trace and the original cache freed before SET_CONFIGURATION.
  A read above EP0 scratch with a null destination returns USB_ERR_PARAM
  before allocating DMA. The default fixture is synthetic. The real Brio capture
  is replayed from scratch.
- test_uhci_ct drives the UHCI schedule model with an eight-byte EP0.
  It reads 256 data packets in one batch, refills at 257 packets,
  transfers 65,535 bytes in successive batches and accepts a short
  2,453-byte reply. Each successful read has one SETUP and one STATUS.
  It checks the TD addresses and DATA0/DATA1 toggles, cancels and times
  out while a batch is waiting for element writeback, and injects a
  stale writeback during the unlink wait. In separate 2,453-byte reads,
  a terminal CRC/timeout and a STALL at the second packet of the second
  batch return USB_ERR_IO and USB_ERR_STALL, respectively. Each counts
  2,056 bytes at UHCI completion and returns zero bytes to the
  synchronous reader. (These figures are those of the 258-TD control pipe. Since design
  record 0055, section 11, the pipe holds 514 TDs: the suite reads 512
  data packets in one chain, refills at 513, injects the later-batch
  errors into a 4,900-byte reply and counts 4,104 bytes;
  `docs/testing/control-data-split.md`, "UHCI's control chain".) The poll terminates the QH element before the
  reader resets EP0, detaching the TD chain while leaving the idle QH
  scheduled. The DMA bounce is freed before stop. Client requests over
  MaxControl are refused and logged before a TD is queued. A bounce
  held when SyncLeft is set is freed at a proven stop.
- test_ohci_ctm and test_ehci_ct enumerate 65,535-byte configurations
  through the controller schedules, compare the complete cache, and
  count eight OHCI data TDs and four EHCI data qTDs. An EHCI timeout
  with an unanswered doorbell retains the bounce until a proven stop.
  When a halt cannot be proven, both stop and release keep the bounce.
- test_xhci_ep0ctl checks the 65,535-byte request and the separate,
  64 KiB-aligned xHCI DMA window, a short reply and DMA refusal. It
  drives GET_CONFIG through the header and full reads, checks allocation
  refusal and free-and-replace of the cache, and detects a change past
  byte 4,096 in a reread for identity. The exported door, soft path and
  ordinary control entry refuse a 4,097-byte configuration read without
  sending a transfer or allocating the window. The suite and test_ctdev pass a nine-byte
  configuration to the splitter and observe zero functions.
  test_enum checks that the state machine requests the full 16-bit
  length, skips a second request for a complete header, and advances
  on a short reply with its actual length.
- test_xhci_adapt drives HcdDmaClose with the configuration window
  allocated. The unpinned case frees it once at the original size and
  with the original host handle. The pinned case leaves it allocated.
  Both cases clear the saved window fields.
- Four altered UHCI builds with MSVC 6.0 fail the suite. The changes
  reset the initial toggle at each refill, omit the data TD offset,
  disable refill, or bypass the client's control length check.
- With either MSVC 6.0 or Open Watcom 2, ignoring TD errors after the
  first UHCI batch fails both later-batch error cases. Skipping only
  the QH element termination fails the unlink check in both cases.
- Restoring the 2,048-byte clamp in a scratch copy fails 15 checks in
  test_ctdev on each compiler. The failures include the Brio byte count
  and both IAD functions.

Standalone core compilation and import checks use the NT 4 and Windows
2000 kits, WDK 7.1, and Open Watcom.

The UHCI host model writes the QH element forward after each successful
TD and supplies LINK_T at the end of a batch. With that writeback held,
the core waits. With it supplied, the core refills the TD chain and
continues at the next byte and toggle. This establishes the core's
response to the modeled writeback. The model leaves the controller's
own element updates and their timing unverified.

Release 2 [task 3.35-2](../roadmap-release-2.md#phase-3---the-uhci-ohci-and-ehci-cores-from-winusb-14) tracks the
viewer lane's emulator reading on Windows 98 SE using QEMU
piix3-usb-uhci, with the 2,453-byte and 8 KiB simulated configurations.
The leg needs a full-speed simulator profile that advertises an
eight-byte EP0 in the device descriptor and the USB-redir endpoint
information. The staged simulator advertises a 64-byte EP0 in both
places, so both fixtures fit in one batch. The eight-byte EP0 model is
needed to force refills with these fixtures.
For each fixture, record that it returns the entire advertised
configuration; since design record 0055, section 11, the batch boundary is
512 packets, so the 8 KiB fixture crosses it and the 2,453-byte fixture is
one chain.

The harness has since read configurations of 2,600, 4,104 and 65,535 bytes
through enumeration on QEMU's piix3-usb-uhci, each with its whole length
and the expected hash of its bytes, the last two
across refills at an eight-byte EP0 ([test record](control-data-split.md#the-guest-reading)).
That guest is a bare-metal test kernel; the Windows 98 SE leg remains owed
under the same task.
