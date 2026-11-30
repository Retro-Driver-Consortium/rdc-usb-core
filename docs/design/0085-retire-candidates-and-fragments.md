# 0085 - Retire the candidate tree and shared-list fragments

Status: agreed by the maintainers' decision for this cleanup.

Gather every pending fragment into its shared file and compare the results
with the dry run before retiring the gatherer. Branches edit the shared files
directly. Record 0062 describes the former process.

Preserve the WINUSB 1.4 candidate and adaptation evidence in the provenance
record before removing the candidate tree. Record the original paths, commit,
blob IDs and first-arrival hashes. Keep the source coordinates and policy
records for WINUSB and WINUSB 1.4. Retire the comparisons that used the
candidate tree or the local WINUSB and WINUSB 1.4 mirrors. Keep the local
checksum checks for the surviving manifests, and keep the xHCI98 and Windows
comparisons on their explicit source checkouts. The core and host contract
behave as before.

Run the list check, checksum check, check-script tests and the build with the
local kits and named source checkouts. Check the changed text and reconcile
remaining references to the retired paths with the historical records.

Record 0087 supersedes this record's source identification and comparison
policy. The retirement of the candidate tree and fragment process stands.
