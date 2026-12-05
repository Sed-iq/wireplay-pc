#include "net/socket.h"

#include <cstring>
#include <vector>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <mstcpip.h>
#include <windows.h>
#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
#endif
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace wp::net {

namespace {

sockaddr_in toSockaddr(const Endpoint& ep) {
  sockaddr_in sa;
  std::memset(&sa, 0, sizeof(sa));
  sa.sin_family = AF_INET;
  sa.sin_port = htons(ep.port);
  sa.sin_addr.s_addr = htonl(ep.ip);
  return sa;
}

Endpoint fromSockaddr(const sockaddr_in& sa) {
  Endpoint ep;
  ep.ip = ntohl(sa.sin_addr.s_addr);
  ep.port = ntohs(sa.sin_port);
  return ep;
}

#ifdef _WIN32
using SockLen = int;
inline SOCKET native(SocketHandle h) { return static_cast<SOCKET>(h); }
#else
using SockLen = socklen_t;
inline int native(SocketHandle h) { return h; }
#endif

}  // namespace

bool initialize() {
#ifdef _WIN32
  static bool done = false;
  if (done) return true;
  WSADATA wsa;
  if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return false;
  done = true;
  return true;
#else
  signal(SIGPIPE, SIG_IGN);
  return true;
#endif
}

std::string ipv4ToString(uint32_t ip) {
  return std::to_string((ip >> 24) & 255) + "." + std::to_string((ip >> 16) & 255) + "." +
         std::to_string((ip >> 8) & 255) + "." + std::to_string(ip & 255);
}

bool parseIpv4(const std::string& s, uint32_t& out) {
  uint32_t parts[4];
  int n = 0;
  size_t i = 0;
  while (n < 4) {
    if (i >= s.size() || s[i] < '0' || s[i] > '9') return false;
    uint32_t v = 0;
    int digits = 0;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
      v = v * 10 + static_cast<uint32_t>(s[i] - '0');
      if (++digits > 3 || v > 255) return false;
      ++i;
    }
    parts[n++] = v;
    if (n < 4) {
      if (i >= s.size() || s[i] != '.') return false;
      ++i;
    }
  }
  if (i != s.size()) return false;
  out = (parts[0] << 24) | (parts[1] << 16) | (parts[2] << 8) | parts[3];
  return true;
}

bool resolveIpv4(const std::string& host, uint32_t& out) {
  if (parseIpv4(host, out)) return true;
  addrinfo hints;
  std::memset(&hints, 0, sizeof(hints));
  hints.ai_family = AF_INET;
  addrinfo* res = nullptr;
  if (getaddrinfo(host.c_str(), nullptr, &hints, &res) != 0 || !res) return false;
  bool ok = false;
  for (addrinfo* a = res; a; a = a->ai_next) {
    if (a->ai_family == AF_INET && a->ai_addr) {
      out = ntohl(reinterpret_cast<sockaddr_in*>(a->ai_addr)->sin_addr.s_addr);
      ok = true;
      break;
    }
  }
  freeaddrinfo(res);
  return ok;
}

std::string Endpoint::ipStr() const { return ipv4ToString(ip); }
std::string Endpoint::str() const { return ipv4ToString(ip) + ":" + std::to_string(port); }

int lastError() {
#ifdef _WIN32
  return WSAGetLastError();
#else
  return errno;
#endif
}

bool isWouldBlock(int err) {
#ifdef _WIN32
  return err == WSAEWOULDBLOCK || err == WSAEINPROGRESS;
#else
  return err == EAGAIN || err == EWOULDBLOCK || err == EINPROGRESS;
#endif
}

std::string errorString(int err) {
#ifdef _WIN32
  wchar_t* buf = nullptr;
  FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                     FORMAT_MESSAGE_IGNORE_INSERTS,
                 nullptr, static_cast<DWORD>(err), 0, reinterpret_cast<LPWSTR>(&buf), 0, nullptr);
  std::string out;
  if (buf) {
    int n = WideCharToMultiByte(CP_UTF8, 0, buf, -1, nullptr, 0, nullptr, nullptr);
    if (n > 1) {
      out.resize(static_cast<size_t>(n - 1));
      WideCharToMultiByte(CP_UTF8, 0, buf, -1, &out[0], n, nullptr, nullptr);
    }
    LocalFree(buf);
  }
  while (!out.empty() && (out.back() == '\n' || out.back() == '\r' || out.back() == ' '))
    out.pop_back();
  return out + " (" + std::to_string(err) + ")";
#else
  return std::string(std::strerror(err)) + " (" + std::to_string(err) + ")";
