# libca_net

跨平台网络子库：地址、DNS、TCP、UDP。命名空间 `ca::net`。

> 设计与选型见 `doc/net-design.rst`；以下为快速示例。接口签名见头文件 Doxygen 注释。

## 地址与 DNS

```cpp
auto ip = ca::net::IpAddress::parse("127.0.0.1").unwrap();
ca::net::SocketAddress address(ip, 8080);

auto resolved = ca::net::DnsResolver::resolve("localhost", 8080);
```

IPv6 socket 地址文本必须带方括号（`[::1]:8080`）；link-link scope 用数字形式（`[fe80::1%3]:8080`）。

## TCP 客户端

```cpp
auto connected = ca::net::TcpStream::connect("example.com", 80);
if (connected.is_err()) { /* ... */ return; }
auto stream = std::move(connected).unwrap();

const std::string request = "GET / HTTP/1.0\r\n\r\n";
stream.write_all(reinterpret_cast<const u8*>(request.data()), request.size());
auto response = stream.read_to_end(1024 * 1024);
```

`TcpStream` 实现 `io::Reader` / `io::Writer`，可直接配合 `read_exact()`、`write_all()`、`BufReader`、`BufWriter`。

## TCP 服务端

```cpp
ca::net::SocketAddress bind_address(ca::net::IpAddress::unspecified_v4(), 8080);
ca::net::TcpListenerOptions listener_options;
listener_options.backlog = 128;
listener_options.reuse_address = true;
auto listener = ca::net::TcpListener::bind(bind_address, listener_options).unwrap();

auto accepted = listener.accept().unwrap();
auto stream = std::move(accepted.stream);
```

端口设为 0 时可经 `local_address()` 读取系统分配的实际端口。

## 超时与非阻塞

```cpp
auto stream = ca::net::TcpStream::connect_timeout(address, std::chrono::milliseconds(500));
auto host_stream = ca::net::TcpStream::connect_timeout(
    "example.com", 80, std::chrono::milliseconds(500));
socket.set_nonblocking(true);
socket.set_read_timeout(std::chrono::milliseconds(200));
```

清除 timeout 传 `std::nullopt`。非阻塞暂时不可完成时返回 `WouldBlock`；POSIX 读写 timeout 到期内核也可能报告为 `WouldBlock`，跨平台代码应同时处理 `WouldBlock` 和 `TimedOut`。 hostname 版本的连接 timeout 从 DNS 解析完成后开始计时，并由所有候选地址共享。

## EventPoller 就绪轮询

```cpp
auto poller = ca::net::EventPoller::create().unwrap();
poller.add(stream.native_socket(), ca::net::PollInterest::Read);
auto events = poller.wait(std::chrono::milliseconds(100)).unwrap();
for (const auto& e : events) {
    if (e.is_readable()) { /* accept / read：socket 应设为非阻塞 */ }
}
```

`EventPoller` 是跨平台 readiness 轮询器（Windows `WSAPoll` / POSIX `poll()`）：
`wait()` 只报告就绪状态，不读写、不持有 socket、不改变其非阻塞状态。
注册前先 `set_nonblocking(true)`，注销后再关闭 socket。设计见 `doc:net-design-event-poller`。

## UDP

```cpp
auto socket = ca::net::UdpSocket::bind(
    ca::net::SocketAddress(ca::net::IpAddress::unspecified_v4(), 0)).unwrap();

socket.send_to(payload.data(), payload.size(), destination);
u8 buffer[2048]{};
auto received = socket.receive_from(buffer, sizeof(buffer)).unwrap();
```

UDP 保留数据报边界，不实现 `Reader` / `Writer`。零长度数据报是合法消息，不表示 EOF。
