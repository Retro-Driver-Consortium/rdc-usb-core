# 0111 - xHCI split Supported Protocol ranges

## Problem

The CPU-side AMD Matisse xHCI controller (1022:149C) reported eight
ports, xHCI 1.10 and HCCPARAMS1 0278FFE5h. The start stopped at
XHCI_INIT_STEP_PORT_MAP with XHCI_CAPS_TOO_MANY_PROTOCOLS when the
parser reached a fifth group. The xHCI Supported Protocol capability
describes a range of ports (xHCI 1.2, section 7.2).

## Decision

The maintainers require the port map to be at least as tolerant as
USBWIN 1.3's XhciHandoff (snapshot USBWIN 1.3, `src/nt/src/hcxhci.c`,
lines 555 to 620, SHA-256
4f3499a577cd5f9e2ea5851a77a1d62a7f801577ac831841a9ae4804c609dd95, Git
blob a2c9f3ea9c96d11b75c1ca834ca8d2577baf8940, read only). USBWIN is what
WINUSB was renamed to at 1.3. It is not the snapshot these documents call
WINUSB 1.4. It has no protocol-count limit, clips
ranges to its port array, lets the last capability name each port's
major revision, and does no pairing. For this comparison use the
capabilities named USB with a trailing space. The reference loop
itself reads the port range without a name check. The core must
start on any layout USBWIN starts, subject to the mapping and
managed-port exceptions below. Pairing is best effort and never
refuses a start.

Intersect each USB 2 or USB 3 range with ports 1 through
HCSPARAMS1.MaxPorts. An earlier capability keeps its claim on each
port. The later group keeps the first maximal run of unclaimed
ports and records that run's offset and count. Any remaining runs
can be named by subsequent capabilities. An empty result is
skipped. Leave ports unpaired when an overlap partly trims a retained
group. Exact duplicates and wholly dropped groups leave pairing
enabled. Bound each Supported Protocol capability by the mapped BAR and
its NEXT offset when present. Read optional words only for retained
groups. All ones is unreadable because the Slot Type and PSI words
contain reserved bits. Use slot type zero if that word is out of bounds
or unreadable. Keep the contiguous PSI prefix within bounds up to the
first unreadable PSI word, even when the Slot Type word is unreadable.
Use the default speed table when the prefix is empty. TrimmedProtocolCount
counts each clamped, overlapping, empty or truncated group once, including
truncation caused by unreadable optional words. The old range and overlap
refusal values remain for historical decoding.

Bound the firmware's legacy capability the same way. The handoff reads
and writes its second word, so a legacy capability whose NEXT pointer
places another capability inside its eight bytes is out of range and
the handoff refuses it without a write.

Keep up to sixteen protocol records. Count additional groups with
usable ranges in SkippedProtocolCount and leave their ports
unmanaged. Their first claims still take precedence over later
groups. This limit does not refuse a start. Trace both counts and
log them on the authoritative pass.

Refuse an unreadable capability header or Supported Protocol name
or range DWORD with XHCI_CAPS_OUT_OF_RANGE. An all-ones read is unreadable.
These fields identify the chain and its port claims. Refuse a looping or overlong chain with XHCI_CAPS_LOOP
because the walk must terminate. The start code raises
XHCI_CAPS_NO_MANAGED_PORTS when the map has no port to serve.

For pairing only, join adjacent port ranges of the same major
revision into a span, including ranges of different minor revisions.
A gap or a different major revision ends a span. Visit spans in the
order of their first capability in the list. Pair each USB 3 span
in port order with the last equally many free ports of the smallest
USB 2 span that has enough free ports, using the current free count
to compare spans. On ties use the first span in capability order.
With USB 2 ranges 1-4 and 5-8 and USB 3 range 9-12 (case D), this
pairs 9-12 with 5-8. Before spans, the same ports paired with 1-4.

If no USB 2 span can take the whole USB 3 span, try its individual
capabilities in list order by the same rule. If a capability still
does not fit, use the first USB 2 span with the most free ports.
Pair the first ports of the capability with the tail of that free
range. Try the capability's remaining ports by the same rule until
it runs out of ports or every USB 2 span is full. In case E, USB 3
ports 3-4 pair with USB 2 ports 1-2 and USB 3 ports 5-6 pair with
USB 2 ports 7-8. With exactly one USB 2 span and one USB 3 group,
leave the entire USB 3 group orphaned if it is larger than the span.
Splitting that USB 2 span into adjacent capability records has no
effect on this decision.

