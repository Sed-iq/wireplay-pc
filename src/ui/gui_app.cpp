// The Wireplay window: GLFW + OpenGL 3.3 + Dear ImGui, XMB-style menu.
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>

#include "ui/gl_loader.h"  // includes GLFW

#include <algorithm>
#include <array>
#include <cstdarg>
#include <ctime>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "app/app.h"
#include "core/jpeg.h"
#include "core/log.h"
#include "core/paths.h"
#include "core/qr.h"
#include "net/netif.h"
#include "server/server.h"
#include "ui/icons.h"
#include "ui/pad_visualizer.h"
#include "ui/theme.h"
#include "ui/wave_background.h"
#include "ui/widgets.h"
#include "ui/xmb.h"

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif

namespace wp {

using namespace ui;

namespace {

void openUrl(const char* url) {
#ifdef _WIN32
  ShellExecuteA(nullptr, "open", url, nullptr, nullptr, SW_SHOWNORMAL);
#else
  const std::string cmd = std::string("xdg-open '") + url + "' >/dev/null 2>&1 &";
  if (std::system(cmd.c_str()) != 0) WP_WARN("Could not open %s", url);
#endif
}

std::string fmt(const char* f, ...) {
  char buf[256];
  va_list ap;
  va_start(ap, f);
  std::vsnprintf(buf, sizeof(buf), f, ap);
  va_end(ap);
  return buf;
}

std::string pinSpaced(const std::string& pin) {
  return pin.size() == 6 ? pin.substr(0, 3) + " " + pin.substr(3) : pin;
}

const char* onOff(bool v) { return v ? "On" : "Off"; }

std::string latencyText(double ms) { return ms < 1.0 ? std::string("<1 ms") : fmt("%.0f ms", ms); }

struct App {
  Config cfg;
  AppOptions opts;
  std::unique_ptr<Server> server;
  ServerSnapshot snap;
  Xmb xmb;
  WaveBackground wave;
  QrMatrix qr;
  std::string qrUri;
  std::array<std::deque<float>, kMaxPlayers> latency;
  std::array<bool, kMaxPlayers> wasConnected{};
  std::string lastPin;
  double lastHistAt = 0;
  char nameBuf[64] = {0};
  int ports[3] = {0, 0, 0};
  int remapPlayer = 1;
  bool restartServer = false;
  std::string serverError;

  void save() {
    if (!opts.saveConfig) return;
    std::string err;
    if (!saveConfig(opts.configPath, cfg, &err)) WP_WARN("Could not save settings: %s", err.c_str());
  }

  void startServer() {
    server = std::make_unique<Server>(cfg, opts.nullPads ? createNullPadBackend() : createPlatformPadBackend(),
                                      opts.nullMouse ? createNullMouse() : createPlatformMouse());
    if (!opts.pin.empty()) server->setPin(opts.pin);
    std::string err;
    serverError.clear();
    if (!server->start(&err)) serverError = err;
    std::snprintf(nameBuf, sizeof(nameBuf), "%s", cfg.serverName.c_str());
    ports[0] = cfg.tcpPort;
    ports[1] = cfg.udpPort;
    ports[2] = cfg.discoveryPort;
  }

  // --- events -> toasts ------------------------------------------------------
  void events(double now) {
    if (snap.uri != qrUri) {
      qrUri = snap.uri;
      qr = makeQr(qrUri);
    }
    if (!lastPin.empty() && snap.pin != lastPin) xmb.toast("New PIN " + pinSpaced(snap.pin), "refresh");
    lastPin = snap.pin;
    for (int i = 0; i < kMaxPlayers; ++i) {
      const PlayerSnapshot& p = snap.players[static_cast<size_t>(i)];
      if (p.connected && !wasConnected[static_cast<size_t>(i)])
        xmb.toast(fmt("Player %d connected: %s", i + 1, p.device.c_str()), "players", tok::kOk);
      if (!p.connected && wasConnected[static_cast<size_t>(i)])
        xmb.toast(fmt("Player %d disconnected", i + 1), "close");
      wasConnected[static_cast<size_t>(i)] = p.connected;
    }
    if (now - lastHistAt > 0.25) {
      lastHistAt = now;
      for (int i = 0; i < kMaxPlayers; ++i) {
        auto& h = latency[static_cast<size_t>(i)];
        const PlayerSnapshot& p = snap.players[static_cast<size_t>(i)];
        if (!p.connected) {
          h.clear();
          continue;
        }
        h.push_back(static_cast<float>(std::max(0.0, p.rttMs)));
        while (h.size() > 60) h.pop_front();
      }
    }
  }

