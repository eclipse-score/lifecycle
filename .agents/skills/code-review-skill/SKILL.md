---
name: code-review-skill
description: >-
  Review checklist for lifecycle changes (Launch Manager, Health Monitor, configuration, docs).
  Use when reviewing a branch, pull request, or diff in this repository.
---

# Code Review Skill

## Steps

1. **Scope**: determine the change under review.
   Default base is the merge base with upstream: `git fetch score main && git diff $(git merge-base HEAD score/main)` (`score` is the `eclipse-score/lifecycle` remote).
   For a pull request, read its description with `GH_PAGER= gh pr view <N> -R eclipse-score/lifecycle` and its diff with `GH_PAGER= gh pr diff <N> -R eclipse-score/lifecycle`.
   The step is complete when every changed file is listed and the intent of the change is known.
2. **Context**: read enough of the surrounding code of every changed function to judge it, including callers of changed interfaces.
3. **Rules**: read the coding skill ([`../coding-skill/SKILL.md`](../coding-skill/SKILL.md)) and check the change against every rule in it.
4. **Checklist**: answer every item of [Checklist](#checklist) for the change.
   An item that does not apply is answered with "not applicable" and a reason, e.g. "no configuration change".
5. **Report**: write the findings as described in [Report](#report).
   The review is complete when every checklist item has an answer and every finding names a location, the violated rule, and a concrete fix.

Report only; change code only when the user asks for fixes.

## Checklist

### Safety

- **Async-signal safety**: code executed in the child between `fork()` and `execve()`, and in signal handlers, calls only async-signal-safe functions: no allocation, no locks, no `LM_LOG_*`/`score/mw/log`, no `std::string`.
  Trace every function called on that path, not only the direct calls in the changed lines.
- **Static memory**: no dynamic allocation after initialization, including hidden allocations (see the coding skill, Memory).
  For the Launch Manager this means nothing reachable from `ProcessGroupManager::run()`; for the Health Monitor, nothing after supervision has started.
- **EINTR**: every system call that can block and fail with `EINTR` is retried, or a comment explains why it cannot be interrupted.
- **Error handling**: every returned error and system call result is handled; `errno` is read directly after the failing call.
- **Concurrency**: shared state is protected, lock order is consistent, no unknown code runs under a lock, and object lifetimes outlive the threads and callbacks that use them.
- **Safety analysis**: a change to a safety mechanism, a failure reaction, or a timing assumption is reflected in the FMEA and DFA (`docs/features/lifecycle/safety_analysis/`, `score/<component>/docs/safety_analysis/`).

### Compatibility

- **Configuration schema**: a change to the user JSON configuration that makes valid files invalid or changes their meaning bumps `schema_version` (see the coding skill, Configuration).
  Compare the schema diff against the previous version: removed or renamed keys, new required keys, narrowed ranges, and changed defaults are incompatible.
- **Public API**: a changed public C++ or Rust API of the Launch Manager client libraries or the Health Monitor is either compatible, or deprecated first, or announced as breaking in the release notes with upgrade instructions.

### Performance

Flag changes that introduce a bottleneck on a runtime path, and estimate the effect:

- Work that scales with the number of components or processes inside a loop over them (quadratic behavior during a Run Target switch).
- Blocking calls, sleeps, or polling on the Launch Manager worker threads or the Health Monitor worker cycle.
- System calls or allocations added to a periodic path, such as the Health Monitor evaluation cycle or alive supervision.
- Lock contention: a lock held across I/O, a system call, or a wait.

### Logging

- Info, warning, and error messages use the glossary terms consistently and are understandable to an integrator without the source code (see the coding skill, Logging).
- Each message names the affected component, Run Target, or process, and an error is logged once where it is handled.

### Documentation

- **Comments**: comments in and around the changed code still describe what the code does.
- **Detailed design**: `score/<component>/docs/detailed_design/` matches the changed classes, sequences, and state machines.
- **Architecture**: the component architecture (`score/<component>/docs/architecture/`) and the feature architecture (`docs/features/lifecycle/architecture/`) match changed interfaces, components, and interactions.
- **User documentation**: configuration documentation, examples, and the config mapping script match configuration changes.
- **Release notes**: a user-visible change has an entry in `docs/release/upcoming.rst` (see the release-notes skill).

### Requirements and tests

- New or changed behavior is covered by a requirement, and requirement changes follow the requirements-management skill.
- New behavior and bug fixes have tests; a bug fix has a test that fails without the fix.
- Test-to-requirement links are correct (see the requirements-management skill, `test-to-requirement-linking.md`).

## Report

Group the findings by severity:

| Severity | Meaning |
|----------|---------|
| **Blocker** | Violates a safety rule, breaks behavior or compatibility, or misses a required schema bump, test, or document update |
| **Should fix** | Violates a coding rule or the C++ Core Guidelines, or leaves documentation or comments stale |
| **Suggestion** | Improves readability or design; the change is acceptable without it |

For each finding give `file:line`, the rule or checklist item, what is wrong, and the concrete fix.
Apply Clean Code pragmatically: a design choice that is reasonable in context, such as a four-parameter function without a natural grouping, is not a finding.
End with the checklist items and their answers, so the reader sees what was checked.
