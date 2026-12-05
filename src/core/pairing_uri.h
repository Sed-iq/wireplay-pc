// QR pairing URI: wireplay://connect?v=1&h=...&p=...&u=...&k=...&n=...
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace wp::proto {

struct PairingInfo {
  int version = 1;
  std::vector<std::string> hosts;
  uint16_t tcpPort = 47820;
  uint16_t udpPort = 47821;
  std::string pin;
  std::string name;
};

std::string percentEncode(const std::string& s);
// Decodes %XX sequences; '+' decodes to a space (form encoding, as Dart's
// Uri.queryParameters does). Invalid escapes are kept literally.
std::string percentDecode(const std::string& s);

std::string buildPairingUri(const PairingInfo& info);
std::optional<PairingInfo> parsePairingUri(const std::string& uri);

// True if `pin` is exactly six ASCII digits.
bool isValidPin(const std::string& pin);

}  // namespace wp::proto
