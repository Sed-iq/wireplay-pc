// LAN interface enumeration (getifaddrs / GetAdaptersAddresses).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace wp::net {

struct NetInterface {
  std::string name;  // interface / adapter friendly name (UTF-8)
  std::string address;
  uint32_t ip = 0;     // host order
  uint32_t mask = 0;   // host order (0 if unknown)
  bool isPrivate = false;
  bool isVirtual = false;
  uint32_t broadcast() const { return mask ? ((ip & mask) | ~mask) : 0xFFFFFFFFu; }
};

// IPv4 candidates for the QR code: loopback and link-local are always
// skipped, virtual adapters (docker, vbox, vmnet, veth, Hyper-V...) are
// skipped unless `includeVirtual`. Private ranges come first.
std::vector<NetInterface> enumerateIPv4(bool includeVirtual = false);

bool isPrivateIPv4(uint32_t ip);
bool isVirtualAdapterName(const std::string& nameOrDescription);
std::string hostName();

}  // namespace wp::net
