cmake_minimum_required(VERSION 4.4)

# `import std;` is experimental in CMake, and each release has its own value to turn it on: see
# Help/dev/experimental.rst in CMake's source. It must be set before project().
if(CMAKE_VERSION VERSION_LESS 4.5)
  set(CMAKE_EXPERIMENTAL_CXX_IMPORT_STD "f35a9ac6-8463-4d38-8eec-5d6008153e7d")
else()
  message(FATAL_ERROR "ki: add the `import std` value of CMake ${CMAKE_VERSION} to CMakeLists.txt")
endif()

project(ki
  VERSION 0.1.0
  DESCRIPTION "chi-style router and Go net/http-style HTTP server for C++23 coroutines"
  LANGUAGES CXX)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
include(cmake/Warnings.cmake)
include(cmake/AddLibrary.cmake)

option(KI_BUILD_TESTS "Build the unit, conformance and integration tests" ${PROJECT_IS_TOP_LEVEL})
option(KI_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
option(KI_GCC_INLINE_ASIO "With GCC, inline Asio, about 3% fewer instructions per small request, without glibc's overflow checks" OFF)
option(KI_CLANG_TIDY "Run clang-tidy on the libraries" OFF)
option(KI_BUILD_FUZZERS "Build the libFuzzer targets, which need Clang" OFF)

# Every module in a program must be compiled alike, `std` included.
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_MODULE_STD ON)
if(NOT CMAKE_GENERATOR MATCHES "^Ninja")
  message(FATAL_ERROR "ki: use the Ninja generator; ${CMAKE_GENERATOR} cannot build modules")
endif()

if(WIN32 AND BUILD_SHARED_LIBS)
  set(CMAKE_WINDOWS_EXPORT_ALL_SYMBOLS ON)
  if(PROJECT_IS_TOP_LEVEL)
    # A program finds the DLLs in its own directory.
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/bin")
  endif()
endif()

if(KI_BUILD_FUZZERS)
  # For every target, because modules compiled with different sanitizers cannot be used together.
  add_compile_options(-g -fsanitize=fuzzer-no-link,address,undefined -fno-sanitize-recover=undefined)
  add_link_options(-fsanitize=address,undefined)
endif()

if(PROJECT_IS_TOP_LEVEL)
  set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
endif()

if(KI_CLANG_TIDY)
  find_program(KI_CLANG_TIDY_EXE NAMES clang-tidy-21 clang-tidy REQUIRED)  # of the version of the Clang in use
endif()

find_package(asio CONFIG REQUIRED)
find_package(re2 CONFIG REQUIRED)
find_package(llhttp CONFIG REQUIRED)
include(cmake/ki-llhttp.cmake)

if(KI_BUILD_TESTS)
  enable_testing()
  find_package(Catch2 3 CONFIG REQUIRED)
  include(Catch)
endif()

add_subdirectory(ki)

if(KI_BUILD_TESTS)
  add_subdirectory(tests)
endif()
if(KI_BUILD_FUZZERS)
  add_subdirectory(tests/fuzz)
endif()

install(EXPORT ki-targets NAMESPACE ki:: DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/ki"
  CXX_MODULES_DIRECTORY modules)
configure_package_config_file(cmake/ki-config.cmake.in "${PROJECT_BINARY_DIR}/ki-config.cmake"
  INSTALL_DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/ki")
write_basic_package_version_file("${PROJECT_BINARY_DIR}/ki-config-version.cmake"
  COMPATIBILITY SameMinorVersion)
install(FILES "${PROJECT_BINARY_DIR}/ki-config.cmake" "${PROJECT_BINARY_DIR}/ki-config-version.cmake"
  cmake/ki-llhttp.cmake DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/ki")
install(FILES LICENSE LICENSE-THIRD-PARTY.md DESTINATION "${CMAKE_INSTALL_DOCDIR}")
