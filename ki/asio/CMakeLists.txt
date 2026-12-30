ki_add_library(asio
  MODULES asio.ixx
  PUBLIC_DEPS asio::asio)
if(MSVC)
  # Keeps what starts Windows' networking, which no code refers to.
  target_link_options(ki_asio INTERFACE /INCLUDE:ki_asio_networking)
endif()
