configure_file("${PROJECT_SOURCE_DIR}/cmake/version.hpp.in" "${PROJECT_BINARY_DIR}/ki/version.hpp" @ONLY)

# The main library: the HTTP types, the router and the server. Sub-directories with their own CMakeLists.txt are
# separate libraries; detail/ holds this library's private headers and sources.
ki_add_library(ki
  SOURCES
    body_limit.cpp
    detail/byte_range.cpp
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
    version.cpp
  HEADERS
    body_limit.hpp
    context.hpp
    error.hpp
    files.hpp
    handler.hpp
    headers.hpp
    ki.hpp
    mime.hpp
    query.hpp
    redirect.hpp
    request.hpp
    response.hpp
    route_context.hpp
    router.hpp
    server.hpp
    status.hpp
    strip_prefix.hpp
    timeout.hpp
    transport.hpp
    url.hpp
  MODULE ki.cppm
  TESTS
    context.test.cpp
    # Private code is not exported by a shared ki, so its tests compile their own copy.
    detail/byte_range.cpp
    detail/byte_range.test.cpp
    detail/http1_parser.cpp
    detail/http1_parser.test.cpp
    detail/http_date.cpp
    detail/http_date.test.cpp
    detail/regular_file.cpp
    detail/regular_file.test.cpp
    detail/run_on.test.cpp
    detail/strings.test.cpp
    files.test.cpp
    headers.test.cpp
    query.test.cpp
    response.test.cpp
    timeout.test.cpp
    url.test.cpp
    version.test.cpp
  PUBLIC_DEPS asio::asio
  PRIVATE_DEPS llhttp::llhttp re2::re2
  TEST_DEPS ki::test llhttp::llhttp)

ki_coroutine_sources(
  detail/connection.cpp
  detail/run_on.test.cpp
  files.cpp
  request.cpp
  server.cpp
  timeout.cpp)

target_sources(ki PUBLIC
  FILE_SET generated_headers TYPE HEADERS FILES "${PROJECT_BINARY_DIR}/ki/version.hpp")

if(WIN32)
  # 0x0A00 is Windows 10; without it Asio guesses a target version and warns.
  target_compile_definitions(ki PUBLIC _WIN32_WINNT=0x0A00)
  target_link_libraries(ki PUBLIC ws2_32 mswsock)
endif()

add_subdirectory(log)
add_subdirectory(test)
