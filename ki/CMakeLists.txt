configure_file("${PROJECT_SOURCE_DIR}/cmake/version.ixx.in" "${PROJECT_BINARY_DIR}/ki/version.ixx" @ONLY)

add_subdirectory(asio)

# ki_add_private_modules(<target> MODULES <files> [SOURCES <files>] [DEPS <targets>]) compiles modules that are part of
# the libraries that link the target, but are not installed: tests can import them and applications cannot. Link it as
# $<BUILD_LOCAL_INTERFACE:target>, so that the installed package does not name it.
function(ki_add_private_modules target)
  cmake_parse_arguments(PARSE_ARGV 1 arg "" "" "MODULES;SOURCES;DEPS")
  add_library(${target} OBJECT ${arg_SOURCES})
  target_sources(${target} PUBLIC FILE_SET CXX_MODULES BASE_DIRS "${PROJECT_SOURCE_DIR}" FILES ${arg_MODULES})
  target_link_libraries(${target} PUBLIC ${arg_DEPS})
  set_target_properties(${target} PROPERTIES POSITION_INDEPENDENT_CODE ON)
  ki_target_warnings(${target})
  if(KI_CLANG_TIDY)
    set_target_properties(${target} PROPERTIES CXX_CLANG_TIDY "${KI_CLANG_TIDY_EXE}")
  endif()
endfunction()

# Apart from the other private modules because ki.http uses it, and they use ki.http.
ki_add_private_modules(ki_detail_strings MODULES detail/strings.ixx)
add_subdirectory(http)
ki_add_private_modules(ki_detail
  MODULES
    detail/byte_range.ixx
    detail/client_address.ixx
    detail/deadline.ixx
    detail/http1_parser.ixx
    detail/http_date.ixx
    detail/media_type.ixx
    detail/regular_file.ixx
    detail/run_on.ixx
  SOURCES
    detail/byte_range.cpp
    detail/client_address.cpp
    detail/http1_parser.cpp
    detail/http_date.cpp
    detail/media_type.cpp
    detail/regular_file.cpp
  DEPS ki_detail_strings ki::asio ki::http llhttp::llhttp)

# The main library: the HTTP types, the router and the server. Sub-directories with their own CMakeLists.txt are
# separate libraries. PRIVATE_MODULES are the private code that uses this library's own types, such as Request. They
# end in .cppm as a workaround for Windows, where MSVC takes every .ixx file for an interface.
ki_add_library(ki
  MODULES
    body_limit.ixx
    client_address.ixx
    context.ixx
    files.ixx
    handler.ixx
    ki.ixx
    mime.ixx
    query.ixx
    redirect.ixx
    request.ixx
    request_id.ixx
    response.ixx
    route_context.ixx
    router.ixx
    server.ixx
    strip_prefix.ixx
    timeout.ixx
    transport.ixx
  GENERATED_MODULES "${PROJECT_BINARY_DIR}/ki/version.ixx"
  PRIVATE_MODULES
    detail/cancellable.cppm
    detail/connection.cppm
    detail/context_limits.cppm
    detail/tree.cppm
  SOURCES
    body_limit.cpp
    detail/cancellable.cpp
    detail/connection.cpp
    detail/tree.cpp
    files.cpp
    host_router.cpp
    query.cpp
    redirect.cpp
    request.cpp
    request_id.cpp
    require_https.cpp
    response.cpp
    route_context.cpp
    router.cpp
    server.cpp
    strip_prefix.cpp
    timeout.cpp
    version.cpp
  TESTS
    context.test.cpp
    files.test.cpp
    http/url.test.cpp
    query.test.cpp
    request_id.test.cpp
    response.test.cpp
    timeout.test.cpp
    version.test.cpp
  PUBLIC_DEPS ki::asio ki::http
  PRIVATE_DEPS
    $<BUILD_LOCAL_INTERFACE:ki_detail>
    $<BUILD_LOCAL_INTERFACE:ki_detail_strings>
    llhttp::llhttp
    re2::re2
  TEST_DEPS ki::test ki_testing_folder)

if(KI_BUILD_TESTS OR KI_BUILD_FUZZERS)
  add_library(ki_testing_parser STATIC)
  target_sources(ki_testing_parser PUBLIC FILE_SET CXX_MODULES
    BASE_DIRS "${PROJECT_SOURCE_DIR}" FILES "${PROJECT_SOURCE_DIR}/tests/support/parser_support.ixx")
  target_link_libraries(ki_testing_parser PUBLIC ki_detail)
  ki_target_warnings(ki_testing_parser)
endif()
if(KI_BUILD_TESTS)
  add_executable(ki_detail_tests
    detail/byte_range.test.cpp
    detail/client_address.test.cpp
    detail/http1_parser.test.cpp
    detail/http_date.test.cpp
    detail/regular_file.test.cpp
    detail/run_on.test.cpp
    detail/strings.test.cpp)
  target_link_libraries(ki_detail_tests PRIVATE
    ki_detail ki_detail_strings ki_testing_folder ki_testing_parser Catch2::Catch2WithMain)
  ki_target_warnings(ki_detail_tests)
  catch_discover_tests(ki_detail_tests DISCOVERY_MODE PRE_TEST)
endif()

ki_coroutine_sources(
  detail/cancellable.cpp
  detail/connection.cpp
  detail/run_on.test.cpp
  files.cpp
  request.cpp
  server.cpp
  timeout.cpp)

if(WIN32)
  # 0x0A00 is Windows 10; without it Asio guesses a target version and warns.
  target_compile_definitions(ki_asio PUBLIC _WIN32_WINNT=0x0A00)
  target_link_libraries(ki PUBLIC ws2_32 mswsock)
endif()

add_subdirectory(log)
add_subdirectory(access_log)
add_subdirectory(test)
