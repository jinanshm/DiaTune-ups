#!/usr/bin/env python3
"""Compile catalog/tweaks/*.json into catalog/index.json."""

from __future__ import annotations

import datetime as dt
import json
import sys
from collections import Counter
from pathlib import Path

from validate_catalog import validate_entry

ROOT = Path(__file__).resolve().parent.parent
TWEAKS_DIR = ROOT / "catalog" / "tweaks"
OUT_PATH = ROOT / "catalog" / "index.json"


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

    # Assign deterministic issue numbers to entries that omit `issue`.
    next_issue = max(used_issues, default=0) + 1
    for entry in sorted(entries, key=lambda x: (x.get("date", ""), x["id"])):
        if "issue" not in entry:
            entry["issue"] = next_issue
            next_issue += 1

    # Sort featured first, then newest date, then issue descending.
    entries.sort(key=lambda x: (not x.get("featured", False), x.get("date", ""), x.get("issue", 0)), reverse=False)
    entries.sort(key=lambda x: (x.get("date", ""), x.get("issue", 0)), reverse=True)
    entries.sort(key=lambda x: not x.get("featured", False))

    tag_counts = Counter()
    for entry in entries:
        for t in entry.get("tags", []):
            tag_counts[t] += 1

    payload = {
        "schemaVersion": 1,
        "generatedAt": dt.datetime.now(dt.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        "abiVersion": 1,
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
