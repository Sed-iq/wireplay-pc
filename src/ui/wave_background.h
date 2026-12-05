// Full-window animated XMB wave background (design/shaders/xmb_wave_gl330.frag).
#pragma once

#include <string>

#include "ui/theme.h"

namespace wp::ui {

class WaveBackground {
 public:
  bool init(std::string* err);
  // Draws into the default framebuffer before ImGui renders. `scale` < 1
  // renders into a smaller FBO and blits it up (for weak GPUs).
  void render(float timeSec, int fbW, int fbH, const HuePreset& hue, float intensity, float scale);
  // Plain gradient (used if the shader failed to compile).
  void renderFallback(int fbW, int fbH, const HuePreset& hue);
  void shutdown();
  bool ok() const { return program_ != 0; }

 private:
  void ensureFbo(int w, int h);
  unsigned program_ = 0, vao_ = 0;
  int locTime_ = -1, locRes_ = -1, locTop_ = -1, locBottom_ = -1, locWave_ = -1, locIntensity_ = -1;
  unsigned fbo_ = 0, fboTex_ = 0;
  int fboW_ = 0, fboH_ = 0;
};

}  // namespace wp::ui
