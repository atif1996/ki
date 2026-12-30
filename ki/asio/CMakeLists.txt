ki_add_library(asio
  MODULES asio.ixx
  PUBLIC_DEPS asio::asio)
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
  # asio.ixx says why.
  if(KI_GCC_INLINE_ASIO)
    target_compile_options(ki_asio PRIVATE -U_FORTIFY_SOURCE)
  else()
    target_sources(ki_asio PRIVATE asio.cpp)
    target_compile_definitions(ki_asio PUBLIC ASIO_SEPARATE_COMPILATION)
  endif()
endif()
if(MSVC)
  # Keeps what starts Windows' networking, which no code refers to.
  if(BUILD_SHARED_LIBS)
    target_link_options(ki_asio INTERFACE /INCLUDE:__imp_ki_asio_networking)
  else()
    target_link_options(ki_asio INTERFACE /INCLUDE:ki_asio_networking)
  endif()
endif()
if(WIN32 AND BUILD_SHARED_LIBS)
  # Otherwise each DLL and program has its own copy of Asio's error categories, and equal errors compare as different.
  target_sources(ki_asio PRIVATE asio.cpp)
  target_compile_definitions(ki_asio PUBLIC ASIO_SEPARATE_COMPILATION)
endif()
