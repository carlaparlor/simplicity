# Tag-triggered verified releases: Windows app on the Releases page — 2026-12-13

## Request / bounded scope

Publish the Windows application as GitHub Releases, driven by a version tag created
after a pull request merges and the gates pass. Constrained by the existing rules: a
tag must match the project version, the published binaries must be the exact artifacts
CI already tested, and no document may claim more than the code does.

This reverses the previous standing rule ("no public releases are automatically
published") explicitly, in `AGENTS.md`, `README.md`, `docs/workflow.md`,
`docs/dependencies.md` and **ADR 0008**, rather than leaving the old sentence to be
quietly contradicted by a new workflow. Nothing about licensing or signing is relaxed.

## Implementation

**Release gate (`tools/check_release.py`, stdlib only)**

- `tag --tag vMAJOR.MINOR.PATCH` — the tag must be exactly that shape and equal
  `project(simplicity VERSION …)` in `CMakeLists.txt`. Mismatch, prerelease or
  build-metadata suffixes fail.
- `plan --sha` — selects the newest successful **push** run of `Quality` for that exact
  commit SHA. Pull-request runs are rejected: they built a contributor's branch head,
  not the merge commit. No qualifying run, or an unreadable API response, fails closed
  with exit 1 rather than guessing.
- `checksums` — `SHA256SUMS.txt` must list exactly `Simplicity-Setup.exe` and
  `Simplicity-Portable.zip`, once each, with digests that match the downloaded files.
  Missing, extra or duplicate entries fail.

**Notes (`tools/render_release_notes.py`)**

Renders the release body from `docs/changes/`. It understands both record title styles
in this repository (`# NNNN — Title` with a `Date:` line, and `# Title — YYYY-MM-DD`),
takes the Request and Known-limitations sections, unwraps list bullets so a bulleted
limitations section does not print a stray `-`, ignores `#` comments inside fenced code
blocks, caps each line so the page stays readable, and refuses to publish when there
are zero records. Every release ends with
a fixed limits block: unsigned build (SmartScreen may warn or block), commercial
JUCE/font rights unresolved, editing-shell scope, Windows x64 only.

**Workflow (`.github/workflows/release.yml`)**

- Triggers on `v*` tags and `workflow_dispatch` (re-publish an existing tag).
- `verify` (default `contents: read`): tag/version check, tagged commit must be an
  ancestor of `origin/main` **and** its subject must begin `Merge pull request #`, then
  `plan` finds the run. A direct push to `main` or a tag on a PR head fails.
- Both jobs grant `actions: read` explicitly, because they query workflow runs and
  artifacts; only `publish` additionally gets `contents: write`.
- `publish` (`contents: write`, the only write permission): `windows-2022`, downloads
  the `Simplicity-Windows-x64-development` artifact **from that run** with
  `download-artifact` (`run-id`), re-verifies checksums locally, renders the notes and
  runs `gh release create`. No rebuild — `setup.cmd` is deliberately absent, so the
  released bytes are the ones the lifecycle gate installed, launched and uninstalled.
- Refuses to reuse an existing tag, never `--clobber`s, never force-moves a tag.
- Actions are pinned to 40-character commit SHAs like the rest of the repository.

**Policy (`tools/check_architecture.py`)**

The release contract is now a gate, not a convention: the workflow must keep its
`v*` trigger, `workflow_dispatch` input, single `contents: write` job, reuse of the
Quality artifact, ancestry check and `gh release create`; it must not rebuild, clobber
or delete. `README.md` may not still claim releases are not automated while
`release.yml` exists and must link the Releases page, and ADR 0008 must remain present.

**Documentation**

- `docs/workflow.md` — "Releasing (tag after merge)" with the exact `git tag` /
  `git push origin` sequence, the blocking conditions, and what to check after.
- `README.md` — "Tagged releases": where to download, version/tag rule, unsigned and
  licensing disclaimer.
- `AGENTS.md`, `docs/dependencies.md` — releases are allowed **only** through tags;
  rights unstated or unsettled still means do not publish commercially.

## Version 0.1.1

The product version is now `0.1.1` (`CMakeLists.txt`), so a release tag must be
`v0.1.1`. The installer takes its version from the same line, so the published Setup and
the release page cannot disagree. `tests/test_release_policy.py` also asserts the
version stays a plain `MAJOR.MINOR.PATCH` that can be turned into a tag verbatim.

## Gate fix found by the 0.1.1 PR

`Required gates` failed on the version-bump PR itself:
`Architecture/policy changes require policy regression test changes` and
`… require an ADR change`. `tools/check_architecture.py` counted any `CMakeLists.txt`
edit as an architecture-policy change, so **every** release bump would have been
blocked — the release procedure could not have been executed twice.

- A diff touching only the `project(simplicity VERSION x.y.z)` line is now treated as
  metadata: it requires a `docs/changes/` record and nothing else.
- Any other change to `CMakeLists.txt` still requires policy tests and an ADR.
- Two mutation tests cover both sides (`test_version_bump_is_not_a_policy_change`,
  `test_non_version_cmake_change_still_requires_policy_evidence`), and ADR 0008 states
  why the bump is exempt.

## Verification (actual results)

Run in this Linux analysis environment. The workflow itself was **not** executed by
GitHub here; only its YAML structure and the Python gates were exercised.

- `python3 tools/check_architecture.py` — **passed** (including change evidence).
- `python3 -m unittest discover -s tests -p 'test_*.py'` — **103 passed**
  (66 before; +31 in `tests/test_release_policy.py`).
- `tools/check_release.py tag --tag v0.1.0` — matched the project version.
- `tools/check_release.py plan` against the real `main` merge commit
  `5d9feb0…` — selected run `40457537858` (run 41); a bogus SHA failed closed.
- `tools/render_release_notes.py` — rendered 11 change records with the mandatory
  limits block; the bulleted-limitations path was checked after the fix.

## First CI run of this branch (PR #11)

`Required gates` failed, which is exactly what it is for:

- `Windows x64 (Debug)` and `Windows x64 (Release)` failed in `setup.cmd`'s ctest step
  with `gui_controls_and_render` → `Missing control id: time-zoom-bar`. Root cause was in
  the previous round's code, not the release work: `WorkspaceView::interactiveControlIds()`
  collected IDs only from `juce::Button`, and the playlist and both zoom grips are plain
  components, so they were unreachable by design. The collector now returns every named
  component and `gui_controls_and_render` asserts every documented ID outright (it
  previously short-circuited three of them, which hid the filter). Documented in
  `docs/modules/gui.md` and `docs/changes/0011-…`.
- The other jobs passed: `Architecture and workflow policy`, `Internal analysis — ASan
  and UBSan`, `Internal analysis — first-party coverage`.
- `actions/upload-artifact` and `actions/checkout` still target Node.js 20, which GitHub
  warns about (forced onto Node 24). Not changed here; it needs a pinned-version bump.
- Second run (head `dc77928`), all gates green: `Architecture and workflow policy`,
  `Windows x64 (Debug)`, `Windows x64 (Release)`,
  `Windows installer and portable verification` (4m33s, so the installer/portable
  lifecycle ran on a real build) and both internal-analysis jobs. Merged as PR #11.

## First real release run (tag v0.1.0, run 49095360605)

`verify` passed end to end on GitHub: the tag matched the version, the commit was the
`Merge pull request #11` merge commit on `main`, and the latest successful `Quality`
push run for that SHA was selected (run 49094645753). `publish` then failed at the
checksum step — a bug in this workflow, not in the artifact:

- The `publish` job is `windows-2022`, which has **no `python3` shim**, and the step
  called bare `python3`. The repository already solves this in `tools/windows/setup.ps1`
  (`py.exe -3` → `python.exe` → `python3.exe`); the release workflow did not.
- Both Python steps in `publish` now resolve the interpreter the same way, splat the
  result (`& $exe @flags`) instead of the non-splatting `@(...)` array form, and write
  the expected-digest JSON as ASCII so Windows PowerShell cannot prepend a BOM.
- The failure path now prints the published `SHA256SUMS.txt` before failing, so a
  mismatch is diagnosable from the annotation alone.
- `tests/test_release_policy.py` asserts no `python3 ` invocation inside `publish`.

No release was created, and none was partially published (`gh release create` never
ran). Because the Quality artifact is kept for 14 days only, the corrected workflow
must be merged and a new tag pushed well inside that window; after it expires the fix
is a new merge and a new tag, never a rebuild.

`v0.1.0` therefore stays a failed tag on a verified commit: releases are immutable and
this project does not move or delete published tags to hide a failure. The project
version is bumped to **0.1.1** and the first real release is `v0.1.1` on the merge
commit of the fix. Version bumps are part of the merge, so the tag and the code it
names always agree.

## Second release run (tag v0.1.1, run 49099275077)

`verify` passed again; `publish` got past interpreter discovery and failed in the checksum
gate. The step reported only "exit code 1", with no reason, and the downloaded log was not
reachable. Two defects were behind that:

- **Values read back from `$GITHUB_OUTPUT` carried a CR.** The resolved interpreter was
  written through PowerShell's redirection/`Add-Content`, which ends lines with CRLF, so
  the command became `& "…\python.exe\r"` — an unrunnable path, exit 1, no message.
  The interpreter and its flags are now written with `[IO.File]::AppendAllText` as LF-only
  UTF-8 without a BOM, read back as `$env:PY_EXE`/`$env:PY_ARGS` and `.Trim()`-ed.
- **A shell no longer hands JSON to the gate.** `checksums` grew `--dir`/`--files` and
  hashes the downloaded assets itself, removing the PowerShell `ConvertTo-Json` file that
  could be BOM-prefixed or use CRLF. `--expected` stays for fixtures.
- A failing gate now prints `::error::` annotations, so the reason appears on the run
  summary even when logs cannot be downloaded. A mismatch also prints the published
  `SHA256SUMS.txt`.

A re-dispatch of `v0.1.1` would not have helped: GitHub runs the workflow file from the
tag's own commit, so it would have re-executed the broken version. Moving the tag onto
the fix is exactly what immutability forbids, so the project version becomes **0.1.2**
and `v0.1.2` is tagged on the merge of the fix. Two tags now exist that name verified,
unreleased commits (`v0.1.0`, `v0.1.1`); they are kept as the honest record of what
failed, not deleted or re-pointed. `v0.1.2` is the same situation (see the third run
below), so the released version is **0.1.3**. A lesson worth keeping: a tag executes
the workflow *as of that commit*, so a broken publisher always costs one more version
rather than a re-run.

## Third release run (tag v0.1.2, run 49101962782)

`verify` passed again and the checksum step failed again with only `exit code 1`. The
`::error::` annotation the gate now emits was never reached, and the step ran far longer
than a 4 MB hash needs, so this was not a digest mismatch — the publisher itself was the
unreliable part. Two Windows-only attempts (missing `python3` shim, then CRLF-corrupted
step outputs) had already produced two unusable tags; guessing at Windows shell semantics
without being able to run PowerShell here was not going to converge.

**Decision: the publisher no longer runs on Windows.** It only downloads, hashes and
uploads files, so `publish` is now `ubuntu-latest` with `shell: bash`. That removes the
`python3` shim, the output-file CRLF, PowerShell splatting and encoding issues in one
change, and leaves a script this environment can actually execute:

- valid assets → exits 0 and prints the published manifest;
- corrupted asset → `::error::Checksum verification failed: …` plus the file listing;
- missing `SHA256SUMS.txt` → same annotation, never a silent pass.
- All three paths were run here with `bash -e` against a CRLF manifest produced the way
  `package.ps1` writes one.

The Windows-specific handling (`Resolve the Python interpreter`, LF-only output writing,
`--dir/--files` hashing, `::error::` annotations) is removed with it, and
`tests/test_release_policy.py` now asserts the publisher stays on Linux, uses no
PowerShell and performs no file-based handoff.

## The release that shipped (tag v0.1.3, run 49103859440)

Every step succeeded, end to end, on real infrastructure:

- `verify`: tag/version match, `Merge pull request #16` merge commit on `main`, and the
  `Quality` push run `49102930228` (run 55) selected for that SHA.
- `publish` (`ubuntu-latest`): artifact downloaded from that run, checksums verified, notes
  rendered, release created.
- Published: <https://github.com/carlaparlor/simplicity/releases/tag/v0.1.3> — `target`
  `236e2e5d…` (the merge commit), assets `Simplicity-Setup.exe` (3,217,808 B),
  `Simplicity-Portable.zip` (1,835,807 B) and `SHA256SUMS.txt` (179 B), authored by
  `github-actions[bot]`, not a draft or prerelease.
- GitHub's own recorded asset digests are present for every asset
  (`sha256:883b6397…` Setup, `sha256:12850d5…` Portable, `sha256:433147c…` sums), so a
  downloader can check both the manifest and the platform-reported digest.
- The published notes open with the commit and the Required-gates run they came from, and
  close with the mandatory unsigned/SmartScreen, unresolved-rights, editing-shell and
  Windows-x64-only limits.

`v0.1.0`, `v0.1.1` and `v0.1.2` remain on record as tags of verified commits whose release
jobs failed. Only `v0.1.3` has a release.

## What the four attempts cost and taught

1. `v0.1.0` — `python3` does not exist on `windows-2022`.
2. `v0.1.1` — PowerShell's CRLF line endings corrupted an output value read back from
   `$GITHUB_OUTPUT`.
3. `v0.1.2` — the checksum step failed with only "exit code 1" and never reached the new
   `::error::` annotation; the step took far longer than hashing 5 MB needs.
4. `v0.1.3` — Linux publisher; all steps green on the first try.

The durable lesson: a workflow that only moves bytes belongs on the shell this project can
execute and test locally. Every Windows-shell step here was unverifiable from the
development environment, and each one cost a version. Two further rules are now enforced by
tests: the publisher stays on `ubuntu-latest` without PowerShell, and a tag can never be
moved to fix a broken publisher — the fix is always a new version.

## Known limitations / not verified here

- `.github/workflows/release.yml` has never run on GitHub. The first tagged release is
  its first real execution; the artifact name, retention window and API fields it
  depends on are asserted by tests but not proven end-to-end.
- The Windows app, installer and lifecycle gates still need CI on the PR head; this
  record is not evidence for them.
- Artifact retention on the Quality run is 14 days, so a tag must be created well
  inside that window. After it expires the release cannot be built from that run and
  fails closed — the fix is a new merge and a new tag, not a rebuild.
- Releases are unsigned. SmartScreen can warn or block, and a checksum proves
  integrity, not publisher identity. Commercial JUCE/font rights remain unresolved;
  publishing previews is **not** a commercial release and does not settle them.
- Branch protection is still not applied server-side, so "merged through review" is
  only as strong as the owner's process plus the `Merge pull request #` subject check.
