# 0092 - Host-test process manifests

The maintainers require Windows host-test executables to run with the
caller's privileges. Windows installer detection can prompt for elevation
on an unmanifested test based on its filename.

Link RT_MANIFEST resource ID 1 with requestedExecutionLevel asInvoker
and uiAccess false. The test launcher reads that resource as PE data and
refuses to start the image if the resource is missing, unreadable, or asks
for a different level. The check applies at each launch, including cached
and mutation-test images. The resource inputs participate in cache stamps.

MSVC runners convert each .res with the CVTRES beside the selected cl.exe,
using that compiler's target machine and an object path unique to the image.
This avoids the shared temporary filenames used by the VC6 linker when
converting a .res. The WDK linker uses the supplied manifest with
/MANIFEST:NO. Open Watcom links the .res directly. The runners fail the
build if rc, wrc or CVTRES reports a warning, even when the tool exits
successfully. Both runner types scan standard output and standard error
from CVTRES using the resource compiler warning patterns and the CVT
diagnostic code used by CVTRES.

Verify the host suites through their normal runners and inspect rejected
examples without launching them. Use warning fixtures for rc, wrc and
CVTRES to verify the warning gate. Run the text and lists checks.