  // --- panels ----------------------------------------------------------------
  void connectPanel(bool) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 o = ImGui::GetWindowPos();
    const float u = theme().u;
    const Fonts& f = theme().fonts;
    auto P = [&](float x, float y) { return ImVec2(o.x + x * u, o.y + y * u); };
    glowText(dl, f.light, tok::kTitlePx * u, P(30, 20), tok::kTextPrimary, "Pair a phone", 0.5f);
    dl->AddText(f.regular, tok::kSecondaryPx * u, P(30, 56), white(tok::kTextSecondaryAlpha),
                "Same Wi-Fi network, 5 GHz recommended");
    drawQr(dl, qr, P(30, 91), tok::kQrPlate * u);
    const float cx = 291;
    auto caption = [&](float y, const char* t) {
      dl->AddText(f.regular, tok::kCaptionPx * u, P(cx, y), white(tok::kTextSecondaryAlpha), t);
    };
    caption(91, "PIN");
    trackedText(dl, f.numeric, tok::kPinPx * u, P(cx - 1, 106), tok::kTextPrimary, pinSpaced(snap.pin).c_str(),
                tok::kPinTrackingEm, 0.6f);
    caption(178, "ADDRESS");
    const std::string ip = snap.interfaces.empty() ? std::string("No network") : snap.interfaces.front().address;
    glowText(dl, f.numeric, tok::kNumericLargePx * u, P(cx, 194), tok::kTextPrimary, ip.c_str(), 0.2f);
    dl->AddText(f.regular, tok::kCaptionPx * u, P(cx, 224), white(0.85f), fmt("port %u", snap.tcpPort).c_str());
    caption(256, "STATUS");
    const float t = static_cast<float>(ImGui::GetTime());
    std::string status;
    ImU32 statusCol = tok::kTextPrimary;
    if (!serverError.empty()) {
      status = "Server not running";
      statusCol = tok::kDanger;
    } else if (snap.padBackend.status != BackendStatus::Ok) {
      status = "Controller driver missing";
      statusCol = tok::kWarning;
    } else if (snap.connectedCount > 0) {
      status = snap.connectedCount == 1 ? "1 phone connected" : fmt("%d phones connected", snap.connectedCount);
    } else {
      status = "Waiting for a phone";
    }
    const float sy = 275;
    if (snap.connectedCount > 0 && statusCol == tok::kTextPrimary) {
      dl->AddCircleFilled(P(cx + 4, sy + 9), 4 * u, tok::kOk);
    } else {
      busyDots(dl, P(cx, sy + 9), t, 2.6f * u);
    }
    dl->AddText(f.regular, tok::kSecondaryPx * u, P(cx + 36, sy), statusCol, status.c_str());
    dl->AddText(f.regular, tok::kCaptionPx * u, P(30, 339), white(tok::kTextSecondaryAlpha),
                "Or enter the address and PIN by hand in the app");
  }

  void networkPanel(bool) {
    panelTitle("Network");
    panelSubtitle("Addresses the QR code offers, best first");
    ImGui::Dummy(ImVec2(1, U(10)));
    if (snap.interfaces.empty()) {
      panelWrapped("No LAN interface found. Connect this PC to the same Wi-Fi or Ethernet network as the phone.", 0.85f);
    }
    for (const auto& n : snap.interfaces)
      kvRow(n.name.c_str(), n.address.c_str(), true);
    ImGui::Dummy(ImVec2(1, U(6)));
    panelWrapped("Use 5 GHz Wi-Fi for the lowest latency. Virtual adapters (Docker, VirtualBox, VMware, "
                 "Hyper-V) are left out.");
  }

  void firewallPanel(bool) {
    panelTitle("Firewall");
    panelSubtitle("Let these ports through on private networks");
    ImGui::Dummy(ImVec2(1, U(10)));
    kvRow("Control (TCP)", fmt("%u", snap.tcpPort).c_str(), true);
    kvRow("Realtime (UDP)", fmt("%u", snap.udpPort).c_str(), true);
    kvRow("Discovery (UDP)", snap.discovery ? fmt("%u", snap.discoveryPort).c_str() : "off", true);
    ImGui::Dummy(ImVec2(1, U(4)));
#ifdef _WIN32
    panelWrapped("Windows asks the first time Wireplay listens. Allow it on Private networks. You can change "
                 "this later in Windows Security > Firewall > Allow an app.");
#else
    panelWrapped("With ufw: sudo ufw allow 47820/tcp and sudo ufw allow 47821:47822/udp (adjust if you changed "
                 "the ports in Settings).");
#endif
  }

