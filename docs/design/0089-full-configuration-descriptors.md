# 0089: full configuration descriptor reads

Status: Proposed. The maintainers chose the behaviour for release 1
(questions 1580-1581). Implementation details are recorded here before
the code.

The recommended option was "Full wTotalLength, like Linux".
Maintainers: "Go with recommended option but double check with linux source code".
Maintainers: "Fix before the cut (Recommended)".
For UHCI enumeration, maintainers: "Keep the batched read".

## Read and ownership

Linux's drivers/usb/core/config.c, usb_get_configuration(), at commit
acbecf60145a2d6259ff3e059fd295cf626ed574 of https://github.com/torvalds/linux
(file SHA-256 f08c050d4903ae126b6c77481280f0dd432d90b21f409e39e0897d77ba7e31ae)
probes the configuration header, allocates max(wTotalLength, 9), reuses a
complete first reply and reports the expected and actual lengths on a short
second reply. It has a 255-byte initial request for devices with
USB_QUIRK_WINDOWS_CONFIG_REQ_SIZE. RDC keeps its nine-byte request. The
Brio answered it, and there is no device evidence requiring the quirk here.
USB 2.0 sections 9.3.5, 9.4.3 and 9.6.3 define wLength, GET_DESCRIPTOR and
the configuration header. GET_DESCRIPTOR starts at offset zero each time.

On both enumeration paths, keep the actual bytes for the device's life
in ordinary resident memory from RdcuSvcMemAlloc. Require a readable
configuration header, trace a short successful full read and pass its
actual length to the existing consumers. They retain their own validation,
including the function splitter. Free a failed read's copy and release an
unpublished device on failure. If allocating the cache or bounce for an
optional vendor configuration fails, log the refusal and continue with
configuration index zero. Root and hub enumeration run on the
controller work sequence, where DMA allocations may wait. Enumeration
reports errors through the existing trace and failure path before presence
is published. There is no host upcall for a device whose enumeration failed.

Keep the original DMA page and its scratch offsets. On the shared core
path, use an on-demand below-4-GB contiguous bounce for a configuration
read above 2,048 bytes. Give it back once safe, or keep it in the device
slot if the waiter left or retirement is uncertain (including EHCI's
unanswered doorbell). Release the bounce after stop retires the transfers
if DmaKept is clear. The normal DMA keep contract
applies if the controller cannot be quiesced. The cache itself is never
passed to the controller. A read above the shared EP0 scratch area requires
a destination buffer and returns USB_ERR_PARAM if Data is NULL. Reset that reattaches a device re-enumerates it,
and the xHCI identity check rereads into DMA scratch and compares it to
the cache without replacing the cache. Select-configuration retains its
existing replacement ownership.

## Controller data stages

EHCI, OHCI and UHCI enter the shared enumerator through
`UsbDevAttach` (`src/common/usbenum.c:476`).
`Enumerate` delegates configuration index zero to `ReadConfig`
(`src/common/usbenum.c:404`). `ReadConfig` probes nine bytes and asks
for the full 16-bit length (`src/common/usbenum.c:208`). `UsbControl`
treats 2,048 bytes as the ordinary scratch size and allocates a bounce
for a larger configuration read (`src/common/usbxfer.c:881`).

The current xHCI core drives its own enumerator. The work loop runs
`XhciEnumStep` and `hcdPerform` (`src/xhci/xhci_enumctl.c:4200`,
`:4222`). The configuration states choose the request length
(`src/xhci/xhci_enum.c:404`), and the GET_CONFIG action reads and
caches it (`src/xhci/xhci_enumctl.c:3869`). The retired interim xHCI
of record 0055 used the shared enumerator. At commit
`5264fe39273a261a81dd1498e5fe7a780b07e994`, its work entry called
`UsbCtlWork` (`src/xhci-interim/hcxhci.c:3430`), which polled root
ports (`src/common/rdcuctl.c:205`) and reached `Enumerate` through
`UsbDevAttach` (`src/common/usbenum.c:635`, `:499`). Its shared
enumeration and alternate configuration reads then had a 2,048-byte
cap (`src/common/usbenum.c:389`, `:222`). The interim core was removed
by task 4.10.

- EHCI already chains up to four data qTDs plus SETUP and STATUS, and
  links short IN to STATUS. Each data qTD spans at most five 4 KiB
  pages and uses its 15-bit byte count (EHCI 1.0 sections 3.5 and 4.10.2).
- OHCI already advances a single control request through two-page TDs,
  using carry between pieces and advancing to STATUS on short IN
  (OHCI 1.0a sections 4.3.1.3 and 6.4.4.2).
