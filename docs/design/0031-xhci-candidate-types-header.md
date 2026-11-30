# 0031: the xHCI candidate's types without the kit: `xhci_compat.h` on `rdcutypes.h`

Agreed under the maintainers' decision on proposed records relied on by shipped code (roadmap, "Decided"). Its question (59) decided under the maintainers' standing instruction, by its recommended option with [an independent review] agreeing, not by the maintainers' own choice ("Decided" below). Written before its code.

## Decided

Under the maintainers' standing instruction (maintainers: "If agent raises a question or you need to make a decision, you may take the recommended option and consult [an independent review] with it."): for question 59 the recommended option was taken, and [an independent review] agreed. The words in brackets stand in for a name in the instruction as given.

- Question 59, what replaces `xhci_compat.h`: (a) `xhci_compat.h` kept as the candidate's thin header over `src/include/rdcutypes.h`, with no operating-system header, holding the kit-named words until their uses go (section 4). The review's correction, made: `KIRQL` and `PKIRQL` are guarded by `_NTDEF_`, since both kits define them in `ntdef.h`; `KSPIN_LOCK` and its pointer stay guarded by `_NTDDK_` and `_WDMDDK_`. Roadmap task 4.3, its first half; record 0030 did the second (the direct calls).

## 1. Why

Record 0002, section 2.3: every file of xHCI98's core reaches `<ntddk.h>` through `xhci_compat.h`, which includes it in a driver build and gives its own types only under `XHCI_HOST_TEST`. Task 4.3 asks for that header to be replaced by a types header of this repository's own, with no `ntddk.h`. Record 0026 made that header, `src/include/rdcutypes.h`: the NT-named scalar and pointer types, `TRUE`, `FALSE`, `NULL` and `VOID`, which keep the kit's when a host file has included `ntdef.h` first. With record 0030 the candidate makes no direct call of the operating system, so what the driver build still takes from the kit is names only.

## 2. What the candidate takes from the kit today

Read by compiling every `xhci_*.c` of `candidate/xhci98` as a host unit, with `xhci_compat.h`'s own types and no kit header (`XHCI_HOST_TEST`, MSVC 6.0, `/W3`): every file compiles; the one name missing is `UNREFERENCED_PARAMETER` (three uses). The code a host unit does not compile, read by hand: `XHCI_HOST_TEST` guards a test hook in `xhci_topo.c` and the suites' sink in `xhci_dbg.c` (neither reaches the kit), the list operations of `xhci_list.h` (in a driver build the kit's), and in `xhci_usbport.h` the declarations of usbport's two exports and one function-pointer type (`NTSTATUS`, `PDRIVER_OBJECT`, `PUNICODE_STRING`), which nothing in either repository calls: the bus driver does not register with usbport. `xhci_hlpr.h` includes `<ntddk.h>` for the helper's own build; it is one of the Windows-meaning files (roadmap question 6) and is left as it is.

What `xhci_compat.h` gives beyond `rdcutypes.h`: `ULONG_PTR`, `PCHAR`, `PUSHORT`, `WCHAR`, `PWSTR`, `PCWSTR`, `KSPIN_LOCK`, `PKSPIN_LOCK`, `KIRQL`, `PKIRQL`, `NTAPI`, `IN`, `OUT`, and its own `XHCI_C_ASSERT` and `XHCI_FIELD_OFFSET`.

## 3. What changes

1. **`xhci_compat.h`**, in both builds the same, with no operating-system header: it includes `rdcutypes.h` for the base types and gives the names of section 2 that `rdcutypes.h` does not, each only where no kit header has given it (the kit's `ntdef.h` defines `_NTDEF_`, its `ntddk.h` `_NTDDK_`, its `wdm.h` `_WDMDDK_`; `KIRQL` and `PKIRQL` are `ntdef.h`'s in both kits, `KSPIN_LOCK` `ntddk.h`'s and `wdm.h`'s), with `UNREFERENCED_PARAMETER`; `XHCI_C_ASSERT` and `XHCI_FIELD_OFFSET` as they are. The kit-named words (`KIRQL`, `KSPIN_LOCK`, `NTAPI`) stay names of the candidate until their uses are retired one by one (the controller lock's `KIRQL` placeholder among them, record 0030); they are not put in `src/include`.
2. **`xhci_list.h`**: the list link and its operations given wherever no kit header has given them (the struct where `_NTDEF_` is not defined, the operations where neither `_NTDDK_` nor `_WDMDDK_` is), in place of `XHCI_HOST_TEST`; the operations are `static`, so a file of the candidate built without the kit and a host file built with it each use their own.
3. **`xhci_usbport.h`**: the usbport exports' block, which no code uses and which names kit types, removed.
4. **The Windows host** (rdc-usb-windows `src/wdm`): `rdcu_hcd.h`, which reached the kit through `xhci_compat.h`, includes `<ntddk.h>` itself first, with the two lines that undo the kit's `ExAllocatePool` and `ExFreePool` macros that `xhci_compat.h` carried; its build stages `src/include/rdcutypes.h` from the core checkout beside `rdcuhost.h` and holds it to the pin. Any other host file that fails to compile once the kit no longer arrives through the core's header is given the kit's include the same way, each a region of its arrival check.

5. **RDCUQUAL** (record 0028), which builds the routing quirk's `xhci_pirq.c` from `candidate/xhci98` with Open Watcom (its question 53 (a): a later change of those files made to keep it building): its build's and its suites' include paths gain `src/include`, as two entries of a list of adaptations of its own, `scripts/arrival/permitted-adapt-rdcuqual.json` (the form of section 2 of record 0030, named by its plan), and `scripts/build-rdcuqual.ps1` copies `rdcutypes.h` beside the files it copies. Found by the core's build after the change, not foreseen when this record was first written.

So in the Windows build the candidate's files compile with no kit header, and the host's with the kit first and the candidate's names giving way to it.

## 4. The options (question 59)

- (a) `xhci_compat.h` kept as the candidate's thin header over `rdcutypes.h`, holding the kit-named words until their uses go (recommended; decided): no kit name enters `src/include`, and the 46 files keep their include.
- (b) `xhci_compat.h` removed, `xhci.h` including `rdcutypes.h`, and the extra names added to `rdcutypes.h`: one header, but `KIRQL`, `KSPIN_LOCK` and `NTAPI` would become names of the contract's folder.
- (c) `xhci_compat.h` removed and the extra names in a new candidate header: the same as (a) under another name, with 46 includes edited.

## 5. What stays

Every type's width (`rdcutypes.h` asserts them), every value, every line of code but the include, the guards and the removed block; the suites' build (they already used `xhci_compat.h`'s own types). No behaviour changes.

## 6. How it is tested

- `strip_compare.py`, `ranges.py check`, `find_citations.py`: 0; every `xhci_*.c` compiled alone as a host unit, now with `/WX`; the candidate's host suites; `scripts/build.ps1`.
- rdc-usb-windows: the four images built, their sizes and imports as before; the arrival check; its host suites. The Windows 98 SE reading of record 0030's step covers the behaviour, which this step does not change (no guest reading of its own, single build output compared).
