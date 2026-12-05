// Windows screen capture: DXGI Desktop Duplication (D3D11) with a GDI BitBlt
// fallback, monitor enumeration, and the process-wide early init (DPI
// awareness so monitor rectangles are in physical pixels).
#ifdef _WIN32

#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

#include "core/log.h"
#include "platform/platform.h"
#include "platform/screen_capture.h"

using Microsoft::WRL::ComPtr;

namespace wp {

namespace {

std::string narrow(const wchar_t* w) {
  if (!w || !*w) return std::string();
  const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
  std::string s(static_cast<size_t>(n > 0 ? n - 1 : 0), '\0');
  if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w, -1, &s[0], n, nullptr, nullptr);
  return s;
}

BOOL CALLBACK monitorEnum(HMONITOR mon, HDC, LPRECT, LPARAM user) {
  auto* list = reinterpret_cast<std::vector<MonitorInfo>*>(user);
  MONITORINFOEXW mi;
  ZeroMemory(&mi, sizeof(mi));
  mi.cbSize = sizeof(mi);
  if (!GetMonitorInfoW(mon, &mi)) return TRUE;
  MonitorInfo m;
  m.name = narrow(mi.szDevice);
  m.rect = Rect{mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left,
                mi.rcMonitor.bottom - mi.rcMonitor.top};
  m.primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
  list->push_back(m);
  return TRUE;
}

// A 32-bit top-down DIB that holds the frame we hand out; the cursor is drawn
// into it with GDI for both capture paths.
class DibBuffer {
 public:
  ~DibBuffer() { release(); }
  bool ensure(int w, int h) {
    if (dc_ && w == w_ && h == h_) return true;
    release();
    HDC screen = GetDC(nullptr);
    dc_ = CreateCompatibleDC(screen);
    ReleaseDC(nullptr, screen);
    BITMAPINFO bmi;
    ZeroMemory(&bmi, sizeof(bmi));
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;  // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    bmp_ = CreateDIBSection(dc_, &bmi, DIB_RGB_COLORS, &bits_, nullptr, 0);
    if (!bmp_ || !bits_) {
      release();
      return false;
    }
    old_ = SelectObject(dc_, bmp_);
    w_ = w;
    h_ = h;
    return true;
  }
  void release() {
    if (dc_ && old_) SelectObject(dc_, old_);
    if (bmp_) DeleteObject(bmp_);
    if (dc_) DeleteDC(dc_);
    dc_ = nullptr;
    bmp_ = nullptr;
    old_ = nullptr;
    bits_ = nullptr;
    w_ = h_ = 0;
  }
  // Draws the pointer; returns its screen position (for change detection).
  POINT drawCursor(const Rect& origin) {
    CURSORINFO ci;
    ZeroMemory(&ci, sizeof(ci));
    ci.cbSize = sizeof(ci);
    if (!GetCursorInfo(&ci) || !(ci.flags & CURSOR_SHOWING) || !ci.hCursor) return POINT{-100000, -100000};
    ICONINFO ii;
    if (!GetIconInfo(ci.hCursor, &ii)) return ci.ptScreenPos;
    DrawIconEx(dc_, ci.ptScreenPos.x - static_cast<int>(ii.xHotspot) - origin.x,
               ci.ptScreenPos.y - static_cast<int>(ii.yHotspot) - origin.y, ci.hCursor, 0, 0, 0, nullptr,
               DI_NORMAL);
    if (ii.hbmMask) DeleteObject(ii.hbmMask);
    if (ii.hbmColor) DeleteObject(ii.hbmColor);
    GdiFlush();
    return ci.ptScreenPos;
  }
  HDC dc() const { return dc_; }
  uint8_t* bits() const { return static_cast<uint8_t*>(bits_); }
  int stride() const { return w_ * 4; }

 private:
  HDC dc_ = nullptr;
  HBITMAP bmp_ = nullptr;
  HGDIOBJ old_ = nullptr;
  void* bits_ = nullptr;
  int w_ = 0, h_ = 0;
};

class WinCapture : public IScreenCapture {
 public:
  ~WinCapture() override { close(); }
  const char* name() const override { return dupl_ ? "DXGI Desktop Duplication" : "GDI BitBlt"; }
  void setDrawCursor(bool on) override { drawCursor_ = on; }

  bool open(const MonitorInfo& mon, std::string* err) override {
    close();
    mon_ = mon;
    if (!openDxgi(mon, err)) {
      WP_WARN("DXGI Desktop Duplication unavailable (%s); using GDI capture", err ? err->c_str() : "");
      closeDxgi();
    }
    if (!dib_.ensure(mon.rect.w, mon.rect.h)) {
      if (err) *err = "CreateDIBSection failed";
      return false;
    }
    if (!dupl_) {
      screenDc_ = GetDC(nullptr);
      if (!screenDc_) {
        if (err) *err = "GetDC failed";
        return false;
      }
    }
    return true;
  }

