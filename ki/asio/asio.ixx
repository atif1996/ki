// ki.asio is the parts of Asio that ki and its handlers use, under their own names. Nothing else includes Asio: with
// GCC, a file cannot both include Asio and import a module that does.
module;

#if defined(__GNUC__) && !defined(__clang__)
// GCC 15 crashes when a module exports code that uses glibc's overflow-checked functions, such as memcpy and snprintf.
// Ubuntu's GCC uses them by default.
#undef _FORTIFY_SOURCE
// It also refuses exported code that uses glibc's macros for these, so Asio gets the functions.
#include <netinet/in.h>
#undef htonl
#undef htons
#undef ntohl
#undef ntohs
#elif defined(_MSC_VER)
// "exported name has internal linkage": Asio's constants, such as asio::detached, are not inline.
#pragma warning(disable : 5304)
#endif

#include <asio/any_io_executor.hpp>
#include <asio/as_tuple.hpp>
#include <asio/awaitable.hpp>
#include <asio/bind_cancellation_slot.hpp>
#include <asio/buffer.hpp>
#include <asio/cancel_after.hpp>
#include <asio/cancellation_signal.hpp>
#include <asio/co_spawn.hpp>
#include <asio/connect.hpp>
#include <asio/detached.hpp>
#include <asio/dispatch.hpp>
#include <asio/error.hpp>
#include <asio/experimental/awaitable_operators.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/address.hpp>
#include <asio/ip/tcp.hpp>
#include <asio/post.hpp>
#include <asio/signal_set.hpp>
#include <asio/steady_timer.hpp>
#include <asio/strand.hpp>
#include <asio/system_executor.hpp>
#include <asio/this_coro.hpp>
#include <asio/thread_pool.hpp>
#include <asio/use_awaitable.hpp>
#include <asio/use_future.hpp>
#include <asio/write.hpp>

export module ki.asio;

import std;

export namespace asio {
using asio::any_io_executor;
using asio::as_tuple;
using asio::as_tuple_t;
using asio::async_connect;
using asio::async_write;
using asio::awaitable;
using asio::bind_cancellation_slot;
using asio::buffer;
using asio::buffer_size;
using asio::cancel_after;
using asio::cancellation_signal;
using asio::cancellation_slot;
using asio::cancellation_state;
using asio::cancellation_type;
using asio::cancellation_type_t;
using asio::co_spawn;
using asio::connect;
using asio::const_buffer;
using asio::detached;
using asio::detached_t;
using asio::dispatch;
using asio::io_context;
using asio::make_strand;
using asio::mutable_buffer;
using asio::post;
using asio::signal_set;
using asio::socket_base;
using asio::steady_timer;
using asio::strand;
using asio::system_executor;
using asio::thread_pool;
using asio::use_awaitable;
using asio::use_awaitable_t;
using asio::use_future;
using asio::use_future_t;
using asio::write;
using asio::operator|;
using asio::operator&;
}  // namespace asio

export namespace asio::error {
using asio::error::basic_errors;
using asio::error::connection_aborted;
using asio::error::connection_reset;
using asio::error::eof;
using asio::error::make_error_code;
using asio::error::misc_errors;
using asio::error::operation_aborted;
}  // namespace asio::error

export namespace asio::experimental::awaitable_operators {
using asio::experimental::awaitable_operators::operator&&;
using asio::experimental::awaitable_operators::operator||;
}  // namespace asio::experimental::awaitable_operators

export namespace asio::ip {
using asio::ip::address;
using asio::ip::address_v4;
using asio::ip::address_v6;
using asio::ip::make_address;
using asio::ip::make_address_v4;
using asio::ip::make_address_v6;
using asio::ip::port_type;
using asio::ip::tcp;
}  // namespace asio::ip

export namespace asio::this_coro {
using asio::this_coro::cancellation_state;
using asio::this_coro::executor;
using asio::this_coro::reset_cancellation_state;
using asio::this_coro::throw_if_cancelled;
}  // namespace asio::this_coro

// GCC finds no promise type for asio::awaitable unless the module has a coroutine of its own.
namespace ki::detail {
[[maybe_unused]] inline asio::awaitable<void> keep_promise_type() { co_return; }
}  // namespace ki::detail
