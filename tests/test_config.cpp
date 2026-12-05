#include <doctest/doctest.h>

#include <filesystem>

#include "core/config.h"

using namespace wp;

TEST_CASE("config round trip") {
  Config c;
  c.serverName = "Living room";
  c.tcpPort = 5000;
  c.allowMouse = false;
  c.defaultPad = "x360";
  c.videoMonitor = 1;
  c.videoMaxFps = 30;
  c.mouseSensitivity = 2.5;
  c.themeColor = "crimson";
  c.players[2].pad = "ds4";
  c.players[2].remap.map[0] = 3;
  c.players[2].remap.map[12] = -1;
  Config d;
  configFromJson(configToJson(c), d);
  CHECK(d.serverName == "Living room");
  CHECK(d.tcpPort == 5000);
  CHECK_FALSE(d.allowMouse);
  CHECK(d.defaultPad == "x360");
  CHECK(d.videoMonitor == 1);
  CHECK(d.videoMaxFps == 30);
  CHECK(d.mouseSensitivity == doctest::Approx(2.5));
  CHECK(d.themeColor == "crimson");
  CHECK(d.players[2].pad == "ds4");
  CHECK(d.players[2].remap.map[0] == 3);
  CHECK(d.players[2].remap.map[12] == -1);
  CHECK(d.players[0].remap.isIdentity());
}

TEST_CASE("config ignores junk and out-of-range values") {
  Config d;
  configFromJson(R"({"tcp_port": 99999, "udp_port": "x", "default_pad": "n64",
                     "video": {"max_fps": 0}, "players": [5, {"pad": "x360", "remap": {"bogus": "east"}}]})",
                 d);
  CHECK(d.tcpPort == 47820);
  CHECK(d.udpPort == 47821);
  CHECK(d.defaultPad == "auto");
  CHECK(d.videoMaxFps == 60);
  CHECK(d.players[1].pad == "x360");
  CHECK(d.players[1].remap.isIdentity());
  Config e;
  configFromJson("not json at all", e);
  CHECK(e.tcpPort == 47820);
}

TEST_CASE("config file save and load") {
  const auto dir = std::filesystem::temp_directory_path() / "wireplay-test-config";
  const auto path = dir / "config.json";
  Config c;
  c.videoMaxFps = 45;
  REQUIRE(saveConfig(path, c));
  Config d;
  REQUIRE(loadConfig(path, d));
  CHECK(d.videoMaxFps == 45);
  std::filesystem::remove_all(dir);
}
