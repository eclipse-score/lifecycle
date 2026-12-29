---
name: release-notes-skill
description: >-
  Maintain the lifecycle release notes in docs/release/.
  Use when a change is user-visible and needs an entry in upcoming.rst, when checking upcoming.rst against the PRs merged since the last release, or when preparing release_note_v_X_Y_Z.rst for a new release.
---

# Release Notes

Release notes are RST files in `docs/release/`:

- `upcoming.rst` collects the changes merged since the last release.
  Each user-visible PR adds its own entry there.
- `release_note_v_X_Y_Z.rst` is the frozen note of release `vX.Y.Z`, listed in the toctree of `index.rst`.
- The `Release` GitHub workflow (`.github/workflows/release.yml`) picks the `release_note_v_*.rst` with the highest version, converts everything after its title line to Markdown with Pandoc, and uses it as the body of the draft GitHub release.
  The note must therefore be merged before the workflow runs.

## Routes

### Add an entry for a change

1. Decide whether the change is notable using [Classifying changes](#classifying-changes-notable-vs-skip); if it is skipped, the route is complete with no edit.
2. Add a bullet to the matching section of `upcoming.rst`, replacing the section's `- None` placeholder if present.
3. When the change requires users to act (a breaking change, a removal, a deprecation, a new `schema_version`), add a bullet under `Upgrade Instructions` that says exactly what to change.
4. When the change bumps the Launch Manager or Health Monitor configuration `schema_version`, state the old and new value in `Upgrade Instructions`, following the existing entries.
5. The route is complete when every user-visible effect of the change is described in `upcoming.rst` and every required user action has an upgrade instruction.

### Verify `upcoming.rst`

1. Find the previous release tag with `git tag --sort=-creatordate | head -1` and fetch the upstream state with `git fetch score main --tags` (`score` is the `eclipse-score/lifecycle` remote).
2. List the merged PRs with `git log --first-parent --format='%h %s' <tag>..score/main`; the PR number is the `(#N)` suffix of each subject.
3. Classify every PR using [Classifying changes](#classifying-changes-notable-vs-skip).
   For a PR whose subject does not support a precise statement, read its body with `GH_PAGER= gh pr view <N> -R eclipse-score/lifecycle --json title,body,url` or its diff with `git show <hash>`.
4. Report each notable PR without an entry, each entry that is inaccurate or no longer true (e.g. reverted later), and each missing upgrade instruction, with the PR number and a proposed bullet.
5. The route is complete when every PR in the range is classified and every entry in `upcoming.rst` is traced to a PR.

### Prepare the note for release `vX.Y.Z`

1. Run [Verify `upcoming.rst`](#verify-upcomingrst) first and resolve its findings.
2. Create `release_note_v_X_Y_Z.rst` from `upcoming.rst`:
   - Set the document need to `lifecycle Release Note vX.Y.Z` with `:id: doc__lifecycle_release_note_vX_Y_Z`.
   - Replace the `UPCOMING` title with `Release Note vX.Y.Z`.
   - Keep `- None` in every section without entries; keep all sections.
   - Update `Compatibility` and `Performed Verification` if the supported platforms or the verification changed.
3. Add `release_note_v_X_Y_Z` to the toctree in `index.rst`, directly below `upcoming`.
4. Reset `upcoming.rst`: move its entries out, leaving `- None` in every change section and the template text unchanged.
5. Run `bazel run //:docs_check`.
6. The route is complete when the docs check passes, the new note holds every entry from the old `upcoming.rst`, and `upcoming.rst` holds none.

For a patch release from a branch, move only the entries of the PRs in the patch release into the new note and leave the others in `upcoming.rst`.

## Classifying changes: notable vs. skip

- **Notable**: breaking API, behavior, or configuration changes; deprecations; new public features or configuration options; user-visible bug fixes; changes to supported platforms; anything that continues or completes a change a previous release note announced.
- **Skip**: CI and workflow changes, dependency bumps (authors `eclipse-score-bot` / `renovate`), test-only changes, requirements and process documentation, internal refactoring without observable effect, agent tooling, and anything that nets to zero since the previous release (e.g. a change and its revert).

## Sections of a release note

| Section | Content |
|---------|---------|
| `New Features` | New capabilities and configuration options |
| `Improvements` | Changed or extended behavior of existing capabilities |
| `Bug Fixes` | User-visible defects that were fixed |
| `Other Changes by Label` | Notable changes that fit no other section |
| `Compatibility` | Supported platforms |
| `Performed Verification` | Verification done for the release |
| `Known Issues` / `Known Vulnerabilities` | Open problems users must know about |
| `Upgrade Instructions` | Every action a user must take when updating from the previous release |

## Style rules

- Write for an integrator of the Launch Manager or Health Monitor: name the configuration key, API, or behavior they see, not the internal class that changed.
- Write configuration keys and API names as RST literals, e.g. ``launch_manager.worker_threads``.
- Link a PR as ``(see `PR #1376 <https://github.com/eclipse-score/lifecycle/pull/1376>`_)`` when it gives the reader useful detail.
- Use only plain RST: Pandoc converts the note for the GitHub release and turns Sphinx-only roles such as `:ref:`, `:term:`, and `:need:` into code literals without a link.
  For example, ``:ref:`hm_cpp_api_migration` `` in v0.12.0 appears on GitHub as the dead text `hm_cpp_api_migration`.
  Link the published page with a full URL instead.
- Put each sentence on its own line inside a bullet, indented as a continuation line.
