// Persistent settings (JSON), see docs: ~/.config/wireplay/config.json or
// %APPDATA%\Wireplay\config.json.
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>

#include "core/pad_mapping.h"

namespace wp {

struct PlayerConfig {
  std::string pad = "auto";  // "auto" | "ds4" | "x360"
  RemapTable remap;
};

struct Config {
  std::string serverName;  // empty = host name
  uint16_t tcpPort = 47820;
  uint16_t udpPort = 47821;
  uint16_t discoveryPort = 47822;
  bool discovery = true;

  bool allowVideo = true;
  bool allowMouse = true;
  bool allowRumble = true;
  bool allowMotion = true;

  std::string defaultPad = "auto";  // "auto" (follow the phone's layout) | "ds4" | "x360"

  int videoMonitor = 0;  // index into the monitor list (primary first)
  int videoMaxFps = 60;
  bool videoShowCursor = true;

  double mouseSensitivity = 1.0;
  int mouseMonitor = -1;  // -1 = same as the video monitor

  bool startMinimized = false;
  std::string themeColor = "blue";  // hue preset id (blue, teal, ...), "month" = by month
  int windowWidth = 1280;
  int windowHeight = 720;

  std::array<PlayerConfig, 4> players;
};

// Missing keys keep their defaults; values are range-checked.
void configFromJson(const std::string& text, Config& cfg);
std::string configToJson(const Config& cfg);

bool loadConfig(const std::filesystem::path& path, Config& cfg, std::string* err = nullptr);
bool saveConfig(const std::filesystem::path& path, const Config& cfg, std::string* err = nullptr);

}  // namespace wp
