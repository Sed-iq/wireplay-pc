// Virtual game controller backend interface (uinput on Linux, ViGEmBus on
// Windows).
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

#include "core/pad_mapping.h"

namespace wp {

struct PadFeedback {
  // Large (low-frequency) and small (high-frequency) motor, 0..255. Called
  // from a backend thread whenever the game changes the rumble.
  std::function<void(uint8_t large, uint8_t small)> rumble;
  // DS4 lightbar colour set by the game (Windows/ViGEm only).
  std::function<void(uint8_t r, uint8_t g, uint8_t b)> lightbar;
};

class IVirtualPad {
 public:
  virtual ~IVirtualPad() = default;
  virtual PadType type() const = 0;
  // Device name as the OS sees it, e.g. "Sony Interactive Entertainment
  // Wireless Controller".
  virtual std::string deviceName() const = 0;
  // Extra details for the UI (event nodes, ViGEm index...).
  virtual std::string details() const { return std::string(); }
  // Writes the state to the device. Called from the server IO thread.
  virtual bool submit(const PadState& state) = 0;
};

enum class BackendStatus { Ok, Unavailable };

struct BackendInfo {
  BackendStatus status = BackendStatus::Ok;
  std::string name;     // "uinput", "ViGEmBus", "null"
  std::string problem;  // human readable reason when unavailable
  std::string fixHint;  // what the user can do about it
  std::string fixUrl;   // optional link (e.g. ViGEmBus download)
};

class IPadBackend {
 public:
  virtual ~IPadBackend() = default;
  // Re-checks availability (cheap; the UI calls it every few seconds).
  virtual BackendInfo probe() = 0;
  virtual std::unique_ptr<IVirtualPad> create(PadType type, int player, PadFeedback feedback,
                                              std::string* err) = 0;
};

// Platform default (uinput / ViGEm).
std::unique_ptr<IPadBackend> createPlatformPadBackend();
// Records states in memory; used by tests and --null-pads.
std::unique_ptr<IPadBackend> createNullPadBackend();

}  // namespace wp
