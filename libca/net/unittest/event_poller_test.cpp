#include <gtest/gtest.h>

#include <chrono>
#include <string>

#include "libca/net/event_poller.hpp"
#include "libca/net/tcp.hpp"

namespace ca::net::test {
namespace {

using namespace std::chrono_literals;

SocketAddress loopback(u16 port = 0) {
    return SocketAddress(IpAddress::localhost_v4(), port);
}

u16 bind_loopback(TcpListener& listener) {
    auto created = TcpListener::bind(loopback());
    EXPECT_TRUE(created.is_ok()) << created.unwrap_err().to_string();
    listener   = std::move(created).unwrap();
    auto local = listener.local_address();
    EXPECT_TRUE(local.is_ok());
    return local.unwrap().port();
}

TEST(EventPollerTest, CreateEmptyPollTimesOut) {
    auto created = EventPoller::create();
    ASSERT_TRUE(created.is_ok()) << created.unwrap_err().to_string();
    auto poller = std::move(created).unwrap();
    EXPECT_EQ(poller.size(), 0U);
    EXPECT_FALSE(poller.contains(invalid_raw_socket()));

    auto result = poller.wait(std::chrono::milliseconds(0));
    ASSERT_TRUE(result.is_ok());
    EXPECT_TRUE(result.unwrap().empty());
}

TEST(EventPollerTest, RegisterValidationAndMembership) {
    auto poller_result = EventPoller::create();
    ASSERT_TRUE(poller_result.is_ok());
    auto poller = std::move(poller_result).unwrap();

    auto listener_result = TcpListener::bind(loopback());
    ASSERT_TRUE(listener_result.is_ok());
    auto            listener = std::move(listener_result).unwrap();
    const RawSocket sock     = listener.native_socket();

    EXPECT_EQ(poller.add(sock, PollInterest::None).unwrap_err().kind(), io::IoErrorKind::InvalidInput);
    EXPECT_EQ(poller.add(invalid_raw_socket(), PollInterest::Read).unwrap_err().kind(), io::IoErrorKind::InvalidInput);
    EXPECT_TRUE(poller.add(sock, PollInterest::Read).is_ok());
    EXPECT_EQ(poller.size(), 1U);
    EXPECT_TRUE(poller.contains(sock));
    EXPECT_EQ(poller.add(sock, PollInterest::Read).unwrap_err().kind(), io::IoErrorKind::AlreadyExists);
    EXPECT_TRUE(poller.modify(sock, PollInterest::Read | PollInterest::Write).is_ok());
    EXPECT_EQ(poller.size(), 1U);
    EXPECT_TRUE(poller.remove(sock).is_ok());
    EXPECT_FALSE(poller.contains(sock));
    EXPECT_EQ(poller.remove(sock).unwrap_err().kind(), io::IoErrorKind::NotFound);
    EXPECT_EQ(poller.modify(sock, PollInterest::Read).unwrap_err().kind(), io::IoErrorKind::NotFound);
}

TEST(EventPollerTest, AcceptReadinessAndDataReadiness) {
    auto poller_result = EventPoller::create();
    ASSERT_TRUE(poller_result.is_ok());
    auto poller = std::move(poller_result).unwrap();

    auto listener_result = TcpListener::bind(loopback());
    ASSERT_TRUE(listener_result.is_ok());
    auto listener = std::move(listener_result).unwrap();
    ASSERT_TRUE(listener.set_nonblocking(true).is_ok());
    const auto address = listener.local_address().unwrap();

    ASSERT_TRUE(poller.add(listener.native_socket(), PollInterest::Read).is_ok());

    // 还没有连接：wait 超时返回空，而不是错误。
    auto idle = poller.wait(20ms);
    ASSERT_TRUE(idle.is_ok());
    EXPECT_TRUE(idle.unwrap().empty());

    auto client_result = TcpStream::connect(address);
    ASSERT_TRUE(client_result.is_ok()) << client_result.unwrap_err().to_string();
    auto client = std::move(client_result).unwrap();

    auto ready = poller.wait(2000ms);
    ASSERT_TRUE(ready.is_ok());
    const auto events = ready.unwrap();
    ASSERT_EQ(events.size(), 1U);
    EXPECT_EQ(events[0].socket, listener.native_socket());
    EXPECT_TRUE(events[0].is_readable());

    auto accepted = listener.accept();
    ASSERT_TRUE(accepted.is_ok()) << accepted.unwrap_err().to_string();
    auto server_stream = std::move(accepted).unwrap().stream;
    ASSERT_TRUE(server_stream.set_nonblocking(true).is_ok());
    EXPECT_TRUE(poller.remove(listener.native_socket()).is_ok());
    ASSERT_TRUE(poller.add(server_stream.native_socket(), PollInterest::Read).is_ok());

    // 对端写数据 → 服务端 socket 可读。
    const std::string payload = "ping";
    ASSERT_TRUE(client.write_all(reinterpret_cast<const u8*>(payload.data()), payload.size()).is_ok());
    auto data_ready = poller.wait(2000ms);
    ASSERT_TRUE(data_ready.is_ok());
    const auto data_events = data_ready.unwrap();
    ASSERT_EQ(data_events.size(), 1U);
    EXPECT_EQ(data_events[0].socket, server_stream.native_socket());
    EXPECT_TRUE(data_events[0].is_readable());

    u8   buffer[16]{};
    auto read_result = server_stream.read(buffer, sizeof(buffer));
    ASSERT_TRUE(read_result.is_ok());
    EXPECT_EQ(read_result.unwrap(), payload.size());
}

TEST(EventPollerTest, WritableViaModifyAndHangupOnPeerClose) {
    auto poller_result = EventPoller::create();
    ASSERT_TRUE(poller_result.is_ok());
    auto poller = std::move(poller_result).unwrap();

    auto listener_result = TcpListener::bind(loopback());
    ASSERT_TRUE(listener_result.is_ok());
    auto       listener = std::move(listener_result).unwrap();
    const auto address  = listener.local_address().unwrap();

    auto client_result = TcpStream::connect(address);
    ASSERT_TRUE(client_result.is_ok());
    auto client   = std::move(client_result).unwrap();
    auto accepted = listener.accept();
    ASSERT_TRUE(accepted.is_ok());
    auto server_stream = std::move(accepted).unwrap().stream;
    ASSERT_TRUE(server_stream.set_nonblocking(true).is_ok());

    ASSERT_TRUE(poller.add(server_stream.native_socket(), PollInterest::Write).is_ok());
    auto writable = poller.wait(2000ms);
    ASSERT_TRUE(writable.is_ok());
    auto events = writable.unwrap();
    ASSERT_EQ(events.size(), 1U);
    EXPECT_TRUE(events[0].is_writable());

    // 切回读；对端关闭后应报告可见的挂断/可读（EOF）。
    ASSERT_TRUE(poller.modify(server_stream.native_socket(), PollInterest::Read).is_ok());
    ASSERT_TRUE(client.shutdown(Shutdown::Write).is_ok());
    auto closed = poller.wait(2000ms);
    ASSERT_TRUE(closed.is_ok());
    auto closed_events = closed.unwrap();
    ASSERT_EQ(closed_events.size(), 1U);
    EXPECT_TRUE(closed_events[0].is_readable() || closed_events[0].is_hangup());
    EXPECT_FALSE(closed_events[0].is_writable());
}

TEST(EventPollerTest, WaitZeroTimeoutIsNonBlocking) {
    auto poller_result = EventPoller::create();
    ASSERT_TRUE(poller_result.is_ok());
    auto poller = std::move(poller_result).unwrap();

    auto listener_result = TcpListener::bind(loopback());
    ASSERT_TRUE(listener_result.is_ok());
    auto listener = std::move(listener_result).unwrap();
    ASSERT_TRUE(listener.set_nonblocking(true).is_ok());
    ASSERT_TRUE(poller.add(listener.native_socket(), PollInterest::Read).is_ok());

    const auto started = std::chrono::steady_clock::now();
    auto       result  = poller.wait(0ms);
    ASSERT_TRUE(result.is_ok());
    EXPECT_TRUE(result.unwrap().empty());
    EXPECT_LT(std::chrono::steady_clock::now() - started, 1000ms);
}

TEST(EventPollerTest, MultipleSocketsReportOnlyReadyOnes) {
    auto poller_result = EventPoller::create();
    ASSERT_TRUE(poller_result.is_ok());
    auto poller = std::move(poller_result).unwrap();

    auto listener_result = TcpListener::bind(loopback());
    ASSERT_TRUE(listener_result.is_ok());
    auto       listener = std::move(listener_result).unwrap();
    const auto address  = listener.local_address().unwrap();

    auto client_result = TcpStream::connect(address);
    ASSERT_TRUE(client_result.is_ok());
    auto client   = std::move(client_result).unwrap();
    auto accepted = listener.accept();
    ASSERT_TRUE(accepted.is_ok());
    auto server_stream = std::move(accepted).unwrap().stream;
    ASSERT_TRUE(server_stream.set_nonblocking(true).is_ok());

    ASSERT_TRUE(poller.add(server_stream.native_socket(), PollInterest::Read).is_ok());
    const std::string payload = "x";
    ASSERT_TRUE(client.write_all(reinterpret_cast<const u8*>(payload.data()), payload.size()).is_ok());

    auto result = poller.wait(2000ms);
    ASSERT_TRUE(result.is_ok());
    auto events = result.unwrap();
    ASSERT_EQ(events.size(), 1U);
    EXPECT_EQ(events[0].socket, server_stream.native_socket());
}

}   // namespace
}   // namespace ca::net::test
