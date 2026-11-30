# tests

Tests that run on the build host.

- `host/`: host tests of WINUSB 1.4's code under `src/` (`host/README.md`).
- `compile/`: compile-only checks of the interim seam and of both forms of `src/include/usbhsvc.h` (`hsvc_seam.c`, `hsvc_contract.c`, the same text of `hsvc_use.h`; design record 0056) and the image's list of the xHCI core's link on the contract (`xhci_image.c`, `RdcuCoreList` with `RdcuCoreXhci`; design record 0061, step 5) (`scripts/build-usb.ps1`), and of the host contract's first form, `src/include/rdcuhost.h` (`contract_host.c`, a dummy host defining every service and calling every entry, with the layout of each structure that crosses the boundary asserted; `contract_ntkit.c`, the header beside a kit's `ntddk.h` and the interim seam) and of its fake host (`host/fakehost.c` alone, and `fakehost_ntkit.c`, the fake after a kit's `ntddk.h`), and of the cores' side of the front of several cores (`core_table.c`, a core's table of `src/include/rdcucore.h` filled with the entries as `rdcuhost.h` declares them, and one with the members a core may leave `RDCU_NULL`; design record 0057, steps 4c and 4d), built with MSVC 6.0, WDK 7.1 for amd64, Open Watcom 2 and the NT 4.0 and Windows 2000 DDKs by `compile/build-contract.ps1`:

  ```
  powershell -NoProfile -ExecutionPolicy Bypass -File tests\compile\build-contract.ps1
  ```

  The kits are found by the environment variables `scripts/build-usb.ps1` reads (`RDCU_MSVC6`, `RDCU_WDK71`, `WATCOM`, `RDCU_NT4DDK`, `RDCU_W2KDDK`).
- `harness/`: WINUSB 1.4's bare-metal test kernel reduced to the USB controllers, built against `src/` and run in QEMU, not on the build host itself (`harness/README.md`; design record 0008, step 7).
- `vxdwait/`: the test VxD that reads the VxD helpers' waits and stalls on Windows 3.0, 3.1, 95 and 98 SE, run in QEMU guests, not on the build host, and the verdict of its readings (`vxdwait/README.md`; design record 0035, section 13; built by `scripts/build-vxdwait.ps1`).
- `xhci98/`: xHCI98's host suites of the xHCI core and of the connection manager's tiers A and P, with their runner (`xhci98/README.md`; design record 0048, step 6; record 0051, step 3).
- `test-checks.ps1`: the build's own self-test (roadmap tasks 0.2 and 0.5), run by `scripts/build.ps1`: in scratch copies of the tree, a byte of 0x80, an operating-system header, an operating-system call, a controller including another's file, a file in a folder with no build step and a host test that fails on purpose are each planted, and the build is seen to stop at its own step (`docs/build-and-test.md`, "The host tests").


tests/fixtures/rdcuqual-usb3.py prepares the private qmodel-c paired-port
reading from an out/ build copy. See design record 0028 for its setup.
