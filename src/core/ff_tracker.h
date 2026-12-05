// Force-feedback effect bookkeeping, modelled on the Linux ff-memless
// behaviour: rumble and periodic effects are combined into a strong (large,
// low-frequency) and a weak (small, high-frequency) motor magnitude.
// Portable: the Linux uinput backend feeds it, tests drive it directly.
#pragma once

#include <array>
#include <cstdint>

namespace wp {

struct FfEffectParams {
  enum class Kind { Rumble, Periodic, Other } kind = Kind::Rumble;
  uint16_t strong = 0;          // rumble strong_magnitude (0..65535)
  uint16_t weak = 0;            // rumble weak_magnitude
  int16_t periodicMagnitude = 0;  // periodic magnitude (-32768..32767)
  uint32_t lengthMs = 0;        // replay.length; 0 = until stopped
  uint32_t delayMs = 0;         // replay.delay
};

class FfTracker {
 public:
  static constexpr int kMaxEffects = 16;

  // Returns false if `id` is out of range.
  bool upload(int id, const FfEffectParams& params, int64_t nowMs);
  void erase(int id);
  // count > 0 starts playback (repeated `count` times), 0 stops.
  void play(int id, int count, int64_t nowMs);
  void setGain(uint16_t gain) { gain_ = gain; }
  void stopAll();

  struct Output {
    uint16_t strong = 0, weak = 0;
  };
  Output current(int64_t nowMs) const;
  // Earliest future time (ms) at which the output may change by itself
  // (an effect starting after its delay or ending), or -1 if none.
  int64_t nextChangeMs(int64_t nowMs) const;
  int activeCount(int64_t nowMs) const;

 private:
  struct Slot {
    bool used = false;
    bool playing = false;
    FfEffectParams p;
    int64_t startMs = 0;  // when the effect becomes audible (after delay)
    int64_t endMs = -1;   // -1 = until stopped
  };
  bool audible(const Slot& s, int64_t nowMs) const;
  std::array<Slot, kMaxEffects> slots_{};
  uint16_t gain_ = 0xFFFF;
};

}  // namespace wp
