#!/usr/bin/env python3
"""Compile catalog/tweaks/*.json into catalog/index.json and package local tweak zips."""

from __future__ import annotations

import datetime as dt
import json
import sys
import zipfile
from collections import Counter
from pathlib import Path

from validate_catalog import validate_entry

ROOT = Path(__file__).resolve().parent.parent
TWEAKS_DIR = ROOT / "catalog" / "tweaks"
DOWNLOADS_DIR = ROOT / "downloads"
OUT_PATH = ROOT / "catalog" / "index.json"


def package_source_folder(entry: dict) -> None:
    folder_rel = entry.get("sourceFolder")
    if not folder_rel:
        return
    src = (ROOT / folder_rel).resolve()
    if not src.exists() or not src.is_dir() or ROOT.resolve() not in src.parents:
        raise RuntimeError(f"sourceFolder '{folder_rel}' not found for {entry['id']}")

    DOWNLOADS_DIR.mkdir(parents=True, exist_ok=True)
    zip_path = DOWNLOADS_DIR / f"{entry['id']}.zip"
    top_name = src.name
    with zipfile.ZipFile(zip_path, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        for file_path in sorted(p for p in src.rglob("*") if p.is_file()):
            rel = file_path.relative_to(src)
            info = zipfile.ZipInfo(f"{top_name}/{rel.as_posix()}", date_time=(2026, 1, 1, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            zf.writestr(info, file_path.read_bytes())


def main() -> int:
    dry_run = "--dry-run" in sys.argv[1:]
    paths = sorted(TWEAKS_DIR.glob("*.json"))
    entries: list[dict] = []
    errors: list[str] = []

    used_issues: set[int] = set()
    for p in paths:
        data = json.loads(p.read_text(encoding="utf-8"))
        errs = validate_entry(data, expected_id=p.stem)
        if errs:
            errors.append(f"{p.name}: " + "; ".join(errs))
            continue
        if isinstance(data.get("issue"), int):
            used_issues.add(data["issue"])
        entries.append(data)

    if errors:
        for e in errors:
            print(f"ERROR {e}", file=sys.stderr)
        return 1

    next_issue = max(used_issues, default=0) + 1
    for entry in sorted(entries, key=lambda x: (x.get("date", ""), x["id"])):
        if "issue" not in entry:
            entry["issue"] = next_issue
            next_issue += 1

    entries.sort(key=lambda x: (x.get("date", ""), x.get("issue", 0)), reverse=True)
    entries.sort(key=lambda x: not x.get("featured", False))

    if not dry_run:
        for entry in entries:
            package_source_folder(entry)

    tag_counts = Counter()
    for entry in entries:
        for t in entry.get("tags", []):
            tag_counts[t] += 1

    payload = {
        "schemaVersion": 1,
        "generatedAt": dt.datetime.now(dt.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        "latestIssue": max((e["issue"] for e in entries), default=0),
        "count": len(entries),
        "tagCounts": dict(sorted(tag_counts.items())),
        "tweaks": entries,
    }

    if dry_run:
        print(f"DRY RUN OK: {len(entries)} tweak(s), latest issue #{payload['latestIssue']}")
        return 0

    OUT_PATH.write_text(json.dumps(payload, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    print(f"Wrote {OUT_PATH} ({len(entries)} tweak(s))")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
