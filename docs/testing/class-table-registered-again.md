# A class table registered again (design record 0054)

What was run for design record 0054 on branch `wt/wu14core`, from `dev` at `81593b1`, on the tree of the branch's code commit. Host tests are readings on the build host with a fake host. No harness configuration or guest was run: nothing registers a class table twice today.

| What | Result |
|---|---|
| `tests/host/test_class.c`, MSVC 6.0 and Open Watcom 2 | PASS, 0 failures, 0 build warnings each |
| `test_class` with GCC under Linux, `-m32`, address and undefined-behaviour sanitizers | PASS, 0 failures |
| The same test against `usbclass.c` before the change (GCC, `-m32`) | 10 failures: the count after the second registrations, the arrival, detach, service and tick lists, the limit (three entries already taken by the repeats), and a registered table at the limit |
| `scripts/test-usb.ps1 -Rebuild`, every host test, MSVC 6.0 and Open Watcom 2 | exit 0; 156 program results, none but exit 0; build warnings only in seven Open Watcom builds of the connection manager's suites, W202 in their shared fake |
| `scripts/build-usb.ps1`, the NT 4.0 DDK, the Windows 2000 DDK, WDK 7.1 and Open Watcom 2 | exit 0; `src/common/usbclass.c` `ok` with each; the link 30 names unresolved with each, 0 outside the seam |
| The arrival and range checks of `scripts/build.ps1`, each run by itself | 0 differences and 0 failures each; the entry of `scripts/arrival-usbnt/ranges.json` for `usbclass.c`'s new code changed with the code (2 failures before that change, as it should read) |
| The text check, the rule check | text clean; 52 files under `src/`, nothing found |

Not run: `scripts/build.ps1` as one run, so not its self-tests, the contract's compile checks by that step, the identifier lengths, RDCUQUAL's build and the VxD helpers' compile check.
