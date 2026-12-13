"""Release policy: a tag may only publish code that Required gates already tested."""
import importlib.util
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def load(name):
    spec = importlib.util.spec_from_file_location(name, ROOT / f"tools/{name}.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


release = load("check_release")
notes = load("render_release_notes")
WORKFLOW = ".github/workflows/quality.yml"
SHA = "5d9feb0246d8e474e237a6a192f680e00bcddff0"


def run(**overrides):
    base = {"id": 1, "head_sha": SHA, "event": "push", "status": "completed",
            "conclusion": "success", "path": WORKFLOW, "run_number": 10,
            "html_url": "https://example.invalid/1"}
    base.update(overrides)
    return base


class TagTests(unittest.TestCase):
    def test_matching_version_passes(self):
        self.assertEqual(release.validate_tag("v0.1.0", "project(simplicity VERSION 0.1.0 LANGUAGES C CXX)"), [])

    def test_version_mismatch_fails(self):
        errors = release.validate_tag("v0.2.0", "project(simplicity VERSION 0.1.0)")
        self.assertTrue(any("does not match project version 0.1.0" in e for e in errors), errors)

    def test_rejects_non_release_shapes(self):
        for tag in ("0.1.0", "v0.1", "v0.1.0-rc1", "v1.0.0.0", "release-1.0.0", "v0.1.0-", ""):
            with self.subTest(tag=tag):
                self.assertTrue(release.validate_tag(tag, "project(simplicity VERSION 0.1.0)"))

    def test_tag_whitespace_is_tolerated(self):
        self.assertEqual(release.validate_tag(" v0.1.0 ", "project(simplicity VERSION 0.1.0)"), [])

    def test_missing_project_version_fails_closed(self):
        self.assertTrue(release.validate_tag("v0.1.0", "project(other VERSION 0.1.0)"))


class RunSelectionTests(unittest.TestCase):
    def test_selects_successful_push_run_for_commit(self):
        chosen, error = release.select_run([run()], SHA, WORKFLOW)
        self.assertEqual(error, "")
        self.assertEqual(chosen["id"], 1)

    def test_rejects_pull_request_runs(self):
        # A PR run built the contributor's branch, not the merged result.
        chosen, error = release.select_run([run(event="pull_request")], SHA, WORKFLOW)
        self.assertIsNone(chosen)
        self.assertIn("No successful Quality push run", error)

    def test_rejects_failed_or_incomplete_runs(self):
        for conclusion, status in ((("failure"), "completed"), ("cancelled", "completed"),
                                   (None, "in_progress"), ("success", "queued")):
            with self.subTest(conclusion=conclusion, status=status):
                chosen, _ = release.select_run(
                    [run(conclusion=conclusion, status=status)], SHA, WORKFLOW)
                self.assertIsNone(chosen)

    def test_rejects_other_commit_and_other_workflow(self):
        self.assertIsNone(release.select_run([run(head_sha="0" * 40)], SHA, WORKFLOW)[0])
        self.assertIsNone(release.select_run([run(path=".github/workflows/other.yml")], SHA, WORKFLOW)[0])

    def test_prefers_newest_run_number(self):
        chosen, _ = release.select_run([run(id=1, run_number=9), run(id=2, run_number=11),
                                        run(id=3, run_number=10)], SHA, WORKFLOW)
        self.assertEqual(chosen["id"], 2)

    def test_missing_sha_fails(self):
        self.assertIsNone(release.select_run([run()], "", WORKFLOW)[0])

    def test_accepts_api_envelope(self):
        chosen, error = release.select_run({"workflow_runs": [run()]}["workflow_runs"], SHA, WORKFLOW)
        self.assertEqual(error, "")
        self.assertIsNotNone(chosen)


class ChecksumTests(unittest.TestCase):
    def test_matching_checksums_pass(self):
        text = "a" * 64 + "  Simplicity-Setup.exe\n" + "b" * 64 + "  Simplicity-Portable.zip\n"
        expected = {"Simplicity-Setup.exe": "a" * 64, "Simplicity-Portable.zip": "b" * 64}
        self.assertEqual(release.verify_checksums(text, expected), [])

    def test_detects_missing_extra_duplicate_and_malformed(self):
        expected = {"Simplicity-Setup.exe": "a" * 64}
        self.assertTrue(release.verify_checksums("", expected))
        self.assertTrue(release.verify_checksums("c" * 64 + "  extra.bin\n", expected))
        self.assertTrue(release.verify_checksums("a" * 64 + "  Simplicity-Setup.exe\n" * 2, expected))
        self.assertTrue(release.verify_checksums("not a checksum\n", expected))

    def test_detects_digest_mismatch(self):
        text = "c" * 64 + "  Simplicity-Setup.exe\n"
        errors = release.verify_checksums(text, {"Simplicity-Setup.exe": "a" * 64})
        self.assertTrue(any("Checksum mismatch" in e for e in errors), errors)


class ReleaseNoteTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.directory = Path(self.temp.name)
        (self.directory / "0001-alpha.md").write_text(
            "# 0001 — Alpha work\n\nDate: 2026-01-02\n\n## Request / scope\nAdd alpha. It does things.\n\n"
            "## Implementation\nInternal detail that is far too long to belong in download notes.\n")
        (self.directory / "0002-beta.md").write_text(
            "# Beta work — 2026-02-03\n\n## Request\nAdd beta.\n\n## Known limitations\nBeta is partial.\n")

    def test_uses_both_record_title_styles(self):
        self.assertEqual(notes.title_and_date((self.directory / "0001-alpha.md").read_text()),
                         ("Alpha work", "2026-01-02"))
        self.assertEqual(notes.title_and_date((self.directory / "0002-beta.md").read_text()),
                         ("Beta work", "2026-02-03"))

    def test_body_keeps_requests_and_limits_but_not_implementation(self):
        body = notes.notes_body(notes.available_records(self.directory))
        self.assertIn("Alpha work", body)
        self.assertIn("Add alpha.", body)
        self.assertIn("Beta is partial.", body)
        self.assertNotIn("Internal detail", body)

    def test_bulleted_limits_keep_their_words_without_the_marker(self):
        (self.directory / "0003-gamma.md").write_text(
            "# 0003 — Gamma work\n\n## Request / bounded scope\nAdd gamma.\n\n"
            "## Known limitations\n\n- Gamma needs a reboot.\n- Gamma is slow.\n")
        body = notes.notes_body(notes.available_records(self.directory))
        self.assertIn("**Known limitations**: Gamma needs a reboot.", body)
        self.assertNotIn("**: - ", body)

    def test_code_fence_comments_are_not_headings(self):
        (self.directory / "0004-delta.md").write_text(
            "# 0004 — Delta work\n\n## Request\nAdd delta.\n\n## Scope plan\n"
            "```cmake\n# Not a heading\nadd_test(NAME x COMMAND x)\n```\n"
            "## Request follow-up\nStill delta.\n")
        body = notes.notes_body(notes.available_records(self.directory))
        self.assertIn("Add delta.", body)
        self.assertNotIn("Not a heading", body)

    def test_notes_always_state_the_real_limits(self):
        text = notes.render("v1.2.3", "1.2.3", SHA, "https://example.invalid/runs/1",
                           notes.available_records(self.directory))
        for required in ("Unsigned build", "SmartScreen", "Commercial rights are unresolved",
                         "Windows 10/11 x64 only", "SHA256SUMS.txt"):
            with self.subTest(required=required):
                self.assertIn(required, text)
        self.assertIn("5d9feb0246d8", text)  # Short commit, so the download is identifiable.
        self.assertIn("v1.2.3", text)

    def test_records_are_ordered_and_complete(self):
        records = notes.available_records(self.directory)
        self.assertEqual([number for number, _ in records], [1, 2])

    def test_cli_refuses_to_publish_without_change_records(self):
        empty = Path(self.temp.name) / "empty"
        empty.mkdir()
        output = Path(self.temp.name) / "notes.md"
        result = subprocess.run([sys.executable, str(ROOT / "tools/render_release_notes.py"),
                                 "--tag", "v1.0.0", "--version", "1.0.0", "--sha", SHA,
                                 "--records", str(empty), "--output", str(output)],
                                capture_output=True, text=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse(output.exists())


class WorkflowContractTests(unittest.TestCase):
    """The release workflow must stay tag-only, verified and least-privilege."""

    def setUp(self):
        self.text = (ROOT / ".github/workflows/release.yml").read_text()

    def test_triggers_on_version_tags_only(self):
        self.assertIn("tags:", self.text)
        self.assertIn("- 'v*'", self.text)
        self.assertNotIn("branches:", self.text.split("jobs:")[0])

    def test_default_permission_is_read_only(self):
        header = self.text.split("jobs:")[0]
        self.assertIn("permissions:\n  contents: read", header)
        # Write access may exist only for publishing the release itself.
        self.assertEqual(self.text.count("contents: write"), 1)
        # Both jobs call the Actions API (runs + artifacts), so reads must be granted.
        self.assertEqual(self.text.count("actions: read"), 3, "top level and both jobs")

    def test_windows_job_never_assumes_a_posix_python_name(self):
        publish = self.text.split("publish:")[1]
        self.assertIn("Get-Command $name", publish)
        self.assertIn("py.exe", publish)
        self.assertIn("python.exe", publish)
        self.assertIn("& $exe @flags tools/check_release.py checksums", publish)
        self.assertIn("& $exe @flags tools/render_release_notes.py", publish)
        # `@(expr)` is not splatting: it would pass the flags array as one argument.
        self.assertNotIn("$python[0] @(", publish)
        # Values read back from $GITHUB_OUTPUT must not keep a CRLF line ending, or the
        # interpreter path is unrunnable; written LF-only and trimmed on read.
        self.assertIn("[IO.File]::AppendAllText($env:GITHUB_OUTPUT", publish)
        self.assertIn('$env:PY_EXE".Trim()', publish)
        for line in publish.splitlines():
            with self.subTest(line=line.strip()):
                self.assertNotIn("python3 ", line, "windows-2022 has no python3 shim")

    def test_checksums_are_hashed_without_a_shell_json_handoff(self):
        # PowerShell writing JSON for Python to parse was the fragile step; the gate
        # hashes the downloaded files itself instead.
        self.assertIn("--dir build/packages", self.text)
        self.assertIn("--files Simplicity-Setup.exe Simplicity-Portable.zip", self.text)
        self.assertNotIn("expected.json", self.text)
        self.assertNotIn("ConvertTo-Json", self.text)

    def test_reuses_the_verified_run_instead_of_rebuilding(self):
        self.assertIn("run-id: ${{ needs.verify.outputs.run-id }}", self.text)
        self.assertIn("Simplicity-Windows-x64-development", self.text)
        self.assertNotIn("setup.cmd", self.text)  # No second, unverified build.

    def test_requires_merge_commit_on_main(self):
        self.assertIn("merge-base --is-ancestor", self.text)
        self.assertIn("Merge pull request #", self.text)

    def test_verifies_checksums_and_versions_before_publishing(self):
        self.assertIn("check_release.py checksums", self.text)
        self.assertIn("check_release.py tag", self.text)
        self.assertIn("check_release.py plan", self.text)

    def test_actions_are_pinned_to_commits(self):
        for line in self.text.splitlines():
            if "uses: " in line:
                with self.subTest(line=line.strip()):
                    ref = line.split("@", 1)[1].split()[0]
                    self.assertRegex(ref, r"^[0-9a-f]{40}$", "actions must be pinned to a commit SHA")

    def test_release_is_never_recreated_or_force_moved(self):
        self.assertIn("gh release view", self.text)
        self.assertIn("gh release create", self.text)
        self.assertNotIn("gh release upload --clobber", self.text)
        self.assertNotIn("--force", self.text)
        self.assertNotIn("git push", self.text)


class RepositoryReleaseStateTests(unittest.TestCase):
    def test_every_tag_on_record_is_a_release_number(self):
        # Tags must never carry suffixes even while a failed release's tag stays on record.
        result = subprocess.run(["git", "tag", "--list", "v*"], cwd=ROOT, text=True,
                                capture_output=True, check=False)
        for tag in result.stdout.split():
            with self.subTest(tag=tag):
                self.assertIsNotNone(release.parse_tag(tag))

    def test_project_version_is_a_plain_release_number(self):
        # A tag must be constructible from the version alone (no suffix, no prerelease).
        version = release.project_version((ROOT / "CMakeLists.txt").read_text())
        self.assertRegex(version, r"^\d+\.\d+\.\d+$")

    def test_repository_version_is_releasable(self):
        errors = release.validate_tag("v" + (release.project_version(
            (ROOT / "CMakeLists.txt").read_text()) or "missing"), (ROOT / "CMakeLists.txt").read_text())
        self.assertEqual(errors, [])

    def test_release_workflow_is_named_in_docs(self):
        workflow = (ROOT / "docs/workflow.md").read_text()
        self.assertIn("release.yml", workflow)
        self.assertIn("git tag", workflow)


if __name__ == "__main__":
    unittest.main()