#endif
}

Socket Socket::udp() {
  Socket s(static_cast<SocketHandle>(::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP)));
#ifdef _WIN32
  if (s.valid()) {
    // Without this, an ICMP "port unreachable" makes the next recvfrom fail
    // with WSAECONNRESET.
    BOOL newBehavior = FALSE;
    DWORD bytes = 0;
    WSAIoctl(native(s.h_), SIO_UDP_CONNRESET, &newBehavior, sizeof(newBehavior), nullptr, 0,
             &bytes, nullptr, nullptr);
  }
#endif
  return s;
}

Socket Socket::tcp() {
  return Socket(static_cast<SocketHandle>(::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)));
}

void Socket::close() {
  if (h_ == kInvalidSocket) return;
#ifdef _WIN32
  ::closesocket(native(h_));
#else
  ::close(h_);
#endif
  h_ = kInvalidSocket;
}

bool Socket::setNonBlocking(bool on) {
#ifdef _WIN32
  u_long mode = on ? 1 : 0;
  return ioctlsocket(native(h_), FIONBIO, &mode) == 0;
#else
  int flags = fcntl(h_, F_GETFL, 0);
  if (flags < 0) return false;
  flags = on ? (flags | O_NONBLOCK) : (flags & ~O_NONBLOCK);
  if (fcntl(h_, F_SETFL, flags) != 0) return false;
  fcntl(h_, F_SETFD, FD_CLOEXEC);
  return true;
#endif
}

bool Socket::setReuseAddr(bool on) {
#ifdef _WIN32
  // SO_REUSEADDR on Windows allows port stealing; use exclusive use instead.
  BOOL v = on ? TRUE : FALSE;
  return setsockopt(native(h_), SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&v),
                    sizeof(v)) == 0;
#else
  int v = on ? 1 : 0;
  return setsockopt(h_, SOL_SOCKET, SO_REUSEADDR, &v, sizeof(v)) == 0;
#endif
}

bool Socket::setNoDelay(bool on) {
  int v = on ? 1 : 0;
  return setsockopt(native(h_), IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&v),
                    sizeof(v)) == 0;
}

bool Socket::setBroadcast(bool on) {
  int v = on ? 1 : 0;
  return setsockopt(native(h_), SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&v),
                    sizeof(v)) == 0;
}

bool Socket::setRecvBuffer(int bytes) {
  return setsockopt(native(h_), SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&bytes),
                    sizeof(bytes)) == 0;
}

bool Socket::setSendBuffer(int bytes) {
  return setsockopt(native(h_), SOL_SOCKET, SO_SNDBUF, reinterpret_cast<const char*>(&bytes),
                    sizeof(bytes)) == 0;
}

bool Socket::bind(const Endpoint& ep) {
  sockaddr_in sa = toSockaddr(ep);
  return ::bind(native(h_), reinterpret_cast<sockaddr*>(&sa), sizeof(sa)) == 0;
}

bool Socket::listen(int backlog) { return ::listen(native(h_), backlog) == 0; }

Socket Socket::accept(Endpoint* peer) {
  sockaddr_in sa;
  SockLen len = sizeof(sa);
  auto h = ::accept(native(h_), reinterpret_cast<sockaddr*>(&sa), &len);
  Socket s(static_cast<SocketHandle>(h));
  if (s.valid() && peer) *peer = fromSockaddr(sa);
  return s;
}

bool Socket::connect(const Endpoint& ep, int timeoutMs) {
  if (!setNonBlocking(true)) return false;
  sockaddr_in sa = toSockaddr(ep);
  int r = ::connect(native(h_), reinterpret_cast<sockaddr*>(&sa), sizeof(sa));
  if (r != 0) {
    const int err = lastError();
    if (!isWouldBlock(err)) return false;
    PollItem item{h_, kPollOut, 0};
    if (poll(&item, 1, timeoutMs) <= 0) return false;
    int soErr = 0;
    SockLen len = sizeof(soErr);
    getsockopt(native(h_), SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&soErr), &len);
    if (soErr != 0) return false;
  }
  return setNonBlocking(false);
}

Endpoint Socket::localEndpoint() const {
  sockaddr_in sa;
  std::memset(&sa, 0, sizeof(sa));
  SockLen len = sizeof(sa);
  getsockname(native(h_), reinterpret_cast<sockaddr*>(&sa), &len);
  return fromSockaddr(sa);
}

