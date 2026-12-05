// Thin portable IPv4 socket layer over BSD sockets / Winsock2.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace wp::net {

#ifdef _WIN32
using SocketHandle = uintptr_t;  // SOCKET
constexpr SocketHandle kInvalidSocket = ~static_cast<uintptr_t>(0);
#else
using SocketHandle = int;
constexpr SocketHandle kInvalidSocket = -1;
#endif

// Call once per process (WSAStartup on Windows; ignores SIGPIPE on POSIX).
bool initialize();

struct Endpoint {
  uint32_t ip = 0;  // host byte order
  uint16_t port = 0;
  std::string str() const;
  std::string ipStr() const;
  bool operator==(const Endpoint& o) const { return ip == o.ip && port == o.port; }
  bool operator!=(const Endpoint& o) const { return !(*this == o); }
};

bool parseIpv4(const std::string& s, uint32_t& ipHostOrder);
std::string ipv4ToString(uint32_t ipHostOrder);
// Resolves a host name or dotted quad to an IPv4 address.
bool resolveIpv4(const std::string& host, uint32_t& ipHostOrder);

// sendto() on a handle owned elsewhere (thread-safe for UDP sockets).
int sendToHandle(SocketHandle h, const void* data, size_t len, const Endpoint& to);

int lastError();
bool isWouldBlock(int err);
std::string errorString(int err);

class Socket {
 public:
  Socket() = default;
  explicit Socket(SocketHandle h) : h_(h) {}
  ~Socket() { close(); }
  Socket(const Socket&) = delete;
  Socket& operator=(const Socket&) = delete;
  Socket(Socket&& o) noexcept : h_(o.h_) { o.h_ = kInvalidSocket; }
  Socket& operator=(Socket&& o) noexcept {
    if (this != &o) {
      close();
      h_ = o.h_;
      o.h_ = kInvalidSocket;
    }
    return *this;
  }

  static Socket udp();
  static Socket tcp();

  bool valid() const { return h_ != kInvalidSocket; }
  SocketHandle handle() const { return h_; }
  void close();

  bool setNonBlocking(bool on);
  bool setReuseAddr(bool on);
  bool setNoDelay(bool on);
  bool setBroadcast(bool on);
  bool setRecvBuffer(int bytes);
  bool setSendBuffer(int bytes);
  bool bind(const Endpoint& ep);
  bool listen(int backlog = 8);
  Socket accept(Endpoint* peer);
  // Blocking connect with a timeout; leaves the socket blocking.
  bool connect(const Endpoint& ep, int timeoutMs);
  Endpoint localEndpoint() const;

  // Return the byte count, or -1 on error (check lastError()/isWouldBlock()).
  int sendTo(const void* data, size_t len, const Endpoint& to);
  int recvFrom(void* buf, size_t cap, Endpoint& from);
  int send(const void* data, size_t len);
  int recv(void* buf, size_t cap);
  // Waits until readable; returns 1 readable, 0 timeout, -1 error.
  int waitReadable(int timeoutMs);

 private:
  SocketHandle h_ = kInvalidSocket;
};

enum PollFlags : short { kPollIn = 1, kPollOut = 2, kPollErr = 4, kPollHup = 8 };

struct PollItem {
  SocketHandle handle = kInvalidSocket;
  short events = 0;   // kPollIn | kPollOut
  short revents = 0;  // filled by poll()
};

// Returns the number of ready items, 0 on timeout, -1 on error.
int poll(PollItem* items, size_t count, int timeoutMs);

// A loopback UDP socket used to wake a thread blocked in poll().
class Waker {
 public:
  bool open();
  void wake();
  void drain();
  SocketHandle handle() const { return sock_.handle(); }

 private:
  Socket sock_;
  Endpoint self_;
};

}  // namespace wp::net
