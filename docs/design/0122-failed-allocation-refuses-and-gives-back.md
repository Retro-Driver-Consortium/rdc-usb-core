# 0122 - A failed allocation refuses one thing and leaves the rest working

Proposed. Asked for by rdc-usb-dos, whose memory pool is to be smaller (its issue 0007).

## 1. What was wrong

Read by their failure paths; none reached a null pointer.

- The xHCI adapter allocated a node for every transfer, so that a device already working failed a transfer while the host's memory was spent.
- An xHCI start whose scratch page was refused answered success, and no port of it was ever enumerated.
- On UHCI, OHCI and EHCI a pipe's open that ran out part way left the pages it took with that controller until its release, so that a refused device kept memory the other controllers needed.
- A port reset whose configuration or Restore had no memory left the device presented with no pipe open.

## 2. What changes

No member or service of the contract changes.

- **The pipe's own node** (`xhci_adapt.c`). Each pipe's host part holds one transfer node, claimed by an exchange; a pipe with one transfer out takes no memory to submit. Further transfers out at once take nodes of the heap, as before. The host part grows by the node.
- **The scratch page** (`xhci_adapt.c`). A start that cannot have it gives back the common block and answers `RDCU_E_NOMEM`.
- **Pages of a failed open** (`dmapool.c`, `UsbDmaMark` and `UsbDmaTrim`). After a `PipeOpen` that failed, the pages added since the mark that hold no block in use are given back to the host.
- **After a reset** (`rdcudev.c`). `RDCU_E_NOMEM` from the configuration or Restore drops the device after End, to be enumerated again, and says so in the log. Any other answer is handled as before.

Where memory is there, the one difference is that an idle pipe's submit allocates nothing.

## 3. Why the pages may be given back

A page goes back only where all of these hold: it was added during a pipe's open that failed; every block of it is on the pool's free list; and the controller's memory is not kept. Each core's open takes all of a pipe's descriptors before it links the queue head or endpoint descriptor into a schedule, so the controller was never told of a block that open took. Pages of pipes that opened stay with the controller until its release, as before. A trimmed place in the pool's page table is filled again by a later page; the table is not compacted, since the address lookup reads it without the lock.

## 4. Not changed

The scratch page of each device slot, the run for a long configuration and the pages of working pipes stay until the controller's release. The retire record of an isochronous page (`hcdCfgIsoPageRelease`) is still allocated when the pipe closes. Refusals are logged as before.

## 5. Tests

`test_uhci_ct`, `test_ohci_ct` and `test_ehci_ct` fail each allocation of the start and of a bulk, interrupt and isochronous open in turn: refused, nothing kept, the pages back, and the open then succeeds. `test_xhci_adapt` fails each allocation of the start in turn, and submits on an idle pipe with no memory. `test_ctdev` fails a Restore for want of memory. Host tests only.