int sendToHandle(SocketHandle h, const void* data, size_t len, const Endpoint& to) {
  sockaddr_in sa = toSockaddr(to);
#ifdef _WIN32
  return ::sendto(native(h), static_cast<const char*>(data), static_cast<int>(len), 0,
                  reinterpret_cast<sockaddr*>(&sa), sizeof(sa));
#else
  return static_cast<int>(::sendto(h, data, len, MSG_NOSIGNAL, reinterpret_cast<sockaddr*>(&sa),
                                   sizeof(sa)));
#endif
}

int Socket::sendTo(const void* data, size_t len, const Endpoint& to) {
  return sendToHandle(h_, data, len, to);
}

int Socket::recvFrom(void* buf, size_t cap, Endpoint& from) {
  sockaddr_in sa;
  SockLen len = sizeof(sa);
#ifdef _WIN32
  int n = ::recvfrom(native(h_), static_cast<char*>(buf), static_cast<int>(cap), 0,
                     reinterpret_cast<sockaddr*>(&sa), &len);
#else
  int n = static_cast<int>(::recvfrom(h_, buf, cap, 0, reinterpret_cast<sockaddr*>(&sa), &len));
#endif
  if (n >= 0) from = fromSockaddr(sa);
  return n;
}

int Socket::send(const void* data, size_t len) {
#ifdef _WIN32
  return ::send(native(h_), static_cast<const char*>(data), static_cast<int>(len), 0);
#else
  return static_cast<int>(::send(h_, data, len, MSG_NOSIGNAL));
#endif
}

int Socket::recv(void* buf, size_t cap) {
#ifdef _WIN32
  return ::recv(native(h_), static_cast<char*>(buf), static_cast<int>(cap), 0);
#else
  return static_cast<int>(::recv(h_, buf, cap, 0));
#endif
}

int Socket::waitReadable(int timeoutMs) {
  PollItem item{h_, kPollIn, 0};
  int r = poll(&item, 1, timeoutMs);
  if (r < 0) return -1;
  return r > 0 ? 1 : 0;
}

int poll(PollItem* items, size_t count, int timeoutMs) {
#ifdef _WIN32
  std::vector<WSAPOLLFD> fds(count);
  for (size_t i = 0; i < count; ++i) {
    fds[i].fd = native(items[i].handle);
    fds[i].events = 0;
    if (items[i].events & kPollIn) fds[i].events |= POLLRDNORM;
    if (items[i].events & kPollOut) fds[i].events |= POLLWRNORM;
    fds[i].revents = 0;
  }
  int r = WSAPoll(fds.data(), static_cast<ULONG>(count), timeoutMs);
  for (size_t i = 0; i < count; ++i) {
    short rv = 0;
    if (fds[i].revents & (POLLRDNORM | POLLRDBAND)) rv |= kPollIn;
    if (fds[i].revents & POLLWRNORM) rv |= kPollOut;
    if (fds[i].revents & (POLLERR | POLLNVAL)) rv |= kPollErr;
    if (fds[i].revents & POLLHUP) rv |= kPollHup;
    items[i].revents = rv;
  }
  return r;
#else
  std::vector<pollfd> fds(count);
  for (size_t i = 0; i < count; ++i) {
    fds[i].fd = items[i].handle;
    fds[i].events = 0;
    if (items[i].events & kPollIn) fds[i].events |= POLLIN;
    if (items[i].events & kPollOut) fds[i].events |= POLLOUT;
    fds[i].revents = 0;
  }
  int r;
  do {
    r = ::poll(fds.data(), static_cast<nfds_t>(count), timeoutMs);
  } while (r < 0 && errno == EINTR);
  for (size_t i = 0; i < count; ++i) {
    short rv = 0;
    if (fds[i].revents & POLLIN) rv |= kPollIn;
    if (fds[i].revents & POLLOUT) rv |= kPollOut;
    if (fds[i].revents & (POLLERR | POLLNVAL)) rv |= kPollErr;
    if (fds[i].revents & POLLHUP) rv |= kPollHup;
    items[i].revents = rv;
  }
  return r;
#endif
}

bool Waker::open() {
  sock_ = Socket::udp();
  if (!sock_.valid()) return false;
  Endpoint lo{0x7F000001u, 0};
  if (!sock_.bind(lo)) return false;
  sock_.setNonBlocking(true);
  self_ = sock_.localEndpoint();
  self_.ip = 0x7F000001u;
  return self_.port != 0;
}

void Waker::wake() {
  const uint8_t b = 1;
  sock_.sendTo(&b, 1, self_);
}

void Waker::drain() {
  uint8_t buf[64];
  Endpoint from;
  for (int i = 0; i < 64; ++i) {
    if (sock_.recvFrom(buf, sizeof(buf), from) < 0) break;
  }
}

}  // namespace wp::net
