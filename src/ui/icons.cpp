#include "ui/icons.h"

#include "ui/gl_loader.h"  // windows.h + GLFW/GL headers in the right order

#include <cmath>
#include <cstring>

#include <nlohmann/json.hpp>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#if defined(_MSC_VER)
#pragma warning(push, 0)
#endif
#include <stb_image.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

extern const unsigned char wp_icon_atlas_png[];
extern const std::size_t wp_icon_atlas_png_size;
extern const unsigned char wp_icon_atlas_json[];
extern const std::size_t wp_icon_atlas_json_size;
extern const unsigned char wp_app_icon_48[];
extern const std::size_t wp_app_icon_48_size;
extern const unsigned char wp_app_icon_256[];
extern const std::size_t wp_app_icon_256_size;

namespace wp::ui {

IconAtlas& icons() {
  static IconAtlas a;
  return a;
}

bool IconAtlas::load(std::string* err) {
  int w = 0, h = 0, n = 0;
  unsigned char* px = stbi_load_from_memory(wp_icon_atlas_png, static_cast<int>(wp_icon_atlas_png_size),
                                            &w, &h, &n, 4);
  if (!px) {
    if (err) *err = "cannot decode the icon atlas";
    return false;
  }
  glGenTextures(1, &tex_);
  glBindTexture(GL_TEXTURE_2D, tex_);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, 0x812F /* GL_CLAMP_TO_EDGE */);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, 0x812F);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
  stbi_image_free(px);

  const auto j = nlohmann::json::parse(
      std::string(reinterpret_cast<const char*>(wp_icon_atlas_json), wp_icon_atlas_json_size),
      nullptr, false);
  if (j.is_discarded() || !j.contains("icons")) {
    if (err) *err = "cannot parse the icon atlas JSON";
    return false;
  }
  const float W = j.value("width", static_cast<float>(w));
  const float H = j.value("height", static_cast<float>(h));
  for (auto it = j["icons"].begin(); it != j["icons"].end(); ++it) {
    const auto& r = it.value();
    const float x = r.value("x", 0.0f), y = r.value("y", 0.0f);
    const float rw = r.value("w", 128.0f), rh = r.value("h", 128.0f);
    rects_[it.key()] = UvRect{ImVec2(x / W, y / H), ImVec2((x + rw) / W, (y + rh) / H)};
  }
  return true;
}

void IconAtlas::shutdown() {
  if (tex_) glDeleteTextures(1, &tex_);
  tex_ = 0;
}

void IconAtlas::draw(ImDrawList* dl, const std::string& name, ImVec2 c, float size, ImU32 tint) const {
  auto it = rects_.find(name);
  if (it == rects_.end() || !tex_) return;
  const float h = size * 0.5f;
  dl->AddImage(ImTextureRef(static_cast<ImTextureID>(tex_)), ImVec2(c.x - h, c.y - h),
               ImVec2(c.x + h, c.y + h), it->second.uv0, it->second.uv1, tint);
}

void IconAtlas::drawGlow(ImDrawList* dl, const std::string& name, ImVec2 c, float size, ImU32 tint,
                         float glow) const {
  if (glow > 0.01f) {
    // A soft halo: the glyph repeated slightly larger and offset at low
    // alpha approximates drop-shadow(0 0 8px white 55%).
    const float r = size * 0.035f;
    for (int i = 0; i < 8; ++i) {
      const float a = i * 0.785398f;
      draw(dl, name, ImVec2(c.x + std::cos(a) * r, c.y + std::sin(a) * r), size * 1.04f,
           IM_COL32(255, 255, 255, static_cast<int>(26 * glow)));
    }
    draw(dl, name, c, size * 1.12f, IM_COL32(255, 255, 255, static_cast<int>(30 * glow)));
  }
  draw(dl, name, c, size, tint);
}

void setWindowIcon(GLFWwindow* window) {
  GLFWimage images[2];
  unsigned char* pixels[2] = {nullptr, nullptr};
  int count = 0;
  const unsigned char* data[2] = {wp_app_icon_48, wp_app_icon_256};
  const std::size_t sizes[2] = {wp_app_icon_48_size, wp_app_icon_256_size};
  for (int i = 0; i < 2; ++i) {
    int w, h, n;
    pixels[i] = stbi_load_from_memory(data[i], static_cast<int>(sizes[i]), &w, &h, &n, 4);
    if (!pixels[i]) continue;
    images[count].width = w;
    images[count].height = h;
    images[count].pixels = pixels[i];
    ++count;
  }
  if (count) glfwSetWindowIcon(window, count, images);
  for (auto* p : pixels)
    if (p) stbi_image_free(p);
}

}  // namespace wp::ui
