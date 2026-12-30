configure_file("${PROJECT_SOURCE_DIR}/cmake/version.ixx.in" "${PROJECT_BINARY_DIR}/ki/version.ixx" @ONLY)

set(ki_modules
    body_limit.ixx
    context.ixx
    error.ixx
    files.ixx
    handler.ixx
    headers.ixx
    ki.ixx
    mime.ixx
    query.ixx
    redirect.ixx
    request.ixx
    response.ixx
    route_context.ixx
    router.ixx
    server.ixx
    status.ixx
    strip_prefix.ixx
    timeout.ixx
    transport.ixx
    url.ixx)
set(ki_generated_modules "${PROJECT_BINARY_DIR}/ki/version.ixx")
set(ki_private_modules
    detail/byte_range.ixx
    detail/cancellable.ixx
    detail/connection.ixx
    detail/context_limits.ixx
    detail/deadline.ixx
    detail/http1_parser.ixx
    detail/http_date.ixx
    detail/media_type.ixx
    detail/regular_file.ixx
    detail/run_on.ixx
    detail/strings.ixx
    detail/tree.ixx)
set(ki_sources
    body_limit.cpp
    detail/byte_range.cpp
    detail/cancellable.cpp
    detail/connection.cpp
    detail/http1_parser.cpp
    detail/http_date.cpp
    detail/media_type.cpp
    detail/regular_file.cpp
    detail/tree.cpp
    files.cpp
    headers.cpp
    host_router.cpp
    query.cpp
    redirect.cpp
    request.cpp
    response.cpp
    route_context.cpp
    router.cpp
    server.cpp
    status.cpp
    strip_prefix.cpp
    timeout.cpp
    url.cpp
    version.cpp)

# The main library: the HTTP types, the router and the server. Sub-directories with their own CMakeLists.txt are
# separate libraries; detail/ holds this library's private modules and sources.
ki_add_library(ki
  MODULES ${ki_modules}
  GENERATED_MODULES ${ki_generated_modules}
  PRIVATE_MODULES ${ki_private_modules}
  SOURCES ${ki_sources}
  TESTS
    context.test.cpp
    files.test.cpp
    headers.test.cpp
    query.test.cpp
    response.test.cpp
    timeout.test.cpp
    url.test.cpp
    version.test.cpp
  PUBLIC_DEPS ki::asio
  PRIVATE_DEPS llhttp::llhttp re2::re2
  TEST_DEPS ki::test ki_testing_folder)

# ki_embed compiles ki into target, for tests of its private code: only module ki itself can import its private
# partitions. Such a target must not link ki::ki or ki::test as well.
set(embedded_modules ${ki_modules} ${ki_private_modules})
list(TRANSFORM embedded_modules PREPEND "${PROJECT_SOURCE_DIR}/ki/")
list(TRANSFORM ki_sources PREPEND "${PROJECT_SOURCE_DIR}/ki/" OUTPUT_VARIABLE embedded_sources)
set_property(GLOBAL PROPERTY ki_embedded_modules
  ${embedded_modules} "${PROJECT_SOURCE_DIR}/tests/support/parser_support.ixx")
set_property(GLOBAL PROPERTY ki_embedded_sources ${embedded_sources})
function(ki_embed target)
  get_property(modules GLOBAL PROPERTY ki_embedded_modules)
  get_property(sources GLOBAL PROPERTY ki_embedded_sources)
  target_sources(${target} PRIVATE ${sources}
    PRIVATE FILE_SET CXX_MODULES BASE_DIRS "${PROJECT_SOURCE_DIR}" FILES ${modules}
    PRIVATE FILE_SET generated_modules TYPE CXX_MODULES BASE_DIRS "${PROJECT_BINARY_DIR}" FILES
      "${PROJECT_BINARY_DIR}/ki/version.ixx")
  target_link_libraries(${target} PRIVATE ki::asio llhttp::llhttp re2::re2)
endfunction()

if(KI_BUILD_TESTS)
  add_executable(ki_private_tests
    detail/byte_range.test.cpp
    detail/context_limits.test.cpp
    detail/http1_parser.test.cpp
    detail/http_date.test.cpp
    detail/regular_file.test.cpp
    detail/run_on.test.cpp
    detail/strings.test.cpp)
  ki_embed(ki_private_tests)
  target_link_libraries(ki_private_tests PRIVATE ki_testing_folder Catch2::Catch2WithMain)
  ki_target_warnings(ki_private_tests)
  catch_discover_tests(ki_private_tests DISCOVERY_MODE PRE_TEST)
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
  target_compile_definitions(ki PUBLIC _WIN32_WINNT=0x0A00)
  target_link_libraries(ki PUBLIC ws2_32 mswsock)
endif()

add_subdirectory(asio)
add_subdirectory(log)
add_subdirectory(test)
