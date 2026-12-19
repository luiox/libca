#include "libca/net/event_poller.hpp"

#include <algorithm>
#include <limits>
#include <thread>
#include <utility>

#include "libca/net/detail/socket_platform.hpp"

#if !defined(_WIN32)
#    include <cerrno>
#    include <poll.h>
#    include <unistd.h>
#endif

namespace ca::net {
namespace {

#if defined(_WIN32)
int to_poll_fd(RawSocket socket) noexcept {
    return static_cast<int>(socket);
}
#else
int to_poll_fd(RawSocket socket) noexcept {
    return static_cast<int>(socket);
}
#endif

/// 把 POSIX poll 的超时毫秒数裁剪到 int 范围；-1 表示无限等待。
int clamp_timeout(std::optional<std::chrono::milliseconds> timeout) noexcept {
    if (!timeout.has_value())
        return -1;
    const auto count = timeout->count();
    if (count < 0)
        return 0;
    if (count > static_cast<long long>(std::numeric_limits<int>::max()))
        return std::numeric_limits<int>::max();
    return static_cast<int>(count);
}

/// 检查 interest 只包含已定义的位，且至少有一位。
bool valid_interest(PollInterest interest) noexcept {
    const u8     raw  = static_cast<u8>(interest);
    constexpr u8 mask = static_cast<u8>(PollInterest::Read) | static_cast<u8>(PollInterest::Write);
    return raw != 0 && (raw & ~mask) == 0;
}

/// 检查 socket 是否可能有效（Windows 上 SOCKET 的无效值是 ~0，POSIX 上是 -1）。
bool socket_value_valid(RawSocket socket) noexcept {
    return detail::native_socket_is_valid(detail::to_native_socket(socket));
}

/// 把平台 poll 的 revents 映射成 PollEvents。
PollEvents map_revents(
#if defined(_WIN32)
    short revents
#else
    short revents
#endif
    ) noexcept {
    PollEvents events = PollEvents::None;
#if defined(_WIN32)
    if (revents & (POLLRDNORM | POLLRDBAND | POLLIN))
        events |= PollEvents::Readable;
    if (revents & (POLLWRNORM | POLLWRBAND | POLLOUT))
        events |= PollEvents::Writable;
#else
    if (revents & (POLLIN | POLLRDNORM | POLLRDBAND))
        events |= PollEvents::Readable;
    if (revents & (POLLOUT | POLLWRNORM | POLLWRBAND))
        events |= PollEvents::Writable;
#endif
    if (revents & POLLERR)
        events |= PollEvents::Error;
    if (revents & POLLHUP)
        events |= PollEvents::Hangup;
    if (revents & POLLNVAL)
        events |= PollEvents::Invalid;
    return events;
}

#if defined(_WIN32)
short to_poll_events(PollInterest interest) noexcept {
    short events = 0;
    if (any_of(interest, PollInterest::Read))
        events |= POLLRDNORM;
    if (any_of(interest, PollInterest::Write))
        events |= POLLWRNORM;
    return events;
}

int wait_system(std::vector<WSAPOLLFD>& fds, int timeout) noexcept {
    return ::WSAPoll(fds.data(), static_cast<ULONG>(fds.size()), timeout);
}
#else
short to_poll_events(PollInterest interest) noexcept {
    short events = 0;
    if (any_of(interest, PollInterest::Read))
        events |= POLLIN;
    if (any_of(interest, PollInterest::Write))
        events |= POLLOUT;
    return events;
}

int wait_system(std::vector<struct pollfd>& fds, int timeout) noexcept {
    return ::poll(fds.data(), fds.size(), timeout);
}
#endif

#if defined(_WIN32)
using NativePollFd = WSAPOLLFD;
#else
using NativePollFd = struct pollfd;
#endif

}   // namespace

EventPoller::EventPoller(EventPoller&& other) noexcept
    : entries_(std::move(other.entries_)) {
    other.entries_.clear();
}

EventPoller& EventPoller::operator=(EventPoller&& other) noexcept {
    if (this != &other)
        entries_ = std::move(other.entries_);
    return *this;
}

EventPoller::~EventPoller() = default;

io::IoResult<EventPoller> EventPoller::create() {
    auto runtime = detail::ensure_socket_runtime();
    if (runtime.is_err())
        return ca::core::Err(runtime.unwrap_err());
    return ca::core::Ok(EventPoller());
}

io::IoResult<void> EventPoller::add(RawSocket socket, PollInterest interest) {
    if (!socket_value_valid(socket) || !valid_interest(interest)) {
        return ca::core::Err(
            io::IoError::from_kind(io::IoErrorKind::InvalidInput, "event poller: invalid socket or interest"));
    }
    if (contains(socket)) {
        return ca::core::Err(
            io::IoError::from_kind(io::IoErrorKind::AlreadyExists, "event poller: socket already registered"));
    }
    entries_.push_back(Entry{socket, interest});
    return ca::core::Ok();
}

io::IoResult<void> EventPoller::modify(RawSocket socket, PollInterest interest) {
    if (!valid_interest(interest)) {
        return ca::core::Err(io::IoError::from_kind(io::IoErrorKind::InvalidInput, "event poller: invalid interest"));
    }
    for (auto& entry : entries_) {
        if (entry.socket == socket) {
            entry.interest = interest;
            return ca::core::Ok();
        }
    }
    return ca::core::Err(io::IoError::from_kind(io::IoErrorKind::NotFound, "event poller: socket not registered"));
}

io::IoResult<void> EventPoller::remove(RawSocket socket) {
    const auto it =
        std::find_if(entries_.begin(), entries_.end(), [socket](const Entry& entry) { return entry.socket == socket; });
    if (it == entries_.end()) {
        return ca::core::Err(io::IoError::from_kind(io::IoErrorKind::NotFound, "event poller: socket not registered"));
    }
    entries_.erase(it);
    return ca::core::Ok();
}

bool EventPoller::contains(RawSocket socket) const noexcept {
    return std::any_of(
        entries_.begin(), entries_.end(), [socket](const Entry& entry) { return entry.socket == socket; });
}

usize EventPoller::size() const noexcept {
    return entries_.size();
}

io::IoResult<std::vector<PollEvent>> EventPoller::wait(std::optional<std::chrono::milliseconds> timeout) {
    if (entries_.empty()) {
        // 空表：没有可等待的对象。Windows 的 WSAPoll 对空表返回 WSAEINVAL，
        // 这里统一用 sleep 实现超时语义，保持跨平台一致。
        if (timeout.has_value() && timeout->count() > 0)
            std::this_thread::sleep_for(*timeout);
        return ca::core::Ok(std::vector<PollEvent>());
    }

    std::vector<NativePollFd> fds(entries_.size());
    for (usize i = 0; i < entries_.size(); ++i) {
        fds[i].fd      = to_poll_fd(entries_[i].socket);
        fds[i].events  = to_poll_events(entries_[i].interest);
        fds[i].revents = 0;
    }

    const int timeout_ms = clamp_timeout(timeout);
    const int ready      = wait_system(fds, timeout_ms);
    if (ready < 0) {
        if (
#if defined(_WIN32)
            WSAGetLastError() == WSAEINTR
#else
            errno == EINTR
#endif
        ) {
            return ca::core::Err(io::IoError::from_kind(io::IoErrorKind::Interrupted, "event poller: interrupted"));
        }
        return ca::core::Err(detail::last_socket_error("event poller wait"));
    }
    if (ready == 0)
        return ca::core::Ok(std::vector<PollEvent>());

    std::vector<PollEvent> out;
    out.reserve(static_cast<usize>(ready));
    for (usize i = 0; i < fds.size(); ++i) {
        if (fds[i].revents == 0)
            continue;
        out.push_back(PollEvent{entries_[i].socket, map_revents(fds[i].revents)});
    }
    return ca::core::Ok(std::move(out));
}

}   // namespace ca::net
