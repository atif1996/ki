# Tests that are not tied to one source file. Unit tests live next to the code they test, as <name>.test.cpp.
# tests/consumer is a separate project, built against an installed package.

# support: modules the tests share.
foreach(support IN ITEMS folder:temporary_folder router:router_support server:server_support
        timer_owner:timer_owner)
  string(REPLACE ":" ";" support "${support}")
  list(GET support 0 name)
  list(GET support 1 file)
  add_library(ki_testing_${name} STATIC)
  target_sources(ki_testing_${name} PUBLIC FILE_SET CXX_MODULES FILES support/${file}.ixx)
  ki_target_warnings(ki_testing_${name})
endforeach()
target_sources(ki_testing_router PRIVATE support/router_support.cpp)
target_sources(ki_testing_server PRIVATE support/server_support.cpp)
target_sources(ki_testing_timer_owner PRIVATE support/timer_owner.cpp)
target_link_libraries(ki_testing_router PUBLIC ki::ki ki::test)
target_link_libraries(ki_testing_server PUBLIC ki::ki)
target_link_libraries(ki_testing_timer_owner PUBLIC ki::ki)

# conformance: chi's and Go's router test suites, ported.
add_executable(ki_conformance_tests
  conformance/chi_mux.test.cpp
  conformance/chi_tree.test.cpp
  conformance/go_servemux.test.cpp)
target_link_libraries(ki_conformance_tests PRIVATE ki::ki ki::test ki_testing_router Catch2::Catch2WithMain)
ki_target_warnings(ki_conformance_tests)
catch_discover_tests(ki_conformance_tests DISCOVERY_MODE PRE_TEST)

# In a shared build the context test has a library boundary between where a value is set and where it is read.
add_library(ki_context_probe integration/shared_library_context/probe.cpp)
target_sources(ki_context_probe PUBLIC
  FILE_SET CXX_MODULES FILES integration/shared_library_context/probe.ixx)
target_link_libraries(ki_context_probe PUBLIC ki::ki)
ki_target_warnings(ki_context_probe)

# integration: several libraries together through their modules.
add_executable(ki_integration_tests
  integration/asio_copy.test.cpp
  integration/form.test.cpp
  integration/readme.test.cpp
  integration/router_api.test.cpp
  integration/shared_library_context/context.test.cpp
  integration/toolchain.test.cpp)
target_link_libraries(ki_integration_tests PRIVATE
  ki::ki ki::access_log ki::test ki_context_probe ki_testing_router ki_testing_server ki_testing_timer_owner
  llhttp::llhttp Catch2::Catch2WithMain)
ki_target_warnings(ki_integration_tests)
catch_discover_tests(ki_integration_tests DISCOVERY_MODE PRE_TEST)

# server: a server on a loopback port, driven byte by byte.
set(server_tests
  integration/server.test.cpp
  integration/server_access_log.test.cpp
  integration/server_blocking.test.cpp
  integration/server_client_address.test.cpp
  integration/server_files.test.cpp
  integration/server_limits.test.cpp
  integration/server_load.test.cpp
  integration/server_time.test.cpp)
add_executable(ki_server_tests ${server_tests})
ki_coroutine_sources(${server_tests})
target_link_libraries(ki_server_tests PRIVATE
  ki::ki ki::access_log ki::test ki_testing_folder ki_testing_server Catch2::Catch2WithMain)
if(MSVC)
  # std::getenv, in the example from docs/behind-a-proxy.md.
  set_source_files_properties(integration/server_client_address.test.cpp PROPERTIES COMPILE_OPTIONS /wd4996)
endif()
target_compile_definitions(ki_server_tests PRIVATE KI_SOURCE_DIR="${PROJECT_SOURCE_DIR}")  # to compare with docs
ki_target_warnings(ki_server_tests)
catch_discover_tests(ki_server_tests DISCOVERY_MODE PRE_TEST PROPERTIES
  TIMEOUT 120
  ENVIRONMENT "TRUSTED_PROXIES=10.0.1.0/24,127.0.0.0/8"  # for the example in docs/behind-a-proxy.md
)
