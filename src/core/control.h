// TCP control channel framing (docs/PROTOCOL.md §3.1): u32 LE length + JSON.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace wp::proto {

using Json = nlohmann::ordered_json;

// Encodes a message as one frame: 4-byte LE length then compact JSON.
std::string encodeControlFrame(const Json& message);
std::string encodeControlFrameRaw(const std::string& body);

// Incremental decoder for a byte stream.
class FrameDecoder {
 public:
  enum class Status { NeedMore, Frame, Error };

  void feed(const uint8_t* data, size_t len);
  // Extracts the next complete frame body. Returns Error for a zero or
  // oversized length (the caller must close the connection).
  Status next(std::string& body);
  size_t buffered() const { return buf_.size() - pos_; }

 private:
  std::vector<uint8_t> buf_;
  size_t pos_ = 0;
};

// Parses a frame body into a JSON object with a string "type". Returns false
// on invalid JSON / not an object / no string type.
bool parseControlMessage(const std::string& body, Json& out, std::string& type);

}  // namespace wp::proto
