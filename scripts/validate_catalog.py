#!/usr/bin/env python3
"""Validate catalog/tweaks/*.json entries strictly as data (repo-only policy, stdlib only)."""

from __future__ import annotations

import datetime as dt
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TWEAKS_DIR = ROOT / "catalog" / "tweaks"
MEDIA_DIR = ROOT / "media"

SLUG_RE = re.compile(r"^[a-z0-9][a-z0-9-]{1,48}[a-z0-9]$")
FOLDER_RE = re.compile(r"^tweaks/[A-Za-z0-9_-]+$")
AUTHOR_RE = re.compile(r"^[A-Za-z0-9](?:[A-Za-z0-9-]{0,37}[A-Za-z0-9])?$")
SEMVER_RE = re.compile(r"^[0-9]+\.[0-9]+\.[0-9]+(?:-[A-Za-z0-9.-]+)?$")
DATE_RE = re.compile(r"^[0-9]{4}-[0-9]{2}-[0-9]{2}$")

STATUS_TAGS = {"stable", "beta", "experimental", "deprecated"}
ALLOWED_TAGS = STATUS_TAGS | {
    "official",
    "community",
    "visual",
    "productivity",
    "sidebar",
    "toolbar",
    "window",
    "utility",
}
ALLOWED_PALETTES = {"sunshine", "mist", "twilight", "creamsicle", "grapefruit", "stone"}
ALLOWED_MEDIA_EXTS = {".png", ".jpg", ".jpeg", ".webp", ".gif", ".mp4", ".webm"}
VIDEO_EXTS = {".mp4", ".webm"}
MAX_IMAGE_BYTES = 10 * 1024 * 1024
MAX_VIDEO_BYTES = 25 * 1024 * 1024

ALLOWED_KEYS = {
    "id",
    "issue",
    "name",
    "headline",
    "tagline",
    "description",
    "author",
    "version",
    "date",
    "tags",
    "featured",
    "sourceFolder",
    "downloadUrl",
    "previewMedia",
    "palette",
    "installNote",
    "changelog",
}
REQUIRED_KEYS = {
    "id",
    "name",
    "headline",
    "tagline",
    "description",
    "author",
    "version",
    "date",
    "tags",
    "sourceFolder",
    "downloadUrl",
}


def validate_date(value: str, label: str, errors: list[str]) -> None:
    if not isinstance(value, str) or not DATE_RE.match(value):
        errors.append(f"{label}: must be YYYY-MM-DD")
        return
    try:
        dt.date.fromisoformat(value)
    except ValueError:
        errors.append(f"{label}: invalid calendar date '{value}'")


