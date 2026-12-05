#include "ui/wave_background.h"

#include <string>
#include <vector>

#include "ui/gl_loader.h"

// The fragment shader is the design system's file, embedded verbatim
// (assets/shaders/xmb_wave_gl330.frag, a copy of design/shaders/).
extern const unsigned char wp_shader_xmb_wave[];
extern const std::size_t wp_shader_xmb_wave_size;

namespace wp::ui {

namespace {

const char* kVertexShader = R"(#version 330 core
void main() {
    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";

unsigned compile(GLenum type, const std::string& src, std::string* err) {
  const GLuint s = gl::CreateShader(type);
  const gl::GLchar* p = src.c_str();
  gl::ShaderSource(s, 1, &p, nullptr);
  gl::CompileShader(s);
  GLint ok = 0;
  gl::GetShaderiv(s, gl::COMPILE_STATUS, &ok);
  if (!ok) {
    GLint len = 0;
    gl::GetShaderiv(s, gl::INFO_LOG_LENGTH, &len);
    std::vector<char> log(static_cast<size_t>(len > 1 ? len : 1));
    gl::GetShaderInfoLog(s, len, nullptr, log.data());
    if (err) *err = std::string("shader compile failed: ") + log.data();
    gl::DeleteShader(s);
    return 0;
  }
  return s;
}

}  // namespace

bool WaveBackground::init(std::string* err) {
  const std::string frag(reinterpret_cast<const char*>(wp_shader_xmb_wave), wp_shader_xmb_wave_size);
  const unsigned vs = compile(gl::VERTEX_SHADER, kVertexShader, err);
  if (!vs) return false;
  const unsigned fs = compile(gl::FRAGMENT_SHADER, frag, err);
  if (!fs) {
    gl::DeleteShader(vs);
    return false;
  }
  program_ = gl::CreateProgram();
  gl::AttachShader(program_, vs);
  gl::AttachShader(program_, fs);
  gl::LinkProgram(program_);
  gl::DeleteShader(vs);
  gl::DeleteShader(fs);
  GLint ok = 0;
  gl::GetProgramiv(program_, gl::LINK_STATUS, &ok);
  if (!ok) {
    char log[1024] = {0};
    gl::GetProgramInfoLog(program_, sizeof(log) - 1, nullptr, log);
    if (err) *err = std::string("shader link failed: ") + log;
    gl::DeleteProgram(program_);
    program_ = 0;
    return false;
  }
  locTime_ = gl::GetUniformLocation(program_, "uTime");
  locRes_ = gl::GetUniformLocation(program_, "uResolution");
  locTop_ = gl::GetUniformLocation(program_, "uColorTop");
  locBottom_ = gl::GetUniformLocation(program_, "uColorBottom");
  locWave_ = gl::GetUniformLocation(program_, "uWaveColor");
  locIntensity_ = gl::GetUniformLocation(program_, "uIntensity");
  gl::GenVertexArrays(1, &vao_);
  return true;
}

void WaveBackground::ensureFbo(int w, int h) {
  if (fbo_ && fboW_ == w && fboH_ == h) return;
  if (!fbo_) {
    gl::GenFramebuffers(1, &fbo_);
    glGenTextures(1, &fboTex_);
  }
  glBindTexture(GL_TEXTURE_2D, fboTex_);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  gl::BindFramebuffer(gl::FRAMEBUFFER, fbo_);
  gl::FramebufferTexture2D(gl::FRAMEBUFFER, gl::COLOR_ATTACHMENT0, GL_TEXTURE_2D, fboTex_, 0);
  gl::BindFramebuffer(gl::FRAMEBUFFER, 0);
  fboW_ = w;
  fboH_ = h;
}

void WaveBackground::render(float t, int fbW, int fbH, const HuePreset& hue, float intensity,
                            float scale) {
  if (!program_ || fbW <= 0 || fbH <= 0) return;
  const bool half = scale < 0.99f;
  int w = fbW, h = fbH;
  if (half) {
    w = static_cast<int>(fbW * scale);
    h = static_cast<int>(fbH * scale);
    if (w < 1 || h < 1) return;
    ensureFbo(w, h);
    gl::BindFramebuffer(gl::FRAMEBUFFER, fbo_);
  }
  glViewport(0, 0, w, h);
  glDisable(GL_DEPTH_TEST);
  glDisable(GL_BLEND);
  glDisable(GL_SCISSOR_TEST);
  gl::UseProgram(program_);
  gl::Uniform1f(locTime_, t);
  gl::Uniform2f(locRes_, static_cast<float>(w), static_cast<float>(h));
  gl::Uniform3f(locTop_, hue.top.r, hue.top.g, hue.top.b);
  gl::Uniform3f(locBottom_, hue.bottom.r, hue.bottom.g, hue.bottom.b);
  gl::Uniform3f(locWave_, hue.wave.r, hue.wave.g, hue.wave.b);
  gl::Uniform1f(locIntensity_, intensity);
  gl::BindVertexArray(vao_);
  glDrawArrays(GL_TRIANGLES, 0, 3);
  gl::BindVertexArray(0);
  gl::UseProgram(0);
  if (half) {
    gl::BindFramebuffer(gl::READ_FRAMEBUFFER, fbo_);
    gl::BindFramebuffer(gl::DRAW_FRAMEBUFFER, 0);
    gl::BlitFramebuffer(0, 0, w, h, 0, 0, fbW, fbH, GL_COLOR_BUFFER_BIT, GL_LINEAR);
    gl::BindFramebuffer(gl::FRAMEBUFFER, 0);
  }
  glViewport(0, 0, fbW, fbH);
}

void WaveBackground::renderFallback(int fbW, int fbH, const HuePreset& hue) {
  glViewport(0, 0, fbW, fbH);
  glClearColor(hue.top.r, hue.top.g, hue.top.b, 1.0f);
  glClear(GL_COLOR_BUFFER_BIT);
}

void WaveBackground::shutdown() {
  if (program_) gl::DeleteProgram(program_);
  if (vao_) gl::DeleteVertexArrays(1, &vao_);
  if (fbo_) gl::DeleteFramebuffers(1, &fbo_);
  if (fboTex_) glDeleteTextures(1, &fboTex_);
  program_ = vao_ = fbo_ = fboTex_ = 0;
}

}  // namespace wp::ui
