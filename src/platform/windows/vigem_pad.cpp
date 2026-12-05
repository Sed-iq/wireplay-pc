// Windows virtual game pads through the ViGEmBus driver (ViGEmClient).
// DualShock 4 uses the extended report (motion + touchpad); rumble and the
// DS4 lightbar come back through ViGEm's notification callbacks.
#ifdef _WIN32

#include <windows.h>

#include <ViGEm/Client.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <vector>

#include "core/clock.h"
#include "core/log.h"
#include "platform/virtual_pad.h"

namespace wp::win {
namespace {

namespace btn = proto::btn;

constexpr const char* kViGEmUrl = "https://github.com/nefarius/ViGEmBus/releases/latest";

std::string vigemErrorText(VIGEM_ERROR e) {
  switch (e) {
    case VIGEM_ERROR_BUS_NOT_FOUND: return "The ViGEmBus driver is not installed";
    case VIGEM_ERROR_NO_FREE_SLOT: return "ViGEmBus has no free slot for another pad";
    case VIGEM_ERROR_BUS_VERSION_MISMATCH: return "The installed ViGEmBus driver version is not supported";
    case VIGEM_ERROR_BUS_ACCESS_FAILED: return "Cannot open the ViGEmBus driver (access failed)";
    case VIGEM_ERROR_TARGET_NOT_PLUGGED_IN: return "The virtual pad is not plugged in";
    default: break;
  }
  char buf[64];
  std::snprintf(buf, sizeof(buf), "ViGEm error 0x%08X", static_cast<unsigned>(e));
  return buf;
}

// One driver connection shared by every pad.
class Bus {
 public:
  ~Bus() {
    if (client_) {
      vigem_disconnect(client_);
      vigem_free(client_);
    }
  }
  // Connects if needed. Returns the client or nullptr with an error.
  PVIGEM_CLIENT get(std::string* err) {
    std::lock_guard<std::mutex> lk(mu_);
    if (client_) return client_;
    PVIGEM_CLIENT c = vigem_alloc();
    if (!c) {
      if (err) *err = "vigem_alloc failed (out of memory)";
      return nullptr;
    }
    const VIGEM_ERROR e = vigem_connect(c);
    if (!VIGEM_SUCCESS(e)) {
      vigem_free(c);
      lastError_ = vigemErrorText(e);
      if (err) *err = lastError_;
      return nullptr;
    }
    client_ = c;
    lastError_.clear();
    return client_;
  }

 private:
  std::mutex mu_;
  PVIGEM_CLIENT client_ = nullptr;
  std::string lastError_;
};

Bus& bus() {
  static Bus b;
  return b;
}

// Callback context. ViGEm's unregister does not wait for an in-flight
// notification, so contexts are never freed while the process runs (a few
// bytes per pad creation); `alive` turns them off.
struct NotifyCtx {
  std::atomic<bool> alive{true};
  std::mutex mu;
  PadFeedback fb;
  uint8_t lastLarge = 0, lastSmall = 0;
  bool haveLight = false;
  uint8_t light[3] = {0, 0, 0};
};

std::mutex g_ctxMu;
std::vector<std::shared_ptr<NotifyCtx>> g_ctxs;

NotifyCtx* newCtx(PadFeedback fb) {
  auto c = std::make_shared<NotifyCtx>();
  c->fb = std::move(fb);
  std::lock_guard<std::mutex> lk(g_ctxMu);
  g_ctxs.push_back(c);
  return c.get();
}

void deliverRumble(NotifyCtx* c, UCHAR large, UCHAR small) {
  if (!c || !c->alive) return;
  std::lock_guard<std::mutex> lk(c->mu);
  if (large == c->lastLarge && small == c->lastSmall) return;
  c->lastLarge = large;
  c->lastSmall = small;
  if (c->fb.rumble) c->fb.rumble(large, small);
}

VOID CALLBACK x360Notify(PVIGEM_CLIENT, PVIGEM_TARGET, UCHAR largeMotor, UCHAR smallMotor, UCHAR,
                         LPVOID userData) {
  deliverRumble(static_cast<NotifyCtx*>(userData), largeMotor, smallMotor);
}

VOID CALLBACK ds4Notify(PVIGEM_CLIENT, PVIGEM_TARGET, UCHAR largeMotor, UCHAR smallMotor,
                        DS4_LIGHTBAR_COLOR color, LPVOID userData) {
  auto* c = static_cast<NotifyCtx*>(userData);
  deliverRumble(c, largeMotor, smallMotor);
  if (!c || !c->alive) return;
  std::lock_guard<std::mutex> lk(c->mu);
  if (c->haveLight && c->light[0] == color.Red && c->light[1] == color.Green && c->light[2] == color.Blue) return;
  c->haveLight = true;
  c->light[0] = color.Red;
  c->light[1] = color.Green;
  c->light[2] = color.Blue;
  if (c->fb.lightbar) c->fb.lightbar(color.Red, color.Green, color.Blue);
}

void putTouch(BYTE* isUp, BYTE* data, const TouchPoint& t, uint8_t trackingId) {
  *isUp = static_cast<BYTE>((t.active ? 0x00 : 0x80) | (trackingId & 0x7F));
  const uint16_t x = t.x, y = t.y;
  data[0] = static_cast<BYTE>(x & 0xFF);
  data[1] = static_cast<BYTE>(((x >> 8) & 0x0F) | ((y & 0x0F) << 4));
  data[2] = static_cast<BYTE>((y >> 4) & 0xFF);
}

class VigemPad : public IVirtualPad {
 public:
  VigemPad(PVIGEM_CLIENT client, PadType type, int player, PadFeedback fb)
      : client_(client), type_(type), player_(player), ctx_(newCtx(std::move(fb))) {}

