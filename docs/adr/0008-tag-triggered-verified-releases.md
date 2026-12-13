# ADR 0008: Tag-triggered releases of already-verified builds

- Status: accepted
- Date: 2026-12-13
- Supersedes the "public releases are not automated" clause of ADR 0002 and the
  matching rule in `AGENTS.md`. Keeps ADR 0002's Windows-only, per-user, low-friction
  delivery and its licensing hold on *commercial* distribution.

## Context

ADR 0002 deliberately stopped at prepared, non-published artifacts because commercial
JUCE licensing and code signing were unresolved. That was the right call for an early
shell, but it left the only delivery path as "open a CI run and download a 14-day
artifact", which needs a GitHub login, a specific successful run, and manual
extraction of a ZIP to reach an installer.

The owner's decision on 2026-12-13: the Windows application should reach the Releases
page once the work is reviewed, merged and gate-passing. The risks that ADR 0002 was
guarding against are (a) shipping untested code, (b) implying licensing/signing is
settled, and (c) publishing something a human never approved. A tag-triggered release
can respect all three if the release job is *verification only*.

## Decision

- **A tag is a request, not an authority.** `.github/workflows/release.yml` runs on
  `v*` tags (and manual redispatch of an existing tag) with `contents: read` by
  default. Every check fails closed:
  1. the tag must be `vMAJOR.MINOR.PATCH` and equal `project(simplicity VERSION …)`;
  2. the commit must be an ancestor of `main` **and** its subject must begin
     `Merge pull request #`, so tagged code is exactly what a reviewed PR delivered;
  3. a successful `Quality` **push** run must exist for that exact commit — PR runs
     built the contributor's branch and never qualify;
  4. the downloaded `SHA256SUMS.txt` must match the downloaded assets, with no
     missing, extra or duplicate entries;
  5. the release must not already exist.
- **Reuse, never rebuild.** The publish job downloads the
  `Simplicity-Windows-x64-development` artifact from the verified run, so the bytes
  users download are the bytes the installer/portable lifecycle tests already
  installed, launched and uninstalled. A second build would be a second, unverified
  artifact.
- **Releases are immutable.** No `--clobber` uploads, no force-moving a tag, no
  deleting and recreating a release. A mistake gets a new version.
- **Notes are generated from `docs/changes/`** and always carry the unsigned-build,
  unresolved-licensing, editing-shell and Windows-x64-only limits. A release never
  reads as a commercial, signed or audited product.
- **Least privilege.** Only the publish job gets `contents: write`; actions are pinned
  to commit SHAs like the rest of the repository.
- **A version bump is metadata, not a policy change.** The change-evidence gate used to
  treat any edit to `CMakeLists.txt` as an architecture decision, so every release bump
  failed `Required gates` for a missing ADR and new policy tests. A diff that touches
  only `project(simplicity VERSION x.y.z)` now requires a change record and nothing
  more; any other edit to that file is still a policy change. Without this, the release
  procedure this ADR defines could not be followed at all.
- **A failed release keeps its tag.** If publishing fails after the tag push, the tag
  stays where it is (it names a genuinely verified commit) and the fix ships as a new
  version, because releases and tags are immutable here. Nothing is deleted or
  force-moved to hide a failure.

## Consequences and alternatives

A tag can now publish. That is the point, and the mitigation is that the tag cannot
publish anything a human did not merge or that `Required gates` did not test. The
release workflow depends on the Quality workflow's artifact name and on the
`Merge pull request #` commit convention; both are asserted in
`tests/test_release_policy.py` so a rename breaks a test rather than silently shipping.

Alternatives rejected:

- *Release from `main` on every push.* Every merge would become a public download with
  no human version decision, and version bumps could not gate it.
- *Rebuild inside the release workflow.* Simplest YAML, but it distributes an artifact
  that no gate ever installed or launched.
- *Keep artifact-only delivery.* Still requires a login and finds the right run by
  hand; it is not a usable distribution channel for a Windows desktop app.

Unsigned-preview friction is unchanged and is stated on every download: SmartScreen
can warn or block, and a checksum proves integrity, not publisher identity. Code
signing and any paid/commercial channel still need a separate owner decision with a
signing identity and cleared JUCE/font rights. Publishing to Releases therefore does
**not** mean the project is commercially licensed.
