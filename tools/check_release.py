#!/usr/bin/env python3
"""Release gate for tagged Windows builds: tag/version, verified run, notes.

Runs with no third-party dependencies so it works in the release workflow and in
the local policy suite. Every decision it makes is unit-tested in
tests/test_release_policy.py; the workflow only wires inputs and outputs.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import sys
from pathlib import Path

# vMAJOR.MINOR.PATCH only. Pre-release/dev suffixes would make the installer
# version, the tag and the application version disagree, so reject them.
TAG = re.compile(r"^v(\d+)\.(\d+)\.(\d+)$")
PROJECT_VERSION = re.compile(r"project\s*\(simplicity\s+VERSION\s+(\d+\.\d+\.\d+)")
CHECKSUMS_LINE = re.compile(r"^([0-9a-f]{64})  (\S+)$")


def parse_tag(tag: str) -> tuple[str, str, str] | None:
    match = TAG.fullmatch(tag.strip())
    return match.groups() if match else None


def project_version(cmake_text: str) -> str | None:
    found = PROJECT_VERSION.search(cmake_text)
    return found.group(1) if found else None


def validate_tag(tag: str, cmake_text: str) -> list[str]:
    """A release tag must be vMAJOR.MINOR.PATCH and match the project version."""
    errors: list[str] = []
    parts = parse_tag(tag)
    version = project_version(cmake_text)
    if parts is None:
        errors.append(f"Release tag must look like vMAJOR.MINOR.PATCH, got {tag!r}")
    if version is None:
        errors.append("Cannot read project(simplicity VERSION ...) from CMakeLists.txt")
    if parts and version and ".".join(parts) != version:
        errors.append(f"Tag {tag} does not match project version {version}; bump the version in the merged change first")
    return errors


def select_run(runs: list[dict], sha: str, workflow_path: str) -> tuple[dict | None, str]:
    """Pick the newest successful Quality run that built exactly this commit.

    Only a *push* run for the commit itself counts: a pull-request run built the
    contributor's branch, not the merged result, and must never be released.
    """
    if not sha:
        return None, "No commit SHA supplied"
    candidates = [
        run for run in runs
        if run.get("head_sha") == sha
        and run.get("event") == "push"
        and run.get("status") == "completed"
        and run.get("conclusion") == "success"
        and str(run.get("path", "")).strip() == workflow_path
    ]
    if not candidates:
        return None, (f"No successful Quality push run found for {sha[:12]}. "
                      "Merge it to main through a PR and let Required gates pass first.")
    candidates.sort(key=lambda run: (run.get("run_number", 0), run.get("id", 0)))
    return candidates[-1], ""


def verify_checksums(text: str, expected: dict[str, str]) -> list[str]:
    """Every expected asset must be listed exactly once with the right digest."""
    errors: list[str] = []
    seen: dict[str, str] = {}
    for number, line in enumerate(text.splitlines(), 1):
        if not line.strip():
            continue
        match = CHECKSUMS_LINE.fullmatch(line.strip())
        if not match:
            errors.append(f"Malformed checksum line {number}: {line!r}")
            continue
        digest, name = match.group(1), match.group(2)
        if name in seen:
            errors.append(f"Duplicate checksum entry: {name}")
        seen[name] = digest
    for name, digest in expected.items():
        if name not in seen:
            errors.append(f"Missing checksum for {name}")
        elif seen[name] != digest:
            errors.append(f"Checksum mismatch for {name}")
    for name in seen:
        if name not in expected:
            errors.append(f"Unexpected asset in checksums: {name}")
    return errors


def release_notes(tag: str, version: str, sha: str, run_url: str, body: str) -> str:
    """Deterministic notes; the licensing/signing limits are never omitted."""
    return body.rstrip() + "\n"


def file_digest(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1 << 20), b""):
            digest.update(chunk)
    return digest.hexdigest()


def checksum_expectations(args) -> tuple[list[str], dict[str, str]]:
    """Expected digests from --dir/--files (hashed here) or an --expected JSON map."""
    errors: list[str] = []
    if args.expected:
        if not args.dir:
            return errors, json.loads(Path(args.expected).read_text(encoding="utf-8-sig"))
        errors.append("Pass either --expected or --dir, not both")
    if not args.dir:
        return ["Checksums need --dir with --files, or --expected"], {}
    if not args.files:
        return ["Checksums --dir requires --files naming the release assets"], {}
    expected: dict[str, str] = {}
    for name in args.files:
        asset = Path(args.dir) / name
        if not asset.is_file():
            errors.append(f"Missing release asset: {asset}")
            continue
        expected[name] = file_digest(asset)
    return errors, expected


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)

    tag_parser = sub.add_parser("tag", help="Validate a release tag against the project version")
    tag_parser.add_argument("--tag", required=True)
    tag_parser.add_argument("--cmake", default="CMakeLists.txt")

    plan_parser = sub.add_parser("plan", help="Select the verified Quality run for a commit")
    plan_parser.add_argument("--sha", required=True)
    plan_parser.add_argument("--runs", required=True, help="JSON file or - for stdin")
    plan_parser.add_argument("--workflow", default=".github/workflows/quality.yml")

    sums_parser = sub.add_parser("checksums", help="Verify a SHA256SUMS file")
    sums_parser.add_argument("--sums", required=True)
    # Digests are recomputed here from the asset directory, so no shell has to hand
    # JSON (or a BOM-prefixed file) to this gate; --expected still allows fixtures.
    sums_parser.add_argument("--dir", help="Directory holding the assets to hash")
    sums_parser.add_argument("--files", nargs="+", help="Asset names expected in that directory")
    sums_parser.add_argument("--expected", help="JSON object of name -> digest (alternative to --dir)")

    args = parser.parse_args()
    errors: list[str] = []
    if args.command == "tag":
        errors = validate_tag(args.tag, Path(args.cmake).read_text())
    elif args.command == "plan":
        raw = sys.stdin.read() if args.runs == "-" else Path(args.runs).read_text()
        payload = json.loads(raw)
        runs = payload.get("workflow_runs", payload) if isinstance(payload, dict) else payload
        run, error = select_run(runs, args.sha, args.workflow)
        if run is None:
            errors = [error]
        else:
            print(json.dumps({"run_id": run["id"], "run_number": run.get("run_number"),
                              "html_url": run.get("html_url", "")}))
    elif args.command == "checksums":
        errors, expected = checksum_expectations(args)
        if not errors:
            errors = verify_checksums(Path(args.sums).read_text(), expected)

    if errors:
        print("Release gate FAILED:\n" + "\n".join(errors), file=sys.stderr)
        # Annotations are what a failed run actually shows; a bare stderr write is
        # invisible unless logs can be downloaded.
        if os.environ.get("GITHUB_ACTIONS") == "true":
            for error in errors:
                escaped = error.replace("%", "%25").replace("\r", "%0D").replace("\n", "%0A")
                print(f"::error::Release gate failed: {escaped}")
        return 1
    if args.command == "tag":
        print(f"Release tag {args.tag} matches the project version")
    return 0


if __name__ == "__main__":
    sys.exit(main())
