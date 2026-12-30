ki_add_library(asio
  MODULES asio.ixx
  SOURCES asio.cpp
  PUBLIC_DEPS asio::asio)
target_compile_definitions(ki_asio PUBLIC ASIO_SEPARATE_COMPILATION)