- UHCI retains its existing client limits. For internal configuration
  reads, feed the existing TD array in batches of endpoint-sized packets
  within one control transfer. Only the first batch carries SETUP, and
  the status TD is available for the final batch or a short IN. Carry the
  next toggle and actual byte count across batches. Use the existing
  short packet detect handling and wait for the queue element to reach
  terminate before reusing a completed batch. UHCI 1.1, page 29,
  section 3.4.1.3, step 9 describes the controller writing the completed
  TD's link into the QH element pointer.
  The bounce is page-aligned, and the allowed EP0 packet sizes divide
  the page, so a data TD stays on one page.
- xHCI uses its existing control engine and one on-demand 64 KiB DMA
  window aligned to 64 KiB for full reads above its 4 KiB scratch limit.
  A private configuration-read flag enables it for GET_CONFIG and the
  retained-device identity reread. The exported door, soft path and
  ordinary control helpers refuse reads above HCD_SCRATCH_CONTROL_BYTES.
  Reuse the window on the work sequence subject to the scratch hold
  and recovery rules and release it with the controller's DMA. A 65,535-byte stage fits
  one 64 KiB boundary (xHCI 1.2 section 4.11.1.1).

Each current controller can read all 65,535 bytes representable by
wTotalLength in the paths above. A configuration descriptor cannot
advertise a larger stage. Allocation refusal and transport failure
return through the existing enumeration error paths. For UHCI clients,
asynchronous control submit refuses lengths over MaxControl with
RDCU_E_PARAM and logs the requested length and limit
(`src/common/rdcudev.c:1002`). MaxControl is 256 times the default pipe's
maximum packet size, capped at 4,096 bytes. Synchronous client control
has its separate scratch limit and returns RDCU_CTL_NOT_SENT. Requests
over MaxControl are also traced there (`src/common/rdcudev.c:1465`).
Neither path sends a prefix of a refused request. Release 2 task 3.35-2
covers the client packet limit.

Since design record 0055, section 11 (task 3.35-2), the UHCI control pipe
holds 514 TDs, a 4,096-byte stage at eight bytes a packet with SETUP and
STATUS, and MaxControl is UHCI's MaxTransfer, 4,096 bytes, at every packet
size. Every client transfer is then one chain, and so is a configuration
read of 512 packets or fewer; a longer one keeps the batches above, the
first of 512 data TDs after SETUP and each later one of up to 513, and the
host tests read their TD addresses and toggles at 512 and 513 packets.

As in Linux, a valid nine-byte header with zero interfaces and
wTotalLength of nine or less completes the configuration read without a
second request. The current xHCI core accepts it as the shared enumerator
already did. On xHCI, HcdHubStart fails to configure a hub with this
reply because it has no hub interface or status endpoint. The shared
core has no hub interface to bind, so it cannot enumerate children.
The splitter reports XHCI_FUNC_NO_SPLIT with zero functions for an
advertised length of nine (`src/xhci/xhci_func.c:149`). An advertised
length below nine still fails the splitter's framing check
(`src/xhci/xhci_func.c:29`).
The Windows hosts use their existing whole-device PDO path when the
splitter produces zero functions (`src/wdm/rdcu_hcd_pdo.c:2380` and
`src/wdm/ehci/usbdi.c:3539` in rdc-usb-windows).

A UHCI timeout or cancel now guards a buffer that the work sequence can
free immediately after completion. For a bounced configuration read,
mark the queue cancelling and terminate its element, then unlink the QH
from the schedule and wait the two milliseconds already used for QH
retirement (UHCI 1.1 sections 3.2.2 and 3.2.3). A controller that fetched
the QH before the unlink may write the element during the wait. Terminate
the element again after the wait, before relinking, so a stale writeback
cannot restart a batch. The poll can neither queue a new batch nor branch
to STATUS while cancellation is in progress.

## Verification

The readings are in [the testing record](../testing/full-configuration-descriptors.md).

