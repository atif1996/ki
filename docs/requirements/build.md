<!-- Generated from build.toml. Do not edit: change that file, then run
     python tools/requirements.py (make genreq). -->

# Build and packaging requirements (KIBLD)

How an application gets ki and links it.

### REQ-KIBLD-020 — Use through import

An application shall be able to use every public ki library through `import`, without including a header of ki or Asio,
from an installed ki, from its Conan package and as a CMake subproject, with ki built static or, except on Windows,
shared.

**Verification:** test: CI builds and runs tests/consumer each way.

### REQ-KIBLD-021 — One copy of Asio

An error that ki reports from Asio shall equal the same error in the application and have the same error category
object.

**Verification:** test.