  bool grab(FrameView& out, int timeoutMs, std::string* err) override {
    bool newFrame = true;
    if (dupl_) {
      const int r = grabDxgi(timeoutMs, err);
      if (r < 0) return false;
      newFrame = r == 1;
      // The DIB gets the clean desktop again whenever it changed or a cursor
      // has to be composited on top of it.
      if (newFrame || drawCursor_) std::memcpy(dib_.bits(), clean_.data(), clean_.size());
    } else {
      if (!BitBlt(dib_.dc(), 0, 0, mon_.rect.w, mon_.rect.h, screenDc_, mon_.rect.x, mon_.rect.y, SRCCOPY)) {
        if (err) *err = "BitBlt failed";
        return false;
      }
      GdiFlush();
    }
    bool cursorMoved = false;
    if (drawCursor_) {
      const POINT p = dib_.drawCursor(mon_.rect);
      cursorMoved = p.x != lastCursor_.x || p.y != lastCursor_.y;
      lastCursor_ = p;
    }
    out.data = dib_.bits();
    out.width = mon_.rect.w;
    out.height = mon_.rect.h;
    out.stride = dib_.stride();
    out.unchanged = dupl_ && !newFrame && !cursorMoved;
    return true;
  }

  void close() override {
    closeDxgi();
    if (screenDc_) {
      ReleaseDC(nullptr, screenDc_);
      screenDc_ = nullptr;
    }
    dib_.release();
  }

 private:
  bool openDxgi(const MonitorInfo& mon, std::string* err) {
    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(factory.GetAddressOf())))) {
      if (err) *err = "CreateDXGIFactory1 failed";
      return false;
    }
    ComPtr<IDXGIAdapter1> adapter;
    ComPtr<IDXGIOutput> output;
    for (UINT a = 0; !output && factory->EnumAdapters1(a, adapter.ReleaseAndGetAddressOf()) != DXGI_ERROR_NOT_FOUND; ++a) {
      ComPtr<IDXGIOutput> o;
      for (UINT i = 0; adapter->EnumOutputs(i, o.ReleaseAndGetAddressOf()) != DXGI_ERROR_NOT_FOUND; ++i) {
        DXGI_OUTPUT_DESC d;
        if (SUCCEEDED(o->GetDesc(&d)) && narrow(d.DeviceName) == mon.name) {
          output = o;
          break;
        }
      }
    }
    if (!output) {
      if (err) *err = "no DXGI output for " + mon.name;
      return false;
    }
    D3D_FEATURE_LEVEL fl;
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
    HRESULT hr = D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                   levels, ARRAYSIZE(levels), D3D11_SDK_VERSION, device_.GetAddressOf(), &fl,
                                   context_.GetAddressOf());
    if (FAILED(hr)) {
      if (err) *err = "D3D11CreateDevice failed";
      return false;
    }
    ComPtr<IDXGIOutput1> output1;
    if (FAILED(output.As(&output1))) {
      if (err) *err = "IDXGIOutput1 not supported";
      return false;
    }
    hr = output1->DuplicateOutput(device_.Get(), dupl_.GetAddressOf());
    if (FAILED(hr)) {
      if (err) *err = hr == E_ACCESSDENIED ? "desktop duplication access denied" : "DuplicateOutput failed";
      dupl_.Reset();
      return false;
    }
    return true;
  }

  void closeDxgi() {
    if (dupl_ && frameHeld_) dupl_->ReleaseFrame();
    frameHeld_ = false;
    staging_.Reset();
    clean_.clear();
    dupl_.Reset();
    context_.Reset();
    device_.Reset();
    haveFrame_ = false;
  }

  // 1 = new frame, 0 = unchanged (previous frame reused), -1 = error.
  int grabDxgi(int timeoutMs, std::string* err) {
    DXGI_OUTDUPL_FRAME_INFO info;
    ComPtr<IDXGIResource> res;
    HRESULT hr = dupl_->AcquireNextFrame(static_cast<UINT>(std::max(0, timeoutMs)), &info, res.GetAddressOf());
    if (hr == DXGI_ERROR_WAIT_TIMEOUT) {
      if (haveFrame_) return 0;
      if (err) *err = "no desktop frame yet";
      return -1;
    }
    if (hr == DXGI_ERROR_ACCESS_LOST) {
      // Mode change, UAC prompt, full-screen switch: reopen.
      const MonitorInfo m = mon_;
      closeDxgi();
      std::string e2;
      if (!openDxgi(m, &e2)) closeDxgi();
      if (err) *err = "desktop duplication was reset";
      return -1;
    }
    if (FAILED(hr)) {
      if (err) *err = "AcquireNextFrame failed";
      return -1;
    }
    frameHeld_ = true;
    if (info.LastPresentTime.QuadPart == 0 && haveFrame_) {
      // Only the pointer moved.
      dupl_->ReleaseFrame();
      frameHeld_ = false;
      return 0;
    }
    ComPtr<ID3D11Texture2D> tex;
    if (FAILED(res.As(&tex))) {
      dupl_->ReleaseFrame();
      frameHeld_ = false;
      if (err) *err = "frame is not a texture";
      return -1;
    }
    D3D11_TEXTURE2D_DESC desc;
    tex->GetDesc(&desc);
    if (!staging_ || stagingW_ != desc.Width || stagingH_ != desc.Height) {
      D3D11_TEXTURE2D_DESC sd = desc;
      sd.Usage = D3D11_USAGE_STAGING;
      sd.BindFlags = 0;
      sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
      sd.MiscFlags = 0;
      sd.MipLevels = 1;
      sd.ArraySize = 1;
      sd.SampleDesc.Count = 1;
      staging_.Reset();
      if (FAILED(device_->CreateTexture2D(&sd, nullptr, staging_.GetAddressOf()))) {
        dupl_->ReleaseFrame();
        frameHeld_ = false;
        if (err) *err = "CreateTexture2D (staging) failed";
        return -1;
      }
      stagingW_ = desc.Width;
      stagingH_ = desc.Height;
    }
    context_->CopyResource(staging_.Get(), tex.Get());
    dupl_->ReleaseFrame();
    frameHeld_ = false;
    D3D11_MAPPED_SUBRESOURCE map;
    if (FAILED(context_->Map(staging_.Get(), 0, D3D11_MAP_READ, 0, &map))) {
      if (err) *err = "Map failed";
      return -1;
    }
    const int w = std::min<int>(static_cast<int>(desc.Width), mon_.rect.w);
    const int h = std::min<int>(static_cast<int>(desc.Height), mon_.rect.h);
    const auto* src = static_cast<const uint8_t*>(map.pData);
    const size_t stride = static_cast<size_t>(mon_.rect.w) * 4;
    clean_.resize(stride * static_cast<size_t>(mon_.rect.h));
    for (int y = 0; y < h; ++y)
      std::memcpy(clean_.data() + static_cast<size_t>(y) * stride, src + static_cast<size_t>(y) * map.RowPitch,
                  static_cast<size_t>(w) * 4);
    context_->Unmap(staging_.Get(), 0);
    haveFrame_ = true;
    return 1;
  }

  MonitorInfo mon_;
  bool drawCursor_ = true;
  DibBuffer dib_;
  HDC screenDc_ = nullptr;
  ComPtr<ID3D11Device> device_;
  ComPtr<ID3D11DeviceContext> context_;
  ComPtr<IDXGIOutputDuplication> dupl_;
  ComPtr<ID3D11Texture2D> staging_;
  UINT stagingW_ = 0, stagingH_ = 0;
  std::vector<uint8_t> clean_;  // last desktop frame without the cursor
  POINT lastCursor_{-1, -1};
  bool frameHeld_ = false;
  bool haveFrame_ = false;
};

}  // namespace