Each port keeps its own capability index, revision, PSI and slot type.
Preflight and post-reset compare every map field. The parser counts
the USB-named capabilities it reads in UsbCapabilityCount, including
unknown revisions, empty ranges and any group that causes a refusal.
It saves the first sixteen entries in list order. UsbCapabilityEvidence
holds the raw revision and range. UsbCapabilityDetail holds the advertised
PSIC, the slot type (zero where the parser did not already read it), and
the outcome. A retained entry reports PSI truncation for a missing or
unreadable Slot Type or PSI word before overlap trimming, and overlap
trimming before clipping
at the port bounds. Skips distinguish an empty or unsupported protocol,
a wholly overlapped or out-of-range group, and a group past the protocol
table limit. A USB capability at the walk limit that requires a further
step is marked refused. A refusal before its name and range are read
cannot identify a USB entry. A group skipped past the protocol table
limit necessarily follows sixteen retained groups, so the skipped count
reports it even though its entry falls outside the saved prefix.
The preflight and post-reset maps each keep their own evidence, including
on refusal. The detail changes neither the reads nor the chosen ports.

At the next rdc-usb-dos core re-pin, refresh its poolsplit.py
XHCI_CORE=434920 and the pool model. The x86 host sizeof reading
against e2e4f52f increased from 1124 to 2208 bytes per map (1084
bytes) and from 117824 to 119992 bytes per extension (2168 bytes
for the two maps). With record 0112, the x86 GCC sizeof reading was
120052 bytes per extension. The two detail arrays add 64 bytes per
map and 128 bytes per extension. The measured x86 GCC sizes are
2272 bytes per map and 120180 bytes per extension. Use those sizes
when updating the pool model.

## Confirmed layouts

The three AMD Matisse 1022:149C functions on one ASRock X570M Pro4
report xHCI 1.10 and HCCPARAMS1 0x0278FFE5. The Windows driver
reported 10, 10 and 8 root ports respectively. Linux debugfs
provided the Supported Protocol register readings. Each chain has one USB 2.0 capability followed
by four USB 3.1 capabilities, one per port. Every slot type is 0 and
every name DWORD is 0x20425355.

| PCI function | USB 2.0 ports (PSIC 0) | USB 3.1 single-port ranges | PSIC and PSI for each USB 3.1 range | USB 3 to USB 2 companions in the replay |
| --- | --- | --- | --- | --- |
| 07:00.1 | 1-6 | 7, 8, 9, 10 | 2: 0x00050134, 0x000A4135 | 7 with 3, 8 with 4, 9 with 5, 10 with 6 |
| 07:00.3 | 1-6 | 7, 8, 9, 10 | 1: 0x00050134 | 7 with 3, 8 with 4, 9 with 5, 10 with 6 |
| 0f:00.3 | 1-4 | 5, 6, 7, 8 | 1: 0x00050134 | 5 with 1, 6 with 2, 7 with 3, 8 with 4 |

Ports 1 and 2 on both 07:00 functions are USB 2-only in the replay.
With PSIC 0, the USB 2 ports use default IDs. The USB 3 PSI word
0x00050134 lists PSIV 4 (5 Gb/s, SuperSpeed) on all three controllers.
The second word on 07:00.1 lists PSIV 5 (10 Gb/s, SuperSpeedPlus).
The fifth capability's NEXT is 8 DWORDs. The dump ends after the
fifth Supported Protocol capability, so the fixtures use a synthetic
capability with ID 0xFF and NEXT 0 at the next offset.

## Tests

Run the new caps cases against the saved parser before changing it,
then against this change. Check clamping at either end, wholly
out-of-range and empty ranges, duplicate and overlapping claims,
readable PSI and the missing-slot default, partial pairing across
USB 2 spans, and exact equality on replay. Check that W and W2 both
leave ports 3-8 orphaned, that P4 pairs 9-10 with 6-7 and 12-15
with 1-4, and that I and R1 pair 5-8 with 1-4. Compare each layout's
managed ports with USBWIN's tags and check the first-claim
difference on the shared port. Keep the checks for per-port PSI
and slot type, overflow, all representable detail outcomes, and the chain
refusals. Check that overflow remains visible in the skipped count and
that replay compares both evidence words. Run all
the existing host suites.

Replay the three confirmed layouts and compare both parses of each.
Check all retained range and detail words, per-port speeds, top
speed and companion ports, and confirm the old four-group limit
with e2e4f52f. Replay the eight-port chain through the modelled
controller start and check the post-reset port-map evidence.

See [the host test record](../testing/xhci-split-protocol-ranges.md).