  void namePanel(bool focused) {
    panelTitle("Server name");
    panelSubtitle("Shown on the phone and in the QR code");
    ImGui::Dummy(ImVec2(1, U(12)));
    ImGui::SetNextItemWidth(-1);
    if (focused && !ImGui::IsAnyItemActive() && !ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    const bool enter = ImGui::InputTextWithHint("##name", net::hostName().c_str(), nameBuf, sizeof(nameBuf),
                                                ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::Dummy(ImVec2(1, U(8)));
    if (textButton("Save", "check") || enter) {
      cfg.serverName = nameBuf;
      server->setServerName(cfg.serverName);
      save();
      xmb.toast("Server name saved");
    }
    ImGui::Dummy(ImVec2(1, U(8)));
    panelWrapped("Leave empty to use the computer's name.");
  }

  void driverPanel(bool) {
    const BackendInfo& b = snap.padBackend;
    panelTitle("Controller driver");
    panelSubtitle(b.status == BackendStatus::Ok ? (b.name + " is ready").c_str() : "Not available");
    ImGui::Dummy(ImVec2(1, U(10)));
    if (b.status == BackendStatus::Ok) {
#ifdef _WIN32
      panelWrapped("Virtual DualShock 4 and Xbox 360 pads are created through the ViGEmBus driver.", 0.85f);
#else
      panelWrapped("Virtual DualShock 4 and Xbox 360 pads are created through /dev/uinput with the same "
                   "layout as the kernel drivers, so Steam, SDL, Proton and Wine recognise them.",
                   0.85f);
#endif
      return;
    }
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(tok::kWarning));
    ImGui::TextWrapped("%s", b.problem.c_str());
    ImGui::PopStyleColor();
    ImGui::Dummy(ImVec2(1, U(6)));
    if (!b.fixHint.empty()) panelWrapped(b.fixHint.c_str(), 0.85f);
    if (!b.fixUrl.empty()) {
      ImGui::Dummy(ImVec2(1, U(8)));
      if (textButton("Download the driver", "arrow-down")) openUrl(b.fixUrl.c_str());
    }
  }

  void playerPanel(int idx, bool) {
    const PlayerSnapshot& p = snap.players[static_cast<size_t>(idx)];
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float u = theme().u;
    panelTitle(fmt("Player %d", idx + 1).c_str());
    if (p.occupied)
      panelSubtitle((p.device + (p.address.empty() ? "" : " \xC2\xB7 " + p.address)).c_str());
    else
      panelSubtitle("No phone in this slot");
    // Slot dots 1..4: filled = connected.
    ImGui::Dummy(ImVec2(1, U(4)));
    const ImVec2 sp = ImGui::GetCursorScreenPos();
    for (int i = 0; i < kMaxPlayers; ++i) {
      const ImVec2 c(sp.x + U(10) + i * U(28), sp.y + U(10));
      const bool me = i == idx, conn = snap.players[static_cast<size_t>(i)].connected;
      if (me) dl->AddCircleFilled(c, U(10), white(0.92f));
      dl->AddCircle(c, U(10), white(me ? 0.9f : 0.35f), 24, 1.0f);
      const std::string num = std::to_string(i + 1);
      const ImVec2 ts = textSize(theme().fonts.numeric, U(12), num.c_str());
      dl->AddText(theme().fonts.numeric, U(12), ImVec2(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f),
                  me ? IM_COL32(10, 20, 40, 255) : white(conn ? 0.9f : 0.45f), num.c_str());
    }
    ImGui::Dummy(ImVec2(1, U(30)));
    if (!p.occupied) {
      panelWrapped("Scan the QR code on the Connect page with the Wireplay app. This phone becomes this "
                   "player when it is the next one to connect.");
      return;
    }
    kvRow("Virtual pad", padTypeLabel(p.padType));
    kvRow("Layout", p.layout == "xbox" ? "Xbox" : (p.layout == "sony" ? "Sony" : "-"));
    kvRow("Latency", p.connected && p.rttMs >= 0 ? latencyText(p.rttMs).c_str() : "-", true);
    kvRow("Input", p.connected ? fmt("%.0f / s", p.inputRate).c_str() : "-", true);
    if (!p.connected) {
      kvRow("Status", fmt("reconnecting, %llds", static_cast<long long>(p.graceRemainingMs / 1000)).c_str(), false,
            tok::kWarning);
    }
    // Live pad.
    const ImVec2 vp = ImGui::GetCursorScreenPos();
    const float vw = ImGui::GetContentRegionAvail().x;
    drawPadVisualizer(dl, vp, ImVec2(vw, vw * 0.5f), p.state, p.padType, 1.0f);
    ImGui::Dummy(ImVec2(vw, vw * 0.5f + U(6)));
    // Latency sparkline.
    const auto& h = latency[static_cast<size_t>(idx)];
    const ImVec2 lp = ImGui::GetCursorScreenPos();
    const float lh = U(22);
    dl->AddRectFilled(ImVec2(lp.x, lp.y), ImVec2(lp.x + vw, lp.y + lh), white(0.04f));
    if (h.size() > 1) {
      float mx = 10;
      for (float v : h) mx = std::max(mx, v);
      std::vector<ImVec2> pts;
      for (size_t i = 0; i < h.size(); ++i)
        pts.emplace_back(lp.x + vw * i / 59.0f, lp.y + lh - 3 - (lh - 6) * (h[i] / mx));
      for (size_t i = 1; i < pts.size(); ++i)  // filled area under the line
        dl->AddQuadFilled(pts[i - 1], pts[i], ImVec2(pts[i].x, lp.y + lh), ImVec2(pts[i - 1].x, lp.y + lh),
                          withAlpha(tok::kAccent, 0.18f));
      dl->AddPolyline(pts.data(), static_cast<int>(pts.size()), tok::kAccent, 0, 1.5f * u);
    }
    ImGui::Dummy(ImVec2(vw, lh + U(10)));
    if (textButton("Disconnect", "close")) server->kick(idx + 1);
    ImGui::SameLine(0, U(10));
    const PadType other = p.padType == PadType::DS4 ? PadType::X360 : PadType::DS4;
    if (textButton(other == PadType::X360 ? "Use Xbox 360" : "Use DualShock 4", "refresh")) {
      cfg.players[static_cast<size_t>(idx)].pad = padTypeId(other);
      server->setPlayerPadChoice(idx + 1, padTypeId(other));
      save();
    }
  }

  void remapPanel(bool) {
    panelTitle("Button remap");
    panelSubtitle("Phone button to PC button, per player");
    ImGui::Dummy(ImVec2(1, U(4)));
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(ImVec4(1, 1, 1, 0.6f), "Player");
    for (int i = 1; i <= kMaxPlayers; ++i) {
      ImGui::SameLine();
      ImGui::PushID(i);
      if (ImGui::RadioButton(fmt("%d", i).c_str(), remapPlayer == i)) remapPlayer = i;
      ImGui::PopID();
    }
    ImGui::Dummy(ImVec2(1, U(4)));
    PlayerConfig& pc = cfg.players[static_cast<size_t>(remapPlayer - 1)];
    const PadType type = snap.players[static_cast<size_t>(remapPlayer - 1)].occupied
                             ? snap.players[static_cast<size_t>(remapPlayer - 1)].padType
                             : PadType::DS4;
    bool changed = false;
    ImGui::BeginChild("##remap_rows", ImVec2(0, -U(48)), ImGuiChildFlags_None);
    if (ImGui::BeginTable("##remap", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
      for (int b = 0; b < proto::btn::kCount; ++b) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(buttonLabel(b, type));
        ImGui::TableNextColumn();
        ImGui::PushID(b);
        ImGui::SetNextItemWidth(-1);
        const int cur = pc.remap.map[static_cast<size_t>(b)];
        if (ImGui::BeginCombo("##to", cur < 0 ? "None" : buttonLabel(cur, type))) {
          if (ImGui::Selectable("None", cur < 0)) {
            pc.remap.map[static_cast<size_t>(b)] = -1;
            changed = true;
          }
          for (int t = 0; t < proto::btn::kCount; ++t) {
            if (ImGui::Selectable(buttonLabel(t, type), cur == t)) {
              pc.remap.map[static_cast<size_t>(b)] = static_cast<int8_t>(t);
              changed = true;
            }
          }
          ImGui::EndCombo();
        }
        ImGui::PopID();
      }
      ImGui::EndTable();
    }
    ImGui::EndChild();
    if (textButton("Reset to default", "refresh")) {
      pc.remap = RemapTable();
      changed = true;
    }
    if (changed) {
      server->setRemap(remapPlayer, pc.remap);
      save();
    }
  }

  void videoPanel(bool) {
    const VideoStats& v = snap.video;
    panelTitle("Video sync");
    if (!snap.videoUnsupported.empty()) {
      panelSubtitle("Not available in this session");
      ImGui::Dummy(ImVec2(1, U(8)));
      panelWrapped(snap.videoUnsupported.c_str(), 0.85f);
      return;
    }
    panelSubtitle(!snap.allowVideo ? "Turned off" : (v.running ? "Streaming to the phone" : "Idle, waiting for a phone to ask"));
    ImGui::Dummy(ImVec2(1, U(10)));
    kvRow("Frame rate", v.running ? fmt("%.1f fps", v.fps).c_str() : "-", true);
    kvRow("Frame size", v.running ? fmt("%.1f KB", v.kbPerFrame).c_str() : "-", true);
    kvRow("Bit rate", v.running ? fmt("%.1f Mbit/s", v.mbitPerSec).c_str() : "-", true);
    kvRow("Encode", v.running ? fmt("%.1f ms", v.encodeMs).c_str() : "-", true);
    kvRow("Capture + scale", v.running ? fmt("%.1f + %.1f ms", v.captureMs, v.scaleMs).c_str() : "-", true);
    kvRow("Source", v.captureW ? fmt("%d x %d", v.captureW, v.captureH).c_str() : "-", true);
    kvRow("Viewers", fmt("%d", v.subscribers).c_str(), true);
    if (!v.error.empty()) panelWrapped(v.error.c_str(), 0.85f);
    ImGui::Dummy(ImVec2(1, U(2)));
    panelWrapped((v.encoder + (v.backend.empty() ? "" : ", " + v.backend)).c_str(), 0.45f);
  }

  void mousePanel(bool) {
    panelTitle("Mouse passthrough");
    panelSubtitle(snap.allowMouse ? "Phones can move the PC cursor" : "Turned off");
    ImGui::Dummy(ImVec2(1, U(10)));
    int users = 0;
    for (const auto& p : snap.players) users += p.mouseUsed ? 1 : 0;
    kvRow("Sensitivity", fmt("%.2fx", snap.mouseSensitivity).c_str(), true);
    kvRow("Phones using it", fmt("%d", users).c_str(), true);
    if (!snap.mouseError.empty()) {
      ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(tok::kWarning));
      ImGui::TextWrapped("%s", snap.mouseError.c_str());
      ImGui::PopStyleColor();
    }
    ImGui::Dummy(ImVec2(1, U(6)));
    panelWrapped("Relative moves turn the camera in games; the phone's absolute mode points at a spot on "
                 "the streamed screen.");
  }

