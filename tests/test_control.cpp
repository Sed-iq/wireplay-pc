// TCP control framing.
#include <doctest/doctest.h>

#include "core/control.h"
#include "test_util.h"

using namespace wp::proto;

TEST_CASE("control frame vectors encode byte-exactly and decode") {
  const auto v = wptest::loadVectors();
  for (const auto& vec : v["tcp_frames"]) {
    CAPTURE(vec["name"].get<std::string>());
    // Build the message with keys in the vector's order.
    Json msg = Json::parse(vec["compact_json"].get<std::string>());
    const std::string frame = encodeControlFrame(msg);
    CHECK(wptest::toHex(reinterpret_cast<const uint8_t*>(frame.data()), frame.size()) ==
          vec["hex"].get<std::string>());

    const std::vector<uint8_t> bytes = wptest::fromHex(vec["hex"]);
    FrameDecoder d;
    d.feed(bytes.data(), bytes.size());
    std::string body;
    REQUIRE(d.next(body) == FrameDecoder::Status::Frame);
    Json parsed;
    std::string type;
    REQUIRE(parseControlMessage(body, parsed, type));
    CHECK(type == vec["json"]["type"].get<std::string>());
    CHECK(nlohmann::json::parse(body) == vec["json"]);
    CHECK(d.next(body) == FrameDecoder::Status::NeedMore);
  }
}

TEST_CASE("frame decoder handles partial input and several frames per chunk") {
  Json a;
  a["type"] = "ping";
  a["t"] = 1;
  Json b;
  b["type"] = "video_start";
  b["max_w"] = 960;
  b["max_h"] = 540;
  b["fps"] = 30;
  b["quality"] = 65;
  const std::string stream = encodeControlFrame(a) + encodeControlFrame(b) + encodeControlFrame(a);
  // Feed one byte at a time.
  FrameDecoder d;
  std::vector<std::string> bodies;
  for (char c : stream) {
    d.feed(reinterpret_cast<const uint8_t*>(&c), 1);
    std::string body;
    while (d.next(body) == FrameDecoder::Status::Frame) bodies.push_back(body);
  }
  REQUIRE(bodies.size() == 3);
  Json m;
  std::string type;
  REQUIRE(parseControlMessage(bodies[1], m, type));
  CHECK(type == "video_start");
  CHECK(m["max_w"] == 960);
  // All at once.
  FrameDecoder d2;
  d2.feed(reinterpret_cast<const uint8_t*>(stream.data()), stream.size());
  std::string body;
  int n = 0;
  while (d2.next(body) == FrameDecoder::Status::Frame) ++n;
  CHECK(n == 3);
  CHECK(d2.buffered() == 0);
}

TEST_CASE("frame decoder rejects zero and oversized lengths") {
  const uint8_t zero[4] = {0, 0, 0, 0};
  FrameDecoder d;
  d.feed(zero, 4);
  std::string body;
  CHECK(d.next(body) == FrameDecoder::Status::Error);

  const uint8_t big[4] = {0x01, 0x00, 0x01, 0x00};  // 65537
  FrameDecoder d2;
  d2.feed(big, 4);
  CHECK(d2.next(body) == FrameDecoder::Status::Error);

  const uint8_t max[4] = {0x00, 0x00, 0x01, 0x00};  // 65536 is allowed
  FrameDecoder d3;
  d3.feed(max, 4);
  CHECK(d3.next(body) == FrameDecoder::Status::NeedMore);
}

TEST_CASE("control message parsing ignores unknown fields, needs a string type") {
  Json m;
  std::string type;
  CHECK(parseControlMessage(R"({"type":"hello","proto":1,"future_field":[1,2]})", m, type));
  CHECK(type == "hello");
  CHECK_FALSE(parseControlMessage(R"({"proto":1})", m, type));
  CHECK_FALSE(parseControlMessage(R"({"type":5})", m, type));
  CHECK_FALSE(parseControlMessage(R"([1,2])", m, type));
  CHECK_FALSE(parseControlMessage("{not json", m, type));
  // UTF-8 survives a round trip.
  Json u;
  u["type"] = "welcome";
  u["server"] = "Büro-PC \xe2\x9c\x93";
  const std::string f = encodeControlFrame(u);
  REQUIRE(parseControlMessage(f.substr(4), m, type));
  CHECK(m["server"] == "Büro-PC \xe2\x9c\x93");
}
