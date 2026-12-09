# Submission Checklist

Use this list before handing the project in or presenting it.

## 1. Team data

- [ ] Confirm the ten names and student IDs in [`docs/team.json`](team.json)
      match the official roster.
- [ ] Confirm the institution line on the cover (currently Egyptian Chinese
      University (ECU)); add `submission_date` to `team.json` only if the cover
      should show a date.
- [ ] Confirm role assignments in [`docs/TEAM.md`](TEAM.md).
- [ ] Fill in the contribution percentages only after the team agrees on them;
      they are intentionally blank.
- [ ] Run `python tools/build_docs.py` to rebuild the PDFs and slides after any
      team-data change.

## 2. Verification

- [ ] `mingw32-make` → builds `kv-snapshot.exe` with no warnings.
- [ ] `mingw32-make test` → **78 test functions, 1,114 assertions, 0 failures**.
- [ ] `kv-snapshot.exe serve --demo --open` → dashboard loads at
      <http://127.0.0.1:8080>.
- [ ] Create an entry, edit it, delete it.
- [ ] Create two snapshots; confirm both appear in **Saved copies**.
- [ ] Restore the older snapshot; confirm the confirmation text and result.
- [ ] Stop the server, restart with `--load-latest`; confirm the restored state.
- [ ] Corrupt a copy of a `.kvs` file and confirm restore returns an error
      without changing live data (see [`DEMO.md`](DEMO.md)).

## 3. Documents

- [ ] [`KV-Snapshot-Project-Report.pdf`](KV-Snapshot-Project-Report.pdf) opens
      and the contents page numbers match.
- [ ] [`KV-Snapshot-Project-Guide.pdf`](KV-Snapshot-Project-Guide.pdf) opens;
      it is the start-here guide for running and understanding the project.
- [ ] [`KV-Snapshot-Code-Discussion-Guide.pdf`](KV-Snapshot-Code-Discussion-Guide.pdf)
      opens.
- [ ] [`KV-Snapshot-Presentation.pptx`](KV-Snapshot-Presentation.pptx) opens and
      the speaker notes are present.
- [ ] The report's team table shows the final names and student IDs, not
      brackets.
- [ ] The repository URL in the README and slides is correct.

## 4. Repository

- [ ] `git status` is clean.
- [ ] The public repository is reachable at
      <https://github.com/seifmomo/kv-snapshot>.
- [ ] The **CI** badge is green on the default branch.
- [ ] The MIT licence and `.gitignore` are present.
- [ ] No snapshot files, build outputs, caches, or local paths are committed.
- [ ] The source tree contains the C implementation only; Python is used only
      for optional documentation tooling under `tools/`.

## 5. Package

```bash
python tools/package_submission.py
```

This writes `dist/KV-Snapshot-Submission.zip` with a clean copy of the project
and the generated documents. The `dist/` folder is intentionally ignored by
Git. The archive excludes build outputs and runtime snapshot files.

## 6. Five-minute demo order

1. Open the dashboard and point out the explicit **in-memory until saved**
   subtitle.
2. Add one entry, then create a snapshot.
3. Change the entry and create a second snapshot.
4. Restore the first snapshot; show that the change is rolled back.
5. Run the corrupt-file demo from [`DEMO.md`](DEMO.md).
6. Show the test summary: **78 test functions, 1,114 assertions, 0 failures**.
