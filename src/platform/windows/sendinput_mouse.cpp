// Windows mouse passthrough through SendInput: relative MOUSEEVENTF_MOVE,
// absolute moves normalised over the virtual desktop
// (MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK), wheel and buttons.
#ifdef _WIN32

#include <windows.h>

#include <mutex>

#include "platform/mouse.h"

namespace wp::win {
namespace {

class SendInputMouse : public IMouse {
 public:
  ~SendInputMouse() override { shutdown(); }

  bool ensureReady(std::string*) override { return true; }

  void moveRelative(int dx, int dy) override {
    if (dx == 0 && dy == 0) return;
    INPUT in;
    ZeroMemory(&in, sizeof(in));
    in.type = INPUT_MOUSE;
    in.mi.dx = dx;
    in.mi.dy = dy;
    in.mi.dwFlags = MOUSEEVENTF_MOVE;
    send(in);
  }

  void moveAbsolute(uint16_t ax, uint16_t ay, const Rect& target, const Rect&) override {
    if (target.empty()) return;
    // The virtual desktop spans all monitors; SendInput wants 0..65535 over it.
    const int vx = GetSystemMetrics(SM_XVIRTUALSCREEN), vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    const int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN), vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (vw <= 1 || vh <= 1) return;
    const double px = target.x + (ax / 65535.0) * (target.w - 1);
    const double py = target.y + (ay / 65535.0) * (target.h - 1);
    INPUT in;
    ZeroMemory(&in, sizeof(in));
    in.type = INPUT_MOUSE;
    in.mi.dx = static_cast<LONG>((px - vx) * 65535.0 / (vw - 1) + 0.5);
    in.mi.dy = static_cast<LONG>((py - vy) * 65535.0 / (vh - 1) + 0.5);
    in.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
    send(in);
  }

  void wheel(int units) override {
    if (units == 0) return;
    INPUT in;
    ZeroMemory(&in, sizeof(in));
    in.type = INPUT_MOUSE;
    in.mi.mouseData = static_cast<DWORD>(units);  // WHEEL_DELTA units, + = away from the user
    in.mi.dwFlags = MOUSEEVENTF_WHEEL;
    send(in);
  }

  void setButtons(uint8_t mask) override {
    std::lock_guard<std::mutex> lk(mu_);
    const uint8_t changed = static_cast<uint8_t>(mask ^ buttons_);
    if (!changed) return;
    INPUT ins[3];
    UINT n = 0;
    auto add = [&](DWORD flag) {
      ZeroMemory(&ins[n], sizeof(INPUT));
      ins[n].type = INPUT_MOUSE;
      ins[n].mi.dwFlags = flag;
      ++n;
    };
    if (changed & 1) add((mask & 1) ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP);
    if (changed & 2) add((mask & 2) ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP);
    if (changed & 4) add((mask & 4) ? MOUSEEVENTF_MIDDLEDOWN : MOUSEEVENTF_MIDDLEUP);
    SendInput(n, ins, sizeof(INPUT));
    buttons_ = mask;
  }

  void shutdown() override { setButtons(0); }

 private:
  static void send(INPUT& in) { SendInput(1, &in, sizeof(INPUT)); }
  std::mutex mu_;
  uint8_t buttons_ = 0;
};

}  // namespace
}  // namespace wp::win

namespace wp {
std::unique_ptr<IMouse> createPlatformMouse() { return std::make_unique<win::SendInputMouse>(); }
}  // namespace wp

#endif  // _WIN32