  void portsPanel(bool) {
    panelTitle("Network ports");
    panelSubtitle("Change only if something else uses them");
    ImGui::Dummy(ImVec2(1, U(10)));
    const char* labels[3] = {"Control (TCP)", "Realtime (UDP)", "Discovery (UDP)"};
    for (int i = 0; i < 3; ++i) {
      ImGui::AlignTextToFramePadding();
      ImGui::TextColored(ImVec4(1, 1, 1, 0.6f), "%s", labels[i]);
      ImGui::SameLine(U(150));
      ImGui::SetNextItemWidth(U(120));
      ImGui::PushID(i);
      ImGui::InputInt("##port", &ports[i], 0, 0);
      ports[i] = std::max(1, std::min(ports[i], 65535));
      ImGui::PopID();
    }
    ImGui::Dummy(ImVec2(1, U(8)));
    if (textButton("Apply and restart server", "refresh")) {
      cfg.tcpPort = static_cast<uint16_t>(ports[0]);
      cfg.udpPort = static_cast<uint16_t>(ports[1]);
      cfg.discoveryPort = static_cast<uint16_t>(ports[2]);
      save();
      restartServer = true;
    }
    ImGui::Dummy(ImVec2(1, U(6)));
    panelWrapped("Connected phones are disconnected and need to scan the new QR code.");
  }

  void aboutPanel(bool) {
    panelTitle("Wireplay");
    panelSubtitle("Your phone as a game controller, over Wi-Fi");
    ImGui::Dummy(ImVec2(1, U(10)));
    kvRow("Version", WIREPLAY_VERSION, true);
    kvRow("Protocol", "v1", true);
    kvRow("Pads", snap.padBackend.name.c_str());
    kvRow("JPEG", JpegEncoder::backendName().c_str());
    kvRow("UI", "Dear ImGui " IMGUI_VERSION);
    ImGui::Dummy(ImVec2(1, U(4)));
    panelWrapped("Inspired by a classic console menu; every icon, font and sound here is original or "
                 "openly licensed.");
  }

  void licencesPanel(bool) {
    panelTitle("Licences");
    ImGui::Dummy(ImVec2(1, U(6)));
    static const char* kText =
        "Public Sans - SIL Open Font License 1.1, The Public Sans Project Authors\n"
        "IBM Plex Sans Condensed - SIL Open Font License 1.1, IBM Corp.\n"
        "Dear ImGui - MIT, Omar Cornut\n"
        "GLFW - zlib/libpng licence\n"
        "nlohmann/json - MIT, Niels Lohmann\n"
        "QR Code generator - MIT, Project Nayuki\n"
        "stb_image - public domain / MIT, Sean Barrett\n"
        "libjpeg-turbo - IJG + BSD-style licences\n"
#ifdef _WIN32
        "ViGEmClient - MIT, Nefarius Software Solutions\n"
#endif
        "\nThe font licence files ship in assets/fonts (OFL-*.txt).";
    panelWrapped(kText, 0.8f);
  }

