# 0017 - The EHCI core keeps the BIOS's SMI on OS ownership change

**Status: Agreed under the maintainers' decision on proposed records relied on by shipped code (roadmap, "Decided"). The maintainers agreed to keep the ownership SMI ("Decided"). The blanket agreement for existing records applies (roadmap, "Decided").** It changes the behaviour of `src/ehci/hcehci.c` by a region of `scripts/arrival-usbnt/permitted-src.json` with its reason, as records 0010, 0012 and 0016 do; `candidate/usbnt` keeps WINUSB 1.4's text unchanged. No change to `src/include`.

## Decided

- **EHCI USBLEGCTLSTS** (`docs/roadmap.md`, question 10; record 0003, EHCI question 1): first "Clear every enable (Recommended)" (maintainers); then, standing in its place, "Keep ownership SMI (Recommended)" (maintainers): the SMI on OS ownership change stays enabled and the others are cleared, so that WINUSB's hand-back (task 3.5) lets the BIOS take the controller back for the keyboard and boot; the core's code changes from today's clear-all (task 3.14).

## What was read

- rdc-usb-core at `d50c455`: `src/ehci/hcehci.c`, `EhciHandoff` (the walk of the extended capabilities from `HCCPARAMS` EECP, the semaphore exchange, then `OsPciWrite(..., off + 4, 0, 4)`).
- EHCI 1.0 (`ehci-r10.pdf`, Revision 1.0, SHA-256 `c58e21fc633794eaef2832e440ade26fbeaa79b33ca6d081ad28a54b53057f11`, the copy records 0012 and 0016 name): section 2.1.8, USBLEGCTLSTS, Table 2-4 (pages 12-13); section 5.1, the ownership state machine (pages 121-123; Figure 5-2, its note 1: "Modifications to the OS Owned semaphore results in an SMI when the SMI on OS Ownership Enable bit in the USBLEGCTLSTS is set to a one"), and its text: "if BIOS has set SMI on OS Ownership Enable in the USBLEGCTLSTS register to a one, it receives an SMI when the OS Driver sets the OS Owned semaphore to a zero. The BIOS observes that the OS has relinquished control and can then take over control of the EHCI controller as appropriate."
- WINUSB at `931b07fed072d1234be0c9c70c0760d43a746722` (WINUSB 1.2, `external/WINUSB`): `src/core/ehci.c`, `legacy_handoff` (481-509) and `legacy_release` (511-527), as interface documentation: it keeps bit 13 as the BIOS set it, writes ones to bits 31:29 and zeros to the rest, and at its release clears OS Owned only when bit 13 is set. No code of WINUSB's is taken.

