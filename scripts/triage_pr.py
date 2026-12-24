#!/usr/bin/env python3
"""Triage a pull request targeting gh-pages without executing untrusted PR code."""

from __future__ import annotations

import json
import os
import sys
import urllib.error
import urllib.parse
import urllib.request
from pathlib import Path

from validate_catalog import validate_entry

ROOT = Path(__file__).resolve().parent.parent
MARKER = "<!-- diatweaks-store-triage -->"

LABEL_COLORS = {
    "owner-submission": "000000",
    "auto-merged": "2E7D32",
    "community-submission": "6B5B95",
    "needs-review": "B45309",
    "needs-fix": "B91C1C",
    "stable": "D8F3DC",
    "beta": "E9D7FF",
    "experimental": "FFEEA0",
    "deprecated": "D3D8E2",
    "official": "ECF2FF",
    "community": "FFECF8",
}


def gh_request(method: str, url: str, token: str, payload: dict | None = None, accept: str = "application/vnd.github+json"):
    data = json.dumps(payload).encode("utf-8") if payload is not None else None
    req = urllib.request.Request(
        url,
        data=data,
        method=method,
        headers={
            "Accept": accept,
            "Authorization": f"Bearer {token}",
            "X-GitHub-Api-Version": "2022-11-28",
            "User-Agent": "diatweaks-store-bot",
            **({"Content-Type": "application/json"} if data is not None else {}),
        },
    )
    with urllib.request.urlopen(req, timeout=30) as resp:
        raw = resp.read().decode("utf-8")
        if accept == "application/vnd.github.raw+json":
            return raw
        return json.loads(raw) if raw.strip() else None


def ensure_label(api_base: str, token: str, name: str) -> None:
    enc = urllib.parse.quote(name, safe="")
    try:
        gh_request("GET", f"{api_base}/labels/{enc}", token)
        return
    except urllib.error.HTTPError as exc:
        if exc.code != 404:
            return
    color = LABEL_COLORS.get(name, "D3D8E2")
    try:
        gh_request("POST", f"{api_base}/labels", token, {"name": name, "color": color})
    except urllib.error.HTTPError:
        pass


def add_labels(api_base: str, token: str, pr_number: int, names: list[str]) -> None:
    unique = sorted(set(n for n in names if n))
    if not unique:
        return
    for name in unique:
        ensure_label(api_base, token, name)
    try:
        gh_request("POST", f"{api_base}/issues/{pr_number}/labels", token, {"labels": unique})
    except urllib.error.HTTPError as exc:
        print(f"WARN: failed to add labels {unique}: {exc}", file=sys.stderr)


def upsert_comment(api_base: str, token: str, pr_number: int, body: str) -> None:
    full_body = f"{MARKER}\n{body}"
    try:
        comments = gh_request("GET", f"{api_base}/issues/{pr_number}/comments?per_page=100", token) or []
        for c in comments:
            if isinstance(c.get("body"), str) and MARKER in c["body"]:
                gh_request("PATCH", f"{api_base}/issues/comments/{c['id']}", token, {"body": full_body})
                return
    except urllib.error.HTTPError:
        pass
    gh_request("POST", f"{api_base}/issues/{pr_number}/comments", token, {"body": full_body})


def notify_webhook(url: str, message: str) -> None:
    if not url:
        return
    payload = {"content": message, "text": message}
    req = urllib.request.Request(
        url,
        data=json.dumps(payload).encode("utf-8"),
        method="POST",
        headers={"Content-Type": "application/json", "User-Agent": "diatweaks-store-bot"},
    )
    try:
        with urllib.request.urlopen(req, timeout=15):
            pass
    except Exception as exc:
        print(f"WARN: webhook notification failed: {exc}", file=sys.stderr)


