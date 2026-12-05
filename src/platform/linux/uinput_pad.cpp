// Linux virtual game pads through /dev/uinput.
//
// The devices reproduce the evdev layout of the kernel drivers for the real
// hardware so SDL, Steam, Proton and Wine pick the right mappings:
//  - DualShock 4 (054c:09cc) as created by hid-playstation: a gamepad, a
//    "Motion Sensors" device and a "Touchpad" device.
//  - Xbox 360 wired pad (045e:028e) as created by xpad.
// Force feedback (FF_RUMBLE, plus the periodic/gain bits ff-memless adds) is
// served through UI_BEGIN/END_FF_UPLOAD and forwarded as rumble.
#include <linux/input.h>
#include <linux/uinput.h>

#include <errno.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <map>
#include <thread>

#include "core/clock.h"
#include "core/ff_tracker.h"
#include "core/log.h"
#include "platform/linux/uinput_common.h"
#include "platform/virtual_pad.h"

namespace wp::lnx {
namespace {

namespace btn = proto::btn;

constexpr const char* kDs4Name = "Sony Interactive Entertainment Wireless Controller";
constexpr const char* kX360Name = "Microsoft X-Box 360 pad";

// hid-playstation DS4 constants.
constexpr int32_t kDs4AccResPerG = 8192;
constexpr int32_t kDs4AccRange = 4 * kDs4AccResPerG;
constexpr int32_t kDs4GyroResPerDegS = 1024;
constexpr int32_t kDs4GyroRange = 2048 * kDs4GyroResPerDegS;
constexpr int32_t kDs4TouchWidth = 1920;
constexpr int32_t kDs4TouchHeight = 942;

// What ff-memless advertises on top of FF_RUMBLE (both xpad and
// hid-playstation use it).
const std::vector<uint16_t> kMemlessFfBits = {FF_RUMBLE, FF_PERIODIC, FF_SQUARE,
                                              FF_TRIANGLE, FF_SINE, FF_GAIN};

std::string physFor(int player) { return "wireplay-p" + std::to_string(player) + "/input0"; }

UinputSpec ds4GamepadSpec(int player) {
  UinputSpec s;
  s.name = kDs4Name;
  s.phys = physFor(player);
  s.bustype = BUS_USB;
  s.vendor = 0x054c;
  s.product = 0x09cc;
  s.version = 0x8111;  // bcdHID 0x0111 | HID_PLAYSTATION_VERSION_PATCH
  s.keys = {BTN_WEST,  BTN_NORTH,  BTN_EAST,  BTN_SOUTH,  BTN_TL,     BTN_TR,  BTN_TL2,
            BTN_TR2,   BTN_SELECT, BTN_START, BTN_THUMBL, BTN_THUMBR, BTN_MODE};
  s.abs = {
      {ABS_X, 0, 255, 0, 0, 0, 128},      {ABS_Y, 0, 255, 0, 0, 0, 128},
      {ABS_Z, 0, 255, 0, 0, 0, 0},        {ABS_RX, 0, 255, 0, 0, 0, 128},
      {ABS_RY, 0, 255, 0, 0, 0, 128},     {ABS_RZ, 0, 255, 0, 0, 0, 0},
      {ABS_HAT0X, -1, 1, 0, 0, 0, 0},     {ABS_HAT0Y, -1, 1, 0, 0, 0, 0},
  };
  s.ffbits = kMemlessFfBits;
  s.ffEffectsMax = FfTracker::kMaxEffects;
  return s;
}

UinputSpec ds4MotionSpec(int player) {
  UinputSpec s;
  s.name = std::string(kDs4Name) + " Motion Sensors";
  s.phys = physFor(player);
  s.bustype = BUS_USB;
  s.vendor = 0x054c;
  s.product = 0x09cc;
  s.version = 0x8111;
  s.props = {INPUT_PROP_ACCELEROMETER};
  s.mscs = {MSC_TIMESTAMP};
  s.abs = {
      {ABS_X, -kDs4AccRange, kDs4AccRange, 16, 0, kDs4AccResPerG, 0},
      {ABS_Y, -kDs4AccRange, kDs4AccRange, 16, 0, kDs4AccResPerG, kDs4AccResPerG},
      {ABS_Z, -kDs4AccRange, kDs4AccRange, 16, 0, kDs4AccResPerG, 0},
      {ABS_RX, -kDs4GyroRange, kDs4GyroRange, 16, 0, kDs4GyroResPerDegS, 0},
      {ABS_RY, -kDs4GyroRange, kDs4GyroRange, 16, 0, kDs4GyroResPerDegS, 0},
      {ABS_RZ, -kDs4GyroRange, kDs4GyroRange, 16, 0, kDs4GyroResPerDegS, 0},
  };
  return s;
}

UinputSpec ds4TouchpadSpec(int player) {
  UinputSpec s;
  s.name = std::string(kDs4Name) + " Touchpad";
  s.phys = physFor(player);
  s.bustype = BUS_USB;
  s.vendor = 0x054c;
  s.product = 0x09cc;
  s.version = 0x8111;
  // input_mt_init_slots(INPUT_MT_POINTER) adds BTN_TOUCH, the tool bits,
  // the ABS_X/ABS_Y pointer emulation axes and INPUT_PROP_POINTER.
  s.keys = {BTN_LEFT, BTN_TOUCH, BTN_TOOL_FINGER, BTN_TOOL_DOUBLETAP};
  s.props = {INPUT_PROP_POINTER, INPUT_PROP_BUTTONPAD};
  s.abs = {
      {ABS_X, 0, kDs4TouchWidth - 1, 0, 0, 0, 0},
      {ABS_Y, 0, kDs4TouchHeight - 1, 0, 0, 0, 0},
      {ABS_MT_SLOT, 0, 1, 0, 0, 0, 0},
      {ABS_MT_POSITION_X, 0, kDs4TouchWidth - 1, 0, 0, 0, 0},
      {ABS_MT_POSITION_Y, 0, kDs4TouchHeight - 1, 0, 0, 0, 0},
      {ABS_MT_TRACKING_ID, 0, 0xFFFF, 0, 0, 0, 0},
  };
  return s;
}

UinputSpec x360Spec(int player) {
  UinputSpec s;
  s.name = kX360Name;
  s.phys = physFor(player);
  s.bustype = BUS_USB;
  s.vendor = 0x045e;
  s.product = 0x028e;
  s.version = 0x0114;  // bcdDevice of the wired pad
  // xpad_common_btn + xpad360_btn. Note BTN_X == BTN_NORTH and
  // BTN_Y == BTN_WEST: xpad reports the Xbox "X" (left) as BTN_X.
  s.keys = {BTN_A,      BTN_B,      BTN_X,  BTN_Y,  BTN_START, BTN_SELECT,
            BTN_THUMBL, BTN_THUMBR, BTN_TL, BTN_TR, BTN_MODE};
  s.abs = {
      {ABS_X, -32768, 32767, 16, 128, 0, 0},  {ABS_Y, -32768, 32767, 16, 128, 0, 0},
      {ABS_RX, -32768, 32767, 16, 128, 0, 0}, {ABS_RY, -32768, 32767, 16, 128, 0, 0},
      {ABS_Z, 0, 255, 0, 0, 0, 0},            {ABS_RZ, 0, 255, 0, 0, 0, 0},
      {ABS_HAT0X, -1, 1, 0, 0, 0, 0},         {ABS_HAT0Y, -1, 1, 0, 0, 0, 0},
  };
  s.ffbits = kMemlessFfBits;
  s.ffEffectsMax = FfTracker::kMaxEffects;
  return s;
}

// Emits an event only when the value differs from the last one sent.
class DiffEmitter {
 public:
  explicit DiffEmitter(UinputDevice& dev) : dev_(dev) {}
  void seed(uint16_t type, uint16_t code, int32_t v) { last_[key(type, code)] = v; }
  void set(uint16_t type, uint16_t code, int32_t v) {
    auto& slot = last_[key(type, code)];
    if (slot == v) return;
    slot = v;
    dev_.emit(type, code, v);
  }

