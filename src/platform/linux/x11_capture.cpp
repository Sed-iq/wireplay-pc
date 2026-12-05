// Linux screen capture through X11 MIT-SHM (XShmGetImage of the root window,
// cropped to a monitor found via XRandR 1.5). The mouse cursor is composited
// in with XFixes when available.
//
// Wayland sessions are reported as unsupported: a PipeWire/xdg-desktop-portal
// backend would implement IScreenCapture and be chosen in
// createScreenCapture().
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/XShm.h>
#include <X11/extensions/Xrandr.h>
#if defined(WIREPLAY_HAVE_XFIXES)
#include <X11/extensions/Xfixes.h>
#endif

#include <sys/ipc.h>
#include <sys/shm.h>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <mutex>

#include "core/log.h"
#include "platform/platform.h"
#include "platform/screen_capture.h"

namespace wp {

namespace {

std::atomic<int> g_lastXError{0};
std::once_flag g_handlerOnce;

int xErrorHandler(Display*, XErrorEvent* e) {
  // Never exit the process on an X error (the Xlib default does).
  g_lastXError = e->error_code ? e->error_code : 1;
  return 0;
}

void installErrorHandler() {
  std::call_once(g_handlerOnce, [] { XSetErrorHandler(xErrorHandler); });
}

bool isWaylandSession() {
  const char* t = std::getenv("XDG_SESSION_TYPE");
  if (t && std::strcmp(t, "wayland") == 0) return true;
  const char* wd = std::getenv("WAYLAND_DISPLAY");
  return wd && *wd;
}

bool queryLayoutOn(Display* dpy, DisplayLayout& out) {
  const int screen = DefaultScreen(dpy);
  const Window root = RootWindow(dpy, screen);
  out.desktop = Rect{0, 0, DisplayWidth(dpy, screen), DisplayHeight(dpy, screen)};
  out.monitors.clear();
  int evBase = 0, errBase = 0, major = 0, minor = 0;
  if (XRRQueryExtension(dpy, &evBase, &errBase) && XRRQueryVersion(dpy, &major, &minor) &&
      (major > 1 || (major == 1 && minor >= 5))) {
    int n = 0;
    XRRMonitorInfo* mons = XRRGetMonitors(dpy, root, True, &n);
    for (int i = 0; mons && i < n; ++i) {
      MonitorInfo m;
      char* name = mons[i].name ? XGetAtomName(dpy, mons[i].name) : nullptr;
      m.name = name ? name : ("Monitor " + std::to_string(i + 1));
      if (name) XFree(name);
      m.rect = Rect{mons[i].x, mons[i].y, mons[i].width, mons[i].height};
      m.primary = mons[i].primary != 0;
      if (!m.rect.empty()) out.monitors.push_back(m);
    }
    if (mons) XRRFreeMonitors(mons);
  }
  if (out.monitors.empty()) {
    MonitorInfo m;
    m.name = "Screen";
    m.rect = out.desktop;
    m.primary = true;
    out.monitors.push_back(m);
  }
  std::stable_sort(out.monitors.begin(), out.monitors.end(),
                   [](const MonitorInfo& a, const MonitorInfo& b) { return a.primary && !b.primary; });
  return true;
}

class X11Capture : public IScreenCapture {
 public:
  ~X11Capture() override { close(); }
  const char* name() const override { return useShm_ ? "X11 XShm" : "X11 XGetImage"; }
  void setDrawCursor(bool on) override { drawCursor_ = on; }