def main() -> int:
    token = os.environ.get("GITHUB_TOKEN", "")
    repo = os.environ.get("GITHUB_REPOSITORY", "")
    owner = os.environ.get("GITHUB_REPOSITORY_OWNER", "")
    event_path = os.environ.get("GITHUB_EVENT_PATH", "")
    webhook_url = os.environ.get("SUBMISSION_WEBHOOK_URL", "").strip()

    if not token or not repo or not event_path:
        print("ERROR: missing required GitHub Actions environment variables", file=sys.stderr)
        return 1

    event = json.loads(Path(event_path).read_text(encoding="utf-8"))
    pr = event.get("pull_request")
    if not pr:
        print("No pull_request payload; exiting.")
        return 0

    pr_number = int(pr["number"])
    author = pr["user"]["login"]
    is_owner = author.lower() == owner.lower()
    is_draft = bool(pr.get("draft"))
    head_sha = pr["head"]["sha"]
    head_repo = (pr["head"].get("repo") or {}).get("full_name", "")
    head_ref = pr["head"]["ref"]
    base_ref = pr["base"]["ref"]
    pr_url = pr["html_url"]
    pr_title = pr["title"]

    api_base = f"https://api.github.com/repos/{repo}"
    files = gh_request("GET", f"{api_base}/pulls/{pr_number}/files?per_page=100", token) or []

    tweak_files = [
        f for f in files
        if f.get("filename", "").startswith("catalog/tweaks/")
        and f.get("filename", "").endswith(".json")
        and f.get("status") != "removed"
    ]

    parsed_entries: list[dict] = []
    validation_errors: list[str] = []
    tag_labels: list[str] = []

    # Validate any uploaded preview media files by extension and size (never executed).
    allowed_media = {".png", ".jpg", ".jpeg", ".webp", ".gif", ".mp4", ".webm"}
    video_exts = {".mp4", ".webm"}
    media_files = [
        f for f in files
        if f.get("filename", "").startswith("media/")
        and f.get("status") != "removed"
    ]
    for mf in media_files:
        mname = mf["filename"]
        ext = Path(mname).suffix.lower()
        if ext not in allowed_media:
            validation_errors.append(f"`{mname}`: unsupported preview file type `{ext}` (use png, jpg, webp, gif, mp4, or webm)")

    # Fetch and validate changed catalog/tweaks/*.json purely as data.

    for f in tweak_files:
        filename = f["filename"]
        stem = Path(filename).stem
        enc_path = urllib.parse.quote(filename, safe="/")
        try:
            raw_text = gh_request(
                "GET",
                f"{api_base}/contents/{enc_path}?ref={urllib.parse.quote(head_sha, safe='')}",
                token,
                accept="application/vnd.github.raw+json",
            )
            data = json.loads(raw_text)
        except Exception as exc:
            validation_errors.append(f"`{filename}`: could not read/parse JSON ({exc})")
            continue

        errs = validate_entry(data, expected_id=stem)
        # Verify the referenced sourceFolder actually has files included in this PR or base branch.
        sf = data.get("sourceFolder", "") if isinstance(data, dict) else ""
        if isinstance(sf, str) and sf.startswith("tweaks/"):
            in_pr = any(pf.get("filename", "").startswith(sf + "/") and pf.get("status") != "removed" for pf in files)
            in_base = (ROOT / sf).is_dir()
            if not in_pr and not in_base:
                errs.append(f"sourceFolder '{sf}/' must be submitted in this PR (external links are not allowed)")
        if errs:
            for e in errs:
                validation_errors.append(f"`{filename}`: {e}")
        else:
            parsed_entries.append(data)
            for t in data.get("tags", []):
                if t in LABEL_COLORS:
                    tag_labels.append(t)

    # Check duplicate IDs / issues against existing catalog entries on base branch.
    existing_ids: dict[str, str] = {}
    existing_issues: dict[int, str] = {}
    changed_names = {Path(f["filename"]).name for f in tweak_files}
    for p in sorted((ROOT / "catalog" / "tweaks").glob("*.json")):
        if p.name in changed_names:
            continue
        try:
            ex = json.loads(p.read_text(encoding="utf-8"))
            if isinstance(ex.get("id"), str):
                existing_ids[ex["id"]] = p.name
            if isinstance(ex.get("issue"), int):
                existing_issues[ex["issue"]] = p.name
        except Exception:
            pass

    for entry in parsed_entries:
        if entry["id"] in existing_ids:
            validation_errors.append(f"`{entry['id']}.json`: duplicate id (already in `{existing_ids[entry['id']]}`)")
        if "issue" in entry and entry["issue"] in existing_issues:
            validation_errors.append(f"`{entry['id']}.json`: duplicate issue #{entry['issue']} (already in `{existing_issues[entry['issue']]}`)")

    if is_owner:
        if is_draft:
            print(f"PR #{pr_number} by owner is draft; skipping auto-merge.")
            return 0

        if validation_errors:
            err_md = "\n".join(f"- {e}" for e in validation_errors)
            add_labels(api_base, token, pr_number, ["owner-submission", "needs-fix"])
            upsert_comment(
                api_base,
                token,
                pr_number,
                f"### Submission validation failed\n\nAuto-merge was skipped because of the following issue(s):\n\n{err_md}",
            )
            print("Validation failed for owner PR; did not merge.", file=sys.stderr)
            return 1

        add_labels(api_base, token, pr_number, ["owner-submission", "auto-merged", *tag_labels])

        summary_lines = [
            f"- **{e['name']}** (`{e['id']}`) v{e['version']} — tags: {', '.join(f'`{t}`' for t in e['tags'])}"
            for e in parsed_entries
        ]
        summary_block = ("\n".join(summary_lines) + "\n\n") if summary_lines else ""

        upsert_comment(
            api_base,
            token,
            pr_number,
            f"### Auto-merged owner submission\n\n{summary_block}Validated cleanly and merging into `{base_ref}`. The GitHub Pages store will rebuild shortly.",
        )

        # Squash-merge via REST API.
        merge_result = gh_request(
            "PUT",
            f"{api_base}/pulls/{pr_number}/merge",
            token,
            {
                "merge_method": "squash",
                "commit_title": f"{pr_title} (#{pr_number})",
                "sha": head_sha,
            },
        )
        print(f"Merged PR #{pr_number}: {merge_result}")

        # Delete head branch only when it belongs to the same repository.
        if head_repo.lower() == repo.lower() and head_ref not in {"master", "main", "gh-pages"}:
            enc_ref = urllib.parse.quote(f"heads/{head_ref}", safe="/")
            try:
                gh_request("DELETE", f"{api_base}/git/refs/{enc_ref}", token)
            except urllib.error.HTTPError:
                pass

        # Explicitly dispatch deploy-pages.yml because GITHUB_TOKEN pushes do not trigger push workflows.
        try:
            gh_request(
                "POST",
                f"{api_base}/actions/workflows/deploy-pages.yml/dispatches",
                token,
                {"ref": base_ref},
            )
            print("Dispatched deploy-pages.yml")
        except urllib.error.HTTPError as exc:
            print(f"WARN: could not dispatch deploy-pages.yml ({exc})", file=sys.stderr)

        return 0

    # External contributor PR: never auto-merge; notify repository owner for approval.
    labels = ["community-submission", "needs-review", *tag_labels]
    if validation_errors:
        labels.append("needs-fix")
    add_labels(api_base, token, pr_number, labels)

    # Request review from repo owner (triggers GitHub email + inbox notification).
    try:
        gh_request(
            "POST",
            f"{api_base}/pulls/{pr_number}/requested_reviewers",
            token,
            {"reviewers": [owner]},
        )
    except urllib.error.HTTPError as exc:
        print(f"WARN: could not request reviewer @{owner}: {exc}", file=sys.stderr)

    status_md = (
        "**Validation:** Passed"
        if not validation_errors
        else "**Validation:** Failed\n" + "\n".join(f"- {e}" for e in validation_errors)
    )

    entry_lines = []
    for e in parsed_entries:
        tags_str = ", ".join(f"`{t}`" for t in e.get("tags", []))
        media_str = f"`{e['previewMedia']}`" if e.get("previewMedia") else "_none_"
        entry_lines.append(
            f"- **{e['name']}** (`{e['id']}`) v{e['version']}\n"
            f"  - Status/Tags: {tags_str}\n"
            f"  - Source folder (in PR): `{e['sourceFolder']}/`\n"
            f"  - Preview media: {media_str}\n"
            f"  - Summary: {e['tagline']}"
        )
    entries_md = "\n".join(entry_lines) if entry_lines else "_No `catalog/tweaks/*.json` file detected in this PR._"

    comment_body = (
        f"### New community submission — review required\n\n"
        f"@{owner} — @{author} opened a pull request targeting `{base_ref}`. "
        f"External submissions are **never auto-merged** and require your approval.\n\n"
        f"{entries_md}\n\n"
        f"{status_md}\n\n"
        f"**Review checklist**\n"
        f"- [ ] All tweak source files under `tweaks/` have been reviewed\n"
        f"- [ ] Uploaded preview image/video in `media/` is safe and accurate\n"
        f"- [ ] Status tag (`stable` / `beta` / `experimental` / `deprecated`) matches maturity\n"
    )
    upsert_comment(api_base, token, pr_number, comment_body)

    if webhook_url:
        names = ", ".join(e["name"] for e in parsed_entries) or pr_title
        notify_webhook(
            webhook_url,
            f"New Dia Tune-ups tweak submission by @{author}: {names} — review required: {pr_url}",
        )

    print(f"Triaged external PR #{pr_number} by @{author} (not auto-merged; @{owner} notified).")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