 private:
  static uint32_t key(uint16_t t, uint16_t c) { return (uint32_t(t) << 16) | c; }
  UinputDevice& dev_;
  std::map<uint32_t, int32_t> last_;
};

class UinputPad : public IVirtualPad {
 public:
  UinputPad(PadType type, int player, PadFeedback fb)
      : type_(type), player_(player), feedback_(std::move(fb)), gp_(gamepad_), tp_(touchpad_) {}

  ~UinputPad() override {
    if (ffThread_.joinable()) {
      stop_ = true;
      uint64_t one = 1;
      ssize_t r = write(stopFd_, &one, sizeof(one));
      (void)r;
      ffThread_.join();
    }
    if (stopFd_ >= 0) close(stopFd_);
    // Release everything before the devices disappear.
    touchpad_.destroy();
    motion_.destroy();
    gamepad_.destroy();
  }

  bool init(std::string* err) {
    startUs_ = nowUs();
    const UinputSpec gs = type_ == PadType::DS4 ? ds4GamepadSpec(player_) : x360Spec(player_);
    if (!gamepad_.create(gs, err)) return false;
    for (const auto& a : gs.abs) gp_.seed(EV_ABS, a.code, a.value);
    for (uint16_t k : gs.keys) gp_.seed(EV_KEY, k, 0);
    if (type_ == PadType::DS4) {
      if (!motion_.create(ds4MotionSpec(player_), err)) return false;
      const UinputSpec ts = ds4TouchpadSpec(player_);
      if (!touchpad_.create(ts, err)) return false;
      for (const auto& a : ts.abs) tp_.seed(EV_ABS, a.code, a.value);
      for (uint16_t k : ts.keys) tp_.seed(EV_KEY, k, 0);
    }
    stopFd_ = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    if (stopFd_ < 0) {
      if (err) *err = "eventfd failed";
      return false;
    }
    ffThread_ = std::thread([this] { ffLoop(); });
    WP_INFO("Player %d: created virtual %s (%s%s)", player_, padTypeLabel(type_),
            gamepad_.eventNode().c_str(),
            type_ == PadType::DS4
                ? (", motion " + motion_.eventNode() + ", touchpad " + touchpad_.eventNode()).c_str()
                : "");
    return true;
  }

