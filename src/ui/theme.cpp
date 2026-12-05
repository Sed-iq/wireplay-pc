#include "ui/theme.h"

#include <cmath>
#include <cstdio>
#include <ctime>

// Embedded design-system fonts (see CMakeLists.txt, wp_embed()).
extern const unsigned char wp_font_public_sans_light[];
extern const std::size_t wp_font_public_sans_light_size;
extern const unsigned char wp_font_public_sans_regular[];
extern const std::size_t wp_font_public_sans_regular_size;
extern const unsigned char wp_font_public_sans_medium[];
extern const std::size_t wp_font_public_sans_medium_size;
extern const unsigned char wp_font_public_sans_semibold[];
extern const std::size_t wp_font_public_sans_semibold_size;
extern const unsigned char wp_font_plex_condensed_medium[];
extern const std::size_t wp_font_plex_condensed_medium_size;

namespace wp::ui {

namespace {
constexpr Rgb hex(unsigned v) {
  return Rgb{((v >> 16) & 255) / 255.0f, ((v >> 8) & 255) / 255.0f, (v & 255) / 255.0f};
}

// tokens.themes.monthMode.months (top, bottom, wave).
const HuePreset kMonths[12] = {
    {"jan", "January", hex(0x1f1f1f), hex(0x9e9e9e), hex(0xffffff)},
    {"feb", "February", hex(0x1f1c08), hex(0x9e8c13), hex(0xfffad7)},
    {"mar", "March", hex(0x151f08), hex(0x619e14), hex(0xedffd7)},
    {"apr", "April", hex(0x1f1316), hex(0x9e596c), hex(0xffebf1)},
    {"may", "May", hex(0x091f09), hex(0x1b9e1a), hex(0xd9ffd9)},
    {"jun", "June", hex(0x19111f), hex(0x7a4d9e), hex(0xf4e7ff)},
    {"jul", "July", hex(0x051f1e), hex(0x029e99), hex(0xd2fffe)},
    {"aug", "August", hex(0x06151f), hex(0x0a619e), hex(0xd4edff)},
    {"sep", "September", hex(0x1d0e1f), hex(0x94389e), hex(0xfce1ff)},
    {"oct", "October", hex(0x1f1805), hex(0x9e7306), hex(0xfff3d3)},
    {"nov", "November", hex(0x1f160a), hex(0x9e6b23), hex(0xfff0db)},
    {"dec", "December", hex(0x1f0c09), hex(0x9e2d1d), hex(0xffdeda)},
};

// Solves a CSS cubic-bezier(x1, y1, x2, y2) for y at x.
float bezier(float x1, float y1, float x2, float y2, float x) {
  if (x <= 0) return 0;
  if (x >= 1) return 1;
  auto bx = [&](float t) { return 3 * (1 - t) * (1 - t) * t * x1 + 3 * (1 - t) * t * t * x2 + t * t * t; };
  auto by = [&](float t) { return 3 * (1 - t) * (1 - t) * t * y1 + 3 * (1 - t) * t * t * y2 + t * t * t; };
  float lo = 0, hi = 1, t = x;
  for (int i = 0; i < 24; ++i) {
    t = 0.5f * (lo + hi);
    if (bx(t) < x) lo = t; else hi = t;
  }
  return by(t);
}

}  // namespace

const std::vector<HuePreset>& huePresets() {
  static const std::vector<HuePreset> presets = {
      {"blue", "Wireplay Blue", hex(0x050b1a), hex(0x123a7a), hex(0xffffff)},
      {"teal", "Lagoon", hex(0x041416), hex(0x0d5f66), hex(0xe6ffff)},
      {"violet", "Violet", hex(0x0b0618), hex(0x3d237a), hex(0xf4eaff)},
      {"amber", "Amber", hex(0x140c02), hex(0x8a5410), hex(0xfff3dc)},
      {"crimson", "Crimson", hex(0x160506), hex(0x7d1d22), hex(0xffe9e6)},
      {"graphite", "Graphite", hex(0x08090b), hex(0x3a414c), hex(0xf2f5f8)},
      {"green", "Forest", hex(0x04120a), hex(0x16622f), hex(0xeaffef)},
  };
  return presets;
}

HuePreset resolveHue(const std::string& id) {
  if (id == kMonthHueId) {
    std::time_t t = std::time(nullptr);
    std::tm tmv{};
#ifdef _WIN32
    localtime_s(&tmv, &t);
#else
    localtime_r(&t, &tmv);
#endif
    HuePreset m = kMonths[tmv.tm_mon % 12];
    m.id = kMonthHueId;
    m.name = "By month";
    return m;
  }
  for (const auto& p : huePresets())
    if (id == p.id) return p;
  return huePresets().front();
}

float ease(Easing e, float t) {
  if (t <= 0) return 0;
  if (t >= 1) return 1;
  switch (e) {
    case Easing::Linear: return t;
    case Easing::OutQuad: return bezier(0.5f, 1.0f, 0.89f, 1.0f, t);
    case Easing::OutCubic: return bezier(0.33f, 1.0f, 0.68f, 1.0f, t);
    case Easing::OutCirc: return bezier(0.0f, 0.55f, 0.45f, 1.0f, t);
    case Easing::InCubic: return bezier(0.32f, 0.0f, 0.67f, 0.0f, t);
  }
  return t;
}

Theme& theme() {
  static Theme t;
  return t;
}

ImU32 withAlpha(ImU32 c, float a) {
  const float alpha = ((c >> IM_COL32_A_SHIFT) & 0xFF) * a;
  const int ai = static_cast<int>(alpha < 0 ? 0 : (alpha > 255 ? 255 : alpha + 0.5f));
  return (c & ~IM_COL32_A_MASK) | (static_cast<ImU32>(ai) << IM_COL32_A_SHIFT);
}

void loadFonts() {
  ImGuiIO& io = ImGui::GetIO();
  ImFontConfig cfg;
  cfg.FontDataOwnedByAtlas = false;  // static embedded data
  auto add = [&](const unsigned char* data, std::size_t size, const char* name) {
    std::snprintf(cfg.Name, sizeof(cfg.Name), "%s", name);
    return io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(data), static_cast<int>(size),
                                          15.0f, &cfg);
  };
  Fonts& f = theme().fonts;
  f.regular = add(wp_font_public_sans_regular, wp_font_public_sans_regular_size, "Public Sans Regular");
  f.light = add(wp_font_public_sans_light, wp_font_public_sans_light_size, "Public Sans Light");
  f.medium = add(wp_font_public_sans_medium, wp_font_public_sans_medium_size, "Public Sans Medium");
  f.semibold = add(wp_font_public_sans_semibold, wp_font_public_sans_semibold_size, "Public Sans SemiBold");
  f.numeric = add(wp_font_plex_condensed_medium, wp_font_plex_condensed_medium_size,
                  "IBM Plex Sans Condensed Medium");
  io.FontDefault = f.regular;
}

