# 0054: a class table registered again is not added again

Agreed under the maintainers' decision on proposed records relied on by shipped code (roadmap, "Decided"). Built on branch `wt/wu14core` with its host test; question 440 decided under the maintainers' standing instruction by its recommended option, not by the maintainers' own choice; an independent review agreeing. It covers the one small patch of record 0053 (I4); the study's other entries change no code.

## 1. The change

`UsbClassRegister` (`src/common/usbclass.c`) given a table it already holds answers `USB_OK` and adds nothing. Before, it added a second entry: the table's `Arrival`, `Detach`, `Service` and `Tick` each ran once more for each registration, and its `Attach` was offered again an interface it had refused. The test is by the table's address, made before the limit, so that a full table still answers for what it holds. A `NULL` table, and a new table past the limit, are refused with `USB_ERR_PARAM` as before. The context is unchanged: worker context, before the first controller starts, no lock.

**What stays.** The order of the entries, `UsbClassRegistered`'s count of entries, the binding, the hub's place. No prototype changes, so neither the seam's headers nor a host's code does. Each caller found by a search of the sources of rdc-usb-windows, rdc-usb-dos, rdc-usb-class-drivers and this repository names each table in one call, but for the limit's case in `tests/host/test_class.c`, which registered one table many times and now registers a table of its own for each entry.

**The source of the behaviour.** WINUSB 1.4-pre's `UsbRegisterClass` (`src/nt/src/usbcore.c`; record 0053, I4) answers a table it holds in the same way. The patch is written from that behaviour; no text of it is copied. Its version, size and `Match` checks are not taken (record 0053).

## 2. Question

Decided under the maintainers' standing instruction, as record 0053's are.

- **440. A table registered again**: (a) answered `USB_OK`, not added (recommended: the state the caller asked for holds, and a caller that treats an error as fatal is not failed for it); (b) refused with `USB_ERR_PARAM`; (c) as before. Decided as (a).

## 3. How it is tested

`tests/host/test_class.c`: the four tables registered again, the count four, and the arrival, detach, service and tick lists those of one entry each; a registered table answered at the limit, a new one refused, the full table's count. Run against the code before the change too, where those cases fail. The range check: the new code of `usbclass.c` is one entry of `scripts/arrival-usbnt/ranges.json`, changed with it. Results in `docs/testing/class-table-registered-again.md`. No harness configuration or guest is needed: nothing registers a table twice today.