  PadType type() const override { return type_; }
  std::string deviceName() const override { return type_ == PadType::DS4 ? kDs4Name : kX360Name; }
  std::string details() const override {
    std::string d = gamepad_.eventNode();
    if (type_ == PadType::DS4) {
      d += " + " + motion_.eventNode() + " (motion) + " + touchpad_.eventNode() + " (touchpad)";
    }
    return d;
  }

  bool submit(const PadState& s) override {
    if (type_ == PadType::DS4)
      submitDs4(s);
    else
      submitX360(s);
    return true;
  }

 private:
  void key(uint16_t code, bool down) { gp_.set(EV_KEY, code, down ? 1 : 0); }
  void abs(uint16_t code, int32_t v) { gp_.set(EV_ABS, code, v); }

  void submitDs4(const PadState& s) {
    const uint32_t b = s.buttons;
    key(BTN_SOUTH, b & btn::South);
    key(BTN_EAST, b & btn::East);
    key(BTN_WEST, b & btn::West);
    key(BTN_NORTH, b & btn::North);
    key(BTN_TL, b & btn::L1);
    key(BTN_TR, b & btn::R1);
    key(BTN_TL2, b & btn::L2);
    key(BTN_TR2, b & btn::R2);
    key(BTN_SELECT, b & btn::Select);
    key(BTN_START, b & btn::Start);
    key(BTN_THUMBL, b & btn::L3);
    key(BTN_THUMBR, b & btn::R3);
    key(BTN_MODE, b & btn::Home);
    abs(ABS_X, padconv::stickToU8(s.lx));
    abs(ABS_Y, padconv::stickToU8(s.ly));
    abs(ABS_RX, padconv::stickToU8(s.rx));
    abs(ABS_RY, padconv::stickToU8(s.ry));
    abs(ABS_Z, padconv::trigger(s.l2, b & btn::L2));
    abs(ABS_RZ, padconv::trigger(s.r2, b & btn::R2));
    abs(ABS_HAT0X, padconv::hatX(b));
    abs(ABS_HAT0Y, padconv::hatY(b));
    gamepad_.flush();

    // Motion sensors: report every update while valid (like the real pad,
    // which streams continuously); return to rest once when it stops.
    if (s.motionValid || motionWasValid_) {
      const bool v = s.motionValid;
      motion_.emit(EV_MSC, MSC_TIMESTAMP, static_cast<int32_t>(static_cast<uint32_t>(nowUs() - startUs_)));
      motion_.emit(EV_ABS, ABS_X, v ? padconv::accelToEvdev(s.accel[0]) : 0);
      motion_.emit(EV_ABS, ABS_Y, v ? padconv::accelToEvdev(s.accel[1]) : kDs4AccResPerG);
      motion_.emit(EV_ABS, ABS_Z, v ? padconv::accelToEvdev(s.accel[2]) : 0);
      motion_.emit(EV_ABS, ABS_RX, v ? padconv::gyroToEvdev(s.gyro[0]) : 0);
      motion_.emit(EV_ABS, ABS_RY, v ? padconv::gyroToEvdev(s.gyro[1]) : 0);
      motion_.emit(EV_ABS, ABS_RZ, v ? padconv::gyroToEvdev(s.gyro[2]) : 0);
      motion_.flush();
      motionWasValid_ = v;
    }

    submitTouch(s);
  }

