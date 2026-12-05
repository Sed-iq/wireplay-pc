// Mouse passthrough on Linux: a relative uinput mouse plus a separate
// absolute pointer. The absolute device has ABS_X/ABS_Y and mouse buttons but
// no touch/tool bits, so udev tags it ID_INPUT_MOUSE (like the VMware/QEMU
// absolute mice) and libinput / the X server map its full range onto the
// whole desktop. Positions on a given monitor are converted accordingly.
#include <linux/input.h>

#include <algorithm>
#include <mutex>

#include "core/clock.h"

#include "core/log.h"
#include "platform/linux/uinput_common.h"
#include "platform/mouse.h"

namespace wp::lnx {
namespace {

constexpr int32_t kAbsMax = 65535;

class UinputMouse : public IMouse {
 public:
  ~UinputMouse() override { shutdown(); }

  bool ensureReady(std::string* err) override {
    std::lock_guard<std::mutex> lk(mu_);
    if (rel_.valid() && abs_.valid()) return true;
    // Don't hammer /dev/uinput on every packet after a failure; retry every
    // few seconds so fixing the permissions takes effect without a restart.
    if (failed_ && nowMs() - failedAtMs_ < 5000) {
      if (err) *err = lastError_;
      return false;
    }
    failed_ = false;
    UinputSpec r;
    r.name = "Wireplay Mouse";
    r.phys = "wireplay-mouse/input0";
    r.bustype = BUS_VIRTUAL;
    r.vendor = 0x5750;  // "WP"
    r.product = 0x0001;
    r.version = 1;
    r.keys = {BTN_LEFT, BTN_RIGHT, BTN_MIDDLE};
    r.rels = {REL_X, REL_Y, REL_WHEEL, REL_WHEEL_HI_RES};
    r.props = {INPUT_PROP_POINTER};
    std::string e;
    if (!rel_.create(r, &e)) {
      failed_ = true;
      failedAtMs_ = nowMs();
      lastError_ = e;
      if (err) *err = e;
      return false;
    }
    UinputSpec a;
    a.name = "Wireplay Absolute Pointer";
    a.phys = "wireplay-mouse/input1";
    a.bustype = BUS_VIRTUAL;
    a.vendor = 0x5750;
    a.product = 0x0002;
    a.version = 1;
    a.keys = {BTN_LEFT, BTN_RIGHT, BTN_MIDDLE};
    a.abs = {{ABS_X, 0, kAbsMax, 0, 0, 0, 0}, {ABS_Y, 0, kAbsMax, 0, 0, 0, 0}};
    if (!abs_.create(a, &e)) {
      rel_.destroy();
      failed_ = true;
      failedAtMs_ = nowMs();
      lastError_ = e;
      if (err) *err = e;
      return false;
    }
    WP_INFO("Mouse passthrough devices created (%s relative, %s absolute)",
            rel_.eventNode().c_str(), abs_.eventNode().c_str());
    return true;
  }

  void moveRelative(int dx, int dy) override {
    std::lock_guard<std::mutex> lk(mu_);
    if (!rel_.valid() || (dx == 0 && dy == 0)) return;
    if (dx) rel_.emit(EV_REL, REL_X, dx);
    if (dy) rel_.emit(EV_REL, REL_Y, dy);
    rel_.flush();
  }

  void moveAbsolute(uint16_t ax, uint16_t ay, const Rect& target, const Rect& desktop) override {
    std::lock_guard<std::mutex> lk(mu_);
    if (!abs_.valid() || target.empty() || desktop.empty()) return;
    // Pixel on the target monitor, then normalised over the desktop.
    const double px = target.x - desktop.x + (ax / 65535.0) * (target.w - 1);
    const double py = target.y - desktop.y + (ay / 65535.0) * (target.h - 1);
    const int32_t vx = clamp(static_cast<int32_t>(px * kAbsMax / std::max(1, desktop.w - 1) + 0.5));
    const int32_t vy = clamp(static_cast<int32_t>(py * kAbsMax / std::max(1, desktop.h - 1) + 0.5));
    if (vx == lastAx_ && vy == lastAy_) return;
    lastAx_ = vx;
    lastAy_ = vy;
    abs_.emit(EV_ABS, ABS_X, vx);
    abs_.emit(EV_ABS, ABS_Y, vy);
    abs_.flush();
  }

  void wheel(int units) override {
    std::lock_guard<std::mutex> lk(mu_);
    if (!rel_.valid() || units == 0) return;
    wheelAcc_ += units;
    rel_.emit(EV_REL, REL_WHEEL_HI_RES, units);
    const int notches = wheelAcc_ / 120;
    if (notches != 0) {
      rel_.emit(EV_REL, REL_WHEEL, notches);
      wheelAcc_ -= notches * 120;
    }
    rel_.flush();
  }

  void setButtons(uint8_t mask) override {
    std::lock_guard<std::mutex> lk(mu_);
    if (!rel_.valid() || mask == buttons_) return;
    const uint8_t changed = mask ^ buttons_;
    if (changed & 1) rel_.emit(EV_KEY, BTN_LEFT, (mask & 1) ? 1 : 0);
    if (changed & 2) rel_.emit(EV_KEY, BTN_RIGHT, (mask & 2) ? 1 : 0);
    if (changed & 4) rel_.emit(EV_KEY, BTN_MIDDLE, (mask & 4) ? 1 : 0);
    rel_.flush();
    buttons_ = mask;
  }

  void shutdown() override {
    std::lock_guard<std::mutex> lk(mu_);
    if (rel_.valid() && buttons_) {
      rel_.emit(EV_KEY, BTN_LEFT, 0);
      rel_.emit(EV_KEY, BTN_RIGHT, 0);
      rel_.emit(EV_KEY, BTN_MIDDLE, 0);
      rel_.flush();
      buttons_ = 0;
    }
    rel_.destroy();
    abs_.destroy();
    failed_ = false;
  }

 private:
  static int32_t clamp(int32_t v) { return v < 0 ? 0 : (v > kAbsMax ? kAbsMax : v); }

  std::mutex mu_;
  UinputDevice rel_, abs_;
  bool failed_ = false;
  int64_t failedAtMs_ = 0;
  std::string lastError_;
  uint8_t buttons_ = 0;
  int wheelAcc_ = 0;
  int32_t lastAx_ = -1, lastAy_ = -1;
};

}  // namespace
}  // namespace wp::lnx

namespace wp {
std::unique_ptr<IMouse> createPlatformMouse() { return std::make_unique<lnx::UinputMouse>(); }
}  // namespace wp