  ~VigemPad() override {
    ctx_->alive = false;
    if (target_) {
      if (registered_) {
        if (type_ == PadType::X360) {
          vigem_target_x360_unregister_notification(target_);
        } else {
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4996)  // deprecated but still the simplest DS4 feedback path
#endif
          vigem_target_ds4_unregister_notification(target_);
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
        }
      }
      vigem_target_remove(client_, target_);
      vigem_target_free(target_);
    }
  }

  bool init(std::string* err) {
    target_ = type_ == PadType::DS4 ? vigem_target_ds4_alloc() : vigem_target_x360_alloc();
    if (!target_) {
      if (err) *err = "vigem_target_alloc failed";
      return false;
    }
    const VIGEM_ERROR e = vigem_target_add(client_, target_);
    if (!VIGEM_SUCCESS(e)) {
      if (err) *err = vigemErrorText(e);
      vigem_target_free(target_);
      target_ = nullptr;
      return false;
    }
    VIGEM_ERROR r;
    if (type_ == PadType::X360) {
      r = vigem_target_x360_register_notification(client_, target_, &x360Notify, ctx_);
    } else {
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4996)
#endif
      r = vigem_target_ds4_register_notification(client_, target_, &ds4Notify, ctx_);
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
    }
    registered_ = VIGEM_SUCCESS(r);
    if (!registered_) WP_WARN("Player %d: rumble notifications unavailable (%s)", player_, vigemErrorText(r).c_str());
    startUs_ = nowUs();
    WP_INFO("Player %d: created virtual %s through ViGEmBus (index %lu)", player_, padTypeLabel(type_),
            static_cast<unsigned long>(vigem_target_get_index(target_)));
    submit(PadState{});
    return true;
  }

  PadType type() const override { return type_; }
  std::string deviceName() const override {
    return type_ == PadType::DS4 ? "Wireless Controller (DualShock 4, ViGEm)" : "Controller (Xbox 360, ViGEm)";
  }
  std::string details() const override {
    return target_ ? "ViGEm index " + std::to_string(vigem_target_get_index(target_)) : std::string();
  }

  bool submit(const PadState& s) override {
    if (!target_) return false;
    return type_ == PadType::DS4 ? submitDs4(s) : submitX360(s);
  }

