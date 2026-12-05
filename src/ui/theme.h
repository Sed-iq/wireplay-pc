// Wireplay PC theme: every colour, font, size and duration of the UI lives
// here, taken from design/tokens.json (v1.0.0). Swap values in theme.cpp to
// restyle the app.
#pragma once

#include <imgui.h>

#include <string>
#include <vector>

namespace wp::ui {

struct Rgb {
  float r = 0, g = 0, b = 0;
};

// A theme hue: gradient top/bottom and the ribbon tint (tokens.themes).
struct HuePreset {
  const char* id;
  const char* name;
  Rgb top, bottom, wave;
};

const std::vector<HuePreset>& huePresets();  // blue (default), teal, violet, amber, ...
// Resolves a config id ("blue", ..., "month") to colours; unknown -> blue.
HuePreset resolveHue(const std::string& id);
constexpr const char* kMonthHueId = "month";

struct Fonts {
  ImFont* light = nullptr;     // Public Sans Light 300
  ImFont* regular = nullptr;   // Public Sans Regular 400
  ImFont* medium = nullptr;    // Public Sans Medium 500
  ImFont* semibold = nullptr;  // Public Sans SemiBold 600
  ImFont* numeric = nullptr;   // IBM Plex Sans Condensed Medium 500
};

enum class Easing { Linear, OutQuad, OutCubic, OutCirc, InCubic };
float ease(Easing e, float t);  // t in 0..1, cubic-bezier curves from tokens

namespace tok {
// Colours (tokens.color).
constexpr ImU32 kTextPrimary = IM_COL32(255, 255, 255, 255);
constexpr float kTextSecondaryAlpha = 0.60f;
constexpr float kTextDisabledAlpha = 0.35f;
constexpr float kGlowAlpha = 0.35f;
constexpr float kShadowAlpha = 0.45f;
constexpr float kPanelFillAlpha = 0.62f;
constexpr float kPanelBorderAlpha = 0.22f;
constexpr float kGlossAlpha = 0.10f;
constexpr float kGlossHeightFraction = 0.35f;
constexpr float kSelectionFillAlpha = 0.14f;
constexpr float kSelectionBorderAlpha = 0.60f;
constexpr ImU32 kAccent = IM_COL32(0x5f, 0xb4, 0xff, 255);
constexpr ImU32 kOk = IM_COL32(0x6b, 0xe0, 0x8a, 255);
constexpr ImU32 kDanger = IM_COL32(0xff, 0x5a, 0x5a, 255);
constexpr ImU32 kWarning = IM_COL32(0xff, 0xc8, 0x57, 255);
constexpr ImU32 kQrInk = IM_COL32(0x0b, 0x1f, 0x4a, 255);  // brand.logoNavy
constexpr ImU32 kQrPlateColor = IM_COL32(0xf4, 0xf6, 0xfa, 255);
// Face colours (Wireplay's own palette).
constexpr ImU32 kSonyTriangle = IM_COL32(0x3a, 0xd6, 0xa5, 255);
constexpr ImU32 kSonyCircle = IM_COL32(0xff, 0x5c, 0x6c, 255);
constexpr ImU32 kSonyCross = IM_COL32(0x6f, 0xa8, 0xff, 255);
constexpr ImU32 kSonySquare = IM_COL32(0xf2, 0x9a, 0xd8, 255);
constexpr ImU32 kXboxA = IM_COL32(0x5d, 0xc2, 0x1e, 255);
constexpr ImU32 kXboxB = IM_COL32(0xe3, 0x26, 0x2f, 255);
constexpr ImU32 kXboxX = IM_COL32(0x2a, 0x78, 0xe4, 255);
constexpr ImU32 kXboxY = IM_COL32(0xf2, 0xc4, 0x0f, 255);
// Controller skin.
constexpr float kDiscFillAlpha = 0.35f;
constexpr float kDiscOutlineAlpha = 0.28f;
constexpr float kDiscGlossAlpha = 0.16f;
constexpr float kPressedFillAlpha = 0.22f;
constexpr float kPressedOutlineAlpha = 0.80f;
constexpr float kPressedGlowAlpha = 0.35f;

// Type scale, px at u = 1 (tokens.type.scale).
constexpr float kDisplayPx = 40, kTitlePx = 28, kCategoryLabelPx = 20, kItemPx = 22;
constexpr float kSecondaryPx = 15, kCaptionPx = 13, kNumericPx = 16, kNumericLargePx = 20;
constexpr float kPinPx = 46, kHudPx = 14;
constexpr float kPinTrackingEm = 0.04f;

// Layout, px at u = 1 on the 1280x720 reference (tokens.layout.pc).
constexpr float kRefW = 1280, kRefH = 720;
constexpr float kRowY = 216, kSelectedX = 346;
constexpr float kIconSelected = 72, kIconPassive = 52;
constexpr float kCategoryPitch = 128, kCategoryExtraGap = 16, kCategoryLabelOffset = 44;
constexpr float kFirstItemY = 316, kItemPitch = 46, kSelectedItemExtra = 10;
constexpr float kItemIconSelected = 44, kItemIconPassive = 34, kItemTextOffset = 36;
constexpr float kValueRight = 868;
constexpr float kInfoRight = 24, kInfoTop = 20;
constexpr float kPromptLeft = 64, kPromptBottom = 34, kPromptCircle = 24;
constexpr float kConnectPanelX = 716, kConnectPanelY = 296, kConnectPanelW = 512, kConnectPanelH = 360;
constexpr float kQrPlate = 232;
constexpr float kPlayerPanelX = 900, kPlayerPanelY = 150, kPlayerPanelW = 328, kPlayerPanelH = 392;
constexpr float kOptionsPanelWidthFraction = 0.30f;
constexpr float kRadiusSm = 3, kRadiusMd = 6, kRadiusLg = 10;

// Opacity / scale rules.
constexpr float kUnselectedScale = 0.72f;
constexpr float kUnselectedOpacity = 0.60f;
constexpr float kDisabledOpacity = 0.35f;

// Motion (tokens.motion.durationMs), seconds.
constexpr float kFast = 0.150f, kNormal = 0.240f, kSlow = 0.400f;
constexpr float kItemScroll = 0.180f, kCategorySlide = 0.240f, kIconScale = 0.200f;
constexpr float kLabelFade = 0.120f, kLabelFadeDelay = 0.080f;
constexpr float kPanelIn = 0.280f, kPanelOut = 0.200f, kDialogIn = 0.180f;
constexpr float kToastStay = 3.5f;
constexpr float kWaveCycle = 30.0f;

// Wave intensity (tokens.wave.intensity).
constexpr float kWaveIntensityMenu = 1.0f;
}  // namespace tok

// Runtime theme state.
struct Theme {
  float u = 1.0f;  // window height / 720, clamped 0.8..2.0
  Fonts fonts;
  HuePreset hue{};
};

Theme& theme();
inline float U(float px) { return px * theme().u; }

// Loads the embedded fonts into the ImGui atlas (once).
void loadFonts();
// Applies ImGuiStyle (INTEGRATION.md B4) for the current u.
void applyStyle(float u);

inline ImU32 white(float a) { return IM_COL32(255, 255, 255, static_cast<int>(a * 255.0f + 0.5f)); }
inline ImU32 black(float a) { return IM_COL32(0, 0, 0, static_cast<int>(a * 255.0f + 0.5f)); }
ImU32 withAlpha(ImU32 c, float alphaMul);

}  // namespace wp::ui
