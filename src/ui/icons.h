// The design system's monoline icon atlas (assets/icons/ui-atlas-128.png +
// .json), drawn as textured quads with a state tint.
#pragma once

#include <imgui.h>

#include <map>
#include <string>
#include <vector>

struct GLFWwindow;

namespace wp::ui {

class IconAtlas {
 public:
  bool load(std::string* err);  // needs a current GL context
  void shutdown();
  bool has(const std::string& name) const { return rects_.count(name) != 0; }
  // Draws icon `name` centred on `c`, `size` px square, tinted.
  void draw(ImDrawList* dl, const std::string& name, ImVec2 c, float size, ImU32 tint) const;
  // Same with a soft white halo (selected state: glow ~8 px at 55%).
  void drawGlow(ImDrawList* dl, const std::string& name, ImVec2 c, float size, ImU32 tint,
                float glow) const;

 private:
  struct UvRect {
    ImVec2 uv0, uv1;
  };
  unsigned tex_ = 0;
  std::map<std::string, UvRect> rects_;
};

IconAtlas& icons();

// Sets the window icon from the embedded app icon PNGs.
void setWindowIcon(GLFWwindow* window);

}  // namespace wp::ui