  void logPanel(bool) {
    panelTitle("Activity log");
    ImGui::Dummy(ImVec2(1, U(4)));
    ImGui::BeginChild("##log", ImVec2(0, 0), ImGuiChildFlags_None);
    ImGui::PushFont(theme().fonts.regular, U(13));
    for (const LogLine& l : log::recent(120)) {
      std::time_t t = static_cast<std::time_t>(l.wallMs / 1000);
      std::tm tmv{};
#ifdef _WIN32
      localtime_s(&tmv, &t);
#else
      localtime_r(&t, &tmv);
#endif
      char ts[16];
      std::strftime(ts, sizeof(ts), "%H:%M:%S", &tmv);
      const ImVec4 col = l.level == LogLevel::Error ? ImGui::ColorConvertU32ToFloat4(tok::kDanger)
                         : l.level == LogLevel::Warn ? ImGui::ColorConvertU32ToFloat4(tok::kWarning)
                                                     : ImVec4(1, 1, 1, 0.8f);
      ImGui::TextColored(ImVec4(1, 1, 1, 0.45f), "%s", ts);
      ImGui::SameLine();
      ImGui::PushStyleColor(ImGuiCol_Text, col);
      ImGui::TextWrapped("%s", l.text.c_str());
      ImGui::PopStyleColor();
    }
    if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 4) ImGui::SetScrollHereY(1.0f);
    ImGui::PopFont();
    ImGui::EndChild();
  }

  // --- categories --------------------------------------------------------------
  PanelSpec connectSpec() {
    PanelSpec p;
    p.x = tok::kConnectPanelX;
    p.y = tok::kConnectPanelY;
    p.w = tok::kConnectPanelW;
    p.h = tok::kConnectPanelH;
    p.draw = [this](bool f) { connectPanel(f); };
    return p;
  }

  PanelSpec sideSpec(std::function<void(bool)> draw, float h = tok::kPlayerPanelH, bool interactive = false,
                     float y = tok::kPlayerPanelY) {
    PanelSpec p;
    p.y = y;
    p.h = h;
    p.interactive = interactive;
    p.draw = std::move(draw);
    return p;
  }

