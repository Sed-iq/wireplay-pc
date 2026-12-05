#include "net/netif.h"

#include <algorithm>
#include <cctype>

#include "net/socket.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <windows.h>
#else
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <unistd.h>
#endif

namespace wp::net {

namespace {

std::string lower(std::string s) {
  for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

#ifdef _WIN32
std::string narrow(const wchar_t* w) {
  if (!w) return std::string();
  int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
  if (n <= 1) return std::string();
  std::string out(static_cast<size_t>(n - 1), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w, -1, &out[0], n, nullptr, nullptr);
  return out;
}
#endif

int rank(const NetInterface& n) {
  // 192.168/16 first (typical home Wi-Fi), then 10/8, then 172.16/12,
  // then everything else.
  if ((n.ip >> 16) == 0xC0A8) return 0;
  if ((n.ip >> 24) == 10) return 1;
  if ((n.ip >> 20) == 0xAC1) return 2;
  return 3;
}

}  // namespace

bool isPrivateIPv4(uint32_t ip) {
  return (ip >> 24) == 10 || (ip >> 20) == 0xAC1 || (ip >> 16) == 0xC0A8;
}

bool isVirtualAdapterName(const std::string& raw) {
  const std::string s = lower(raw);
  static const char* prefixes[] = {"docker", "br-", "veth", "virbr", "vboxnet", "vmnet", "lxcbr",
                                   "lxdbr", "podman", "cni", "flannel", "kube", "tun", "tap",
                                   "zt", "vnet", "waydroid"};
  for (const char* p : prefixes)
    if (s.rfind(p, 0) == 0) return true;
  static const char* contains[] = {"virtual", "vmware", "virtualbox", "hyper-v", "vethernet",
                                   "loopback", "tap-windows", "wintun", "wsl", "pseudo",
                                   "bluetooth"};
  for (const char* c : contains)
    if (s.find(c) != std::string::npos) return true;
  return false;
}

std::string hostName() {
#ifdef _WIN32
  wchar_t buf[256];
  DWORD n = 256;
  if (GetComputerNameExW(ComputerNameDnsHostname, buf, &n) && n > 0) return narrow(buf);
  n = 256;
  if (GetComputerNameW(buf, &n)) return narrow(buf);
  return "Wireplay PC";
#else
  char buf[256] = {0};
  if (gethostname(buf, sizeof(buf) - 1) == 0 && buf[0]) {
    std::string s(buf);
    const size_t dot = s.find('.');
    if (dot != std::string::npos && dot > 0) s.resize(dot);
    return s;
  }
  return "Wireplay PC";
#endif
}

std::vector<NetInterface> enumerateIPv4(bool includeVirtual) {
  std::vector<NetInterface> out;
#ifdef _WIN32
  ULONG size = 16 * 1024;
  std::vector<unsigned char> buf;
  ULONG ret = ERROR_BUFFER_OVERFLOW;
  for (int attempt = 0; attempt < 4 && ret == ERROR_BUFFER_OVERFLOW; ++attempt) {
    buf.resize(size);
    ret = GetAdaptersAddresses(AF_INET,
                               GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST |
                                   GAA_FLAG_SKIP_DNS_SERVER,
                               nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data()), &size);
  }
  if (ret != NO_ERROR) return out;
  for (auto* a = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data()); a; a = a->Next) {
    if (a->OperStatus != IfOperStatusUp) continue;
    if (a->IfType == IF_TYPE_SOFTWARE_LOOPBACK || a->IfType == IF_TYPE_TUNNEL) continue;
    const std::string friendly = narrow(a->FriendlyName);
    const std::string desc = narrow(a->Description);
    const bool virt = isVirtualAdapterName(friendly) || isVirtualAdapterName(desc);
    for (auto* u = a->FirstUnicastAddress; u; u = u->Next) {
      if (!u->Address.lpSockaddr || u->Address.lpSockaddr->sa_family != AF_INET) continue;
      const auto* sin = reinterpret_cast<const sockaddr_in*>(u->Address.lpSockaddr);
      NetInterface n;
      n.ip = ntohl(sin->sin_addr.s_addr);
      n.name = friendly.empty() ? desc : friendly;
      const unsigned prefix = u->OnLinkPrefixLength;
      n.mask = (prefix == 0 || prefix > 32) ? 0 : (0xFFFFFFFFu << (32 - prefix));
      n.isVirtual = virt;
      out.push_back(n);
    }
  }
#else
  ifaddrs* list = nullptr;
  if (getifaddrs(&list) != 0) return out;
  for (ifaddrs* a = list; a; a = a->ifa_next) {
    if (!a->ifa_addr || a->ifa_addr->sa_family != AF_INET) continue;
    if (!(a->ifa_flags & IFF_UP) || !(a->ifa_flags & IFF_RUNNING)) continue;
    if (a->ifa_flags & IFF_LOOPBACK) continue;
    NetInterface n;
    n.ip = ntohl(reinterpret_cast<sockaddr_in*>(a->ifa_addr)->sin_addr.s_addr);
    if (a->ifa_netmask)
      n.mask = ntohl(reinterpret_cast<sockaddr_in*>(a->ifa_netmask)->sin_addr.s_addr);
    n.name = a->ifa_name ? a->ifa_name : "";
    n.isVirtual = isVirtualAdapterName(n.name);
    out.push_back(n);
  }
  freeifaddrs(list);
#endif
  std::vector<NetInterface> filtered;
  for (auto& n : out) {
    if ((n.ip >> 24) == 127) continue;        // loopback
    if ((n.ip >> 16) == 0xA9FE) continue;     // 169.254/16 link-local
    if (n.ip == 0) continue;
    if (n.isVirtual && !includeVirtual) continue;
    n.isPrivate = isPrivateIPv4(n.ip);
    n.address = ipv4ToString(n.ip);
    if (std::any_of(filtered.begin(), filtered.end(),
                    [&](const NetInterface& f) { return f.ip == n.ip; }))
      continue;
    filtered.push_back(n);
  }
  std::stable_sort(filtered.begin(), filtered.end(), [](const NetInterface& a, const NetInterface& b) {
    return rank(a) < rank(b);
  });
  return filtered;
}

}  // namespace wp::net
