// VIDEO packet fragmentation and reassembly (docs/PROTOCOL.md §4.5).
#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <vector>

#include "core/protocol.h"

namespace wp::proto {

inline uint16_t fragmentCount(size_t frameSize) {
  return static_cast<uint16_t>((frameSize + kMaxFragPayload - 1) / kMaxFragPayload);
}

// Writes fragment `index` of a frame into `out` (capacity >= kMaxVideoPacket).
// Returns the datagram length, or 0 on bad arguments.
size_t buildVideoFragment(uint32_t session, uint32_t seq, uint32_t frameId, uint16_t width,
                          uint16_t height, const uint8_t* frame, size_t frameSize, uint16_t index,
                          uint8_t* out, size_t cap);

struct CompletedFrame {
  uint32_t frameId = 0;
  uint16_t width = 0, height = 0;
  uint8_t codec = 1;
  std::vector<uint8_t> data;
};

struct ReassemblerStats {
  uint64_t fragments = 0;
  uint64_t duplicates = 0;
  uint64_t completed = 0;
  uint64_t droppedIncomplete = 0;  // partial frames thrown away
  uint64_t lateFragments = 0;      // fragments of frames older than the shown one
  uint64_t invalid = 0;
};

// Rebuilds frames by frame_id. A frame is returned once all fragments have
// arrived. Frames older than the last returned one are dropped; incomplete
// frames older than the newest complete frame or than `maxAgeMs` are dropped.
class Reassembler {
 public:
  explicit Reassembler(int64_t maxAgeMs = 200) : maxAgeMs_(maxAgeMs) {}

  // Returns true and fills `out` when `frag` completes a frame.
  bool push(const VideoFragment& frag, int64_t nowMs, CompletedFrame& out);
  // Drops stale partial frames (call periodically).
  void expire(int64_t nowMs);
  const ReassemblerStats& stats() const { return stats_; }
  size_t pending() const { return partial_.size(); }
  void reset();

 private:
  struct Partial {
    uint32_t frameSize = 0;
    uint16_t count = 0, received = 0;
    uint16_t width = 0, height = 0;
    uint8_t codec = 1;
    int64_t firstMs = 0;
    std::vector<uint8_t> data;
    std::vector<uint8_t> got;
  };
  void dropOlderThan(uint32_t frameId);

  int64_t maxAgeMs_;
  bool haveShown_ = false;
  uint32_t lastShown_ = 0;
  std::map<uint32_t, Partial> partial_;
  ReassemblerStats stats_;
};

}  // namespace wp::proto