  std::vector<XmbCategory> build() {
    std::vector<XmbCategory> cats;
    const bool padsOk = snap.padBackend.status == BackendStatus::Ok;

    // Connect.
    {
      XmbCategory c{"connect", "connect", "Connect", {}};
      XmbItem pair;
      pair.id = "pair";
      pair.icon = "connect";
      pair.label = "Pair with QR code";
      pair.secondary = "Scan with the Wireplay app";
      pair.panel = connectSpec();
      c.items.push_back(pair);
      XmbItem pin;
      pin.id = "pin";
      pin.icon = "refresh";
      pin.label = "Regenerate PIN";
      pin.secondary = "Phones already connected stay connected";
      pin.kind = ItemKind::Action;
      pin.onActivate = [this] { server->regeneratePin(); };
      pin.panel = connectSpec();
      c.items.push_back(pin);
      XmbItem netw;
      netw.id = "network";
      netw.icon = snap.interfaces.empty() ? "wifi-weak" : "wifi";
      netw.label = "Network";
      netw.value = snap.interfaces.empty() ? "No network" : snap.interfaces.front().name;
      netw.secondary = fmt("%zu address%s in the QR code", snap.interfaces.size(),
                           snap.interfaces.size() == 1 ? "" : "es");
      netw.panel = sideSpec([this](bool f) { networkPanel(f); }, 330);
      c.items.push_back(netw);
      XmbItem fw;
      fw.id = "firewall";
      fw.icon = "lock";
      fw.label = "Firewall";
      fw.value = fmt("%u / %u", snap.tcpPort, snap.udpPort);
      fw.valueNumeric = true;
      fw.secondary = "Ports to allow on private networks";
      fw.panel = sideSpec([this](bool f) { firewallPanel(f); }, 360);
      c.items.push_back(fw);
      XmbItem disc;
      disc.id = "discovery";
      disc.icon = "qr-scan";
      disc.label = "LAN discovery";
      disc.value = onOff(snap.discovery);
      disc.secondary = "Phones can find this PC without the QR code";
      disc.kind = ItemKind::Toggle;
      disc.onActivate = [this] {
        cfg.discovery = !cfg.discovery;
        server->setDiscovery(cfg.discovery);
        save();
      };
      c.items.push_back(disc);
      XmbItem name;
      name.id = "name";
      name.icon = "monitor";
      name.label = "Server name";
      name.value = snap.name;
      name.secondary = "Press Enter to edit";
      name.kind = ItemKind::Panel;
      name.panel = sideSpec([this](bool f) { namePanel(f); }, 260, true);
      c.items.push_back(name);
      cats.push_back(std::move(c));
    }

    // Controllers.
    {
      XmbCategory c{"controllers", "controller", "Controllers", {}};
      if (!padsOk) {
        XmbItem d;
        d.id = "driver";
        d.icon = "controller";
        d.label = "Controller driver missing";
        d.secondary = snap.padBackend.problem;
        d.valueColor = tok::kWarning;
        d.value = "Fix";
        d.kind = ItemKind::Panel;
        d.panel = sideSpec([this](bool f) { driverPanel(f); }, 420, true);
        c.items.push_back(d);
      }
      for (int i = 0; i < kMaxPlayers; ++i) {
        const PlayerSnapshot& p = snap.players[static_cast<size_t>(i)];
        XmbItem it;
        it.id = fmt("p%d", i + 1);
        it.icon = "players";
        if (p.occupied) {
          it.label = fmt("Player %d \xC2\xB7 %s", i + 1, p.device.c_str());
          std::string sec = std::string(p.layout == "xbox" ? "Xbox layout" : "Sony layout") + " \xC2\xB7 " +
                            padTypeLabel(p.padType);
          if (p.connected && p.state.motionValid) sec += " \xC2\xB7 motion on";
          if (!p.connected) sec = fmt("Reconnecting \xC2\xB7 slot kept %llds", static_cast<long long>(p.graceRemainingMs / 1000));
          it.secondary = sec;
          if (p.connected && p.rttMs >= 0) {
            it.value = latencyText(p.rttMs);
            it.valueNumeric = true;
          }
        } else {
          it.label = fmt("Player %d \xC2\xB7 empty", i + 1);
        }
        it.kind = ItemKind::Panel;
        it.panel = sideSpec([this, i](bool f) { playerPanel(i, f); }, p.occupied ? (p.connected ? 486 : 515) : 300,
                            true);
        c.items.push_back(it);
      }
      XmbItem dp;
      dp.id = "default_pad";
      dp.icon = "layouts";
      dp.label = "Virtual pad type";
      dp.secondary = "Used when a phone connects";
      dp.kind = ItemKind::Choice;
      dp.choices = {"Follow the phone's layout", "DualShock 4", "Xbox 360"};
      dp.choice = cfg.defaultPad == "ds4" ? 1 : (cfg.defaultPad == "x360" ? 2 : 0);
      dp.value = dp.choice == 0 ? "Follow phone" : dp.choices[static_cast<size_t>(dp.choice)];
      dp.onChoose = [this](int i) {
        cfg.defaultPad = i == 1 ? "ds4" : (i == 2 ? "x360" : "auto");
        for (auto& pl : cfg.players) pl.pad = "auto";
        server->setDefaultPad(cfg.defaultPad);
        for (int k = 1; k <= kMaxPlayers; ++k) server->setPlayerPadChoice(k, "auto");
        save();
      };
      c.items.push_back(dp);
      XmbItem rm;
      rm.id = "remap";
      rm.icon = "keyboard";
      rm.label = "Button remap";
      rm.secondary = "Applied before the virtual pad";
      rm.kind = ItemKind::Panel;
      int custom = 0;
      for (const auto& pl : cfg.players) custom += pl.remap.isIdentity() ? 0 : 1;
      rm.value = custom ? fmt("%d custom", custom) : "Default";
      rm.panel = sideSpec([this](bool f) { remapPanel(f); }, 520, true);
      c.items.push_back(rm);
      cats.push_back(std::move(c));
    }

    // Video sync.
    {
      XmbCategory c{"video", "video", "Video Sync", {}};
      const bool unsupported = !snap.videoUnsupported.empty();
      XmbItem al;
      al.id = "allow";
      al.icon = "video";
      al.label = "Video sync";
      al.secondary = unsupported ? "Needs an X11 session" : "Phones can request a live view of the screen";
      al.value = unsupported ? "Unavailable" : onOff(snap.allowVideo);
      al.valueColor = unsupported ? tok::kWarning : 0;
      al.kind = ItemKind::Toggle;
      al.onActivate = [this] {
        cfg.allowVideo = !cfg.allowVideo;
        server->setPermissions(cfg.allowVideo, cfg.allowMouse, cfg.allowRumble, cfg.allowMotion);
        save();
      };
      al.panel = sideSpec([this](bool f) { videoPanel(f); }, 400);
      c.items.push_back(al);
      XmbItem mon;
      mon.id = "monitor";
      mon.icon = "monitor";
      mon.label = "Monitor";
      mon.secondary = "Captured for the phone";
      mon.kind = ItemKind::Choice;
      for (const auto& m : snap.display.monitors)
        mon.choices.push_back(fmt("%s  %dx%d", m.name.c_str(), m.rect.w, m.rect.h));
      if (mon.choices.empty()) mon.choices.push_back("Default");
      mon.choice = std::min<int>(cfg.videoMonitor, static_cast<int>(mon.choices.size()) - 1);
      mon.value = mon.choices[static_cast<size_t>(std::max(0, mon.choice))];
      mon.onChoose = [this](int i) {
        cfg.videoMonitor = i;
        server->setVideoMonitor(i);
        save();
      };
      c.items.push_back(mon);
      XmbItem fps;
      fps.id = "fps";
      fps.icon = "arrow-up";
      fps.label = "Max frame rate";
      fps.secondary = "Upper limit for every phone";
      fps.kind = ItemKind::Choice;
      static const int kFps[] = {15, 24, 30, 45, 60, 90, 120};
      for (int v : kFps) fps.choices.push_back(fmt("%d fps", v));
      fps.choice = 4;
      for (int i = 0; i < 7; ++i)
        if (kFps[i] == cfg.videoMaxFps) fps.choice = i;
      fps.value = fmt("%d fps", cfg.videoMaxFps);
      fps.onChoose = [this](int i) {
        cfg.videoMaxFps = kFps[i];
        server->setVideoMaxFps(cfg.videoMaxFps);
        save();
      };
      c.items.push_back(fps);
      XmbItem cur;
      cur.id = "cursor";
      cur.icon = "mouse";
      cur.label = "Show mouse cursor";
      cur.value = onOff(cfg.videoShowCursor);
      cur.secondary = "Draw the pointer into the video";
      cur.kind = ItemKind::Toggle;
      cur.onActivate = [this] {
        cfg.videoShowCursor = !cfg.videoShowCursor;
        server->setVideoShowCursor(cfg.videoShowCursor);
        save();
      };
      c.items.push_back(cur);
      XmbItem st;
      st.id = "stats";
      st.icon = "latency";
      st.label = "Live stats";
      st.secondary = "Frame rate, size and encode time";
      st.value = snap.video.running ? fmt("%.0f fps", snap.video.fps) : "Idle";
      st.valueNumeric = snap.video.running;
      st.panel = sideSpec([this](bool f) { videoPanel(f); }, 400);
      c.items.push_back(st);
      cats.push_back(std::move(c));
    }

    // Mouse.
    {
      XmbCategory c{"mouse", "mouse", "Mouse", {}};
      XmbItem al;
      al.id = "allow";
      al.icon = "mouse";
      al.label = "Mouse passthrough";
      al.secondary = "Drag on the phone to move the PC cursor";
      al.value = onOff(snap.allowMouse);
      al.kind = ItemKind::Toggle;
      al.onActivate = [this] {
        cfg.allowMouse = !cfg.allowMouse;
        server->setPermissions(cfg.allowVideo, cfg.allowMouse, cfg.allowRumble, cfg.allowMotion);
        save();
      };
      al.panel = sideSpec([this](bool f) { mousePanel(f); }, 360);
      c.items.push_back(al);
      XmbItem se;
      se.id = "sensitivity";
      se.icon = "settings";
      se.label = "Sensitivity";
      se.secondary = "Multiplier for relative moves";
      se.kind = ItemKind::Choice;
      static const double kSens[] = {0.25, 0.5, 0.75, 1.0, 1.25, 1.5, 2.0, 3.0, 4.0};
      int best = 3;
      for (int i = 0; i < 9; ++i) {
        se.choices.push_back(fmt("%.2fx", kSens[i]));
        if (std::fabs(kSens[i] - cfg.mouseSensitivity) < std::fabs(kSens[best] - cfg.mouseSensitivity)) best = i;
      }
      se.choice = best;
      se.value = fmt("%.2fx", cfg.mouseSensitivity);
      se.valueNumeric = true;
      se.onChoose = [this](int i) {
        cfg.mouseSensitivity = kSens[i];
        server->setMouseSensitivity(cfg.mouseSensitivity);
        save();
      };
      se.panel = sideSpec([this](bool f) { mousePanel(f); }, 360);
      c.items.push_back(se);
      XmbItem am;
      am.id = "abs_monitor";
      am.icon = "monitor";
      am.label = "Absolute pointer";
      am.secondary = "Screen that the phone's touch position maps to";
      am.kind = ItemKind::Choice;
      am.choices.push_back("Same as video sync");
      for (const auto& m : snap.display.monitors) am.choices.push_back(m.name);
      am.choice = std::min<int>(cfg.mouseMonitor + 1, static_cast<int>(am.choices.size()) - 1);
      am.value = am.choices[static_cast<size_t>(std::max(0, am.choice))];
      am.onChoose = [this](int i) {
        cfg.mouseMonitor = i - 1;
        server->setMouseMonitor(cfg.mouseMonitor);
        save();
      };
      c.items.push_back(am);
      cats.push_back(std::move(c));
    }

    // Settings.
    {
      XmbCategory c{"settings", "settings", "Settings", {}};
      XmbItem th;
      th.id = "theme";
      th.icon = "layouts";
      th.label = "Theme colour";
      th.secondary = "Background gradient and ribbons";
      th.kind = ItemKind::Choice;
      int sel = 0, i = 0;
      for (const auto& p : huePresets()) {
        th.choices.push_back(p.name);
        if (cfg.themeColor == p.id) sel = i;
        ++i;
      }
      th.choices.push_back("Follow the month");
      if (cfg.themeColor == kMonthHueId) sel = i;
      th.choice = sel;
      th.value = th.choices[static_cast<size_t>(sel)];
      th.onChoose = [this](int k) {
        const auto& ps = huePresets();
        cfg.themeColor = k < static_cast<int>(ps.size()) ? ps[static_cast<size_t>(k)].id : kMonthHueId;
        theme().hue = resolveHue(cfg.themeColor);
        save();
      };
      c.items.push_back(th);
      XmbItem ru;
      ru.id = "rumble";
      ru.icon = "haptics";
      ru.label = "Rumble";
      ru.secondary = "Send the game's vibration to the phones";
      ru.value = onOff(snap.allowRumble);
      ru.kind = ItemKind::Toggle;
      ru.onActivate = [this] {
        cfg.allowRumble = !cfg.allowRumble;
        server->setPermissions(cfg.allowVideo, cfg.allowMouse, cfg.allowRumble, cfg.allowMotion);
        save();
      };
      c.items.push_back(ru);
      XmbItem mo;
      mo.id = "motion";
      mo.icon = "gyro";
      mo.label = "Motion sensors";
      mo.secondary = "Phone gyro and accelerometer to the DualShock 4";
      mo.value = onOff(snap.allowMotion);
      mo.kind = ItemKind::Toggle;
      mo.onActivate = [this] {
        cfg.allowMotion = !cfg.allowMotion;
        server->setPermissions(cfg.allowVideo, cfg.allowMouse, cfg.allowRumble, cfg.allowMotion);
        save();
      };
      c.items.push_back(mo);
      XmbItem po;
      po.id = "ports";
      po.icon = "lock";
      po.label = "Network ports";
      po.value = fmt("%u / %u / %u", cfg.tcpPort, cfg.udpPort, cfg.discoveryPort);
      po.valueNumeric = true;
      po.secondary = "Press Enter to change";
      po.kind = ItemKind::Panel;
      po.panel = sideSpec([this](bool f) { portsPanel(f); }, 330, true);
      c.items.push_back(po);
      XmbItem mi;
      mi.id = "minimized";
      mi.icon = "arrow-down";
      mi.label = "Start minimised";
      mi.value = onOff(cfg.startMinimized);
      mi.secondary = "Open as a minimised window";
      mi.kind = ItemKind::Toggle;
      mi.onActivate = [this] {
        cfg.startMinimized = !cfg.startMinimized;
        save();
      };
      c.items.push_back(mi);
      XmbItem cf;
      cf.id = "config";
      cf.icon = "settings";
      cf.label = "Settings file";
      cf.secondary = pathToUtf8(opts.configPath);
      c.items.push_back(cf);
      cats.push_back(std::move(c));
    }

    // About.
    {
      XmbCategory c{"about", "about", "About", {}};
      XmbItem ab;
      ab.id = "about";
      ab.icon = "about";
      ab.label = "Wireplay " WIREPLAY_VERSION;
      ab.secondary = "Phone as a game controller";
      ab.panel = sideSpec([this](bool f) { aboutPanel(f); }, 360);
      c.items.push_back(ab);
      XmbItem dr;
      dr.id = "driver";
      dr.icon = "controller";
      dr.label = "Controller driver";
      dr.value = padsOk ? snap.padBackend.name + " ready" : "Unavailable";
      dr.valueColor = padsOk ? tok::kOk : tok::kWarning;
      dr.kind = ItemKind::Panel;
      dr.panel = sideSpec([this](bool f) { driverPanel(f); }, 420, !padsOk);
      c.items.push_back(dr);
      XmbItem li;
      li.id = "licences";
      li.icon = "check";
      li.label = "Licences";
      li.secondary = "Fonts and libraries";
      li.panel = sideSpec([this](bool f) { licencesPanel(f); }, 400);
      c.items.push_back(li);
      XmbItem lg;
      lg.id = "log";
      lg.icon = "latency";
      lg.label = "Activity log";
      lg.secondary = "Connections and errors";
      lg.kind = ItemKind::Panel;
      lg.panel = sideSpec([this](bool f) { logPanel(f); }, 520, true, 120);
      lg.panel.x = tok::kConnectPanelX;
      lg.panel.w = tok::kConnectPanelW;
      c.items.push_back(lg);
      cats.push_back(std::move(c));
    }
    return cats;
  }
};