def validate_entry(data: object, expected_id: str | None = None, check_source_exists: bool = False) -> list[str]:
    errors: list[str] = []
    if not isinstance(data, dict):
        return ["entry must be a JSON object"]

    extra = set(data.keys()) - ALLOWED_KEYS
    if extra:
        errors.append(f"unexpected field(s): {', '.join(sorted(extra))} (external URLs are not permitted)")

    missing = REQUIRED_KEYS - set(data.keys())
    if missing:
        errors.append(f"missing required field(s): {', '.join(sorted(missing))}")

    tid = data.get("id")
    if not isinstance(tid, str) or not SLUG_RE.match(tid):
        errors.append("id: must match ^[a-z0-9][a-z0-9-]{1,48}[a-z0-9]$")
    elif expected_id is not None and tid != expected_id:
        errors.append(f"id '{tid}' must match filename '{expected_id}.json'")

    if "issue" in data:
        issue = data["issue"]
        if not isinstance(issue, int) or isinstance(issue, bool) or issue < 1:
            errors.append("issue: must be a positive integer")

    for field, lo, hi in (("name", 2, 64), ("headline", 4, 48), ("tagline", 8, 140), ("description", 20, 2000)):
        val = data.get(field)
        if not isinstance(val, str) or not (lo <= len(val.strip()) <= hi):
            errors.append(f"{field}: must be a string between {lo} and {hi} characters")

    author = data.get("author")
    if not isinstance(author, str) or not AUTHOR_RE.match(author):
        errors.append("author: must be a valid GitHub username")

    ver = data.get("version")
    if not isinstance(ver, str) or not SEMVER_RE.match(ver):
        errors.append("version: must be semver (e.g. 1.0.0)")

    validate_date(data.get("date", ""), "date", errors)

    tags = data.get("tags")
    if not isinstance(tags, list) or not (1 <= len(tags) <= 6):
        errors.append("tags: must be a non-empty array of 1..6 strings")
    else:
        if len(set(tags)) != len(tags):
            errors.append("tags: must not contain duplicates")
        bad = [t for t in tags if not isinstance(t, str) or t not in ALLOWED_TAGS]
        if bad:
            errors.append(f"tags: invalid tag(s) {bad}; allowed: {sorted(ALLOWED_TAGS)}")
        if not any(t in STATUS_TAGS for t in tags if isinstance(t, str)):
            errors.append(f"tags: include at least one status tag ({', '.join(sorted(STATUS_TAGS))})")

    if "featured" in data and not isinstance(data["featured"], bool):
        errors.append("featured: must be a boolean")

    # Strict repo-only policy: source must live inside tweaks/<Folder>/ in this repo.
    sf = data.get("sourceFolder", "")
    if not isinstance(sf, str) or not FOLDER_RE.match(sf):
        errors.append("sourceFolder: must be 'tweaks/<FolderName>' inside this repository")
    elif check_source_exists:
        src_path = (ROOT / sf).resolve()
        if not src_path.is_dir() or ROOT.resolve() not in src_path.parents:
            errors.append(f"sourceFolder '{sf}' does not exist in this repository")

    # downloadUrl must point strictly to the CI-packaged archive for this id.
    dl = data.get("downloadUrl", "")
    expected_dl = f"downloads/{tid}.zip" if isinstance(tid, str) else ""
    if dl != expected_dl:
        errors.append(f"downloadUrl: must be '{expected_dl}' (external download links are disallowed)")

    # previewMedia must be empty or a local uploaded image/video inside media/<id>.<ext>.
    if "previewMedia" in data:
        pm = data["previewMedia"]
        if not isinstance(pm, str):
            errors.append("previewMedia: must be a string")
        elif pm != "":
            ext = Path(pm).suffix.lower()
            expected_prefix = f"media/{tid}." if isinstance(tid, str) else "media/"
            if not pm.startswith(expected_prefix) or ".." in pm or "/" in pm[len("media/"):] or ext not in ALLOWED_MEDIA_EXTS:
                errors.append(f"previewMedia: must be empty or 'media/{tid}.(png|jpg|jpeg|webp|gif|mp4|webm)' (no external URLs)")

    if "palette" in data and data["palette"] not in ALLOWED_PALETTES:
        errors.append(f"palette: must be one of {sorted(ALLOWED_PALETTES)}")

    if "installNote" in data and (not isinstance(data["installNote"], str) or len(data["installNote"]) > 240):
        errors.append("installNote: must be a string <= 240 characters")

    if "changelog" in data:
        cl = data["changelog"]
        if not isinstance(cl, list):
            errors.append("changelog: must be an array")
        else:
            for idx, item in enumerate(cl):
                if not isinstance(item, dict):
                    errors.append(f"changelog[{idx}]: must be an object")
                    continue
                if set(item.keys()) - {"version", "date", "notes"}:
                    errors.append(f"changelog[{idx}]: unexpected keys")
                if not isinstance(item.get("version"), str) or not item["version"].strip():
                    errors.append(f"changelog[{idx}].version: required string")
                validate_date(item.get("date", ""), f"changelog[{idx}].date", errors)
                notes = item.get("notes")
                if not isinstance(notes, str) or not (4 <= len(notes.strip()) <= 600):
                    errors.append(f"changelog[{idx}].notes: must be 4..600 chars")

    return errors


def validate_media_dir() -> list[str]:
    errs: list[str] = []
    if not MEDIA_DIR.exists():
        return errs
    for p in sorted(MEDIA_DIR.iterdir()):
        if not p.is_file() or p.name.startswith("."):
            continue
        ext = p.suffix.lower()
        if ext not in ALLOWED_MEDIA_EXTS:
            errs.append(f"media/{p.name}: unsupported extension '{ext}'")
            continue
        limit = MAX_VIDEO_BYTES if ext in VIDEO_EXTS else MAX_IMAGE_BYTES
        size = p.stat().st_size
        if size > limit:
            errs.append(f"media/{p.name}: {size / (1024 * 1024):.1f} MB exceeds {limit // (1024 * 1024)} MB limit")
    return errs


def main(argv: list[str]) -> int:
    is_full = len(argv) <= 1
    paths = sorted(TWEAKS_DIR.glob("*.json")) if is_full else [Path(p) for p in argv[1:]]
    all_ok = True
    seen_ids: dict[str, Path] = {}
    seen_issues: dict[int, Path] = {}

    for path in paths:
        if not path.exists():
            print(f"ERROR {path}: file does not exist", file=sys.stderr)
            all_ok = False
            continue
        try:
            data = json.loads(path.read_text(encoding="utf-8"))
        except Exception as exc:
            print(f"ERROR {path.name}: invalid JSON ({exc})", file=sys.stderr)
            all_ok = False
            continue

        expected_id = path.stem if path.parent.resolve() == TWEAKS_DIR.resolve() else None
        errs = validate_entry(data, expected_id=expected_id, check_source_exists=is_full)

        if isinstance(data, dict):
            tid = data.get("id")
            if isinstance(tid, str):
                if tid in seen_ids:
                    errs.append(f"duplicate id '{tid}' (also in {seen_ids[tid].name})")
                else:
                    seen_ids[tid] = path
            issue = data.get("issue")
            if isinstance(issue, int) and not isinstance(issue, bool):
                if issue in seen_issues:
                    errs.append(f"duplicate issue #{issue} (also in {seen_issues[issue].name})")
                else:
                    seen_issues[issue] = path

        if errs:
            all_ok = False
            print(f"ERROR {path.name}:", file=sys.stderr)
            for e in errs:
                print(f"  - {e}", file=sys.stderr)
        else:
            print(f"OK {path.name}")

    if is_full:
        for me in validate_media_dir():
            all_ok = False
            print(f"ERROR {me}", file=sys.stderr)

    return 0 if all_ok else 1


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
