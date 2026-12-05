// Mouse passthrough backend (uinput rel + abs devices on Linux, SendInput on
// Windows).
#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include "platform/screen_capture.h"

namespace wp {

class IMouse {
 public:
  virtual ~IMouse() = default;
  // Creates the OS devices if needed. Returns false with a reason.
  virtual bool ensureReady(std::string* err) = 0;
  virtual void moveRelative(int dx, int dy) = 0;
  // ax/ay are 0..65535 across `target`; `desktop` is the whole virtual
  // desktop in the same coordinate space.
  virtual void moveAbsolute(uint16_t ax, uint16_t ay, const Rect& target, const Rect& desktop) = 0;
  // 1/120-notch units, + = away from the user.
  virtual void wheel(int units) = 0;
  // Full button mask (proto::mousebtn); only changes are sent.
  virtual void setButtons(uint8_t mask) = 0;
  virtual void shutdown() = 0;
};

std::unique_ptr<IMouse> createPlatformMouse();
std::unique_ptr<IMouse> createNullMouse();

}  // namespace wp
