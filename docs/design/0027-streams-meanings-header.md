# 0027 - The streams meanings header, `src/include/rdcustream.h`

**Status: Agreed under the maintainers' decision on proposed records relied on by shipped code (roadmap, "Decided"). The maintainers agreed to the split and answered questions 1 and 2. The blanket agreement for existing records applies (roadmap, "Decided").** Built. Its questions 1 and 2 answered by the maintainers ("Questions for the maintainers"). Its direction decided by the maintainers in rdc-usb-windows (that repository's roadmap question 123, design record 0011, question Q6: "Split as [an independent review] says (Recommended)"; the words in brackets stand in for a name, as that repository records them). It adds one header to the contract, `src/include/rdcustream.h`, and includes it in the contract's compile-only checks; `rdcuhost.h` and its version are unchanged, and no code under `src/` or `candidate/` changes.

## What was decided

rdc-usb-windows's design record 0011, section 5.6, records the maintainers' split of the streams header that arrived as `candidate/xhci98/rdcu_streams.h`:

- in rdc-usb-core, a new header independent of any operating system, `rdcustream.h`, with the stream meanings in the core's types and names: the counts and limits (31 streams marked as the current implementation limit, not as a contract), the client's recovery declaration, the controller restriction flag, the per-endpoint acknowledgment, and the cancel, reset and handle-lifetime guarantees; no IOCTL number, no signature, no Windows version, no URB, no IRP and no pipe handle;
- in rdc-usb-windows, `src/include/rdcu_streams.h`, beside `rdcu_xfer.h`, with the Windows request codes and structures, the extension of that record and xHCI98's arrived private open and close;
- the UAS class core uses neither; it has neutral lower-edge operations of its own, translated by adapters (rdc-usb-class-drivers).

This record carries out the first item.

## What changes

1. **`src/include/rdcustream.h`, new.** It includes `rdcuhost.h` for the types and nothing else. It holds:
   Answered: (a) (maintainers: "Keep status reasons (Recommended)"), put to them as: "Core record 0027 Q1 (streams meanings header rdcustream.h): the header also defines RDCU_STREAM_R_* status reasons, one per Windows stream status, so every Windows status has a core meaning to map to (record 0011 risk 1 asks for a mapping row per status). Keep them?" The option chosen reads: one core reason per Windows status, the mapping test covering each row; the other option was dropping them, the core header carrying no status reasons and the Windows statuses staying Windows-only.
   - **The counts.** `RDCU_STREAM_ID_FIRST` (1; Stream ID 0 reserved, xHCI 1.2c sections 4.12 and 6.2.4) and `RDCU_STREAM_LIMIT` (31), stated in the header as the cores' implementation limit (it bounds the memory a stream endpoint costs, as `XHCI_STREAM_MAX_ENTRIES` in `candidate/xhci98/xhci_stream.h` says: "a policy, not a limit of either side"), not as a contract; and, as a comment, the rule of the count an endpoint is allowed: the smallest of the controller's (2^(MaxPSASize+1) entries less entry 0, xHCI 1.2c 5.3.6), the endpoint's (2^MaxStreams, USB 3.2 9.6.7) and the limit. Whether an ask beyond that count is refused or granted less is the host request's rule (rdc-usb-windows's record 0011, question Q4), not a meaning of the core.
   - **The client's declaration**, its own type `RDCU_STREAM_DECL`: `RDCU_STREAM_CLIENT_RECOVERS`, with the meaning xHCI98's `CLIENT_RECOVERS` has, and the mask `RDCU_STREAM_DECL_KNOWN`.
   - **The core's answer**, its own type `RDCU_STREAM_ANSWER`: `RDCU_STREAM_HC_RESTRICTED` (the controller restriction flag: this controller would acknowledge a declaring client) and `RDCU_STREAM_EP_ACKNOWLEDGED` (this endpoint is held to the contract, as its open decided), with the mask `RDCU_STREAM_ANSWER_KNOWN`. The two are distinct bits with distinct names, and the header says that the second is never derived from the first (record 0011, section 5.6, risk 3).
   - **The reasons** a stream operation is refused, `RDCU_STREAM_REASON`, `RDCU_STREAM_R_NONE` to `RDCU_STREAM_R_FAILED` and `RDCU_STREAM_R_COUNT`: the meanings of the arrived header's nine status values, in the core's words (no "pipe handle"; "not an open endpoint of this device, or a stream where the endpoint itself is needed"). Not in the list record 0011 gives; added because its risk 1 asks for one mapping row for each flag and each status, and a status row needs a core meaning to map to. Open to the maintainers (question 1).
   - **The guarantees G1 to G10**, as the header's opening comment: what a transfer, a cancel of one stream or of the endpoint, a reset of the endpoint or of the device, a close, a configuration or interface change, removal and an open do to an endpoint with streams open, and the hold of an acknowledged endpoint (no doorbell after a cancel that takes a transfer off a stream until the client's reset; no Set TR Dequeue Pointer naming a stream, xHCI 1.2c 4.6.10). They are the rules of the arrived header's opening comment and of record 0011, section 4, said of an endpoint and its streams in place of pipe handles.
