// Headless mode: QR code as Unicode block art, IPs and PIN in the terminal,
// connections logged. Commands on stdin: r = new PIN, s = status, q = quit.
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>

#include "app/app.h"
#include "core/log.h"
#include "core/qr.h"
#include "server/server.h"

#ifdef _WIN32
#include <io.h>
#define isatty _isatty
#define fileno _fileno
#else
#include <unistd.h>
#endif

namespace wp {

namespace {

std::atomic<bool> g_quit{false};
std::atomic<int> g_command{0};

void onSignal(int) { g_quit = true; }

void printPairing(const ServerSnapshot& s, bool ansi) {
  const QrMatrix qr = makeQr(s.uri);
  std::printf("\n%s\n", qrToTerminal(qr, ansi).c_str());
  std::printf("  Wireplay server \"%s\"\n", s.name.c_str());
  std::printf("  Scan the QR code with the Wireplay app, or enter manually:\n");
  for (const auto& n : s.interfaces)
    std::printf("    host %-15s  (%s)\n", n.address.c_str(), n.name.c_str());
  if (s.interfaces.empty()) std::printf("    (no LAN interface found - is Wi-Fi/Ethernet up?)\n");
  std::printf("    port %u   PIN %s\n", s.tcpPort, s.pin.c_str());
  std::printf("  UDP %u, discovery %s\n", s.udpPort,
              s.discoveryOk ? ("on (UDP " + std::to_string(s.discoveryPort) + ")").c_str() : "off");
  std::printf("  URI: %s\n", s.uri.c_str());
  std::printf("  Commands: r = new PIN, s = status, q = quit\n\n");
  std::fflush(stdout);
}

void printStatus(const ServerSnapshot& s) {
  std::printf("--- status: %d connected, pads via %s%s\n", s.connectedCount, s.padBackend.name.c_str(),
              s.padBackend.status == BackendStatus::Ok ? "" : " (UNAVAILABLE)");
  for (const auto& p : s.players) {
    if (!p.occupied) continue;
    std::printf("  P%d %-16s %-15s %s %s  rtt %.1f ms  %.0f pkt/s  %s\n", p.player, p.device.c_str(),
                p.address.c_str(), padTypeId(p.padType), p.padDetails.c_str(), p.rttMs, p.inputRate,
                p.connected ? "" : "(grace)");
  }
  if (s.video.running)
    std::printf("  video: %.1f fps, %.1f KB/frame, capture %.2f ms, scale %.2f ms, encode %.2f ms, "
                "%.1f Mbit/s, sent %llu dropped %llu\n",
                s.video.fps, s.video.kbPerFrame, s.video.captureMs, s.video.scaleMs,
                s.video.encodeMs, s.video.mbitPerSec,
                static_cast<unsigned long long>(s.video.framesSent),
                static_cast<unsigned long long>(s.video.framesDropped));
  std::fflush(stdout);
}

}  // namespace

int runHeadless(Config cfg, const AppOptions& opts) {
  std::signal(SIGINT, onSignal);
  std::signal(SIGTERM, onSignal);

  Server server(cfg, opts.nullPads ? createNullPadBackend() : createPlatformPadBackend(),
                opts.nullMouse ? createNullMouse() : createPlatformMouse());
  if (!opts.pin.empty()) server.setPin(opts.pin);
  std::string err;
  if (!server.start(&err)) {
    std::fprintf(stderr, "Wireplay: %s\n", err.c_str());
    return 1;
  }
  // Wait for the first snapshot with the URI.
  ServerSnapshot snap;
  for (int i = 0; i < 100; ++i) {
    snap = server.snapshot();
    if (!snap.uri.empty()) break;
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  const bool ansi = opts.ansiQr && isatty(fileno(stdout));
  printPairing(snap, ansi);
  if (snap.padBackend.status != BackendStatus::Ok) {
    std::printf("  WARNING: virtual controllers unavailable: %s\n", snap.padBackend.problem.c_str());
    if (!snap.padBackend.fixHint.empty()) std::printf("  %s\n", snap.padBackend.fixHint.c_str());
    if (!snap.padBackend.fixUrl.empty()) std::printf("  %s\n", snap.padBackend.fixUrl.c_str());
    std::printf("\n");
  }
  if (!snap.videoUnsupported.empty()) std::printf("  Note: %s\n\n", snap.videoUnsupported.c_str());
  std::fflush(stdout);

  // stdin commands (detached: a blocking read can't be interrupted portably).
  if (isatty(fileno(stdin))) {
    std::thread([] {
      std::string line;
      while (!g_quit && std::getline(std::cin, line)) {
        if (line == "q" || line == "quit") g_quit = true;
        if (line == "r") g_command = 'r';
        if (line == "s" || line.empty()) g_command = 's';
      }
    }).detach();
  }

  std::string lastPin = snap.pin;
  auto lastVideoLog = std::chrono::steady_clock::now();
  while (!g_quit) {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    const int cmd = g_command.exchange(0);
    if (cmd == 'r') server.regeneratePin();
    snap = server.snapshot();
    if (cmd == 's') printStatus(snap);
    if (snap.pin != lastPin) {
      lastPin = snap.pin;
      printPairing(snap, ansi);
    }
    const auto now = std::chrono::steady_clock::now();
    if (snap.video.running && now - lastVideoLog > std::chrono::seconds(5)) {
      lastVideoLog = now;
      WP_INFO("Video: %.1f fps, %.1f KB/frame, capture %.2f ms, scale %.2f ms, encode %.2f ms, "
              "%.1f Mbit/s (%dx%d source, %s)",
              snap.video.fps, snap.video.kbPerFrame, snap.video.captureMs, snap.video.scaleMs,
              snap.video.encodeMs, snap.video.mbitPerSec, snap.video.captureW, snap.video.captureH,
              snap.video.encoder.c_str());
    }
  }
  std::printf("\nShutting down...\n");
  server.stop();
  return 0;
}

}  // namespace wp
