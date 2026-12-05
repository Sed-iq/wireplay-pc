// Helpers around /dev/uinput: device creation from a spec, batched writes.
#pragma once

#include <linux/input.h>

#include <cstdint>
#include <string>
#include <vector>

namespace wp::lnx {

struct AbsAxisSpec {
  uint16_t code;
  int32_t min, max, fuzz, flat, resolution, value;
};

struct UinputSpec {
  std::string name;
  std::string phys;
  uint16_t bustype = BUS_USB;
  uint16_t vendor = 0, product = 0, version = 0;
  std::vector<uint16_t> keys;
  std::vector<uint16_t> rels;
  std::vector<AbsAxisSpec> abs;
  std::vector<uint16_t> props;
  std::vector<uint16_t> mscs;
  std::vector<uint16_t> ffbits;
  uint32_t ffEffectsMax = 0;
};

// Returns an empty string if /dev/uinput can be opened for writing, else a
// human-readable explanation.
std::string uinputProblem();
std::string uinputFixHint();

class UinputDevice {
 public:
  UinputDevice() = default;
  ~UinputDevice() { destroy(); }
  UinputDevice(const UinputDevice&) = delete;
  UinputDevice& operator=(const UinputDevice&) = delete;

  bool create(const UinputSpec& spec, std::string* err);
  void destroy();
  bool valid() const { return fd_ >= 0; }
  int fd() const { return fd_; }
  const std::string& sysName() const { return sysName_; }  // "input42"
  std::string eventNode() const;                          // "/dev/input/event17"

  // Queue an event; flush() appends SYN_REPORT and writes the batch.
  void emit(uint16_t type, uint16_t code, int32_t value);
  bool flush();
  bool hasPending() const { return !batch_.empty(); }

 private:
  int fd_ = -1;
  std::string sysName_;
  std::vector<input_event> batch_;
};

}  // namespace wp::lnx
