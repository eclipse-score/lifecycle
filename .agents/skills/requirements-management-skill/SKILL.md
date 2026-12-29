---
name: requirements-management-skill
description: >-
  Requirements traceability for the lifecycle Sphinx-Needs.
  Use when authoring or reviewing comp_req/aou_req requirements of the Launch Manager or Health Monitor, looking up feat_req__lifecycle__ or stkh_req needs, linking C++/Rust/Python tests to requirements, or checking whether a feature requirement is fully verified.
---

# Requirements Management Skill

## Routes

### Author or edit `comp_req` / `aou_req`

1. Edit the component's requirement file from [Directory Structure](#directory-structure).
2. Use a stable lower-snake-case ID with the component prefix from [Requirement Types, Traceability & Naming](#requirement-types-traceability--naming), for example `comp_req__launch_man__<short_name>` or `comp_req__health_monitor__<short_name>`.
3. Write the body following [Requirement Wording](#requirement-wording); split non-atomic requirements into separate needs.
4. Set every required attribute from [Requirement Attributes](#requirement-attributes), including `:version:`.
5. Pin every `:derived_from:` and `:covers:` target as `<target_id>[version==N]`.
6. Check that each linked target exists and that the pinned version matches the authoritative need data (see [Look up `feat_req` / `stkh_req`](#look-up-feat_req--stkh_req)).
7. Validate with `bazel run //:docs_check`; the route is complete when the docs check reports no metamodel, link, or schema error caused by the change.

### Review `comp_req` / `aou_req`

1. Read the component's inspection checklist, `score/<component>/docs/requirements/chklst_req_inspection.rst`.
2. Check each new or changed requirement against every checklist item and report findings by item ID, e.g. `REQ_02_03`.
   Leave the checklist file itself unchanged; filling it in is the human inspector's job.
3. The route is complete when every checklist item is answered for every requirement under review.

### Look up `feat_req` / `stkh_req`

1. Feature and stakeholder requirements are not authored in this repository; they come from the `score_platform` Bazel module.
2. Locate the Bazel output base with `bazel info output_base`.
3. Read the lifecycle feature requirements in `external/score_platform+/docs/features/lifecycle/requirements/index.rst` and stakeholder requirements in `external/score_platform+/docs/requirements/stakeholder/index.rst`.
   If `external/score_platform+` is missing, run `bazel run //:docs` once to fetch it.
4. For process-level needs such as `wp__requirements_comp`, read the sources under `external/score_process_description+/process/`.
5. The route is complete when each referenced need ID, version, safety level, and upstream trace is accounted for.

### Link tests to requirements

1. Read [`test-to-requirement-linking.md`](test-to-requirement-linking.md) for linking scope, metadata rules, and review criteria.
2. Link each in-scope test to the requirement it verifies, following the per-language rules there.
3. The route is complete when every touched test satisfies the scope rules in [`test-to-requirement-linking.md`](test-to-requirement-linking.md) and the documentation build reports no unresolved links.

### Check feature requirement verification

A `feat_req__lifecycle__...` is verified through its component requirements, not through tests that link it directly.
The rule is implemented in `docs/feat_req_verification_table.py` and rendered on the module verification report page:

| Feature requirement state | Condition |
|---------------------------|-----------|
| verified | It has at least one derived `comp_req`, and every derived `comp_req` has at least one `FullyVerifies` test |
| partly verified | Its derived `comp_req`s have mixed states, or all of them are only partially verified |
| not verified | It has no derived `comp_req`, or no derived `comp_req` has any verifying test |

Only valid `feat_req`s satisfied by `feat__lifecycle` are evaluated.
A test linking a `feat_req` directly does not change its state.

1. Run `bazel run //:docs`; it writes `_build/needs.json`.
2. For each `feat_req` in scope, collect its `derived_from_back` entries of type `comp_req`, and for each of those read `fully_verifies_back` and `partially_verifies_back`.
3. Classify each `feat_req` with the table above.
4. For each `feat_req` that is not verified, name the gap: a missing `comp_req`, or the `comp_req`s without a `FullyVerifies` test.
5. The route is complete when every `feat_req` in scope has a state and every non-verified one has a named gap.

## Requirement Types, Traceability & Naming

Traceability runs `stkh_req --derived_from-> feat_req --derived_from-> comp_req`.
`stkh_req` and `feat_req` are external; `comp_req` and `aou_req` are authored here.
`aou_req` has no `derived_from` because it is an assumption, not a derived requirement.

| Type | `:id:` pattern | Origin | Traceability |
|------|----------------|--------|--------------|
| Stakeholder (`stkh_req`) | `stkh_req__<area>__...` | External (`score_platform`) | Root |
| Feature (`feat_req`) | `feat_req__lifecycle__<name>` | External (`score_platform`) | `derived_from` >=1 `stkh_req`; `satisfied_by` `feat__lifecycle` |
| Component (`comp_req`), Launch Manager | `comp_req__launch_man__<name>` | **Authored here** | `derived_from` >=1 `feat_req`; `satisfied_by` `comp__lifecycle_launch_manager` |
| Component (`comp_req`), Health Monitor | `comp_req__health_monitor__<name>` | **Authored here** | `derived_from` >=1 `feat_req`; `satisfied_by` `comp__health_monitor` |
| Assumption of Use (`aou_req`) | `aou_req__launch_manager__<name>` or `aou_req__health_monitor__<name>` | **Authored here** | No `derived_from`; linked to by a requirement via `covers` |

Note that the Launch Manager `comp_req` prefix is `launch_man`, while its `aou_req` prefix is `launch_manager`.

Other IDs: requirements documents `doc__launch_manager_requirements` and `doc__health_monitor_requirements`.

- The directive title is a short noun phrase; put `shall`, `must`, `will`, and other normative wording in the body.
- Use `:status: invalid` with a TODO instead of linking to a `feat_req` that does not exist yet.
- Do not rename an existing `:id:` casually; tests, downstream links, and `:need:` references depend on it.

## Requirement Wording

- Follow the formulation template `gd_temp__req_formulation`, defined in `external/score_process_description+/process/process_areas/requirements_engineering/guidance/requirements_templates.rst` under the Bazel output base.
- Name the actor with its glossary term, e.g. ``The :term:`Launch Manager` shall ...``.
- Keep each requirement atomic (checklist item `REQ_02_03`): it states one behavior that one positive test case can verify.
- Split a body that joins independent behaviors with "and" / "or", enumerates several capabilities, or contains a bullet list of features into one need per behavior, each with its own ID.
- Keep a requirement non-atomic only when splitting would make it harder to understand.

## Requirement Attributes

### Authored need attributes

| Option | Required | Values / Notes |
|--------|----------|----------------|
| directive title | Yes | Short noun phrase, no `shall` / `must` / `will` |
| `:id:` | Yes | Stable ID matching the need type pattern |
| `:reqtype:` | Yes | `Functional` \| `Interface` \| `Process` \| `Non-Functional` |
| `:safety:` | Yes | `QM` \| `ASIL_B` |
| `:security:` | Yes | `YES` \| `NO` |
| `:status:` | Yes | `valid` \| `valid_inspected` \| `invalid`; see [Requirement Status](#requirement-status) |
| `:version:` | Yes | Whole number, starting at `1`; see [Need Versioning](#need-versioning) |
| body (content) | Yes | Normative text for `comp_req`; integrator/user assumption for `aou_req` |

### `comp_req`-only attributes

| Option | Required | Values / Notes |
|--------|----------|----------------|
| `:derived_from:` | Yes | Comma-separated `feat_req__lifecycle__...` IDs, **each version-pinned** as `feat_req__...[version==N]` |
| `:satisfied_by:` | Recommended | `comp__lifecycle_launch_manager` or `comp__health_monitor`; existing requirements leave it unpinned, follow the surrounding file |
| `:covers:` | Optional | `aou_req__...[version==N]` this requirement covers |
| `:valid_from:` | Optional | First release in which the requirement applies, e.g. `v1.0.0` |
| `:tags:` | Optional | Comma-separated tags |

`aou_req` has no type-specific required attributes and no `:derived_from:` link.

## Safety Classification (ASIL)

`safety` is either `QM` or `ASIL_B`.
A `QM` requirement may not be `derived_from` an `ASIL_B` requirement; re-check the chain whenever you change safety.

## Material Changes

A change is material if it changes any of the following:

- The meaning of the need's body.
- Its safety classification.
- Its security classification.
- What a link traces to.

Non-material changes preserve all of these.
Examples include typo and formatting fixes, title-only or version-only changes, and retargeting a link to a renamed or re-versioned need without changing what it traces to.

## Need Versioning

Bump a need's `:version:` only for a [material change](#material-changes).
For non-material changes, keep the version so existing pins stay valid and downstream needs require no edits.

Link values are written as `<target_id>[version==N]`, where `N` is the current version of the target need:

```rst
:derived_from: feat_req__lifecycle__launch_support[version==1],
               feat_req__lifecycle__process_ordering[version==1]
```

- For comma-separated links, pin each ID individually.
- On unresolved-link failures, check the target version as well as the target ID.

## Requirement Status

- `valid`: the requirement is in force but has not passed a requirements inspection.
  Use it for every new requirement.
- `valid_inspected`: the requirement passed a human requirements inspection according to the S-CORE process, and the human inspector filled out the inspection checklist.
  An automated or AI-assisted review or a successful documentation build does not replace the human inspection or justify setting this status.
- `invalid`: the requirement is not in force, for example while its `feat_req` does not exist yet.

After a [material change](#material-changes), reset `valid_inspected` to `valid` because a new human inspection is required.
For non-material changes, preserve the status.

## Directory Structure

```
score/<component>/docs/              # <component> is launch_manager or health_monitor
├── requirements/requirements.rst          # comp_req
├── requirements/chklst_req_inspection.rst # inspection checklist
├── safety_analysis/aou_requirements.rst   # safety aou_req
├── security_analysis/aou_requirements.rst # security aou_req
├── architecture/                          # component architecture
└── detailed_design/
docs/features/lifecycle/              # feature architecture and safety analysis (no feature requirements)
tests/integration/                    # Python integration tests
```

Some `aou_requirements.rst` files still hold template placeholders such as `aou_req__mod_temp_component_name__...`; leave them as they are unless the task is to replace them.

Each requirement file opens with a `.. document::` need, then groups its directives under local headings.

## Building & Validating

```bash
bazel run //:docs_check   # Sphinx-Needs consistency checks only
bazel run //:docs         # Checks plus HTML build, output at _build/index.html and _build/needs.json
```

A build failure reporting a missing/invalid option, an unknown link target, or a broken reference means a requirement violates the metamodel and must be fixed.

If validation behaves unexpectedly, inspect the authoritative metamodel at `external/score_docs_as_code+/src/extensions/score_metamodel/metamodel.yaml` under the Bazel output base.
