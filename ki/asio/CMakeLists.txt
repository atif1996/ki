ki_add_library(asio
  MODULES asio.ixx
  SOURCES asio.cpp
  PUBLIC_DEPS asio::asio)
# GCC 15 crashes unless Asio's functions are compiled apart from the module. Other compilers inline them.
target_compile_definitions(ki_asio PUBLIC $<$<CXX_COMPILER_ID:GNU>:ASIO_SEPARATE_COMPILATION>)
