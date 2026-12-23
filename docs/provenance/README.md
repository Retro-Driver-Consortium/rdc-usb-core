# Arrival evidence

No public upstream commit is pinned for own-lineage arrivals (maintainers: "Snapshot + hashes everywhere").

The ARRIVAL manifests record the current working files. Whole-file rows
include the source snapshot name, source path, SHA-256 and Git blob ID.
Range destinations and their source maps are listed in ARRIVAL-ranges.tsv.
The source rows are in `range-sources.tsv`. Its `map` column can name a
map file or cite a design record, as in "design records 0020 and 0043" or
"design record 0058, step 1". For files taken from RDC repositories,
the snapshot name includes the source repository and identifies the file
version by context. The source path, SHA-256 and Git blob ID identify the
file as taken. Each source SHA-256 hashes the raw Git blob contents, with
their stored line endings. The Git blob ID also includes the Git blob header.

The HCD, connection-manager, OS companion and VxD range maps
(scripts/arrival/hcd-ranges.json, cm-ranges.json, oscp-ranges.json,
vxdhost-ranges.json and docs/provenance/vxd-ranges.json) preserve historical
range coordinates, adaptations and range-text hashes. The source comparison
that consumed these maps is retired. The build verifies current destination
files through the ARRIVAL manifests. ARRIVAL-build.tsv covers the VxD wait
image layout script.

The local check, `scripts/refresh-arrival-sha.ps1 -Check`, verifies
`sha256_here` and `blob_id_here` in all ARRIVAL manifests. Both hashes use
the exact working-file bytes. A Git blob ID includes the blob header, as
with `git hash-object --no-filters`. Run the script without `-Check` to
refresh these columns after an intentional change.

first-arrivals.tsv gives the whole-file source fingerprints and earliest
tracked arrival fingerprints, including retired and pre-move paths.
range-destinations.tsv preserves the earliest tracked version located for
each mapped destination. The historical SHA-256 columns describe the
CRLF bytes and the historical blob IDs describe the original stored Git
objects. The historical tables require no source checkout.

Record 0063, section 16 adaptations are listed in
`scripts/arrival/ehci-iso-ranges.json`.

See [legal provenance](../legal-provenance.md) and
[record 0087](../design/0087-snapshot-arrival-provenance.md).