void glfwError(int code, const char* msg) { WP_ERROR("GLFW error %d: %s", code, msg); }

}  // namespace

int runGui(Config cfg, const AppOptions& opts) {
  glfwSetErrorCallback(glfwError);
  if (!glfwInit()) {
    WP_ERROR("Cannot start the window system; falling back to headless mode");
    return runHeadless(cfg, opts);
  }
  glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
  glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
  glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
#ifdef __APPLE__
  glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE);
#endif
  glfwWindowHintString(GLFW_X11_CLASS_NAME, "wireplay");
  glfwWindowHintString(GLFW_X11_INSTANCE_NAME, "wireplay");
  GLFWwindow* window = glfwCreateWindow(cfg.windowWidth, cfg.windowHeight, "Wireplay", nullptr, nullptr);
  if (!window) {
    WP_ERROR("Cannot create an OpenGL 3.3 window; falling back to headless mode");
    glfwTerminate();
    return runHeadless(cfg, opts);
  }
  glfwSetWindowSizeLimits(window, 1024, 576, GLFW_DONT_CARE, GLFW_DONT_CARE);
  glfwMakeContextCurrent(window);
  glfwSwapInterval(1);
  if (!gl::load()) WP_WARN("Some OpenGL 3.3 functions are missing; the background is disabled");
  setWindowIcon(window);

  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.LogFilename = nullptr;
  ImGui_ImplGlfw_InitForOpenGL(window, true);
  ImGui_ImplOpenGL3_Init("#version 330 core");

  auto app = std::make_unique<App>();
  app->cfg = cfg;
  app->opts = opts;
  theme().hue = resolveHue(cfg.themeColor);
  loadFonts();
  float u = std::max(0.8f, std::min(2.0f, cfg.windowHeight / tok::kRefH));
  theme().u = u;
  applyStyle(u);
  std::string err;
  if (!icons().load(&err)) WP_WARN("Icons: %s", err.c_str());
  if (!app->wave.init(&err)) WP_WARN("Wave background: %s", err.c_str());
  if (cfg.startMinimized) glfwIconifyWindow(window);
  app->startServer();
  if (!app->serverError.empty()) app->xmb.toast(app->serverError, "close", tok::kDanger);

  double lastHueCheck = 0;
  while (!glfwWindowShouldClose(window)) {
    if (glfwGetWindowAttrib(window, GLFW_ICONIFIED)) {
      glfwWaitEventsTimeout(0.25);
      continue;
    }
    const double now0 = glfwGetTime();
    const bool focused = glfwGetWindowAttrib(window, GLFW_FOCUSED) != 0;
    if (focused) {
      glfwPollEvents();
    } else {
      glfwWaitEventsTimeout(1.0 / 30.0);  // 30 fps cap in the background
    }
    int ww, wh, fbw, fbh;
    glfwGetWindowSize(window, &ww, &wh);
    glfwGetFramebufferSize(window, &fbw, &fbh);
    if (ww <= 0 || wh <= 0) continue;
    const float nu = std::max(0.8f, std::min(2.0f, wh / tok::kRefH));
    if (std::fabs(nu - u) > 0.001f) {
      u = nu;
      theme().u = u;
      applyStyle(u);
    }
    if (app->cfg.themeColor == kMonthHueId && now0 - lastHueCheck > 60.0) {
      lastHueCheck = now0;
      theme().hue = resolveHue(kMonthHueId);
    }

    app->snap = app->server->snapshot();
    const double now = glfwGetTime();
    app->events(now);

    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();
    std::vector<XmbCategory> cats = app->build();
    XmbStatus st;
    st.controllers = app->snap.connectedCount;
    st.network = !app->snap.interfaces.empty();
    st.warning = app->snap.padBackend.status != BackendStatus::Ok;
    app->xmb.frame(cats, st, static_cast<float>(now));
    ImGui::Render();

    glViewport(0, 0, fbw, fbh);
    if (app->wave.ok())
      app->wave.render(static_cast<float>(std::fmod(now, 3000.0)), fbw, fbh, theme().hue,
                       tok::kWaveIntensityMenu, 1.0f);
    else
      app->wave.renderFallback(fbw, fbh, theme().hue);
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    glfwSwapBuffers(window);

    if (app->restartServer) {
      app->restartServer = false;
      app->server->stop();
      app->server.reset();
      app->startServer();
      app->xmb.toast(app->serverError.empty() ? "Server restarted" : app->serverError,
                     app->serverError.empty() ? "refresh" : "close",
                     app->serverError.empty() ? 0 : tok::kDanger);
    }
  }

  int ww, wh;
  glfwGetWindowSize(window, &ww, &wh);
  if (!glfwGetWindowAttrib(window, GLFW_ICONIFIED) && ww > 0 && wh > 0) {
    app->cfg.windowWidth = ww;
    app->cfg.windowHeight = wh;
    app->save();
  }
  app->server->stop();
  app->wave.shutdown();
  icons().shutdown();
  ImGui_ImplOpenGL3_Shutdown();
  ImGui_ImplGlfw_Shutdown();
  ImGui::DestroyContext();
  glfwDestroyWindow(window);
  glfwTerminate();
  return 0;
}

}  // namespace wp
