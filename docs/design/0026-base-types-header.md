# 0026: the base types in a header of their own, `src/include/rdcutypes.h`

Agreed under the maintainers' decision on proposed records relied on by shipped code (roadmap, "Decided"). The maintainers agreed to the shared header (rdc-usb-class-drivers's roadmap question 37). The blanket agreement for existing records applies (roadmap, "Decided").

## Decided

- **A types-only header in rdc-usb-core** (maintainers: "New core rdcutypes.h (Recommended)"; rdc-usb-class-drivers's `docs/roadmap.md`, question 37, where the question and the answer are recorded as put): the base types split into `src/include/rdcutypes.h`, which the interim seam's `usbos.h` and the class cores include; the UAS core's own types header (rdc-usb-class-drivers's `src/uas/rdcuasty.h`) goes away once it lands. As put to them: "a small types-only header: new rdc-usb-core src/include/rdcutypes.h (UCHAR, ULONG, BOOLEAN, PVOID... and basic constants; no OS headers, no controller services), included by the core's usbos.h and directly by class cores like UAS." The other options were the core's `usbos.h` directly, and the UAS core's own header.

## 1. Why a record of its own

A change to `src/include` needs a design record (`AGENTS.md`). The types came into `usbos.h` with record 0008, the interim seam, whose scope is frozen and which record 0006's header replaces (roadmap task 2.3). `rdcutypes.h` is not part of that seam: the class cores of rdc-usb-class-drivers include it with no seam at all (the UAS core's pure part), and it is meant to outlive `usbos.h`. A section of record 0008 would tie it to the header it outlives, so it is written here.

## 2. What changes

- **`src/include/rdcutypes.h`, written new.** The NT-named types the cores and the class cores use, of the kits' widths: `UCHAR`, `USHORT`, `ULONG`, `CHAR`, `SHORT`, `LONG`, `BOOLEAN`, `PVOID`, `PUCHAR`, `PULONG`; the macros `VOID`, `TRUE`, `FALSE` and `NULL`. Nothing else: no operating system header (no `#include` of any kind), no controller object, no host service. Which names: the eight `usbos.h` defined (every NT-named type the code under `src/` uses: a count of `src/` at `18a3075` finds no other), and `PUCHAR`, `PULONG` and `VOID`, which the UAS core's pure part uses (rdc-usb-class-drivers's `src/uas/rdcuasty.h`, its definitions of them). A name is added when a core needs it.
- **The yield to a kit, as before.** All of it is defined only when `_NTDEF_` is not: a host file that includes its kit's `ntdef.h` (through `ntddk.h`) first keeps the kit's types, which are the same names of the same widths; every kit read defines `_NTDEF_` there. This is `usbos.h`'s rule unchanged. `VOID`, `TRUE` and `NULL` are each defined only where not already defined, as there. A kit header included after this one is not provided for, as before.
- **`BOOLEAN` stays one byte.** It is the kits' `BOOLEAN`, used in the seam's and the class cores' structures and calls; it is not the contract's `RDCU_BOOL` (`rdcuhost.h`, 32 bits), and neither is defined from the other.
- **Width checks.** The header asserts at compile time, whichever header defined the types: `UCHAR`, `CHAR` and `BOOLEAN` one byte, `USHORT` and `SHORT` two, `ULONG` and `LONG` four, `PUCHAR` and `PULONG` as wide as `PVOID`, and `PVOID` eight bytes where `_WIN64` is defined and four where it is not. An LP64 build (where `long` is 64 bits) stops there; the four toolchains are ILP32 or LLP64. The checks' typedef names take the prefix `rdcu_types_`, apart from `rdcuhost.h`'s `rdcu_assert_`.
- **`src/include/usbos.h` includes it** in place of its block of types (and the `#endif` that closed it). `OS_IRQL`, `USB_UPTR`, `OS_ASSERT`, `OS_OFFSET` and the rest of the seam are unchanged; so is the seam's comment that its types yield to a kit's `ntdef.h`. The range map's edit of those lines (`scripts/arrival-usbnt/ranges.json`, the replacement of WINUSB 1.4's `usbos.h` lines 15 to 35, which takes in the two deletions the lines carried before) says so with its reason.

## 3. What stays

No code under `src/` changes and no core's code differs: the same names are defined to the same types in the same order of inclusion (section 5, "What was read"). `rdcuhost.h` and its version (0.3) are unchanged. The interim seam's services are unchanged.

## 4. For the embedders

