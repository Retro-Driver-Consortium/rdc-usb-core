# 0087. Record arrivals by snapshot and file hashes

Agreed by the maintainers.

The maintainers' final decision (maintainers: "Snapshot + hashes everywhere")
supersedes the provenance and check policy in record 0085 for arrivals
from WINUSB 1.4 (including its NT line), WINUSB 1.2, WINusb and xHCI98.
The maintainers clarified the scope as "Only our own lineage". No public
upstream commit is pinned for these arrivals. Files taken from RDC
repositories are recorded by repository and source path with the SHA-256
and Git blob ID of the file as taken. See [legal provenance](../legal-provenance.md)
for the maintainers' decision on pre-squash commits and the published
msi4nt exception. Preserve third-party pins,
citations and checks as recorded. Earlier design and test records describe the
sources and comparison results as understood at the time.

Record the source snapshot name, SHA-256 and Git blob ID for each
arrived file. Preserve source paths, range coordinates, adaptation
reasons and notices. The live manifests also hold both hashes of the
current working files, including destinations assembled from ranges.
The blob ID in a live destination column hashes the exact bytes on disk
with Git's blob header. Keep fingerprints for retired destinations as
historical evidence.

The normal build checks the live manifests using files from this tree.
Retire comparisons that read own-lineage source checkouts. Keep shared token
comparison functions available to their callers. Use the same layout
program for the VxD wait images from a file tracked here, with its source
fingerprints recorded. The controller contract and code are unchanged.

Check that a stale SHA-256 or blob ID is refused, that refreshing updates
both values, and that the build checks the manifests and produces all
three wait images without an upstream checkout. Run the text, lists and
build self-tests and inspect the live records for obsolete pins and
checkout arguments.
