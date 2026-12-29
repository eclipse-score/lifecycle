---
name: coding-skill
description: >-
  Coding rules for the lifecycle C++ and Rust code under score/.
  Use when writing or modifying Launch Manager or Health Monitor code or its unit tests.
---

# Coding Skill

These rules apply to production and test code under `score/`.
The code review skill checks the same rules, so they are the bar a change is measured against.

## Steps

1. Read the code around the change and the component's detailed design (`score/<component>/docs/detailed_design/`) before editing.
2. Write the change following every rule in [Rules](#rules).
3. Build and test the affected targets, see [Build, test, format](#build-test-format).
4. Update in the same change what the code change made stale: comments, detailed design, architecture, configuration documentation and schema, requirements, and `docs/release/upcoming.rst` (see the release-notes skill).
5. The task is complete when the affected targets build and their tests pass on `x86_64-linux`, `bazel run //:format.fix` leaves no diff, and every artifact from step 4 matches the new behavior.

## Rules

### Order of precedence

1. Safety rules in this file ([Memory](#memory), [Processes and signals](#processes-and-signals), [Error handling](#error-handling)).
2. Conventions of the component being changed, as enforced by `.clang-format` and `.clang-tidy`.
3. The [C++ Core Guidelines](https://isocpp.github.io/CppCoreGuidelines/CppCoreGuidelines).
4. Clean Code principles, applied pragmatically (see [Design](#design)).

The C++ standard is C++17.
Code compiles without warnings on Linux and QNX 8.0, x86_64 and AArch64.

### Design

- **Single responsibility**: a class or function has one reason to change.
  Split it when it mixes concerns, for example parsing configuration and starting processes.
- **Dependency injection**: pass collaborators, especially OS access, clocks, and IPC, into the constructor as interfaces, so unit tests can replace them with mocks.
  The Launch Manager OSAL (`score/launch_manager/src/daemon/src/osal/`) is the model.
- **Composition over inheritance**: inherit to implement an interface; compose to reuse behavior.
- **Interface segregation**: keep interfaces small and focused on one client's needs.
- **Open/closed and Liskov substitution**: an implementation of an interface honors the interface's contract, including its error behavior.
- **Pragmatism**: Clean Code is a guide, not a target.
  A function with four parameters is fine when the parameters are independent and no natural grouping exists; introduce a parameter struct only when the values belong together.
  A longer function that reads top to bottom is better than one split into fragments that each make sense only in context.
  Prefer the simplest design that meets the requirement over abstractions for hypothetical needs.

### C++ Core Guidelines

Apply all of the guidelines; these are the ones that matter most in this code base:

- **Resources**: manage every resource with RAII (R.1), never with naked `new`/`delete` (R.11); use `std::unique_ptr` for ownership (R.20) and `std::shared_ptr` only for genuinely shared ownership (R.21).
  Wrap file descriptors and other OS handles in an owning type.
- **Classes**: follow the rule of zero, or define all five special members (C.20, C.21); give a polymorphic base class a public virtual or protected non-virtual destructor (C.35); mark overrides `override` or `final` (C.128).
- **Functions**: pass cheap types by value and others by `const&` (F.16); return values rather than output parameters (F.20); mark functions `noexcept` when they cannot fail (F.6).
- **Expressions**: initialize every object (ES.20); avoid narrowing conversions (ES.46); use named casts, never C-style casts (ES.48, ES.49); avoid magic numbers (ES.45).
- **Constness**: make objects and member functions `const` by default (Con.1, Con.2); use `constexpr` for values known at compile time (Con.5).
- **Enumerations**: use `enum class` (Enum.3).
- **Concurrency**: hold locks with `std::lock_guard` or `std::unique_lock` (CP.20); wait on a condition variable with a predicate (CP.42); keep critical sections short and call no unknown code while holding a lock (CP.43, CP.22).
- **Interfaces**: make interfaces precise and strongly typed (I.4); prefer `score::cpp::span` or a typed range over pointer plus length (I.13).

The Core Guidelines' error-handling section (E) assumes exceptions; this repository replaces it with [Error handling](#error-handling).

### Baselibs first

Prefer a `@score_baselibs` facility over the standard library or raw POSIX when one exists:

| Need | Use | Instead of |
|------|-----|------------|
| Error return | `score::Result<T>`, `score::ResultBlank`, `score::MakeUnexpected` | exceptions, `bool` + output parameter, error integers |
| C++20+ facilities in C++17 | `score::cpp::span`, `score::cpp::jthread`, `score::cpp::stop_token`, `score::cpp::expected` (`score/language/futurecpp`) | hand-written backports |
| OS calls | `score/os` wrappers, or the Launch Manager OSAL in `score/launch_manager/src/daemon/src/osal/` | direct POSIX calls in component logic |
| Filesystem | `score/filesystem` | `<filesystem>` |
| Logging | `LM_LOG_*` macros in the Launch Manager, `score/mw/log` elsewhere | `std::cout`, `printf` |
| JSON | `score/json` | other JSON libraries |
| Interruptible waiting | `score/concurrency:interruptible_wait` | ad-hoc sleep loops |

Check `@score_baselibs` for an existing facility before writing a utility.
A new external dependency needs the user's approval.

### Error handling

- Return failures as `score::Result<T>` with an error code from the component's error domain; mark functions returning a result `[[nodiscard]]`.
- C++ exceptions are not used; code that can only fail by exception, e.g. allocation, does so only during initialization.
- Handle every returned error: propagate it, recover from it, or log it and act on it.
  Discard a result only with `static_cast<void>(...)` and a comment saying why ignoring it is safe.
- Check the return value of every system call and evaluate `errno` immediately after the failing call, before any other call can overwrite it.
- Use assertions (`SCORE_LANGUAGE_FUTURECPP_ASSERT_*`) for programming errors and violated invariants, not for runtime conditions such as invalid configuration or a failed system call.
- Rust: return `Result` for failures that can occur at runtime; use `expect()` only for an invariant the surrounding code guarantees, with a message stating that invariant.

### Memory

- No dynamic memory allocation after initialization.
  - Launch Manager: initialization ends when `ProcessGroupManager::initialize()` has returned successfully (see `score/launch_manager/src/daemon/src/run.cpp`); `run()` and everything it calls allocate nothing.
    Reserve capacity and build containers during initialization; `InitOnlyResource` (`common/init_only_resource.hpp`) enforces this for `std::pmr` containers.
  - Health Monitor: no allocation after supervision has started (`comp_req__health_monitor__static_memory`).
- Hidden allocations count: `std::string` concatenation, `std::function` with large captures, `std::vector::push_back` beyond capacity, `std::make_shared`, and logging that formats into a growing buffer.
- Bound every container that grows at runtime by a configured or compile-time limit.

### Processes and signals

- Between `fork()` and `execve()` in the child, and in signal handlers, call only async-signal-safe functions (see `man 7 signal-safety`).
  No heap allocation, no locks, no `LM_LOG_*` or `score/mw/log`, no `std::string`; use `signal_safe_log` (`common/signal_safe_log.hpp`) for diagnostics and `osal::sysexit()` (which calls `std::_Exit()`) to leave the child.
- Retry a system call that can fail with `EINTR` in a loop, as in `run.cpp`'s `reserveFD()`, unless the call cannot block; then add a comment that no retry is needed.
- Close or mark `FD_CLOEXEC` every file descriptor that a child process must not inherit.

### Logging

- Write log messages for an integrator who knows the configuration, not the source code.
  Use the glossary terms (`Launch Manager`, `Health Monitor`, `Run Target`, `Component`, ...) exactly as defined in the lifecycle glossary (`docs/features/lifecycle/glossary_detailed.rst` and `features/lifecycle/glossary.rst` in `score_platform`), and name the affected component, Run Target, or process.
- Choose the level by audience: `Info` for state changes an integrator expects to see, `Warn` for recoverable anomalies, `Error` for failures, `Debug` for developer detail.
- Log an error once, where it is handled, not at every level it passes through.

### Configuration

- A change to the user JSON configuration that makes previously valid files invalid or changes their meaning bumps `schema_version` in the schema (`score/launch_manager/src/daemon/src/configuration/config_schema/launch_manager.schema.json`, `score/health_monitor/configuration/health_monitor_config_schema.json`) and in the loader that checks it.
- Update the configuration documentation (`score/launch_manager/docs/product_documentation/configuration.rst`), the examples, and the config mapping script `scripts/config_mapping/lifecycle_config.py` together with the schema.

### Readability and comments

- Choose names that say what a thing is or does, in the domain's vocabulary; a reader understands a function's purpose from its name and parameters.
- Document every public class, function, and non-obvious member with a Doxygen comment (`/// @brief`, `@param`, `@return`, `@details` where needed).
- Comment the **why**: the reason for a design choice, a constraint, a platform difference, or a non-obvious ordering requirement.
  Leave self-explanatory code uncommented.
- Keep comments true: when code changes, update or delete every comment that describes it.

### Tests

- Every behavior change comes with unit tests; every bug fix comes with a test that fails without the fix.
- Unit tests use GoogleTest and GoogleMock; they are colocated with the source and named like their neighbors: `*_UT.cpp` in the Launch Manager, `*_test.cpp` in the Health Monitor.
- Link tests to requirements following the requirements-management skill.
- Test through the public interface and replace OS access with mocks of the injected interfaces.

## Build, test, format

```bash
bazel build --config=x86_64-linux //score/...
bazel test --config=x86_64-linux //score/...                    # unit tests
bazel test --config=x86_64-linux //tests/integration/<name>     # one integration test, runs in Docker
bazel run //:format.fix                                         # C++, Rust, Python, Starlark, YAML
cargo clippy --all-features --all-targets --workspace -- -D warnings
```

Narrow `//score/...` to the affected package while iterating.
QNX configurations (`--config=x86_64-qnx`, `--config=arm64-qnx`) need SDP credentials, see `README.md`; ask before relying on them.
