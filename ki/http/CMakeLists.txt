ki_add_library(http
  MODULES
    error.ixx
    headers.ixx
    http.ixx
    status.ixx
    url.ixx
  SOURCES
    headers.cpp
    status.cpp
    url.cpp
  TESTS headers.test.cpp
  PRIVATE_DEPS ki::asio $<BUILD_LOCAL_INTERFACE:ki_detail_strings>)
