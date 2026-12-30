# ki_add_library(<name> MODULES <files> SOURCES <files> [PRIVATE_MODULES <files>] [GENERATED_MODULES <files>]
#                [TESTS <files>] [PUBLIC_DEPS <targets>] [PRIVATE_DEPS <targets>] [TEST_DEPS <targets>])
#
# Adds the library in ki/<name> as the target ki::<name>, with C++23 required of its consumers, and install rules. The
# name "ki" is the main library: it lives in ki/ itself and its target is ki::ki. MODULES are the module interfaces;
# they are installed, because a consumer compiles them for itself. PRIVATE_MODULES are the partitions only the library
# can import. GENERATED_MODULES are interfaces in the build directory. TESTS are built into one executable and
# registered with CTest. Paths are relative to the calling directory.
function(ki_add_library name)
  cmake_parse_arguments(PARSE_ARGV 1 arg "" ""
    "MODULES;SOURCES;PRIVATE_MODULES;GENERATED_MODULES;TESTS;PUBLIC_DEPS;PRIVATE_DEPS;TEST_DEPS")
  if(name STREQUAL "ki")
    set(target ki)
  else()
    set(target ki_${name})
  endif()

  add_library(${target})
  add_library(ki::${name} ALIAS ${target})
  target_sources(${target}
    PRIVATE
      ${arg_SOURCES}
    PUBLIC
      FILE_SET CXX_MODULES
      BASE_DIRS "${PROJECT_SOURCE_DIR}"
      FILES ${arg_MODULES})
  set(generated_set "")
  if(arg_GENERATED_MODULES)
    # A file set of its own: the build directory is usually inside the source directory, and one file set cannot have a
    # base directory nested in another.
    target_sources(${target} PUBLIC
      FILE_SET generated_modules TYPE CXX_MODULES BASE_DIRS "${PROJECT_BINARY_DIR}" FILES ${arg_GENERATED_MODULES})
    set(generated_set FILE_SET generated_modules DESTINATION "${CMAKE_INSTALL_LIBDIR}/ki/modules")
  endif()
  if(arg_PRIVATE_MODULES)
    target_sources(${target} PRIVATE
      FILE_SET private_modules TYPE CXX_MODULES BASE_DIRS "${PROJECT_SOURCE_DIR}" FILES ${arg_PRIVATE_MODULES})
  endif()

  target_compile_features(${target} PUBLIC cxx_std_23)
  if(BUILD_SHARED_LIBS)
    # A shared library has linked these already, but CMake would still ask consumers for them, to compile the modules.
    list(TRANSFORM arg_PRIVATE_DEPS REPLACE "^([^$].*)$" "$<BUILD_LOCAL_INTERFACE:\\1>")
  endif()
  target_link_libraries(${target} PUBLIC ${arg_PUBLIC_DEPS} PRIVATE ${arg_PRIVATE_DEPS})
  set_target_properties(${target} PROPERTIES
    EXPORT_NAME ${name}
    POSITION_INDEPENDENT_CODE ON
    WINDOWS_EXPORT_ALL_SYMBOLS ON
    # An installed shared library finds the other ki libraries next to it.
    INSTALL_RPATH "$<IF:$<PLATFORM_ID:Darwin>,@loader_path,$ORIGIN>"
    VERSION ${PROJECT_VERSION}
    # Before 1.0 a minor release may break the ABI.
    SOVERSION ${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR})
  if(NOT name STREQUAL "asio")
    ki_target_warnings(${target})
  endif()
  if(KI_CLANG_TIDY)
    set_target_properties(${target} PROPERTIES CXX_CLANG_TIDY "${KI_CLANG_TIDY_EXE}")
  endif()

  install(TARGETS ${target} EXPORT ki-targets
    FILE_SET CXX_MODULES DESTINATION "${CMAKE_INSTALL_LIBDIR}/ki/modules" ${generated_set})

  if(KI_BUILD_TESTS AND arg_TESTS)
    add_executable(${target}_tests ${arg_TESTS})
    target_link_libraries(${target}_tests PRIVATE ki::${name} ${arg_TEST_DEPS} Catch2::Catch2WithMain)
    ki_target_warnings(${target}_tests)
    catch_discover_tests(${target}_tests DISCOVERY_MODE PRE_TEST)
  endif()
endfunction()
