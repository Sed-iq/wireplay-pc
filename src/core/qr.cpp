#include "core/qr.h"

#include <qrcodegen.hpp>

namespace wp {

QrMatrix makeQr(const std::string& text) {
  using qrcodegen::QrCode;
  QrMatrix m;
  try {
    const QrCode qr = QrCode::encodeText(text.c_str(), QrCode::Ecc::MEDIUM);
    m.size = qr.getSize();
    m.dark.resize(static_cast<size_t>(m.size) * m.size);
    for (int y = 0; y < m.size; ++y)
      for (int x = 0; x < m.size; ++x)
        m.dark[static_cast<size_t>(y) * m.size + x] = qr.getModule(x, y) ? 1 : 0;
  } catch (...) {
    m = QrMatrix{};
  }
  return m;
}

std::string qrToTerminal(const QrMatrix& qr, bool ansi) {
  const int quiet = 2;
  const int n = qr.size + 2 * quiet;
  std::string out;
  // A "light" cell is drawn with ink (foreground), a dark cell as background.
  auto light = [&](int x, int y) { return !qr.at(x - quiet, y - quiet); };
  for (int y = 0; y < n; y += 2) {
    if (ansi) out += "\x1b[97;40m";  // bright white ink on black
    for (int x = 0; x < n; ++x) {
      const bool top = light(x, y);
      const bool bot = (y + 1 < n) ? light(x, y + 1) : false;
      if (top && bot)
        out += "\xe2\x96\x88";  // U+2588 full block
      else if (top)
        out += "\xe2\x96\x80";  // U+2580 upper half
      else if (bot)
        out += "\xe2\x96\x84";  // U+2584 lower half
      else
        out += ' ';
    }
    if (ansi) out += "\x1b[0m";
    out += '\n';
  }
  return out;
}

}  // namespace wp
