#include "core/config.h"

#include <fstream>
#include <sstream>

#include <nlohmann/json.hpp>

namespace wp {

using Json = nlohmann::ordered_json;

namespace {

template <typename T>
void readNum(const Json& j, const char* key, T& out, T lo, T hi) {
  auto it = j.find(key);
  if (it == j.end() || !it->is_number()) return;
  const double v = it->get<double>();
  if (v < static_cast<double>(lo) || v > static_cast<double>(hi)) return;
  out = static_cast<T>(v);
}

void readBool(const Json& j, const char* key, bool& out) {
  auto it = j.find(key);
  if (it != j.end() && it->is_boolean()) out = it->get<bool>();
}

void readStr(const Json& j, const char* key, std::string& out) {
  auto it = j.find(key);
  if (it != j.end() && it->is_string()) out = it->get<std::string>();
}

bool validPadChoice(const std::string& s) { return s == "auto" || s == "ds4" || s == "x360"; }

}  // namespace

void configFromJson(const std::string& text, Config& cfg) {
  Json j = Json::parse(text, nullptr, false);
  if (j.is_discarded() || !j.is_object()) return;
  readStr(j, "server_name", cfg.serverName);
  readNum<uint16_t>(j, "tcp_port", cfg.tcpPort, 1, 65535);
  readNum<uint16_t>(j, "udp_port", cfg.udpPort, 1, 65535);
  readNum<uint16_t>(j, "discovery_port", cfg.discoveryPort, 1, 65535);
  readBool(j, "discovery", cfg.discovery);
  readBool(j, "allow_video", cfg.allowVideo);
  readBool(j, "allow_mouse", cfg.allowMouse);
  readBool(j, "allow_rumble", cfg.allowRumble);
  readBool(j, "allow_motion", cfg.allowMotion);
  std::string pad = cfg.defaultPad;
  readStr(j, "default_pad", pad);
  if (validPadChoice(pad)) cfg.defaultPad = pad;
  if (auto v = j.find("video"); v != j.end() && v->is_object()) {
    readNum<int>(*v, "monitor", cfg.videoMonitor, 0, 64);
    readNum<int>(*v, "max_fps", cfg.videoMaxFps, 1, 120);
    readBool(*v, "show_cursor", cfg.videoShowCursor);
  }
  if (auto m = j.find("mouse"); m != j.end() && m->is_object()) {
    readNum<double>(*m, "sensitivity", cfg.mouseSensitivity, 0.05, 20.0);
    readNum<int>(*m, "monitor", cfg.mouseMonitor, -1, 64);
  }
  if (auto u = j.find("ui"); u != j.end() && u->is_object()) {
    readBool(*u, "start_minimized", cfg.startMinimized);
    readStr(*u, "theme_color", cfg.themeColor);
    readNum<int>(*u, "window_width", cfg.windowWidth, 320, 16384);
    readNum<int>(*u, "window_height", cfg.windowHeight, 240, 16384);
  }
  if (auto p = j.find("players"); p != j.end() && p->is_array()) {
    for (size_t i = 0; i < p->size() && i < cfg.players.size(); ++i) {
      const Json& pj = (*p)[i];
      if (!pj.is_object()) continue;
      PlayerConfig& pc = cfg.players[i];
      std::string ppad = pc.pad;
      readStr(pj, "pad", ppad);
      if (validPadChoice(ppad)) pc.pad = ppad;
      if (auto r = pj.find("remap"); r != pj.end() && r->is_object()) {
        RemapTable t;
        for (auto it = r->begin(); it != r->end(); ++it) {
          const int from = buttonFromId(it.key());
          if (from < 0 || !it->is_string()) continue;
          const std::string to = it->get<std::string>();
          const int toBit = to == "none" ? -1 : buttonFromId(to);
          if (toBit < 0 && to != "none") continue;
          t.map[static_cast<size_t>(from)] = static_cast<int8_t>(toBit);
        }
        pc.remap = t;
      }
    }
  }
}

std::string configToJson(const Config& cfg) {
  Json j;
  j["server_name"] = cfg.serverName;
  j["tcp_port"] = cfg.tcpPort;
  j["udp_port"] = cfg.udpPort;
  j["discovery_port"] = cfg.discoveryPort;
  j["discovery"] = cfg.discovery;
  j["allow_video"] = cfg.allowVideo;
  j["allow_mouse"] = cfg.allowMouse;
  j["allow_rumble"] = cfg.allowRumble;
  j["allow_motion"] = cfg.allowMotion;
  j["default_pad"] = cfg.defaultPad;
  j["video"] = {{"monitor", cfg.videoMonitor},
                {"max_fps", cfg.videoMaxFps},
                {"show_cursor", cfg.videoShowCursor}};
  j["mouse"] = {{"sensitivity", cfg.mouseSensitivity}, {"monitor", cfg.mouseMonitor}};
  j["ui"] = {{"start_minimized", cfg.startMinimized},
             {"theme_color", cfg.themeColor},
             {"window_width", cfg.windowWidth},
             {"window_height", cfg.windowHeight}};
  Json players = Json::array();
  for (const PlayerConfig& pc : cfg.players) {
    Json pj;
    pj["pad"] = pc.pad;
    Json remap = Json::object();
    for (int i = 0; i < proto::btn::kCount; ++i) {
      const int t = pc.remap.map[static_cast<size_t>(i)];
      if (t != i) remap[buttonId(i)] = t < 0 ? "none" : buttonId(t);
    }
    pj["remap"] = remap;
    players.push_back(pj);
  }
  j["players"] = players;
  return j.dump(2);
}

bool loadConfig(const std::filesystem::path& path, Config& cfg, std::string* err) {
  std::ifstream f(path, std::ios::binary);
  if (!f) {
    if (err) *err = "cannot open config";
    return false;
  }
  std::stringstream ss;
  ss << f.rdbuf();
  configFromJson(ss.str(), cfg);
  return true;
}

bool saveConfig(const std::filesystem::path& path, const Config& cfg, std::string* err) {
  std::error_code ec;
  std::filesystem::create_directories(path.parent_path(), ec);
  std::filesystem::path tmp = path;
  tmp += ".tmp";
  {
    std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
    if (!f) {
      if (err) *err = "cannot write config";
      return false;
    }
    f << configToJson(cfg) << "\n";
    if (!f) {
      if (err) *err = "write failed";
      return false;
    }
  }
  std::filesystem::rename(tmp, path, ec);
  if (ec) {
    if (err) *err = ec.message();
    return false;
  }
  return true;
}

}  // namespace wp