  bool open(const MonitorInfo& mon, std::string* err) override {
    close();
    installErrorHandler();
    dpy_ = XOpenDisplay(nullptr);
    if (!dpy_) {
      if (err) *err = "cannot open the X display";
      return false;
    }
    screen_ = DefaultScreen(dpy_);
    root_ = RootWindow(dpy_, screen_);
    rect_ = mon.rect;
    // Clamp to the root window.
    const int rw = DisplayWidth(dpy_, screen_), rh = DisplayHeight(dpy_, screen_);
    rect_.x = std::max(0, std::min(rect_.x, rw - 1));
    rect_.y = std::max(0, std::min(rect_.y, rh - 1));
    rect_.w = std::min(rect_.w, rw - rect_.x);
    rect_.h = std::min(rect_.h, rh - rect_.y);
    if (rect_.empty()) {
      if (err) *err = "empty capture area";
      close();
      return false;
    }
    Visual* visual = DefaultVisual(dpy_, screen_);
    const int depth = DefaultDepth(dpy_, screen_);

    useShm_ = XShmQueryExtension(dpy_) != 0;
    if (useShm_) {
      img_ = XShmCreateImage(dpy_, visual, static_cast<unsigned>(depth), ZPixmap, nullptr, &shm_,
                             static_cast<unsigned>(rect_.w), static_cast<unsigned>(rect_.h));
      if (img_) {
        shm_.shmid = shmget(IPC_PRIVATE, static_cast<size_t>(img_->bytes_per_line) * img_->height,
                            IPC_CREAT | 0600);
        if (shm_.shmid >= 0) {
          shm_.shmaddr = img_->data = static_cast<char*>(shmat(shm_.shmid, nullptr, 0));
          if (shm_.shmaddr == reinterpret_cast<char*>(-1)) {
            shm_.shmaddr = img_->data = nullptr;
          }
        }
        if (img_->data) {
          shm_.readOnly = False;
          g_lastXError = 0;
          XShmAttach(dpy_, &shm_);
          XSync(dpy_, False);
          if (g_lastXError == 0) attached_ = true;
        }
        if (shm_.shmid >= 0) shmctl(shm_.shmid, IPC_RMID, nullptr);  // freed on detach
      }
      if (!attached_) {
        WP_WARN("MIT-SHM attach failed, falling back to XGetImage (slower)");
        destroyShm();
        useShm_ = false;
      }
    }
    if (useShm_) {
      if (img_->bits_per_pixel != 32 || img_->red_mask != 0xFF0000 || img_->green_mask != 0xFF00 ||
          img_->blue_mask != 0xFF) {
        if (err) *err = "unsupported X pixel format (need 24/32-bit BGRX)";
        close();
        return false;
      }
    }
#if defined(WIREPLAY_HAVE_XFIXES)
    int fxEv = 0, fxErr = 0;
    haveXfixes_ = XFixesQueryExtension(dpy_, &fxEv, &fxErr) != 0;
#endif
    return true;
  }

  bool grab(FrameView& out, int /*timeoutMs*/, std::string* err) override {
    if (!dpy_) return false;
    g_lastXError = 0;
    if (useShm_) {
      if (!XShmGetImage(dpy_, root_, img_, rect_.x, rect_.y, AllPlanes) || g_lastXError) {
        if (err) *err = "XShmGetImage failed (display layout changed?)";
        return false;
      }
    } else {
      if (fallbackImg_) XDestroyImage(fallbackImg_);
      fallbackImg_ = XGetImage(dpy_, root_, rect_.x, rect_.y, static_cast<unsigned>(rect_.w),
                               static_cast<unsigned>(rect_.h), AllPlanes, ZPixmap);
      if (!fallbackImg_ || g_lastXError) {
        if (err) *err = "XGetImage failed";
        return false;
      }
      if (fallbackImg_->bits_per_pixel != 32) {
        if (err) *err = "unsupported X pixel format";
        return false;
      }
    }
    XImage* im = useShm_ ? img_ : fallbackImg_;
    out.data = reinterpret_cast<const uint8_t*>(im->data);
    out.width = im->width;
    out.height = im->height;
    out.stride = im->bytes_per_line;
    if (drawCursor_) compositeCursor(reinterpret_cast<uint8_t*>(im->data), im->width, im->height,
                                     im->bytes_per_line);
    return true;
  }