  void submitTouch(const PadState& s) {
    int count = 0;
    int firstActive = -1;
    for (int i = 0; i < 2; ++i) {
      const TouchPoint& t = s.touch[i];
      Slot& sl = slots_[i];
      if (t.active) {
        ++count;
        if (firstActive < 0) firstActive = i;
        const bool fresh = !sl.active || sl.phoneId != t.id;
        if (fresh) {
          selectSlot(i);
          touchpad_.emit(EV_ABS, ABS_MT_TRACKING_ID, nextTracking_);
          nextTracking_ = (nextTracking_ + 1) & 0xFFFF;
        }
        if (fresh || sl.x != t.x || sl.y != t.y) {
          selectSlot(i);
          touchpad_.emit(EV_ABS, ABS_MT_POSITION_X, t.x);
          touchpad_.emit(EV_ABS, ABS_MT_POSITION_Y, t.y);
        }
        sl.active = true;
        sl.phoneId = t.id;
        sl.x = t.x;
        sl.y = t.y;
      } else if (sl.active) {
        selectSlot(i);
        touchpad_.emit(EV_ABS, ABS_MT_TRACKING_ID, -1);
        sl.active = false;
      }
    }
    // Pointer emulation (what input_mt_sync_frame() does for the kernel
    // driver).
    tp_.set(EV_KEY, BTN_TOUCH, count > 0);
    tp_.set(EV_KEY, BTN_TOOL_FINGER, count == 1);
    tp_.set(EV_KEY, BTN_TOOL_DOUBLETAP, count == 2);
    if (firstActive >= 0) {
      tp_.set(EV_ABS, ABS_X, s.touch[firstActive].x);
      tp_.set(EV_ABS, ABS_Y, s.touch[firstActive].y);
    }
    tp_.set(EV_KEY, BTN_LEFT, (s.buttons & btn::Touchpad) != 0);
    if (touchpad_.hasPending()) touchpad_.flush();
  }

  void selectSlot(int i) {
    if (curSlot_ == i) return;
    touchpad_.emit(EV_ABS, ABS_MT_SLOT, i);
    curSlot_ = i;
  }

  void submitX360(const PadState& s) {
    const uint32_t b = s.buttons;
    key(BTN_A, b & btn::South);
    key(BTN_B, b & btn::East);
    key(BTN_X, b & btn::West);   // Xbox X sits on the west face
    key(BTN_Y, b & btn::North);  // Xbox Y on the north face
    key(BTN_TL, b & btn::L1);
    key(BTN_TR, b & btn::R1);
    key(BTN_SELECT, b & (btn::Select | btn::Touchpad));
    key(BTN_START, b & btn::Start);
    key(BTN_THUMBL, b & btn::L3);
    key(BTN_THUMBR, b & btn::R3);
    key(BTN_MODE, b & btn::Home);
    abs(ABS_X, s.lx);
    abs(ABS_Y, s.ly);  // evdev + = down, same as the protocol
    abs(ABS_RX, s.rx);
    abs(ABS_RY, s.ry);
    abs(ABS_Z, padconv::trigger(s.l2, b & btn::L2));
    abs(ABS_RZ, padconv::trigger(s.r2, b & btn::R2));
    abs(ABS_HAT0X, padconv::hatX(b));
    abs(ABS_HAT0Y, padconv::hatY(b));
    gamepad_.flush();
  }

  // --- force feedback ------------------------------------------------------