 private:
  bool submitX360(const PadState& s) {
    XUSB_REPORT r;
    std::memset(&r, 0, sizeof(r));
    const uint32_t b = s.buttons;
    USHORT w = 0;
    if (b & btn::DpadUp) w |= XUSB_GAMEPAD_DPAD_UP;
    if (b & btn::DpadDown) w |= XUSB_GAMEPAD_DPAD_DOWN;
    if (b & btn::DpadLeft) w |= XUSB_GAMEPAD_DPAD_LEFT;
    if (b & btn::DpadRight) w |= XUSB_GAMEPAD_DPAD_RIGHT;
    if (b & btn::Start) w |= XUSB_GAMEPAD_START;
    if (b & (btn::Select | btn::Touchpad)) w |= XUSB_GAMEPAD_BACK;
    if (b & btn::L3) w |= XUSB_GAMEPAD_LEFT_THUMB;
    if (b & btn::R3) w |= XUSB_GAMEPAD_RIGHT_THUMB;
    if (b & btn::L1) w |= XUSB_GAMEPAD_LEFT_SHOULDER;
    if (b & btn::R1) w |= XUSB_GAMEPAD_RIGHT_SHOULDER;
    if (b & btn::Home) w |= XUSB_GAMEPAD_GUIDE;
    if (b & btn::South) w |= XUSB_GAMEPAD_A;
    if (b & btn::East) w |= XUSB_GAMEPAD_B;
    if (b & btn::West) w |= XUSB_GAMEPAD_X;
    if (b & btn::North) w |= XUSB_GAMEPAD_Y;
    r.wButtons = w;
    r.bLeftTrigger = padconv::trigger(s.l2, (b & btn::L2) != 0);
    r.bRightTrigger = padconv::trigger(s.r2, (b & btn::R2) != 0);
    r.sThumbLX = s.lx;
    r.sThumbLY = padconv::flipAxis(s.ly);  // XInput: + = up
    r.sThumbRX = s.rx;
    r.sThumbRY = padconv::flipAxis(s.ry);
    return VIGEM_SUCCESS(vigem_target_x360_update(client_, target_, r));
  }

  bool submitDs4(const PadState& s) {
    DS4_REPORT_EX r;
    std::memset(&r, 0, sizeof(r));
    const uint32_t b = s.buttons;
    r.Report.bThumbLX = padconv::stickToU8(s.lx);
    r.Report.bThumbLY = padconv::stickToU8(s.ly);  // DS4: 0 = up, same as + = down
    r.Report.bThumbRX = padconv::stickToU8(s.rx);
    r.Report.bThumbRY = padconv::stickToU8(s.ry);
    USHORT w = static_cast<USHORT>(padconv::ds4Hat(b));
    if (b & btn::West) w |= DS4_BUTTON_SQUARE;
    if (b & btn::South) w |= DS4_BUTTON_CROSS;
    if (b & btn::East) w |= DS4_BUTTON_CIRCLE;
    if (b & btn::North) w |= DS4_BUTTON_TRIANGLE;
    if (b & btn::L1) w |= DS4_BUTTON_SHOULDER_LEFT;
    if (b & btn::R1) w |= DS4_BUTTON_SHOULDER_RIGHT;
    if (b & btn::L2) w |= DS4_BUTTON_TRIGGER_LEFT;
    if (b & btn::R2) w |= DS4_BUTTON_TRIGGER_RIGHT;
    if (b & btn::Select) w |= DS4_BUTTON_SHARE;
    if (b & btn::Start) w |= DS4_BUTTON_OPTIONS;
    if (b & btn::L3) w |= DS4_BUTTON_THUMB_LEFT;
    if (b & btn::R3) w |= DS4_BUTTON_THUMB_RIGHT;
    r.Report.wButtons = w;
    BYTE special = 0;
    if (b & btn::Home) special |= DS4_SPECIAL_BUTTON_PS;
    if (b & btn::Touchpad) special |= DS4_SPECIAL_BUTTON_TOUCHPAD;
    r.Report.bSpecial = special;
    r.Report.bTriggerL = padconv::trigger(s.l2, (b & btn::L2) != 0);
    r.Report.bTriggerR = padconv::trigger(s.r2, (b & btn::R2) != 0);
    // DS4 timestamp ticks are 16/3 microseconds.
    r.Report.wTimestamp = static_cast<USHORT>(((nowUs() - startUs_) * 3 / 16) & 0xFFFF);
    if (s.motionValid) {
      r.Report.wGyroX = padconv::gyroToDs4Raw(s.gyro[0]);
      r.Report.wGyroY = padconv::gyroToDs4Raw(s.gyro[1]);
      r.Report.wGyroZ = padconv::gyroToDs4Raw(s.gyro[2]);
      r.Report.wAccelX = padconv::accelToDs4Raw(s.accel[0]);
      r.Report.wAccelY = padconv::accelToDs4Raw(s.accel[1]);
      r.Report.wAccelZ = padconv::accelToDs4Raw(s.accel[2]);
    } else {
      r.Report.wAccelY = 8192;  // at rest, 1 g up
    }
    r.Report.bBatteryLvlSpecial = 0x1B;  // cable connected, full
    // Touchpad: one packet with both fingers.
    for (int i = 0; i < 2; ++i) {
      const TouchPoint& t = s.touch[i];
      if (t.active && (!touchActive_[i] || t.id != touchPhoneId_[i])) touchTrack_[i] = nextTrack_++ & 0x7F;
      touchActive_[i] = t.active;
      touchPhoneId_[i] = t.id;
    }
    if (s.touch[0].active || s.touch[1].active || touchWasActive_) ++touchCounter_;
    touchWasActive_ = s.touch[0].active || s.touch[1].active;
    r.Report.bTouchPacketsN = 1;
    r.Report.sCurrentTouch.bPacketCounter = touchCounter_;
    putTouch(&r.Report.sCurrentTouch.bIsUpTrackingNum1, r.Report.sCurrentTouch.bTouchData1, s.touch[0], touchTrack_[0]);
    putTouch(&r.Report.sCurrentTouch.bIsUpTrackingNum2, r.Report.sCurrentTouch.bTouchData2, s.touch[1], touchTrack_[1]);

    if (!legacyDs4_) {
      const VIGEM_ERROR e = vigem_target_ds4_update_ex(client_, target_, r);
      if (VIGEM_SUCCESS(e)) return true;
      if (e != VIGEM_ERROR_NOT_SUPPORTED) return false;
      legacyDs4_ = true;  // driver older than 1.17: no motion / touch
      WP_WARN("ViGEmBus is too old for the extended DS4 report; motion and touchpad are disabled");
    }
    DS4_REPORT basic;
    std::memset(&basic, 0, sizeof(basic));
    basic.bThumbLX = r.Report.bThumbLX;
    basic.bThumbLY = r.Report.bThumbLY;
    basic.bThumbRX = r.Report.bThumbRX;
    basic.bThumbRY = r.Report.bThumbRY;
    basic.wButtons = r.Report.wButtons;
    basic.bSpecial = r.Report.bSpecial;
    basic.bTriggerL = r.Report.bTriggerL;
    basic.bTriggerR = r.Report.bTriggerR;
    return VIGEM_SUCCESS(vigem_target_ds4_update(client_, target_, basic));
  }

