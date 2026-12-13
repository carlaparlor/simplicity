#!/usr/bin/env python3
"""Render release notes from the merged change records for a tagged release.

The licensing, signing and SmartScreen limits are fixed text, not author input:
a release must never read as a commercial, signed or audited product.
"""
from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

# Two record styles exist: "# 0001 — Title" with "Date: ..." below (older records)
# and "# Title — YYYY-MM-DD" (newer). Accept both and prefer the oldest title.
HEADING = re.compile(r"^#\s+(.+?)\s+[—-]+\s+(\d{4}-\d{2}-\d{2})\s*$")
NUMBERED = re.compile(r"^#\s+\d{4}\s+[—-]+\s+(.+?)\s*$")
DATE_LINE = re.compile(r"^Date:\s*(\d{4}-\d{2}-\d{2})\s*$")
REQUEST = ("request", "known limitations")
SUMMARY_WORDS = 45
LIMITS = """## Limits you must know before you install

- **Unsigned build.** Windows SmartScreen and some antivirus tools may warn about or
  block this executable. Never disable security protections to run it. The bundled
  `SHA256SUMS.txt` detects corruption or tampering; it does **not** prove who
  published the file.
- **Commercial rights are unresolved.** JUCE, the bundled RetroByte font and the
  application icon are not cleared for redistribution as a commercial product. These
  are development previews, not a licensed public release.
- **Still an editing shell.** No audio output, recording, media import, plugin
  hosting or project saving. Closing the application loses the sketch.
- **Windows 10/11 x64 only.** No ARM64, Linux or macOS build is produced or supported.
"""


def title_and_date(markdown: str) -> tuple[str, str]:
    title = date = ""
    for line in markdown.splitlines():
        match = HEADING.match(line)
        if match and not title:
            title, date = match.group(1), match.group(2)
        elif not title:
            numbered = NUMBERED.match(line)
            if numbered:
                title = numbered.group(1)
        if not date:
            stamped = DATE_LINE.match(line)
            if stamped:
                date = stamped.group(1)
    return title, date


def available_records(directory: Path) -> list[tuple[int, Path]]:
    records = []
    for path in sorted(directory.glob("[0-9][0-9][0-9][0-9]-*.md")):
        records.append((int(path.name[:4]), path))
    return records


def sections(markdown: str):
    """Yield (heading, body lines) for each `##` section, in document order."""
    heading: str | None = None
    body: list[str] = []
    in_fence = False
    for line in markdown.splitlines()[1:]:
        # A fence hides '#' comments (CMake, shell) that would otherwise read as headings.
        if line.lstrip().startswith("```"):
            in_fence = not in_fence
            continue
        if in_fence:
            continue
        if line.startswith("## "):
            if heading is not None:
                yield heading, body
            heading, body = line[3:].strip(), []
        elif line.startswith("# "):
            break  # A following record's title ends this one.
        elif heading is not None and line.strip():
            body.append(line.strip())
    if heading is not None:
        yield heading, body


def notes_body(records: list[tuple[int, Path]]) -> str:
    lines: list[str] = []
    for number, path in records:
        text = path.read_text()
        title, date = title_and_date(text)
        lines.append(f"### {number:04d} — {title or path.stem}" + (f" ({date})" if date else ""))
        # Keep each record to its request/scope and limitations; implementation detail
        # belongs in the repository, not in a download page.
        found = False
        for heading, raw_body in sections(text):
            if not heading.lower().startswith(REQUEST):
                continue
            # Unwrap markdown list bullets before summarising, so a bulleted
            # limitations section does not leak a bare "- " prefix onto the page.
            text_line = " ".join(
                re.sub(r"^(?:[-*+]|\d+[.)])\s+", "", line) for line in raw_body
            )
            sentence = re.split(r"(?<=[.!?])\s", text_line, maxsplit=1)[0]
            if len(sentence.split()) > SUMMARY_WORDS:
                sentence = " ".join(sentence.split()[:SUMMARY_WORDS]) + " …"
            lines.append(f"- **{heading}**: {sentence}")
            found = True
        if not found:
            lines.append("- See the change record in the repository.")
        lines.append("")
    return "\n".join(lines).strip()


def render(tag: str, version: str, sha: str, run_url: str, records: list[tuple[int, Path]]) -> str:
    header = [
        f"# Simplicity {tag}",
        "",
        f"Windows 10/11 x64 development preview built from commit `{sha[:12]}`",
        (f"after the [Required gates]({run_url}) passed on main." if run_url else
         "after the required gates passed on main."),
        "",
        "Download `Simplicity-Setup.exe` (per-user install, no admin prompt) or",
        "`Simplicity-Portable.zip` (no installer). Verify both against `SHA256SUMS.txt`.",
        "",
        "## What changed",
        "",
        notes_body(records) or "- No change records found.",
        "",
        LIMITS,
    ]
    return "\n".join(header).rstrip() + "\n"


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--tag", required=True)
    parser.add_argument("--version", required=True)
    parser.add_argument("--sha", required=True)
    parser.add_argument("--run-url", default="")
    parser.add_argument("--records", default="docs/changes")
    parser.add_argument("--output", required=True)
    parser.add_argument("--empty-note", default="")
    args = parser.parse_args()
    records = available_records(Path(args.records))
    if not records:
        # Never publish a release with no explanation of what it contains.
        print(f"Release notes FAILED: no change records found in {args.records}", file=sys.stderr)
        return 1
    text = render(args.tag, args.version, args.sha, args.run_url, records)
    if args.empty_note:
        text = text.replace("## What changed\n", f"## What changed\n\n{args.empty_note.strip()}\n", 1)
    Path(args.output).write_text(text)
    print(f"Wrote {args.output} ({len(records)} change records)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
