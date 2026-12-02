# 0091. Require warning-free Windows host-test builds
Agreed by the maintainers in the release warning cleanup request.

The Windows host-test runner treats any compiler, linker or NASM warning
as a failed build. It reports the diagnostic, skips the affected executable
and exits nonzero after continuing with the remaining suites. A build that
produces warnings does not receive a reuse stamp. A reused build's log is
also checked before its executable can run.

Keep the existing compiler warning levels. Repair the warning sources in
the tests and models, including the wrapped frame input and constant
assertions. Remove only the unused local from the xHCI hub driver. Declare
RDCUQUAL's existing bounded formatter where Watcom's strict C89 headers
omit its prototype. No host-contract or controller behavior changes.

Rebuild the host suites with both supported compilers. Compile the warning
fixture with each compiler and require a diagnostic and a failed runner
exit without executing the fixture. Build RDCUQUAL and run its host suites
with Open Watcom.