Exercise the Brio topology, 8,192 and 65,535 bytes, successful short
reply, allocation refusal and a complete initial reply. Verify both
vendor alternate allocation failures, transport abort and removal,
short reply and replacement of the original cache.
Exercise the xHCI GET_CONFIG action and identity path across both DMA
areas, the public read limits, DMA close and pinned retention. Check
UHCI TD addresses and toggles at 256 and 257 packets and on the full
65,535-byte read. Exercise cancel and timeout between batches and
release after stop with a left waiter or an unanswered
EHCI doorbell. Drive 65,535-byte configuration reads through the
EHCI and OHCI schedules and through shared enumeration. Run the host
suites on both compilers, the build's size and import checks, and text
and list checks. The viewer lane's guest readings of batched UHCI
configuration reads, including the full-length read, are owed under
release 2 [task 3.35-2](../roadmap-release-2.md#phase-3---the-uhci-ohci-and-ehci-cores-from-winusb-14).

## Host allocators and memory

The shared core uses RdcuSvcMemAlloc through OsAlloc and both paths use
RdcuSvcDmaAlloc for DMA. The work entry serializes root and hub
enumeration without the controller lock held. The host may allocate and
free DMA there. The ordinary allocation also permits deferred context
under the existing contract. Neither allocation requires a new service.

| Host | Ordinary memory | DMA and rebuild |
|---|---|---|
| Windows 98 SE and Me WDM via NTKERN, and NT-family UHCI/OHCI/EHCI WDM | NonPagedPool in src/wdm/ehci/rdcu_ehci_os.c | MmAllocateContiguousMemory with a 32-bit upper address and explicit alignment and boundary checks. Enumeration and release run at PASSIVE_LEVEL. Repin and rebuild rdcuehci.sys, which embeds all three cores. |
| Windows xHCI WDM | HcdPoolAlloc in src/wdm/rdcu_hcd_csvc.c and rdcu_hcd_pool.c selects resident nonpaged memory, using the NX pool on systems that offer it. | RdcuSvcDmaAlloc takes a common or contiguous window with a 32-bit device-address check. The xHCI worker and DMA release run at PASSIVE_LEVEL. Repin and rebuild rdcuxhci.sys. |
| Windows VxD standalone storage | BhHeapAlloc in src/vxd/msbv/rdcumsbh.c uses the resident VMM heap. | The host uses VMM page allocation with the contiguous and fixed flags, with page count and mask from RdcuMsBqDmaPlan. Its work sequence provides the allocation context. Repin and rebuild the core-enabled RDCUMSBV.VXD. |
| DOS host and its enhanced-mode VxD | rdcu_heap_alloc for DOS and the resident VMM heap for the VxD. | src/dos/rdcusvc.c delegates to the DOS DMA pool or the VxD service in rdcutsv.c. The DOS worker and the VxD work sequence run the reads. Repin and rebuild the images embedding the changed core. |
| Function drivers | Class-side adapters consume the bus's reported length or allocate from the received header. | The separate function-driver images can use a rebuilt bus. The Windows or DOS image that embeds a class adapter together with the core needs the host rebuild. |

A shared-core device still uses the existing 4,096-byte DMA page. The
configuration cache goes from min(wTotalLength, 2,048) to the advertised
length with a nine-byte minimum. The Brio cache grows by 405 bytes. The
slot adds one pointer and a 32-bit length (700 to 708 bytes on MSVC 6
x86), and the large-read bounce
requests wTotalLength bytes, rounded or overallocated by the host when
needed. The UHCI queue uses the same number of TDs and reuses a padding
byte for cancellation state. xHCI formerly cached at most 4,096 bytes.
Its ordinary scratch remains 4,096 control bytes plus the hub status
area per controller. The first private read above 4,096 bytes allocates
the 65,536-byte DMA window with 65,536-byte alignment and boundary
(`src/xhci/xhci_enumctl.c:2060`). Both GET_CONFIG
(`src/xhci/xhci_enumctl.c:3869`) and the identity reread reuse it.
HcdDmaClose frees it (`src/xhci/xhci_adapt.c:3109`) unless
CommonBufferPinned is set, in which case the host keeps the DMA for the
run. The maximum extra DMA requested by the core is 64 KiB per controller,
plus one pointer and one device address in the controller state
(eight bytes on x86). A host allocator can have its own overhead. xHCI logs enum.config.short with
expected in the high 16 bits and actual in the low 16 bits.

## Other bounded descriptor and control paths

Searches covered the release sources in the core, rdc-usb-windows dev
d45c94562192322b54670d028c66153d1646bc77, rdc-usb-function-drivers dev
b5615b4ffe3d2871443fb4e6ef32074e744603f2 and rdc-usb-dos dev
96f7d0faf1a1298f06ad63232bc786092055d700. Terms included 2048, 0x800,
2 KiB, wTotalLength, configuration descriptor types, GET_DESCRIPTOR,
MaxControl and named descriptor buffer sizes.

| Path | Result |
|---|---|
| Core UsbDlDevControl and UsbDlDevControlData, src/common/rdcudev.c | The synchronous host scratch entry refuses requests above 2,048 bytes. Ordinary asynchronous EP0 submission uses the reported MaxControl. UHCI's asynchronous path applies the 256-packet limit and MaxTransfer. It refuses requests of 2,049 bytes or more at an 8-byte maximum packet size and 4,097 bytes or more at a maximum packet size of 16 bytes or more. |
| Core UsbControl and xHCI HcdThreadControlAny | The shared core scratch refuses unrelated control reads above 2,048 bytes. xHCI's ordinary work scratch, exported door, soft path and host DevControl entry refuse reads above 4,096. The optional BOS read also stops at that capacity and enumeration continues without BOS. The private configuration reads use the new DMA paths. |
| Core configuration consumers and XhciFuncSplit | Use the actual length. The split rejects malformed framing or an advertised length above the reply and allows the existing whole-device fallback. |
| Core ReadString, ReadStrings, UsbCheckDeviceStrings and HubAttach | 128-byte text requests and a 32-byte language probe intentionally read prefixes. The USB hub descriptor and status requests are bounded by their protocol formats. The device descriptor reads ask for its fixed-size header and body. |
| RDCUQUAL, rdcuqual/devid.c | DESC_BUF is 256. Both the EP0 helper and configuration identification walk clamp to it. Descriptors after the prefix can be missed. The diagnostic has its own DOS path. |
| Windows UHCI/OHCI/EHCI, src/wdm/ehci/rdcu_ehci_tree.c, usbdi.c and rdcu_ehci_door.c | ReadConfigIndex uses nine bytes per index to match bConfigurationValue. Cached active and per-function configuration replies use the stored lengths and the caller's requested size. DoorControlIn refuses forwarded reads above USB_DEV_DATA_MAX (2,048). |
| Windows xHCI, src/wdm/rdcu_hcd_urb.c and rdcu_hcd_door.c | Cached configuration and function replies use stored lengths and caller capacity. XhciHubDescPlan forwards other descriptors with Send clamped to the 4 KiB scratch. |
| Windows USB Tree, src/tree/rdcutree.c | usb_config and rst_scan9x decline wTotalLength above 4,096. The BOS display also declines lengths above 4,096. The descriptor walker bounds the walk by the actual bytes and wTotalLength, and reports a short reply. Its 2,048-byte text and registry work buffers serve other operations. The storage probe's 512-byte buffer is for STORAGE_DEVICE_DESCRIPTOR, outside USB EP0. |
| Function drivers, src/adapt/rdcuclaw.c and the class parsers | The WDM attach path allocates wTotalLength and refuses an incomplete reply. Audio, MIDI, video and serial use length-bounded parsing or the class adapter's configuration view. The HID report reader has a separate 4,096-byte report limit. UAS serial reads use the USB string limit of 255, and RtsxSerial0 intentionally reads four bytes for the first USB string character. |
| Function drivers, src/manufacturer/gamepad/rdcupad/rdcupdub.c | XP_CFG_MAX is 1,024. Attach refuses a larger advertised configuration with STATUS_DEVICE_CONFIGURATION_ERROR. Its separate 512-byte HID report buffer stores a descriptor generated by the driver. |
| Function drivers, src/class/midi/rdcumden.c and src/class/printer/rdcupren.c | MIDI UmpDiscover requests a 160-byte Group Terminal Block prefix without a full reread. Printer ReadId asks for up to 1,025 bytes of IEEE 1284 ID, clamps to the bus control limit and bounds the payload by actual bytes. These are class requests. |
| DOS, src/dos/rdcuapid.c, src/dos/rdcuusbc.c and src/adapt/rdcuclad.c | Walk or pass through ConfigLength. Raw class control requests exceeding the core's MaxControl are refused, including UHCI's eight-byte MPS case. |
| DOS, src/common/rdcuapi.c, src/dostools/rdcuinfo.c and src/wintools/rdcutree.c | RDCU_FN_USBDESC copies the whole cached blob or returns RDCU_E_SMALL. The supplied tools' 32 KiB and 48 KiB reply buffers can reject larger configurations, including the 24-byte reply overhead. |

## Capture provenance

The core test generates a synthetic Brio-shaped configuration by
default because the repository excludes third-party captures. Its
optional RDCU_BRIO_CONFIG_HEX input was read from scratch
using rdc-usb-function-drivers file tests/host/captured/brio100-config0.hex,
with source SHA-256 1d14105949a0d7008054f3da32f43a4166a466207222a9c0e72da6d3e7e7a81d
and Git blob ID 00b9c9df0a714f3ed2250e200e6133153c05000e.
That repository's captured-set manifest identifies the original
usb-wdm-free CONFIG.BIN and the 2,453-byte decoded SHA-256
4c6975d2262f3267ccd639c23a0843c4c101f71ea99d6c3768d6eb8d14d7eeb7.
The first IAD covers video interfaces 0-1 and the second audio 2-3.