void applyStyle(float u) {
  ImGuiStyle& s = ImGui::GetStyle();
  s = ImGuiStyle();
  s.WindowRounding = tok::kRadiusMd * u;
  s.ChildRounding = tok::kRadiusSm * u;
  s.FrameRounding = tok::kRadiusSm * u;
  s.PopupRounding = 4 * u;
  s.GrabRounding = tok::kRadiusSm * u;
  s.ScrollbarRounding = tok::kRadiusSm * u;
  s.WindowBorderSize = 1;
  s.FrameBorderSize = 1;
  s.PopupBorderSize = 1;
  s.WindowPadding = ImVec2(16 * u, 16 * u);
  s.FramePadding = ImVec2(10 * u, 5 * u);
  s.ItemSpacing = ImVec2(8 * u, 8 * u);
  s.ItemInnerSpacing = ImVec2(8 * u, 6 * u);
  s.ScrollbarSize = 10 * u;
  s.GrabMinSize = 12 * u;
  s.FontSizeBase = tok::kSecondaryPx * u;
  ImVec4* c = s.Colors;
  c[ImGuiCol_WindowBg] = ImVec4(0, 0, 0, tok::kPanelFillAlpha);
  c[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
  c[ImGuiCol_PopupBg] = ImVec4(0.02f, 0.03f, 0.06f, 0.92f);
  c[ImGuiCol_Border] = ImVec4(1, 1, 1, tok::kPanelBorderAlpha);
  c[ImGuiCol_Text] = ImVec4(1, 1, 1, 1);
  c[ImGuiCol_TextDisabled] = ImVec4(1, 1, 1, tok::kTextDisabledAlpha);
  c[ImGuiCol_FrameBg] = ImVec4(1, 1, 1, 0.08f);
  c[ImGuiCol_FrameBgHovered] = ImVec4(1, 1, 1, 0.14f);
  c[ImGuiCol_FrameBgActive] = ImVec4(1, 1, 1, 0.20f);
  c[ImGuiCol_Button] = ImVec4(1, 1, 1, 0.08f);
  c[ImGuiCol_ButtonHovered] = ImVec4(1, 1, 1, 0.14f);
  c[ImGuiCol_ButtonActive] = ImVec4(1, 1, 1, 0.22f);
  c[ImGuiCol_Header] = ImVec4(1, 1, 1, 0.14f);
  c[ImGuiCol_HeaderHovered] = ImVec4(1, 1, 1, 0.18f);
  c[ImGuiCol_HeaderActive] = ImVec4(1, 1, 1, 0.24f);
  c[ImGuiCol_SliderGrab] = ImVec4(0.373f, 0.706f, 1, 1);
  c[ImGuiCol_SliderGrabActive] = ImVec4(0.55f, 0.80f, 1, 1);
  c[ImGuiCol_CheckMark] = ImVec4(0.373f, 0.706f, 1, 1);
  c[ImGuiCol_Separator] = ImVec4(1, 1, 1, 0.14f);
  c[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0);
  c[ImGuiCol_ScrollbarGrab] = ImVec4(1, 1, 1, 0.18f);
  c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(1, 1, 1, 0.28f);
  c[ImGuiCol_ScrollbarGrabActive] = ImVec4(1, 1, 1, 0.36f);
  c[ImGuiCol_NavCursor] = ImVec4(1, 1, 1, 0.60f);
  c[ImGuiCol_TableRowBg] = ImVec4(0, 0, 0, 0);
  c[ImGuiCol_TableRowBgAlt] = ImVec4(1, 1, 1, 0.03f);
  c[ImGuiCol_TableBorderLight] = ImVec4(1, 1, 1, 0.10f);
  c[ImGuiCol_TableBorderStrong] = ImVec4(1, 1, 1, 0.18f);
  c[ImGuiCol_TextSelectedBg] = ImVec4(0.373f, 0.706f, 1, 0.35f);
}

}  // namespace wp::ui
