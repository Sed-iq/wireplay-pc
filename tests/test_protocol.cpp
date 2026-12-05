// Byte-exact checks against docs/protocol-test-vectors.json.
#include <doctest/doctest.h>

#include "core/protocol.h"
#include "test_util.h"

using namespace wp::proto;
using wptest::fromHex;
using wptest::toHex;

namespace {

InputPacket inputFromFields(const nlohmann::json& f) {
  InputPacket p;
  p.session = f["session"].get<uint32_t>();
  p.seq = f["seq"].get<uint32_t>();
  p.buttons = f["buttons"].get<uint32_t>();
  p.lx = f["lx"].get<int16_t>();
  p.ly = f["ly"].get<int16_t>();
  p.rx = f["rx"].get<int16_t>();
  p.ry = f["ry"].get<int16_t>();
  p.l2 = f["l2"].get<uint8_t>();
  p.r2 = f["r2"].get<uint8_t>();
  p.flags = f["flags"].get<uint8_t>();
  p.mouse_buttons = f["mouse_buttons"].get<uint8_t>();
  p.gyro_x = f["gyro_x"].get<int16_t>();
  p.gyro_y = f["gyro_y"].get<int16_t>();
  p.gyro_z = f["gyro_z"].get<int16_t>();
  p.accel_x = f["accel_x"].get<int16_t>();
  p.accel_y = f["accel_y"].get<int16_t>();
  p.accel_z = f["accel_z"].get<int16_t>();
  p.mouse_dx_total = f["mouse_dx_total"].get<int32_t>();
  p.mouse_dy_total = f["mouse_dy_total"].get<int32_t>();
  p.wheel_total = f["wheel_total"].get<int32_t>();
  p.abs_x = f["abs_x"].get<uint16_t>();
  p.abs_y = f["abs_y"].get<uint16_t>();
  p.touch0_id = f["touch0_id"].get<uint8_t>();
  p.touch1_id = f["touch1_id"].get<uint8_t>();
  p.touch0_x = f["touch0_x"].get<uint16_t>();
  p.touch0_y = f["touch0_y"].get<uint16_t>();
  p.touch1_x = f["touch1_x"].get<uint16_t>();
  p.touch1_y = f["touch1_y"].get<uint16_t>();
  return p;
}

void checkInputEqual(const InputPacket& a, const InputPacket& b) {
  CHECK(a.session == b.session);
  CHECK(a.seq == b.seq);
  CHECK(a.buttons == b.buttons);
  CHECK(a.lx == b.lx);
  CHECK(a.ly == b.ly);
  CHECK(a.rx == b.rx);
  CHECK(a.ry == b.ry);
  CHECK(a.l2 == b.l2);
  CHECK(a.r2 == b.r2);
  CHECK(a.flags == b.flags);
  CHECK(a.mouse_buttons == b.mouse_buttons);
  CHECK(a.gyro_x == b.gyro_x);
  CHECK(a.gyro_y == b.gyro_y);
  CHECK(a.gyro_z == b.gyro_z);
  CHECK(a.accel_x == b.accel_x);
  CHECK(a.accel_y == b.accel_y);
  CHECK(a.accel_z == b.accel_z);
  CHECK(a.mouse_dx_total == b.mouse_dx_total);
  CHECK(a.mouse_dy_total == b.mouse_dy_total);
  CHECK(a.wheel_total == b.wheel_total);
  CHECK(a.abs_x == b.abs_x);
  CHECK(a.abs_y == b.abs_y);
  CHECK(a.touch0_id == b.touch0_id);
  CHECK(a.touch1_id == b.touch1_id);
  CHECK(a.touch0_x == b.touch0_x);
  CHECK(a.touch0_y == b.touch0_y);
  CHECK(a.touch1_x == b.touch1_x);
  CHECK(a.touch1_y == b.touch1_y);
}

}  // namespace

