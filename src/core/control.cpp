#include "core/control.h"

#include "core/protocol.h"

namespace wp::proto {

std::string encodeControlFrameRaw(const std::string& body) {
  std::string out;
  out.resize(4 + body.size());
  putU32(reinterpret_cast<uint8_t*>(&out[0]), static_cast<uint32_t>(body.size()));
  if (!body.empty()) out.replace(4, body.size(), body);
  return out;
}

std::string encodeControlFrame(const Json& message) {
  // Compact output, UTF-8 kept as-is; invalid UTF-8 is replaced instead of
  // throwing.
  return encodeControlFrameRaw(message.dump(-1, ' ', false, Json::error_handler_t::replace));
}

void FrameDecoder::feed(const uint8_t* data, size_t len) {
  if (pos_ > 0 && pos_ == buf_.size()) {
    buf_.clear();
    pos_ = 0;
  } else if (pos_ > 65536) {
    buf_.erase(buf_.begin(), buf_.begin() + static_cast<std::ptrdiff_t>(pos_));
    pos_ = 0;
  }
  buf_.insert(buf_.end(), data, data + len);
}

FrameDecoder::Status FrameDecoder::next(std::string& body) {
  const size_t avail = buf_.size() - pos_;
  if (avail < 4) return Status::NeedMore;
  const uint32_t len = getU32(buf_.data() + pos_);
  if (len == 0 || len > kMaxControlFrame) return Status::Error;
  if (avail < 4u + len) return Status::NeedMore;
  body.assign(reinterpret_cast<const char*>(buf_.data() + pos_ + 4), len);
  pos_ += 4u + len;
  return Status::Frame;
}

bool parseControlMessage(const std::string& body, Json& out, std::string& type) {
  out = Json::parse(body, nullptr, /*allow_exceptions=*/false);
  if (out.is_discarded() || !out.is_object()) return false;
  auto it = out.find("type");
  if (it == out.end() || !it->is_string()) return false;
  type = it->get<std::string>();
  return true;
}

}  // namespace wp::proto
