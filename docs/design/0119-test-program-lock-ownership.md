# 0119 Test program lock paths and ownership
Agreed for this fix by the maintainers' lock-fix task.

At ebe727a9, scripts/testcache.ps1 passed a relative lock path to FileStream.
After Set-Location, PowerShell's location can differ from the process working
directory. The gate made the compiler folder at the PowerShell location.
FileStream looked under the process working directory, and the retry loop
reported the missing directory as contention. Starting a child PowerShell
from the checkout gave the child the checkout as its process working directory.

Resolve output paths against the PowerShell location before deriving any
compiler or assembler path. Keep the image, build log and stamp beside one
another under the compiler directory. Give each suite its own object directory
under that compiler, and put its generated inputs and assembler logs there.
Acquire the image lock before preparing those inputs, and hold it through
the reuse check, build, stamp and test execution. Different suites can build
independently. Runners sharing an image serialize all writes to its files.
Assemble the switch reproducibly so its timestamp does not invalidate an
otherwise matching stamp.

Each successful acquisition returns its own writer handle. Its caller
disposes that handle in a finally block. An acquisition from a nested scope
contends like any other acquisition, including when the same scope tries
again. A failed acquisition returns no handle to release. A caller that
already owns the handle keeps it across the operations it needs to protect.

The lock file stays beside the image. An open handle with write access and
read-only sharing is the lock. The PID in the file is advisory and may be
empty or stale during handover. All contenders wait up to the requested
timeout, regardless of what the file says. The system closes the handle on
process exit. Acquisition overwrites the PID. Other file errors are reported
immediately.

Test relative acquisition with distinct PowerShell and process directories,
nested acquisition after loading the library again, contention and release
across processes, and a contender waiting while a stale PID names itself.
Exercise the runner with a relative output path and distinct directories.
Build the SMBIOS suites with different defines and verify that their objects
are separate. Run the selected suites under both compilers and repeat the
encoded gate launch from outside the checkout.