  void ffLoop() {
    const int fd = gamepad_.fd();
    uint16_t lastStrong = 0, lastWeak = 0;
    while (!stop_) {
      const int64_t now = nowMs();
      int timeout = 250;
      const int64_t next = ff_.nextChangeMs(now);
      if (next >= 0) timeout = static_cast<int>(std::max<int64_t>(1, std::min<int64_t>(next - now, 250)));
      pollfd fds[2] = {{fd, POLLIN, 0}, {stopFd_, POLLIN, 0}};
      int r = poll(fds, 2, timeout);
      if (r < 0 && errno != EINTR) break;
      if (fds[1].revents) break;
      if (r > 0 && (fds[0].revents & POLLIN)) {
        input_event evs[32];
        for (;;) {
          ssize_t n = read(fd, evs, sizeof(evs));
          if (n <= 0) break;
          const size_t cnt = static_cast<size_t>(n) / sizeof(input_event);
          for (size_t i = 0; i < cnt; ++i) handleEvent(fd, evs[i]);
        }
      }
      const auto out = ff_.current(nowMs());
      const uint8_t l = static_cast<uint8_t>(out.strong >> 8);
      const uint8_t sm = static_cast<uint8_t>(out.weak >> 8);
      if ((out.strong >> 8) != (lastStrong >> 8) || (out.weak >> 8) != (lastWeak >> 8)) {
        lastStrong = out.strong;
        lastWeak = out.weak;
        if (feedback_.rumble) feedback_.rumble(l, sm);
      }
    }
  }

  void handleEvent(int fd, const input_event& ev) {
    if (ev.type == EV_UINPUT) {
      if (ev.code == UI_FF_UPLOAD) {
        uinput_ff_upload up;
        std::memset(&up, 0, sizeof(up));
        up.request_id = static_cast<uint32_t>(ev.value);
        if (ioctl(fd, UI_BEGIN_FF_UPLOAD, &up) < 0) return;
        FfEffectParams p;
        p.lengthMs = up.effect.replay.length;
        p.delayMs = up.effect.replay.delay;
        if (up.effect.type == FF_RUMBLE) {
          p.kind = FfEffectParams::Kind::Rumble;
          p.strong = up.effect.u.rumble.strong_magnitude;
          p.weak = up.effect.u.rumble.weak_magnitude;
        } else if (up.effect.type == FF_PERIODIC) {
          p.kind = FfEffectParams::Kind::Periodic;
          p.periodicMagnitude = up.effect.u.periodic.magnitude;
        } else {
          p.kind = FfEffectParams::Kind::Other;
        }
        up.retval = ff_.upload(up.effect.id, p, nowMs()) ? 0 : -EINVAL;
        ioctl(fd, UI_END_FF_UPLOAD, &up);
        WP_DEBUG("Player %d: FF upload id=%d type=0x%x strong=%u weak=%u len=%ums", player_,
                 up.effect.id, up.effect.type, p.strong, p.weak, p.lengthMs);
      } else if (ev.code == UI_FF_ERASE) {
        uinput_ff_erase er;
        std::memset(&er, 0, sizeof(er));
        er.request_id = static_cast<uint32_t>(ev.value);
        if (ioctl(fd, UI_BEGIN_FF_ERASE, &er) < 0) return;
        ff_.erase(static_cast<int>(er.effect_id));
        er.retval = 0;
        ioctl(fd, UI_END_FF_ERASE, &er);
      }
    } else if (ev.type == EV_FF) {
      if (ev.code == FF_GAIN) {
        ff_.setGain(static_cast<uint16_t>(std::min(ev.value, 0xFFFF)));
      } else {
        ff_.play(ev.code, ev.value, nowMs());
      }
    }
  }

  struct Slot {
    bool active = false;
    uint8_t phoneId = 0;
    uint16_t x = 0, y = 0;
  };

  PadType type_;
  int player_;
  PadFeedback feedback_;
  UinputDevice gamepad_, motion_, touchpad_;
  DiffEmitter gp_, tp_;
  Slot slots_[2];
  int curSlot_ = 0;
  int32_t nextTracking_ = 1;
  bool motionWasValid_ = false;
  int64_t startUs_ = 0;

  FfTracker ff_;
  std::thread ffThread_;
  std::atomic<bool> stop_{false};
  int stopFd_ = -1;
};

class UinputPadBackend : public IPadBackend {
 public:
  BackendInfo probe() override {
    BackendInfo i;
    i.name = "uinput";
    i.problem = uinputProblem();
    if (!i.problem.empty()) {
      i.status = BackendStatus::Unavailable;
      i.fixHint = uinputFixHint();
    }
    return i;
  }

  std::unique_ptr<IVirtualPad> create(PadType type, int player, PadFeedback fb,
                                      std::string* err) override {
    auto pad = std::make_unique<UinputPad>(type, player, std::move(fb));
    if (!pad->init(err)) return nullptr;
    return pad;
  }
};

}  // namespace
}  // namespace wp::lnx

namespace wp {
std::unique_ptr<IPadBackend> createPlatformPadBackend() {
  return std::make_unique<lnx::UinputPadBackend>();
}
}  // namespace wp
