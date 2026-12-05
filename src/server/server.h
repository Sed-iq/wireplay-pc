// The Wireplay server: TCP control + UDP realtime + discovery, player slots,
// virtual pads, mouse passthrough and video sync. All session state lives on
// one IO thread; the public methods are thread-safe and post commands to it.
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "core/config.h"
#include "core/pad_mapping.h"
#include "net/netif.h"
#include "platform/mouse.h"
#include "platform/screen_capture.h"
#include "platform/virtual_pad.h"
#include "server/video_streamer.h"

namespace wp {

constexpr int kMaxPlayers = 4;
constexpr int64_t kGracePeriodMs = 10000;
constexpr int64_t kLivenessTimeoutMs = 5000;
constexpr int64_t kStaleInputMs = 500;
constexpr int64_t kRumbleRefreshMs = 500;
constexpr int64_t kPingIntervalMs = 1000;

struct PlayerSnapshot {
  int player = 0;  // 1..4
  bool occupied = false;
  bool connected = false;
  std::string device, clientId, address, app, layout;
  PadType padType = PadType::DS4;
  bool padReady = false;
  std::string padName, padDetails, padError;
  double rttMs = -1;        // TCP ping round trip
  double inputRate = 0;     // INPUT packets per second
  int64_t lastInputAgeMs = -1;
  int64_t graceRemainingMs = 0;
  uint64_t inputPackets = 0, outOfOrder = 0;
  bool udpKnown = false;
  PadState state;  // what the virtual pad currently shows (after remap)
  uint8_t rumbleLarge = 0, rumbleSmall = 0;
  bool lightbarKnown = false;
  uint8_t lightbar[3] = {0, 0, 0};
  bool videoActive = false;
  int videoW = 0, videoH = 0, videoFps = 0;
  RemapTable remap;
  bool mouseUsed = false;
};

struct ServerSnapshot {
  bool running = false;
  std::string error;
  std::string name, pin, uri;
  std::vector<net::NetInterface> interfaces;
  uint16_t tcpPort = 0, udpPort = 0, discoveryPort = 0;
  bool discovery = false;
  bool discoveryOk = false;
  bool allowVideo = true, allowMouse = true, allowRumble = true, allowMotion = true;
  std::string defaultPad;
  BackendInfo padBackend;
  std::string mouseError;
  std::string videoUnsupported;  // empty if video capture can work here
  VideoStats video;
  DisplayLayout display;
  int videoMonitor = 0, mouseMonitor = -1, videoMaxFps = 60;
  bool videoShowCursor = true;
  double mouseSensitivity = 1.0;
  std::array<PlayerSnapshot, kMaxPlayers> players;
  int connectedCount = 0;
  uint64_t generation = 0;
};

class Server {
 public:
  Server(const Config& cfg, std::unique_ptr<IPadBackend> pads, std::unique_ptr<IMouse> mouse);
  ~Server();
  Server(const Server&) = delete;
  Server& operator=(const Server&) = delete;

  // Binds the sockets and starts the IO thread. Ports set to 0 in the config
  // pick free ports (tests).
  bool start(std::string* err);
  // Says "bye" (server_shutdown) to every phone, releases the devices.
  void stop();
  bool running() const;

  ServerSnapshot snapshot() const;

  // Thread-safe commands.
  void regeneratePin();
  void setPin(const std::string& pin);
  void kick(int player);
  void setPadType(int player, PadType type);
  void setRemap(int player, const RemapTable& remap);
  void setPermissions(bool video, bool mouse, bool rumble, bool motion);
  void setDiscovery(bool on);
  void setVideoMonitor(int index);
  void setVideoMaxFps(int fps);
  void setVideoShowCursor(bool on);
  void setMouseSensitivity(double s);
  void setMouseMonitor(int index);
  void setServerName(const std::string& name);
  void setDefaultPad(const std::string& choice);
  void setPlayerPadChoice(int player, const std::string& choice);

  uint16_t tcpPort() const;
  uint16_t udpPort() const;
  uint16_t discoveryPort() const;

  struct Impl;

 private:
  std::unique_ptr<Impl> impl_;
};

std::string generatePin();

}  // namespace wp
