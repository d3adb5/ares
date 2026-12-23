/**
 * @file tests/unit/test_socket_wait.cpp
 * @brief Test src/socket_wait.h.
 */
#include "../tests_common.h"

#include <boost/asio.hpp>
#include <src/socket_wait.h>

using namespace std::chrono_literals;
using udp = boost::asio::ip::udp;

namespace {
  std::chrono::steady_clock::duration time_wait(udp::socket &socket, std::chrono::milliseconds timeout) {
    const auto start = std::chrono::steady_clock::now();
    socket_wait::readable(socket.native_handle(), timeout);
    return std::chrono::steady_clock::now() - start;
  }
}  // namespace

TEST(SocketWaitTest, SleepsForTheTimeoutWhileNothingArrives) {
  boost::asio::io_context io;
  udp::socket socket {io, udp::endpoint {boost::asio::ip::address_v4::loopback(), 0}};

  EXPECT_GE(time_wait(socket, 50ms), 50ms);
}

TEST(SocketWaitTest, ReturnsAtOnceForAQueuedDatagram) {
  boost::asio::io_context io;
  udp::socket socket {io, udp::endpoint {boost::asio::ip::address_v4::loopback(), 0}};
  udp::socket sender {io, udp::v4()};
  sender.send_to(boost::asio::buffer("x", 1), socket.local_endpoint());

  EXPECT_LT(time_wait(socket, 5s), 1s);
}