  void close() override {
    destroyShm();
    if (fallbackImg_) {
      XDestroyImage(fallbackImg_);
      fallbackImg_ = nullptr;
    }
    if (dpy_) {
      XCloseDisplay(dpy_);
      dpy_ = nullptr;
    }
  }

 private:
  void destroyShm() {
    if (attached_ && dpy_) {
      XShmDetach(dpy_, &shm_);
      XSync(dpy_, False);
    }
    attached_ = false;
    if (shm_.shmaddr) {
      shmdt(shm_.shmaddr);
      shm_.shmaddr = nullptr;
    }
    if (img_) {
      img_->data = nullptr;  // not malloc'ed
      XDestroyImage(img_);
      img_ = nullptr;
    }
    std::memset(&shm_, 0, sizeof(shm_));
    shm_.shmid = -1;
  }

  void compositeCursor(uint8_t* px, int w, int h, int stride) {
#if defined(WIREPLAY_HAVE_XFIXES)
    if (!haveXfixes_) return;
    XFixesCursorImage* c = XFixesGetCursorImage(dpy_);
    if (!c) return;
    const int ox = c->x - c->xhot - rect_.x;
    const int oy = c->y - c->yhot - rect_.y;
    for (int cy = 0; cy < c->height; ++cy) {
      const int y = oy + cy;
      if (y < 0 || y >= h) continue;
      for (int cx = 0; cx < c->width; ++cx) {
        const int x = ox + cx;
        if (x < 0 || x >= w) continue;
        // Pixels are premultiplied ARGB stored in unsigned longs.
        const unsigned long p = c->pixels[static_cast<size_t>(cy) * c->width + cx];
        const uint32_t a = (p >> 24) & 0xFF;
        if (!a) continue;
        uint8_t* d = px + static_cast<size_t>(y) * stride + static_cast<size_t>(x) * 4;
        const uint32_t inv = 255 - a;
        d[0] = static_cast<uint8_t>((p & 0xFF) + (d[0] * inv + 127) / 255);
        d[1] = static_cast<uint8_t>(((p >> 8) & 0xFF) + (d[1] * inv + 127) / 255);
        d[2] = static_cast<uint8_t>(((p >> 16) & 0xFF) + (d[2] * inv + 127) / 255);
      }
    }
    XFree(c);
#else
    (void)px;
    (void)w;
    (void)h;
    (void)stride;
#endif
  }

  Display* dpy_ = nullptr;
  int screen_ = 0;
  Window root_ = 0;
  Rect rect_;
  bool useShm_ = false;
  bool attached_ = false;
  XShmSegmentInfo shm_{0, -1, nullptr, False};
  XImage* img_ = nullptr;
  XImage* fallbackImg_ = nullptr;
  bool drawCursor_ = true;
  bool haveXfixes_ = false;
};

}  // namespace

void platformEarlyInit() { XInitThreads(); }

bool queryDisplayLayout(DisplayLayout& out, std::string* why) {
  installErrorHandler();
  Display* dpy = XOpenDisplay(nullptr);
  if (!dpy) {
    if (why) *why = "no X display (is DISPLAY set?)";
    out = DisplayLayout{};
    return false;
  }
  queryLayoutOn(dpy, out);
  XCloseDisplay(dpy);
  return true;
}

bool screenCaptureSupported(std::string* why) {
  if (isWaylandSession()) {
    if (why)
      *why = "Video sync needs an X11 session. Wayland capture (PipeWire) is not implemented "
             "yet; log in with an X11 / Xorg session to use it.";
    return false;
  }
  const char* d = std::getenv("DISPLAY");
  if (!d || !*d) {
    if (why) *why = "No X display found (DISPLAY is not set)";
    return false;
  }
  return true;
}

std::unique_ptr<IScreenCapture> createScreenCapture() { return std::make_unique<X11Capture>(); }

}  // namespace wp
