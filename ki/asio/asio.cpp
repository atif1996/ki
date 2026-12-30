// Asio's own code, compiled once for the program where it is not part of the module.
#if defined(_MSC_VER)
// Those of asio.ixx, because both must see the same Asio.
#define ASIO_HAS_INLINE_VARIABLES 1
#define ASIO_INLINE_VARIABLE inline
#define ASIO_DISABLE_WORKING_EXPRESSION_SFINAE
#define ASIO_DISABLE_DEPRECATED_MSG
#endif
#include <asio/impl/src.hpp>