void platformEarlyInit() {
  // Per-monitor DPI awareness v2 (Windows 10 1703+), resolved at runtime so
  // older systems still start.
  // DPI_AWARENESS_CONTEXT is a handle type; PER_MONITOR_AWARE_V2 is (-4).
  using SetCtxFn = BOOL(WINAPI*)(HANDLE);
  HMODULE user32 = GetModuleHandleW(L"user32.dll");
  auto fn = user32 ? reinterpret_cast<SetCtxFn>(reinterpret_cast<void*>(GetProcAddress(user32, "SetProcessDpiAwarenessContext")))
                   : nullptr;
  if (!fn || !fn(reinterpret_cast<HANDLE>(static_cast<intptr_t>(-4)))) SetProcessDPIAware();
}

bool queryDisplayLayout(DisplayLayout& out, std::string* why) {
  out = DisplayLayout{};
  EnumDisplayMonitors(nullptr, nullptr, monitorEnum, reinterpret_cast<LPARAM>(&out.monitors));
  out.desktop = Rect{GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN),
                     GetSystemMetrics(SM_CXVIRTUALSCREEN), GetSystemMetrics(SM_CYVIRTUALSCREEN)};
  std::stable_sort(out.monitors.begin(), out.monitors.end(),
                   [](const MonitorInfo& a, const MonitorInfo& b) { return a.primary && !b.primary; });
  if (out.monitors.empty()) {
    if (why) *why = "no monitor found";
    return false;
  }
  return true;
}

bool screenCaptureSupported(std::string*) { return true; }

std::unique_ptr<IScreenCapture> createScreenCapture() { return std::make_unique<WinCapture>(); }

}  // namespace wp

#endif  // _WIN32
