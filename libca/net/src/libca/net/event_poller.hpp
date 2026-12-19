#pragma once

#include <chrono>
#include <optional>
#include <vector>

#include "libca/core/datatype.hpp"
#include "libca/io/error.hpp"
#include "libca/net/socket.hpp"

namespace ca::net {

/// @brief poller 关心的就绪条件；可组合。
/// @note 注册时至少要有 Read 或 Write 之一，None 返回 InvalidInput。
enum class PollInterest : u8 {
    None  = 0,   ///< 不关心任何事件（仅用于比较，不能注册）
    Read  = 1,   ///< 可读：accept 就绪、有数据可读或对端关闭
    Write = 2,   ///< 可写：发送缓冲有空间、非阻塞 connect 完成
};

/// @brief 一次 wait() 报告的 socket 事件；可组合。
enum class PollEvents : u8 {
    None     = 0,
    Readable = 1,
    Writable = 2,
    Error    = 4,   ///< 对应的 socket 出现错误（可用 SO_ERROR 读取）
    Hangup   = 8,   ///< 对端关闭或连接挂断；通常同时带 Readable，此时 read 返回 0
    Invalid  = 16   ///< 注册的 socket 已无效（被关闭或从未有效）
};

constexpr PollInterest operator|(PollInterest lhs, PollInterest rhs) noexcept {
    return static_cast<PollInterest>(static_cast<u8>(lhs) | static_cast<u8>(rhs));
}

constexpr PollInterest operator&(PollInterest lhs, PollInterest rhs) noexcept {
    return static_cast<PollInterest>(static_cast<u8>(lhs) & static_cast<u8>(rhs));
}

constexpr PollInterest& operator|=(PollInterest& lhs, PollInterest rhs) noexcept {
    lhs = lhs | rhs;
    return lhs;
}

constexpr PollInterest& operator&=(PollInterest& lhs, PollInterest rhs) noexcept {
    lhs = lhs & rhs;
    return lhs;
}

constexpr PollEvents operator|(PollEvents lhs, PollEvents rhs) noexcept {
    return static_cast<PollEvents>(static_cast<u8>(lhs) | static_cast<u8>(rhs));
}

constexpr PollEvents operator&(PollEvents lhs, PollEvents rhs) noexcept {
    return static_cast<PollEvents>(static_cast<u8>(lhs) & static_cast<u8>(rhs));
}

constexpr PollEvents& operator|=(PollEvents& lhs, PollEvents rhs) noexcept {
    lhs = lhs | rhs;
    return lhs;
}

constexpr PollEvents& operator&=(PollEvents& lhs, PollEvents rhs) noexcept {
    lhs = lhs & rhs;
    return lhs;
}

/// @brief 判定事件集合里是否包含某个标志。
constexpr bool any_of(PollEvents events, PollEvents flag) noexcept {
    return (events & flag) != PollEvents::None;
}

/// @brief 判定 interest 里是否包含某个关心条件。
constexpr bool any_of(PollInterest interest, PollInterest flag) noexcept {
    return (interest & flag) != PollInterest::None;
}

/// @brief wait() 报告的一条就绪事件。
struct PollEvent {
    /// 报告事件的 socket（调用方注册时的原生值）。
    RawSocket socket{invalid_raw_socket()};

    /// 本次就绪的事件集合；可能同时包含多个标志。
    PollEvents events{PollEvents::None};

    bool is_readable() const noexcept { return any_of(events, PollEvents::Readable); }

    bool is_writable() const noexcept { return any_of(events, PollEvents::Writable); }

    bool is_error() const noexcept { return any_of(events, PollEvents::Error); }

    bool is_hangup() const noexcept { return any_of(events, PollEvents::Hangup); }

    bool is_invalid() const noexcept { return any_of(events, PollEvents::Invalid); }
};

/// @brief 跨平台 socket readiness 轮询器：POSIX poll() / Windows WSAPoll() 的统一封装。
///
/// 只报告就绪状态，不做读写；调用方拿到事件后在非阻塞 socket 上自行 accept / read / write。
/// 这是事件循环的地基（reactor 的 poll 部分），不提供回调、定时器或任务队列。
/// 设计取舍见 doc:net-design-event-poller。
///
/// 不持有 socket 所有权，注册的 RawSocket 必须保持有效且非阻塞，直到 remove()。
/// 同一个 socket 不能重复注册；在 poller 存活期间删除已注册 socket 前必须先 remove()，
/// 否则 wait() 会报告 Invalid/Error 事件。
/// wait() 是阻塞调用，不做线程安全承诺：并发 add/modify/remove 需要调用方加锁。
class EventPoller {
public:
    EventPoller(const EventPoller&)            = delete;
    EventPoller& operator=(const EventPoller&) = delete;

    /// @brief 转移轮询器及其已注册表；被移动对象变为空。
    EventPoller(EventPoller&& other) noexcept;
    EventPoller& operator=(EventPoller&& other) noexcept;

    /// @brief 释放轮询器资源；不解绑、不关闭已注册的 socket。
    ~EventPoller();

    /// @brief 创建空的轮询器（Windows 上会先做 WSAStartup 幂等初始化）。
    static io::IoResult<EventPoller> create();

    /// @brief 注册 socket 及关心的条件；重复注册返回 AlreadyExists。
    io::IoResult<void> add(RawSocket socket, PollInterest interest);

    /// @brief 修改已注册 socket 的关心条件；未注册返回 NotFound。
    io::IoResult<void> modify(RawSocket socket, PollInterest interest);

    /// @brief 注销 socket；未注册返回 NotFound。
    io::IoResult<void> remove(RawSocket socket);

    /// @brief 阻塞等待，直到至少一个 socket 就绪或 timeout 到期。
    /// @param timeout 等待上限；nullopt 表示无限等待，0 表示只做一次非阻塞轮询。
    /// @return 就绪事件列表（没有事件就是空列表，超时不是错误）；系统错误返回 IoError。
    /// @note POSIX 上被信号打断返回 Interrupted，调用方可以重新 wait()。
    io::IoResult<std::vector<PollEvent>> wait(std::optional<std::chrono::milliseconds> timeout);

    /// @brief 当前已注册的 socket 数量。
    usize size() const noexcept;

    /// @brief 是否已注册该 socket。
    bool contains(RawSocket socket) const noexcept;

private:
    EventPoller() noexcept = default;

    struct Entry {
        RawSocket    socket{invalid_raw_socket()};
        PollInterest interest{PollInterest::None};
    };

    std::vector<Entry> entries_;
};

}   // namespace ca::net
