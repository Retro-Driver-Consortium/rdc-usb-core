# 0062 - The shared lists' fragments

Superseded by the maintainer's decision of 11-29: branches edit the shared files directly.

**Status: Agreed under the maintainers' decision on proposed records relied on by shipped code (roadmap, "Decided"). An independent review checked and agrees with the fragment layout and gathering rules used by the release checks.** It decides no roadmap question: the maintainers' instruction to split the shared lists is its whole remit, and the choices below are the form that instruction takes. It is rdc-usb-windows's design record 0059, the same layout and the same script, here.

**Roadmap:** none; a change of how work is done, for every lane. The maintainers asked for it in these words: "Split shared lists".

## 1. The problem

Nearly every branch adds to the same few files: the roadmap's questions and their notes, the README's status, the arrival manifests (`src/ARRIVAL-xhci98.tsv`, `src/ARRIVAL-usbnt.tsv`, `tests/xhci98/ARRIVAL.tsv` and the others), the permitted differences and adaptations (`scripts/arrival/permitted-*.json`, `scripts/arrival-usbnt/permitted-*.json`) and the range maps (`scripts/arrival/*-ranges.json`). Two branches that each add a line at the end of one list conflict in git, so a batch of branches is merged by hand, and no branch merges on its own.

## 2. What changes, and what stays

- **Changes.** A lane writes what it adds to a shared list in a fragment of its own: `fragments/<lane>/<the shared file's path>`, `<lane>` its branch's name without `wt/`. A lane adds to and changes only its own fragments, and the batch gathers and deletes them, so two lanes never write the same file and a merge of their branches never conflicts on a list. `scripts/gather-fragments.py` folds the fragments into their shared files in a fixed order (section 4): the batch runs it as a step, commits the result and the fragments' deletion. Every check that reads a shared list reads it with its fragments gathered (section 5), so a lane's branch passes its checks without touching the shared file.
- **Stays.** The shared files keep their form, their place and their readers; after a gather each is the file it would have been had the lanes edited it in turn. An edit of a line already in a shared list (a task line ticked, a question's text changed, a status line reworded) is still an edit of the shared file: fragments add, they do not rewrite, except a manifest's row, which a fragment may replace whole (section 3). `scripts/gather-fragments.py` is the same file as rdc-usb-windows's, so that one rule serves both.

## 3. The forms

The form is set by the shared file's extension; each is append-only and keyed so that a fragment never needs another lane's file to read.

- **`.md`, the roadmap and the READMEs.** Blocks, each opened by a directive line: `<!-- question N -->` (a new Open question, placed by number in "## Open questions"), `<!-- note to question N -->` (lines at the end of question N's entry), `<!-- note to task N.M -->` (lines after task N.M's line and its indented lines), `<!-- end of section TITLE -->` (lines at the end of a section, a blank line first where they are a paragraph of their own) and `<!-- end of list in section TITLE -->` (a new item after the last of that section's first list). A question number already in the roadmap or in another fragment is refused; so is a note to a question or task the file does not have once.
- **`.tsv`, an arrival manifest.** A manifest with the shared header. A row for a file the shared manifest lists replaces that row (how a lane's changed file gets its new SHA-256); any other row is added after the shared rows. A file two fragments list is refused, and so is a row the shared manifest holds unchanged.
- **`.json`, the permitted differences, the adaptations and the range maps.** An object whose keys are lists of the shared object; their items are added after the shared items. An item already in the list is refused. The shared file must be in the form the arrival tools write (indent 2, CRLF); every such file in the tree but `scripts/arrival-usbnt/renames-src.json` is, and that one takes no fragment until it is.

Every fragment is ASCII with CRLF line endings, as every tracked file, and `check-text.ps1` holds it to that like any other.

## 4. The order

Lanes in the ordinal order of their folders' names; in a lane, blocks or rows as written; questions by number wherever they come from. The same fragments always give the same bytes, whatever order the branches were merged in.

## 5. The checks

- `scripts/check-lists.ps1` runs `gather-fragments.py check` when `fragments/` holds a lane's folder: every fragment of every list is gathered in memory, and a refused one fails the check, and so the build. It then reads the roadmap with its fragments gathered; `-Fix` writes the shared file alone.
- `scripts/refresh-arrival-sha.ps1` (and its `-Check`, the build's arrival hash check) reads each manifest with its fragments, by the `.tsv` rule above. It refreshes a stale row a fragment holds in that fragment, and writes a stale shared row, on a lane's branch, as a row of that lane's fragment; on any other branch (dev's, a batch's) or with `-Shared`, in the shared manifest as before. Its self-test gains the cases.
- `scripts/arrival/strip_compare.py`'s `read_manifest` and `read_json`, and `read_json` of `scripts/arrival-usbnt/arrival.py` and `ranges.py`, read through `gather-fragments.py`; in a checkout that has no such script (an older pin) they read the file alone. rdc-usb-windows's arrival scripts load `strip_compare.py` from the core checkout they are given and read their own lists through their own copy of the script.
- A tool that writes a list in place (`arrival-usbnt/arrival.py make`, `ranges.py make`) still writes the shared file; `gather-fragments.py split --lane <lane> <file>` then moves what it added into the lane's fragment and puts the shared file back. The delegated `apply_renames.py` step of `arrival-usbnt/arrival.py make` reads the shared lists alone, so fragment-only regions are unavailable to that step; the lane completes generation before splitting, and fragments are gathered into the shared files at batch time. `ranges.py make` and the later region pass of `arrival.py` read gathered fragments.

## 6. How it is tested

`tests/test-gather-fragments.py`, the same file as rdc-usb-windows's (run by `tests/test-checks.ps1`): the order (questions by number across lanes, notes and rows by lane, the same bytes twice); the refusals (a question number twice, in two fragments or against the roadmap; a bad fragment of each form; a row two lanes give; a layout fault); the commands (`gather` writes and deletes, `check` after it finds nothing, nothing written when one fragment is refused, `split`); and this tree's own lists, each split into two lanes' fragments and gathered again to the file's bytes. `tests/test-checks.ps1` adds the checks' cases: the lists check passing with a lane's question and failing, and stopping the build, on a number two lanes take; the arrival hash check naming a stale row in its fragment, the refresh writing it there with the shared manifest unchanged, and the check passing after. The refresh's own self-test adds a fragment's row refreshed in its fragment, a lane's stale shared row written in its fragment, and a file two fragments give refused.
