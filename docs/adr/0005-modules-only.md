# ADR 0005: ki is C++ modules, without headers

- Date: 2026-12-30
- Plan: Phase 0
- Requirements: REQ-KIBLD-020, REQ-KIBLD-021

## Context

With GCC, a program that includes Asio and also imports a module that includes Asio fails to link, so a module that
re-exports headers cannot be used beside them. Supporting both ways would double what is built, tested and documented.

## Decision

- **ki is written as modules and has no headers.** Applications write `import std; import ki;`.
- **`ki.asio` is the only code that includes Asio.** It exports the names ki and its examples use, and `ki` re-exports it.
- **Private code that needs tests is in modules of its own, `ki.detail.*`,** which are not installed.
- **ki's libraries are all static or all shared,** so a program holds one copy of Asio.
  On Windows, CMake exports every symbol of the DLLs.
- **Clang 21 is the supported compiler on Linux. GCC 15 is built and tested, but experimental.**
- **Asio's functions are part of the module, so that they are inlined.** With GCC this is an option, off by default. DLLs on
  Windows compile Asio once instead, because each DLL and program would otherwise have its own copy of Asio's error
  categories.

## Alternatives considered

| Option | Why not |
|---|---|
| Headers only | Every file that uses ki compiles Asio again. |
| Headers, and modules that re-export them | Fails to link with GCC when a program does both. |
| `__declspec(dllexport)` on every public declaration | CMake exports the DLLs' symbols without it. |
| Asio's functions compiled apart from the module | Costs about 3% more instructions for each request. |

## Consequences

- Apps built with Xcode cannot use ki, because CMake cannot build modules with Apple Clang.
- ki and its users need CMake 4.4, Ninja and CMake's experimental support for `import std;`.
- The Conan package installs ki's own CMake configuration, since the files Conan generates do not describe modules.
- An application that needs a part of Asio that `ki.asio` does not export must ask for it.
- With GCC, Asio is compiled apart from the module, because GCC crashes when a module exports code that uses glibc's
  overflow checks (`_FORTIFY_SOURCE`), which Ubuntu turns on by default. `-DKI_GCC_INLINE_ASIO=ON` inlines it: a small
  request takes about 3% fewer instructions, but Asio's own calls to C functions such as `memcpy`, `snprintf` and `recv`
  go without the checks. ki's other code keeps them. Clang does not turn them on by default, for Asio or for ki.
- GCC 15.2 does not destroy the Asio members of a class whose destructor is in another file, and gives no warning.
