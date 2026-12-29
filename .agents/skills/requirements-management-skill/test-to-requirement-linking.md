# Test-to-Requirement Linking

Use this reference when linking, migrating, or reviewing tests against lifecycle requirements.

## Scope

This reference covers C++ gtest unit tests under `score/`, Rust tests under `score/health_monitor/src/rust/`, and Python integration tests under `tests/integration/`.
Python unit tests of tooling, e.g. under `scripts/`, are out of scope.

| Test kind | May link | Notes |
|-----------|----------|-------|
| C++ / Rust unit test | `comp_req__launch_man__...`, `comp_req__health_monitor__...` | Links to the `comp_req` of the component whose code it executes |
| Python integration test (`tests/integration/`) | `comp_req__...` and `feat_req__lifecycle__...` | Exercises the real Launch Manager and Health Monitor binaries |

Tests never link `aou_req__...` or `stkh_req__...`.
A direct `feat_req` link from a test documents the test but does not count towards the feature requirement's verification state; that state comes from its `comp_req`s (see the *Check feature requirement verification* route in [`SKILL.md`](SKILL.md)).
When a test is meant to close a feature-level gap, link the `comp_req` it verifies.

A test links to a requirement only when it executes production code, asserts observable behavior, and verifies a `Functional` or `Interface` requirement.
These categories stay unlinked (no `PartiallyVerifies`, `FullyVerifies`, or verification metadata required):

- Tooling, build, CI, and example tests.
- Test-infrastructure self-tests: tests for mocks, fakes, stubs, and helpers, and tests calling external or standard-library APIs directly without component code.
- Non-functional and process requirements: they are verified by analysis and inspection.
- Production tests without a matching requirement: author a missing `Functional` or `Interface` `comp_req` first if the behavior belongs in the component specification, or leave the test unlinked with a brief rationale in the pull request.

## Routes

### Define or update a test link

