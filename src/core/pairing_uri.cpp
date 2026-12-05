#include "core/pairing_uri.h"

#include <cctype>
#include <cstdlib>

namespace wp::proto {
namespace {

int hexVal(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

bool parsePort(const std::string& s, uint16_t& out) {
  if (s.empty() || s.size() > 5) return false;
  long v = 0;
  for (char c : s) {
    if (c < '0' || c > '9') return false;
    v = v * 10 + (c - '0');
  }
  if (v < 1 || v > 65535) return false;
  out = static_cast<uint16_t>(v);
  return true;
}

std::vector<std::string> splitComma(const std::string& s) {
  std::vector<std::string> out;
  size_t start = 0;
  while (start <= s.size()) {
    size_t c = s.find(',', start);
    if (c == std::string::npos) c = s.size();
    std::string part = s.substr(start, c - start);
    if (!part.empty()) out.push_back(part);
    start = c + 1;
  }
  return out;
}

}  // namespace

std::string percentEncode(const std::string& s) {
  static const char* hex = "0123456789ABCDEF";
  std::string out;
  out.reserve(s.size() * 3);
  for (unsigned char c : s) {
    if (std::isalnum(c) || c == '-' || c == '.' || c == '_' || c == '~') {
      out.push_back(static_cast<char>(c));
    } else {
      out.push_back('%');
      out.push_back(hex[c >> 4]);
      out.push_back(hex[c & 15]);
    }
  }
  return out;
}

std::string percentDecode(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  for (size_t i = 0; i < s.size(); ++i) {
    char c = s[i];
    if (c == '%' && i + 2 < s.size()) {
      int hi = hexVal(s[i + 1]), lo = hexVal(s[i + 2]);
      if (hi >= 0 && lo >= 0) {
        out.push_back(static_cast<char>((hi << 4) | lo));
        i += 2;
        continue;
      }
    }
    out.push_back(c == '+' ? ' ' : c);
  }
  return out;
}

bool isValidPin(const std::string& pin) {
  if (pin.size() != 6) return false;
  for (char c : pin)
    if (c < '0' || c > '9') return false;
  return true;
}

std::string buildPairingUri(const PairingInfo& info) {
  std::string uri = "wireplay://connect?v=" + std::to_string(info.version) + "&h=";
  for (size_t i = 0; i < info.hosts.size(); ++i) {
    if (i) uri += ',';
    uri += percentEncode(info.hosts[i]);
  }
  uri += "&p=" + std::to_string(info.tcpPort);
  uri += "&u=" + std::to_string(info.udpPort);
  uri += "&k=" + percentEncode(info.pin);
  uri += "&n=" + percentEncode(info.name);
  return uri;
}

std::optional<PairingInfo> parsePairingUri(const std::string& uri) {
  const std::string scheme = "wireplay://connect";
  if (uri.size() < scheme.size()) return std::nullopt;
  for (size_t i = 0; i < scheme.size(); ++i) {
    if (std::tolower(static_cast<unsigned char>(uri[i])) != scheme[i]) return std::nullopt;
  }
  size_t q = scheme.size();
  if (q < uri.size() && uri[q] == '/') ++q;  // tolerate "connect/?"
  if (q >= uri.size() || uri[q] != '?') return std::nullopt;
  std::string query = uri.substr(q + 1);
  size_t hash = query.find('#');
  if (hash != std::string::npos) query.resize(hash);

  PairingInfo info;
  bool haveHosts = false, haveVersion = false;
  size_t start = 0;
  while (start <= query.size()) {
    size_t amp = query.find('&', start);
    if (amp == std::string::npos) amp = query.size();
    std::string pair = query.substr(start, amp - start);
    start = amp + 1;
    if (pair.empty()) continue;
    size_t eq = pair.find('=');
    std::string key = percentDecode(pair.substr(0, eq));
    std::string val = eq == std::string::npos ? std::string() : pair.substr(eq + 1);
    if (key == "v") {
      std::string d = percentDecode(val);
      char* end = nullptr;
      long v = std::strtol(d.c_str(), &end, 10);
      if (d.empty() || *end != '\0') return std::nullopt;
      info.version = static_cast<int>(v);
      haveVersion = true;
    } else if (key == "h") {
      // Split before decoding so an encoded comma never splits a host.
      for (const auto& h : splitComma(val)) info.hosts.push_back(percentDecode(h));
      haveHosts = !info.hosts.empty();
    } else if (key == "p") {
      if (!parsePort(percentDecode(val), info.tcpPort)) return std::nullopt;
    } else if (key == "u") {
      if (!parsePort(percentDecode(val), info.udpPort)) return std::nullopt;
    } else if (key == "k") {
      info.pin = percentDecode(val);
    } else if (key == "n") {
      info.name = percentDecode(val);
    }
    // Unknown keys are ignored (forward compatibility).
  }
  if (!haveHosts || !haveVersion) return std::nullopt;
  return info;
}

}  // namespace wp::proto
