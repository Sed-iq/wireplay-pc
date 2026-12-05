// Screen capture backend interface (X11 XShm on Linux, DXGI Desktop
// Duplication / GDI on Windows). New backends (e.g. PipeWire for Wayland)
// implement IScreenCapture and hook into createScreenCapture().
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace wp {

struct Rect {
  int x = 0, y = 0, w = 0, h = 0;
  bool empty() const { return w <= 0 || h <= 0; }
  bool operator==(const Rect& o) const { return x == o.x && y == o.y && w == o.w && h == o.h; }
  bool operator!=(const Rect& o) const { return !(*this == o); }
};

struct MonitorInfo {
  std::string name;  // "eDP-1", "\\.\DISPLAY1"...
  Rect rect;         // in desktop coordinates
  bool primary = false;
};

struct DisplayLayout {
  Rect desktop;                       // bounding box of all monitors
  std::vector<MonitorInfo> monitors;  // primary first
};

// Queries monitors. Returns false (with a reason) when there is no usable
// display, e.g. no X server.
bool queryDisplayLayout(DisplayLayout& out, std::string* why);

// A captured frame in BGRX byte order (B, G, R, unused), top-down.
struct FrameView {
  const uint8_t* data = nullptr;
  int width = 0, height = 0, stride = 0;
  bool unchanged = false;  // backend knows nothing changed since the last grab
};

class IScreenCapture {
 public:
  virtual ~IScreenCapture() = default;
  virtual const char* name() const = 0;
  // Prepares capture of `monitor`. Called on the capture thread.
  virtual bool open(const MonitorInfo& monitor, std::string* err) = 0;
  // Grabs the current contents. The view stays valid until the next grab or
  // close. Blocks for at most ~timeoutMs when the backend waits for changes.
  virtual bool grab(FrameView& out, int timeoutMs, std::string* err) = 0;
  virtual void close() = 0;
  virtual void setDrawCursor(bool on) = 0;
};

// Returns false with a reason when capture can't work in this session (e.g.
// Wayland without a PipeWire backend).
bool screenCaptureSupported(std::string* why);
std::unique_ptr<IScreenCapture> createScreenCapture();

}  // namespace wp
