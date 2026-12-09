# Build and packaging requirements (KIBLD)

How ki is built, packaged and used from other projects.

### REQ-KIBLD-001 — Conan package

ki shall be available as a Conan package, built as a static or a shared library.

**Verification:** test — CI creates the Conan package as a static and as a shared library, runs its
tests, and builds and runs a consumer against it.

### REQ-KIBLD-002 — vcpkg port

ki shall build with its dependencies from a vcpkg manifest.

**Verification:** test — CI builds ki with vcpkg and runs its tests.

### REQ-KIBLD-003 — Installed CMake package

An installed ki shall be found with CMake's `find_package`, which shall also find ki's dependencies,
with only the install prefix given.

**Verification:** test — CI installs ki and builds and runs a consumer that finds it with
`find_package`.

### REQ-KIBLD-004 — CMake subproject

ki shall build as part of another CMake project through `add_subdirectory`, without building ki's
tests.

**Verification:** test — CI builds and runs a consumer that adds ki with `add_subdirectory`, and checks
that ki's tests were not built.

### REQ-KIBLD-005 — Shared library interface

The shared library shall export the whole public interface.

**Verification:** test — CI builds the shared library and links ki's tests and consumers against it.

### REQ-KIBLD-006 — One version

ki shall have one version, reported identically by its build, every package description and
`ki::version()`.

**Verification:** test — CI compares the version in the build and in each package description, and a
test compares `ki::version()` with the version the headers were built with.

### REQ-KIBLD-007 — Self-contained headers

Every public header shall compile on its own.

**Verification:** test — the build compiles each public header alone in its own translation unit.

### REQ-KIBLD-008 — Only the dependencies in use

The installed package shall require only the dependencies of the features it was built with.

**Verification:** test — CI checks that the package's dependency graph and installed configuration
name no dependency outside the features built.

### REQ-KIBLD-009 — Headers and modules

Every ki library shall be usable through `#include`. Where the compiler can build ki's modules, every
ki library shall also be usable through `import`. Code that includes ki's headers shall never depend
on module support.

**Verification:** test — CI builds ki where the compiler builds its modules and runs tests that use ki
only through `import`; where it cannot, CI checks that ki builds and passes its tests through headers
alone.
