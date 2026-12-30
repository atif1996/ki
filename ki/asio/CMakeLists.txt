ki_add_library(asio
  MODULES asio.ixx
  PUBLIC_DEPS asio::asio)
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
  # GCC 15 crashes when a module exports code that uses glibc's overflow-checked functions, such as memcpy and snprintf.
  # So either the module does not use them, or Asio's functions are compiled apart from it.
  if(KI_GCC_INLINE_ASIO)
    target_compile_options(ki_asio PRIVATE -U_FORTIFY_SOURCE)
  else()
    target_sources(ki_asio PRIVATE asio.cpp)
    target_compile_definitions(ki_asio PUBLIC ASIO_SEPARATE_COMPILATION)
  endif()
endif()
if(MSVC)
  # Keeps what starts Windows' networking, which no code refers to.
  target_link_options(ki_asio INTERFACE /INCLUDE:ki_asio_networking)
endif()
