# DOS core pin statement template

Generate the statement after tasks 4.12, 4.14, 8.5, 8.4 and 3.39 are
merged and all gates have passed in one named run at the pin commit.
Use `scripts/vxd-pin-report.py` with `--commit`, `--logs` and one
`--task TASK=MERGE_COMMIT` per task. The default tag is `dos-pin-1`.
The generated statement will replace this template.

Retain the run folder with the release record. Put the run name in
`results.json` under `run` and list every gate under `results`. Each
result has `kind` (`suite` or `altered-copy`), `name`, `log`
(a filename ending in `.log`), and `exit_status` (the process exit code).
Begin each log with the lines `Commit: FULL_COMMIT_ID` and `Run: RUN_NAME`.

The statement records the commit and tag, the contract version, both
inventories with file hashes, the services manifest hash, the task merge
commits, and the run's suite and altered-copy exit statuses and log digests.

Create the tag named in the generated statement on its pin commit before
rdc-usb-dos adopts it. Run `scripts/vxd-pin-report.py --check --require-tag`
to verify the released statement. Use `--logs` if the retained folder moved.
