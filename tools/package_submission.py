#!/usr/bin/env python3
"""Create a clean submission zip for the KV Snapshot project.

Usage:
    python tools/package_submission.py

The archive is written to ``dist/KV-Snapshot-Submission.zip`` and contains a
single top-level ``kv-snapshot/`` folder. Build outputs, runtime snapshot files,
caches, the ``dist`` folder itself, and unrelated local files are excluded.
"""

from __future__ import annotations

import json
import zipfile
from datetime import datetime, timezone
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DIST = ROOT / "dist"
ARCHIVE = DIST / "KV-Snapshot-Submission.zip"

EXCLUDED_DIRS = {
    ".git",
    ".github",  # CI config is published in the repository, not needed in the zip
    ".venv",
    "venv",
    "__pycache__",
    ".pytest_cache",
    ".vs",
    ".vscode",
    ".idea",
    "snapshots",
    "ci-snapshots",
    "dist",
    "demo-data",
    "smoke-data",
}
EXCLUDED_NAMES = {
    "queue.cpp",  # unrelated local exercise, not part of this project
    "kv-snapshot",
    "kv-snapshot.exe",
    "kv-snapshot-tests",
    "kv-snapshot-tests.exe",
    "smoke.log",
    "smoke.err",
}
EXCLUDED_SUFFIXES = {".pyc", ".pyo", ".kvs", ".tmp", ".o", ".obj"}


def included_files() -> list[Path]:
    files: list[Path] = []
    for path in ROOT.rglob("*"):
        if not path.is_file():
            continue
        relative = path.relative_to(ROOT)
        if any(part in EXCLUDED_DIRS for part in relative.parts):
            continue
        if path.name in EXCLUDED_NAMES:
            continue
        if path.suffix.lower() in EXCLUDED_SUFFIXES:
            continue
        files.append(path)
    return sorted(files, key=lambda item: item.relative_to(ROOT).as_posix())


def main() -> int:
    team_data = json.loads((ROOT / "docs" / "team.json").read_text(encoding="utf-8"))
    pending = [
        member["name"]
        for member in team_data.get("members", [])
        if str(member.get("name", "")).strip().startswith("[")
    ]

    manifest = [
        "KV Snapshot — submission package",
        f"Generated: {datetime.now(timezone.utc).strftime('%Y-%m-%d %H:%M UTC')}",
        "Implementation: C99 (no third-party runtime libraries)",
        "Tests: 78 test functions, 1,114 assertions",
        "Build (Windows): mingw32-make",
        "Build (Linux/macOS): make",
        "Run: kv-snapshot serve --demo --open",
        "Docs: docs/KV-Snapshot-Project-Report.pdf",
        "      docs/KV-Snapshot-Code-Discussion-Guide.pdf",
        "      docs/KV-Snapshot-Project-Guide.pdf",
        "      docs/KV-Snapshot-Presentation.pptx",
        "",
        (
            f"Team placeholders still present: {len(pending)} "
            "(update docs/team.json and rebuild the PDFs)"
            if pending
            else "Team data: complete"
        ),
        "",
    ]

    files = included_files()
    DIST.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(ARCHIVE, "w", compression=zipfile.ZIP_DEFLATED) as archive:
        archive.writestr("kv-snapshot/SUBMISSION.txt", "\n".join(manifest))
        for path in files:
            archive.write(path, f"kv-snapshot/{path.relative_to(ROOT).as_posix()}")

    size_mib = ARCHIVE.stat().st_size / (1024 * 1024)
    print(f"Wrote {ARCHIVE.relative_to(ROOT)}")
    print(f"  {len(files) + 1} files, {size_mib:.1f} MiB")
    if pending:
        print(f"  note: {len(pending)} team placeholders remain in docs/team.json")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
