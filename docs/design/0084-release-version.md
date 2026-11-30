# 0084: Release 1 version stamping

Agreed by the maintainers' Release 1 version decision in the roadmap.

## Version and build date

The core package version is the four-part value in
`rdcuqual/rdcu_version.h`. RDCUQUAL prints it in its usage, help, quick
scan and reports through `TOOL_VERSION`. The version is already the agreed
value. The report's compiler timestamp continues to identify its build.

At the base commit `da43365e`, the core has no resource scripts, INF files
or installer. The release cut date applies to INF DriverVer stamps in the
repositories that build those packages. The core's build therefore needs no
INF generator or date argument. The VxD wait test has its own DDB version.
The candidate snapshot and the versions of the host contract, device
interfaces and record formats have their own meanings.

## Check

Run the version check in the normal build before compilation. Check that
the tool includes the version header and that each version banner uses its
macro. Read adjacent C string literals as one format, ignoring comments.
Require at least the five version banners in the main program and reject
literal versions and alternate version formats. Compare any checked-in
resource or INF version fields with the header. Exercise the checker on
matching input, a missing banner, and changed source, resource and INF
stamps. Build RDCUQUAL with Open Watcom and run the repository's text
and lists checks.