2. **The values are the core's own.** The answer bits are not those of the Windows flags (`RDCU_STREAMS_F_ACK_CONTRACT` is `0x00010000` there; `RDCU_STREAM_EP_ACKNOWLEDGED` is `0x00000002` here), so that a host that passes a core word to its client unmapped is caught by its test, not by a client. The declaration bit and the reasons happen to equal the Windows values; nothing may rely on that.
   Answered: (a) (maintainers: "Separate values (Recommended)"), put to them as: "Core record 0027 Q2: the core's answer bits have values of their own (RDCU_STREAM_EP_ACKNOWLEDGED = 0x2, where Windows' RDCU_STREAMS_F_ACK_CONTRACT = 0x00010000), so any word passed through without mapping is caught by the test. Keep separate values?" The option chosen reads: forces explicit mapping, the test catching a pass-through; the other option was the same values as the Windows bits.
3. **`tests/compile`.** `contract_host.c` includes the header and asserts its types are 32 bits, the limit and the first Stream ID fill a 32-entry array, the masks cover exactly the bits, the two answer bits are apart, and the reasons are counted; `contract_ntkit.c` includes it after `ntddk.h`, the interim seam and `rdcuhost.h`, so a clash of names with a kit or the seam stops the compile.
4. **`src/include/README.md`** lists the header.

## What stays

- `rdcuhost.h`, its contents and its version (0.3): the new header is an addition beside it.
- `candidate/xhci98`, `rdcu_streams.h` and `xhci_stream.c` among them. `xhci_stream.c` includes `rdcu_streams.h` for three flag constants today; it changes to `rdcustream.h` with the executor's move, which adapts that file (rdc-usb-windows's record 0011, section 8), not here. Until then the candidate's `rdcu_streams.h` stays as it arrived and is checked against xHCI98 as before.
- Every core under `src/`: none has streams yet; the interim seam's `USB_PIPE.Stream`, `NumStreams` and `UsbOpenStreams` are not changed.

## For the hosts

- **rdc-usb-windows** takes the Windows side into `src/include/rdcu_streams.h` with a written table between the Windows flags and statuses and the names here, and a host test that checks every row in both directions and the frozen Windows values (its record 0011, section 5.6, risks 1 and 2). Its bus driver maps between the two when the executor's move switches `xhci_stream.c` to this header.
- **rdc-usb-dos** has no streams request; nothing to do.
- A host that includes the header recompiles nothing else; no structure of the contract changes.

## How it is tested

- The rule check (`scripts/check-rules.py`): the header includes only `rdcuhost.h`, a file of `src/include`, and names nothing of an operating system.
- The contract's compile-only checks (`tests/compile/build-contract.ps1`) on the five legs (MSVC 6.0, WDK 7.1 amd64, Open Watcom 2 at both packings, the NT 4.0 and Windows 2000 DDKs), as above.
- The whole build (`scripts/build.ps1`), which also holds the header to the text check and the identifier lengths.
- The mapping and the round trips are tested on the Windows side (rdc-usb-windows, `tests/host/test_streams_map.c`), where both headers are seen together.

## Questions for the maintainers

1. **The reasons.** (a) Keep `RDCU_STREAM_R_*` in the header, one for each status of the arrived Windows header, so that each status has a mapping row. (b) Leave them out; the Windows statuses map to the contract's `RDCU_E_*`, several to one, and only the flags are mapped both ways. Recommended: (a); adopted for the work, open to the maintainers.
2. **The answer bits' values.** (a) The core's own, apart from the Windows flags' (as built). (b) The Windows flags' values, so the bus passes the word through. Recommended: (a), so that a missed mapping is caught by the test; adopted for the work, open to the maintainers.
3. **The header's types.** It includes `rdcuhost.h` for `RDCU_U32`. Once a header of the base types alone exists (proposed separately), it may include that instead. Recommended: change it then, with that record; nothing now.