- **rdc-usb-windows and rdc-usb-dos:** nothing to do. Their files include `usbnt.h` (and so `usbos.h`) from `src/include`, which now also holds `rdcutypes.h`. Three names are new to a host file that includes the seam with no kit header first: `PUCHAR` and `PULONG` (typedefs) and `VOID` (a macro). A search of their `src/` (the VxD's and the DOS host's files) found no definition of them.
- **rdc-usb-class-drivers:** listed in section 6.

## 5. How it is tested

- Two compile-only checks in `tests/compile`, units of `scripts/build-usb.ps1` with the four kits: `types_alone.c` (the header alone and twice, then `usbnt.h` and `rdcuhost.h`, with `BOOLEAN` asserted not as wide as `RDCU_BOOL`, `ULONG` as wide as `RDCU_U32` and `PVOID` as `RDCU_UPTR`), and `types_ntkit.c` (`ntddk.h` first, then the header, `usbnt.h` and `rdcuhost.h`: the kit's types held by the width checks; NT kits only). The existing `seam_ntkit.c` and `contract_ntkit.c` keep checking `usbos.h` after a kit's `ntddk.h`.
- The range check (`scripts/arrival-usbnt/ranges.py check`): `usbos.h` built from its ranges and edits, 0 differences.
- The whole build (`scripts/build.ps1`): the rule check over the new header among the rest, and every other step.

### What was read

On the build host, single, on branch `wt/core-types` from `dev` at `18a3075`, the tree of `dfd7195`:

- `scripts/build-usb.ps1`: every unit, `types_alone.c` and `types_ntkit.c` among them, "ok" with the NT 4.0 DDK, the Windows 2000 DDK, WDK 7.1 (amd64) and Open Watcom 2 (`types_ntkit.c` not applicable to Open Watcom, which has no NT kit); the link of the objects under `src/` leaves the seam's 25 services unresolved and nothing outside it, as before.
- The objects of the twelve units under `src/` and of `seam_alone.c` and `seam_ntkit.c`, built from `dev` at `18a3075` and from the branch in two worktrees whose paths are of one length, compared: with MSVC 6.0 and both DDKs, the same but for the time stamp and the one letter of the path that differs; with WDK 7.1, the same code, data, relocations and symbols (`link /dump /disasm /rawdata /relocations /symbols`, and `/all` for `dmapool.obj`); with Open Watcom 2, the same disassembly (`wdis`) for every object but `dmapool.obj`, whose three static arrays the compiler lays out in its uninitialised data in another order (`DmaPages` before `DmaFree`; the same sizes and the same code), the objects longer by the include record of the new header.
- A width check made false on purpose (`sizeof(ULONG) == 8`) stops MSVC 6.0's compile (C2118). The header alone compiles with MSVC 6.0 and WDK 7.1's amd64 compiler at `-Za -W4 -WX`, and `types_alone.c` with GCC `-m32 -std=c89 -pedantic -Wall -Wextra` (the harness's compiler), with no message.
- `scripts/build.ps1`, every step, with the four kits and the WINUSB 1.4 and xHCI98 sources: "BUILD PASSED" (the self-tests, the text and rule checks, the folders' step, the host tests with both compilers, the per-unit compiles and the link, the contract's compiles, the identifier lengths, every arrival and range check, `ranges.json` 52 ranges and 67 edits with 0 failures and `usbos.h` 0 differences).

## 6. What rdc-usb-class-drivers changes, when its pin of rdc-usb-core moves past this record

- `src/uas/rdcuasty.h` is removed; `src/uas/rdcuasiu.h` includes `rdcutypes.h` in its place, with rdc-usb-core's `src/include` on the include path of the UAS core's builds (`scripts/test-uas.ps1` and whatever builds `rdcuasiu.c`), which it does not need today. The range map's edit that makes `rdcuasiu.h` include `rdcuasty.h` (`scripts/arrival-uas/uas-ranges.json`) is changed with it, and `src/uas/README.md`'s row for `rdcuasty.h` and its sentence that nothing of rdc-usb-core is needed to build the pure part are rewritten.
- Until then the two must not meet: `rdcuasty.h` defines `PUCHAR` and `PULONG` whenever `_NTDEF_` is not defined, and since this record `usbos.h` defines them too, so a unit that includes `usbos.h` (or `usbnt.h`) and then `rdcuasty.h` stops with a typedef defined twice. No unit of rdc-usb-class-drivers does so today (`tests/host/rdcuasti.c` includes `rdcuasiu.h` alone).
- The storage and HID cores (`src/storage/rdcumssc.h`, `src/hid/rdcuhdin.h`) get the types through `usbnt.h` and need no change; including `rdcutypes.h` first states that they use the base types, and is harmless.
- Its records that say the UAS core's header goes away when `rdcutypes.h` lands (record 0006, section 4; roadmap question 37) are brought up to date with the commit that removes it.
