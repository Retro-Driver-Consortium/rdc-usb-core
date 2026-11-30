# Release 1 version checks

Design record [0084](../design/0084-release-version.md) covers the core
package version and the build check.

- `python -B scripts/check-version.py` passed on the core worktree.
- `python -B scripts/check-version.py --self-test` accepted matching
  source, resource and INF stamps and refused altered stamps, a missing
  include and an invalid version header.
- The full `scripts/build.ps1` run after merging `dev` at `b81ea587`
  passed. Its 30 build self-test cases included a planted RDCUQUAL
  version override that stopped the build at the version check. The
  text, lists, fragments and provenance checks passed, as did 159
  host suites on each of MSVC 6.0 and Open Watcom 2, the four-toolchain
  compile and link, and the contract compile checks.
- The full build produced `out/rdcuqual-build/rdcuqual/rdcuqual.exe`
  with Open Watcom 2 after nine tool host suites passed (3,178 checks).
  The executable contained one NUL-terminated `0.1.0.0` string.

## Banner regression checks

The version check and its five self-tests passed on the worktree after
merging `dev` at `33782626`. In memory, bumping the header and replacing
the real usage banner with adjacent literals or with four numeric format
arguments produced a diagnostic at the banner. Removing the usage banner
reported four sites. The text and lists checks passed.

`scripts/build-rdcuqual.ps1 -Out out/rdcuqual-ver-core2` passed with Open
Watcom 2. Its nine host suites passed 3,178 checks, and inspection of the
DOS executable found one NUL-terminated `0.1.0.0` string.

`scripts/test-usb.ps1 -Rebuild` passed all 159 core host suites on each
of MSVC 6.0 and Open Watcom 2, including the xHCI adapter, firmware halt,
isochronous publish and common-buffer suites.