  PVIGEM_CLIENT client_;
  PVIGEM_TARGET target_ = nullptr;
  PadType type_;
  int player_;
  NotifyCtx* ctx_;
  bool registered_ = false;
  bool legacyDs4_ = false;
  int64_t startUs_ = 0;
  bool touchActive_[2] = {false, false};
  uint8_t touchPhoneId_[2] = {0, 0};
  uint8_t touchTrack_[2] = {0, 0};
  uint8_t nextTrack_ = 1;
  BYTE touchCounter_ = 0;
  bool touchWasActive_ = false;
};

class VigemBackend : public IPadBackend {
 public:
  BackendInfo probe() override {
    BackendInfo i;
    i.name = "ViGEmBus";
    std::string err;
    if (!bus().get(&err)) {
      i.status = BackendStatus::Unavailable;
      i.problem = err;
      i.fixHint = "Install the ViGEmBus driver (Nefarius), then restart Wireplay. It provides the virtual "
                  "Xbox 360 and DualShock 4 controllers that games see.";
      i.fixUrl = kViGEmUrl;
    }
    return i;
  }

  std::unique_ptr<IVirtualPad> create(PadType type, int player, PadFeedback fb, std::string* err) override {
    PVIGEM_CLIENT c = bus().get(err);
    if (!c) return nullptr;
    auto pad = std::make_unique<VigemPad>(c, type, player, std::move(fb));
    if (!pad->init(err)) return nullptr;
    return pad;
  }
};

}  // namespace
}  // namespace wp::win

namespace wp {
std::unique_ptr<IPadBackend> createPlatformPadBackend() { return std::make_unique<win::VigemBackend>(); }
}  // namespace wp

#endif  // _WIN32
