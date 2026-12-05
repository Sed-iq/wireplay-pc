// QR code matrix (Nayuki QR-Code-generator) and terminal rendering.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace wp {

struct QrMatrix {
  int size = 0;                 // modules per side (no quiet zone)
  std::vector<uint8_t> dark;    // size*size, 1 = dark module
  bool at(int x, int y) const {
    return x >= 0 && y >= 0 && x < size && y < size && dark[static_cast<size_t>(y) * size + x];
  }
};

// Encodes UTF-8 text with error correction level M (boosted when free).
QrMatrix makeQr(const std::string& text);

// Unicode half-block rendering, two module rows per text line, with a 2-module
// quiet zone. `ansi` adds explicit black/white colours so it scans on any
// terminal theme; without it, light terminal text on a dark background is
// assumed.
std::string qrToTerminal(const QrMatrix& qr, bool ansi);

}  // namespace wp