1. Confirm the test is in [Scope](#scope); leave it unlinked if it is not.
2. Identify the requirement the test verifies, authoring a missing `comp_req` first when needed.
3. Decide per requirement whether the test alone verifies it (`FullyVerifies`) or contributes partial coverage (`PartiallyVerifies`).
   One test may fully verify some IDs and partially verify others; each ID appears in exactly one of the two lists.
4. Choose `TestType` and `DerivationTechnique` from [Metadata Reference](#metadata-reference).
5. Write a description that states objective, input, and expected outcome (see [Description](#description)).
6. Record the metadata using the language-specific mechanism below.
7. Run the narrow test target to confirm the test still passes, for example `bazel test --config=x86_64-linux //score/launch_manager/...` or `bazel test --config=x86_64-linux //tests/integration/<name>`.
8. Run `bazel run //:docs_check` to confirm the linked requirement IDs resolve.
   A passing test does not prove this: the properties are untyped strings that are not checked against the metamodel when the test runs, so a typoed or removed ID only surfaces in the docs build.
   The route is complete when both the test passes and the docs check reports no unresolved-link or missing-property issue for it.

### Review test linkage

Check [Scope](#scope) first for every touched test case, and accept unlinked tests covered by its exclusions.

For every linked test case:

- It records `TestType`, `DerivationTechnique`, a description, and at least one of `FullyVerifies` / `PartiallyVerifies`.
- Every linked ID exists and is allowed for the test kind by [Scope](#scope).
- `FullyVerifies` is used only when this test alone covers the requirement; otherwise use `PartiallyVerifies`.
- The assertions exercise the linked requirement's normative behavior.
- No `ASIL` or `Priority` property is recorded; safety belongs on the requirement, not the test.

## Metadata Reference

| Metadata key | Required | Meaning |
|--------------|----------|---------|
| `FullyVerifies` | At least one of `FullyVerifies` / `PartiallyVerifies` | Requirement ID(s) fully covered by this single test |
| `PartiallyVerifies` | See above | Requirement ID(s) partially covered by this test |
| `Description` | Yes, non-empty | Objective, input, expected outcome; in Python this is the test's docstring |
| `TestType` | Yes | One of the values below |
| `DerivationTechnique` | Yes | One of the values below |

`TestType` is chosen from what aspect of the test subject is being exercised:

| Use | When the test is exercising... |
|-----|--------------------------------|
| `requirements-based` | Whether the unit fulfils a specific requirement's normative statement, and does not exhibit unintended additional functionality |
| `interface-test` | Correctness of data and control passed across an interface: parameter passing, data format/encoding, protocol/sequencing, or how a communication error is handled |
| `fault-injection` | Detection and handling of a deliberately induced fault: a corrupted value, an error forced from a mocked dependency, a crashing or hanging child process, verifying a safety mechanism reacts correctly; not a plain out-of-range argument |
| `resource-usage` | Whether resource consumption, e.g. execution time, memory, stack, or file descriptors, stays within its budget, including under worst-case or exhausted conditions |

`DerivationTechnique` is chosen from how the test case was derived:

| Use | When the test is derived from... |
|-----|--------------------------------|
| `requirements-analysis` | The requirement's normative statement, both its nominal behavior and the negative behavior it implies |
| `design-analysis` | Design or architecture rather than requirement text |
| `equivalence-classes` | A representative value from a partition of valid/invalid inputs or outputs; pick this only once boundary values are ruled out |
| `boundary-values` | A value at, or one step inside/outside, a partition's edge: minimum, maximum, zero, off-by-one, first/last element, a collection of zero/one/two items, or a limit stated in the requirement text; wins over `equivalence-classes` whenever a value could be read either way |
| `fuzz-testing` | Randomized or generated inputs |
| `error-guessing` | An atypical value, combination, or timing (e.g. a signal during a run target switch) added from tester experience, lessons learned, or FMEA findings |
| `explorative-testing` | Ad-hoc manual exploration |

## Description

Keep the C++/Rust `Description` to one or two sentences.
It must state objective, input, and expected outcome without restating every value from the test body.

```text
"Check that a component which does not reach its ready state within ready_timeout_ms is reported as failed."
```

Python integration tests carry the description in the docstring, using the `Objective:` and `Expected Behaviour:` layout of the existing tests.

## C++ gtest

Use `RecordProperty`.
Put fixture-wide metadata in `SetUp()` only when the whole fixture shares the same values; keep per-test linkage and `Description` inside each test case.
Multiple IDs are one comma-separated string.

```cpp
TEST_F(ComponentTest, StopsProcessGracefully)
{
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "requirements-analysis");
    RecordProperty("FullyVerifies", "comp_req__launch_man__graceful_p_shutd");
    RecordProperty("Description", "Check that stopping a running component sends the configured stop signal and waits for exit.");

    EXPECT_EQ(/* ... */);
}
```

## Rust

Use `#[record_property("Key", "Value")]` from the `test_properties` crate on each `#[test]` function, as in baselibs.

```rust
use test_properties::record_property;

#[record_property("PartiallyVerifies", "comp_req__health_monitor__cfg_time_range")]
#[record_property("Description", "Check that a time range whose minimum exceeds its maximum is rejected with an error.")]
#[record_property("TestType", "requirements-based")]
#[record_property("DerivationTechnique", "boundary-values")]
#[test]
fn given_min_above_max_when_from_range_then_returns_error() {
    assert!(/* ... */);
}
```

No Rust test is linked yet, and `test_properties` is not yet a dependency of this repository.
Before linking the first Rust test, ask the user whether to add the crate; do not invent a substitute.
In-crate `#[cfg(test)]` unit tests map to unit testing; tests under a crate's `tests/` directory map to component integration testing.

## Python integration tests

Use `add_test_properties` from `attribute_plugin` (provided by `score_tooling`).
The decorator rejects a test without a docstring.

```python
from attribute_plugin import add_test_properties


@add_test_properties(
    fully_verifies=["comp_req__launch_man__multi_start_support"],
    partially_verifies=["feat_req__lifecycle__running_processes"],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
def test_multi_start(target, setup_test, assert_test_results, remote_test_dir):
    """
    Objective: Verifies that the launch manager can launch the same executable concurrently for multiple components.

    Expected Behaviour: All three processes run at the same time and the Run Target is activated.
    """
```