**Where the bit positions come from.** The [WINUSB and WINUSB 1.4 source snapshots](../legal-provenance.md#the-sources) were used for comparison; the positions are not verified from them, only seen to agree with them (WINUSB's mask `0x2000`). They are verified from the EHCI 1.0 copy named above, which is not one of the mirrors and is not tracked (`docs/references/README.md`): Table 2-4 lists bits 31, 30, 29, 28:22, 21 to 16, 15, 14, 13, 12:6 and 5 to 0, and the section's own sentence "Bits [21:16] of this register are simply shadow bit of USBSTS register [5:0]" fixes the shadows' place, from which the rest follow in the table's order.

## The register (EHCI 1.0, section 2.1.8, Table 2-4)

USBLEGCTLSTS, at EECP + 04h, default 00000000h:

| Bits | Field | Attribute |
|---|---|---|
| 31 | SMI on BAR | R/WC |
| 30 | SMI on PCI Command | R/WC |
| 29 | SMI on OS Ownership Change | R/WC |
| 28:22 | Reserved | |
| 21:16 | SMI on Async Advance, Host System Error, Frame List Rollover, Port Change Detect, USB Error, USB Complete: shadows of `USBSTS` 5:0 | RO |
| 15 | SMI on BAR Enable | R/W |
| 14 | SMI on PCI Command Enable | R/W |
| 13 | SMI on OS Ownership Enable | R/W |
| 12:6 | Reserved | |
| 5:0 | SMI on Async Advance, Host System Error, Frame List Rollover, Port Change, USB Error Enable, and USB SMI Enable | R/W |

## 1. The finding

`EhciHandoff` writes USBLEGCTLSTS 0 after the semaphore exchange (WINUSB 1.4's code), clearing every SMI enable, the SMI on OS Ownership Enable among them. A later hand-back of the controller (WINUSB's `legacy_release`, task 3.5) clears OS Owned so that the BIOS takes the controller back on the SMI that change raises; with bit 13 cleared the BIOS gets no SMI and the keyboard and boot devices it serves stay dead.

## 2. The change

One region of `src/ehci/hcehci.c`, `EhciHandoff`'s write of USBLEGCTLSTS, with this record and its reason:

- USBLEGCTLSTS read; written back with bit 13 as read and every other enable 0, and ones written to bits 31:29: `(v & 0x00002000) | 0xE0000000`. Named constants in the file: `LEGCTL_SMI_OS_OWN_EN` (bit 13) and `LEGCTL_SMI_STATUS` (bits 31:29).
- **Adopted for the work, open to the maintainers:** bit 13 is kept as the BIOS set it, not set by the core: a BIOS that did not ask for the SMI does not get one. The three R/WC status bits are written one, which clears them (Table 2-4), so that a status left set from the exchange just made (bit 29 set by the core's own write of OS Owned) does not raise an SMI again with bit 13 still enabled; writing zero to them, as WINUSB 1.4 does, leaves them as they are. The reserved bits and the read-only shadows are written 0.

Context: work, no lock held, as the start already is.

**What stays.** The walk of the capabilities, the semaphore exchange and its 1 s bound, the forced release (`off + 2` written 0); the hand-back itself, which is task 3.5's; the other cores. The forced path keeps bit 13 by the same rule: the BIOS that did not release may still want the SMI when the controller is handed back.

## 3. How it is tested

A register-model host test, `tests/host/test_ehci_handoff.c`, in the pattern of `test_disc.c` and `test_ehci_stop.c`: the core's source included with `OsPciRead` and `OsPciWrite` redirected to a model of the EHCI function's configuration space (an extended capability at EECP 68h, USBLEGSUP with its two semaphores, and USBLEGCTLSTS with its R/W enables, its R/WC status bits and its RO shadows), a BIOS that releases when OS Owned is set (or never), and `EhciHandoff` called directly. Cases: the BIOS's enables with bit 13 set (bit 13 kept, every other enable cleared, the status bits cleared, one 4-byte write at EECP + 4 after the exchange); bit 13 clear (left clear); a BIOS that never releases (forced; the same rule); a second capability before the legacy one (walked past, not written); no extended capability (nothing read or written in configuration space). Built against the code before this change (the write of 0), it must fail the case with bit 13 set. The other host tests, the arrival checks and the compiles as record 0016.

## 4. What a host must do

Nothing. The change is inside the core's start; the interim seam is unchanged.

## Questions for the maintainers

1. **The status bits:** (a) written one, clearing an SMI status left set, as adopted; (b) written zero, left as found, as WINUSB 1.4 does.
   Answered: (a) (maintainers: "Accept all (Recommended)"; `roadmap.md`, question 38), put to them as: "Fence and failure details (records 0017-0018), adopted for the work: EHCI hand-off writes the BIOS's SMI status bits as one, which clears them; the OS-ownership SMI is left clear if the BIOS didn't set it; the core asks the driver to turn off bus mastering through a new service; a driver that can't do so leaves the transfers held; UHCI and OHCI removals aren't fenced (they take no caller memory); a fatal error's halt waits at most 2 ms under the lock; the new halt-one-controller call doesn't end the stuck worker's transfers (that needs the lock the worker may hold)."
2. **A BIOS that did not enable the SMI on OS ownership change:** (a) left clear, as adopted; (b) set by the core, so that a later hand-back always raises the SMI.
   Answered: (a) (maintainers: "Accept all (Recommended)"; `roadmap.md`, question 38), put to them as: "Fence and failure details (records 0017-0018), adopted for the work: EHCI hand-off writes the BIOS's SMI status bits as one, which clears them; the OS-ownership SMI is left clear if the BIOS didn't set it; the core asks the driver to turn off bus mastering through a new service; a driver that can't do so leaves the transfers held; UHCI and OHCI removals aren't fenced (they take no caller memory); a fatal error's halt waits at most 2 ms under the lock; the new halt-one-controller call doesn't end the stuck worker's transfers (that needs the lock the worker may hold)."

### Answers adopted for the work

1. **(a).** Bit 13 kept enabled with bit 29 still set would raise the SMI again; clearing it leaves the BIOS nothing stale. WINUSB does the same.
2. **(a).** A BIOS that did not ask for the SMI has no handler waiting for it.