TEST_CASE("every UDP vector encodes and decodes byte-exactly") {
  const auto v = wptest::loadVectors();
  REQUIRE(v.contains("udp"));
  int checked = 0;
  for (const auto& vec : v["udp"]) {
    const std::string name = vec["name"];
    const std::string type = vec["type"];
    const auto& f = vec["fields"];
    const std::vector<uint8_t> expected = fromHex(vec["hex"]);
    CAPTURE(name);
    if (type == "INPUT") {
      const InputPacket in = inputFromFields(f);
      uint8_t buf[kInputSize];
      REQUIRE(encodeInput(in, buf, sizeof(buf)) == kInputSize);
      CHECK(toHex(buf, sizeof(buf)) == vec["hex"].get<std::string>());
      InputPacket dec;
      REQUIRE(decodeInput(expected.data(), expected.size(), dec));
      checkInputEqual(dec, in);
    } else if (type == "PING" || type == "PONG") {
      const PacketType pt = type == "PING" ? PacketType::Ping : PacketType::Pong;
      PingPacket p{f["session"].get<uint32_t>(), f["seq"].get<uint32_t>(), f["t"].get<uint64_t>()};
      uint8_t buf[kPingSize];
      REQUIRE(encodePing(pt, p, buf, sizeof(buf)) == kPingSize);
      CHECK(toHex(buf, sizeof(buf)) == vec["hex"].get<std::string>());
      PingPacket d;
      REQUIRE(decodePing(expected.data(), expected.size(), pt, d));
      CHECK(d.session == p.session);
      CHECK(d.seq == p.seq);
      CHECK(d.t == p.t);
      // A PING must not decode as a PONG and vice versa.
      CHECK_FALSE(decodePing(expected.data(), expected.size(),
                             pt == PacketType::Ping ? PacketType::Pong : PacketType::Ping, d));
    } else if (type == "VIDEO") {
      const std::vector<uint8_t> payload = fromHex(f["payload_hex"]);
      VideoFragment fr;
      fr.session = f["session"];
      fr.seq = f["seq"];
      fr.frame_id = f["frame_id"];
      fr.frame_size = f["frame_size"];
      fr.frag_index = f["frag_index"];
      fr.frag_count = f["frag_count"];
      fr.codec = f["codec"];
      fr.flags = f["flags"];
      fr.width = f["width"];
      fr.height = f["height"];
      fr.payload_len = f["payload_len"];
      fr.payload = payload.data();
      REQUIRE(payload.size() == fr.payload_len);
      std::vector<uint8_t> buf(kMaxVideoPacket);
      const size_t n = encodeVideoFragment(fr, buf.data(), buf.size());
      REQUIRE(n == kVideoHeaderSize + fr.payload_len);
      CHECK(toHex(buf.data(), n) == vec["hex"].get<std::string>());
      VideoFragment d;
      REQUIRE(decodeVideoFragment(expected.data(), expected.size(), d));
      CHECK(d.session == fr.session);
      CHECK(d.seq == fr.seq);
      CHECK(d.frame_id == fr.frame_id);
      CHECK(d.frame_size == fr.frame_size);
      CHECK(d.frag_index == fr.frag_index);
      CHECK(d.frag_count == fr.frag_count);
      CHECK(d.codec == fr.codec);
      CHECK(d.flags == fr.flags);
      CHECK(d.width == fr.width);
      CHECK(d.height == fr.height);
      CHECK(d.payload_len == fr.payload_len);
      CHECK(std::equal(payload.begin(), payload.end(), d.payload));
    } else {
      FAIL("unknown vector type " << type);
    }
    ++checked;
  }
  CHECK(checked == static_cast<int>(v["udp"].size()));
  CHECK(checked >= 5);
}

TEST_CASE("decoders reject wrong magic, version, type and length") {
  const auto v = wptest::loadVectors();
  std::vector<uint8_t> input = fromHex(v["udp"][0]["hex"]);
  InputPacket p;
  REQUIRE(decodeInput(input.data(), input.size(), p));
  CHECK_FALSE(decodeInput(input.data(), input.size() - 1, p));
  std::vector<uint8_t> longer = input;
  longer.push_back(0);
  CHECK_FALSE(decodeInput(longer.data(), longer.size(), p));
  auto bad = input;
  bad[0] = 0x58;
  CHECK_FALSE(decodeInput(bad.data(), bad.size(), p));
  bad = input;
  bad[2] = 2;
  CHECK_FALSE(decodeInput(bad.data(), bad.size(), p));
  bad = input;
  bad[3] = 0x02;
  CHECK_FALSE(decodeInput(bad.data(), bad.size(), p));

  std::vector<uint8_t> video = fromHex(v["udp"][4]["hex"]);
  VideoFragment f;
  REQUIRE(decodeVideoFragment(video.data(), video.size(), f));
  CHECK_FALSE(decodeVideoFragment(video.data(), video.size() - 1, f));
  auto badv = video;
  badv[22] = 0;  // frag_count 0
  badv[23] = 0;
  CHECK_FALSE(decodeVideoFragment(badv.data(), badv.size(), f));
}

TEST_CASE("wrap-aware sequence comparison matches the vectors") {
  const auto v = wptest::loadVectors();
  for (const auto& e : v["seq_newer_examples"]) {
    const uint32_t last = e["last"], incoming = e["incoming"];
    CAPTURE(last);
    CAPTURE(incoming);
    CHECK(seqNewer(incoming, last) == e["is_newer"].get<bool>());
  }
  CHECK(seqNewer(5, 4));
  CHECK(seqNewer(0x80000000u, 1));
  CHECK_FALSE(seqNewer(0x80000001u, 1));
}

TEST_CASE("mouse delta from running totals matches the vectors") {
  const auto v = wptest::loadVectors();
  for (const auto& e : v["mouse_delta_examples"]) {
    const int32_t last = e["last_total"], now = e["new_total"], exp = e["expected_delta"];
    CHECK(totalDelta(now, last) == exp);
  }
  CHECK(totalDelta(10, 10) == 0);
  CHECK(totalDelta(-5, 5) == -10);
}
