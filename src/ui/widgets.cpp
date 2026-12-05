#include "ui/widgets.h"

#include <imgui_internal.h>

#include <cctype>
#include <cfloat>
#include <cstring>
#include <cmath>

#include "ui/icons.h"

namespace wp::ui {

ImVec2 textSize(ImFont* font, float size, const char* text) {
  return font->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
}

void glowText(ImDrawList* dl, ImFont* font, float size, ImVec2 pos, ImU32 col, const char* text,
              float glow, bool shadow) {
  const float a = ((col >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f;
  if (shadow) {
    // #000 45%, 2 px down, 4 px blur: two offsets approximate the blur.
    const float s = U(2.0f);
    dl->AddText(font, size, ImVec2(pos.x, pos.y + s), black(0.30f * a), text);
    dl->AddText(font, size, ImVec2(pos.x + s * 0.5f, pos.y + s * 1.5f), black(0.18f * a), text);
  }
  if (glow > 0.01f) {
    // #fff 35%, 6 px blur: a ring of faint copies.
    const float r = U(1.6f);
    const ImU32 g = white(0.10f * glow * a);
    for (int i = 0; i < 8; ++i) {
      const float ang = i * 0.785398f;
      dl->AddText(font, size, ImVec2(pos.x + std::cos(ang) * r, pos.y + std::sin(ang) * r), g, text);
    }
    const float r2 = U(3.2f);
    const ImU32 g2 = white(0.05f * glow * a);
    for (int i = 0; i < 4; ++i) {
      const float ang = 0.3927f + i * 1.5708f;
      dl->AddText(font, size, ImVec2(pos.x + std::cos(ang) * r2, pos.y + std::sin(ang) * r2), g2, text);
    }
  }
  dl->AddText(font, size, pos, col, text);
}

float trackedWidth(ImFont* font, float size, const char* text, float trackingEm) {
  float w = 0;
  char buf[8];
  for (const char* p = text; *p;) {
    unsigned int c = 0;
    const int n = ImTextCharFromUtf8(&c, p, nullptr);
    if (n <= 0) break;
    std::memcpy(buf, p, static_cast<size_t>(n));
    buf[n] = 0;
    w += textSize(font, size, buf).x;
    p += n;
    if (*p) w += trackingEm * size;
  }
  return w;
}

void trackedText(ImDrawList* dl, ImFont* font, float size, ImVec2 pos, ImU32 col, const char* text,
                 float trackingEm, float glow) {
  char buf[8];
  float x = pos.x;
  for (const char* p = text; *p;) {
    unsigned int c = 0;
    const int n = ImTextCharFromUtf8(&c, p, nullptr);
    if (n <= 0) break;
    std::memcpy(buf, p, static_cast<size_t>(n));
    buf[n] = 0;
    glowText(dl, font, size, ImVec2(x, pos.y), col, buf, glow);
    x += textSize(font, size, buf).x + trackingEm * size;
    p += n;
  }
}

void panelFrame(ImDrawList* dl, ImVec2 a, ImVec2 b, float alpha) {
  const float r = U(tok::kRadiusMd);
  dl->AddRectFilled(a, b, black(tok::kPanelFillAlpha * alpha), r);
  const float gh = (b.y - a.y) * tok::kGlossHeightFraction;
  dl->AddRectFilledMultiColor(ImVec2(a.x + 1, a.y + 1), ImVec2(b.x - 1, a.y + gh),
                              white(tok::kGlossAlpha * alpha), white(tok::kGlossAlpha * alpha),
                              white(0), white(0));
  dl->AddRect(a, b, white(tok::kPanelBorderAlpha * alpha), r, 0, 1.0f);
}

bool beginPanel(const char* id, ImVec2 pos, ImVec2 size, float alpha, bool scroll) {
  ImGui::SetNextWindowPos(pos);
  ImGui::SetNextWindowSize(size);
  ImGui::SetNextWindowBgAlpha(0.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(U(30), U(24)));
  ImGuiWindowFlags f = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                       ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoResize;
  if (!scroll) f |= ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoScrollbar;
  const bool open = ImGui::Begin(id, nullptr, f);
  panelFrame(ImGui::GetWindowDrawList(), pos, ImVec2(pos.x + size.x, pos.y + size.y), alpha);
  return open;
}

void endPanel() {
  ImGui::End();
  ImGui::PopStyleVar(3);
}

namespace {
void textAtCursor(ImFont* font, float size, ImU32 col, const char* text, float glow = 0, float extraY = 0) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  glowText(dl, font, size, ImVec2(p.x, p.y + extraY), col, text, glow, glow > 0);
  const ImVec2 ts = textSize(font, size, text);
  ImGui::Dummy(ImVec2(ts.x, ts.y + extraY));
}
}  // namespace

void panelTitle(const char* text) {
  textAtCursor(theme().fonts.light, U(tok::kTitlePx), tok::kTextPrimary, text, 0.6f);
  ImGui::SetCursorPosY(ImGui::GetCursorPosY() - U(6));
}

void panelSubtitle(const char* text) {
  textAtCursor(theme().fonts.regular, U(tok::kSecondaryPx), white(tok::kTextSecondaryAlpha), text);
}

void panelCaption(const char* text) {
  std::string up(text);
  for (auto& ch : up) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
  textAtCursor(theme().fonts.regular, U(tok::kCaptionPx), white(tok::kTextSecondaryAlpha), up.c_str());
  ImGui::SetCursorPosY(ImGui::GetCursorPosY() - U(4));
}

void panelText(const char* text, float alpha, float size) {
  textAtCursor(theme().fonts.regular, U(size), white(alpha), text);
}

void panelWrapped(const char* text, float alpha) {
  ImGui::PushFont(theme().fonts.regular, U(tok::kSecondaryPx));
  ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, alpha));
  ImGui::TextWrapped("%s", text);
  ImGui::PopStyleColor();
  ImGui::PopFont();
}

void kvRow(const char* label, const char* value, bool numeric, ImU32 valueCol) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float w = ImGui::GetContentRegionAvail().x;
  const float size = U(tok::kSecondaryPx);
  dl->AddText(theme().fonts.regular, size, p, white(tok::kTextSecondaryAlpha), label);
  ImFont* vf = numeric ? theme().fonts.numeric : theme().fonts.regular;
  const float vsize = numeric ? U(tok::kNumericPx) : size;
  const ImVec2 vs = textSize(vf, vsize, value);
  const float valueX = p.x + w * 0.62f;
  // Values start at a column (as in the mockup); long ones right-align.
  const float x = (valueX + vs.x > p.x + w) ? p.x + w - vs.x : valueX;
  dl->AddText(vf, vsize, ImVec2(x, p.y + (size - vsize) * 0.5f), valueCol ? valueCol : tok::kTextPrimary,
              value);
  ImGui::Dummy(ImVec2(w, size + U(6)));  // + ItemSpacing = 29 px pitch (mockup)
}

bool togglePill(const char* id, bool* value) {
  const float w = U(36), h = U(18);
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const bool clicked = ImGui::InvisibleButton(id, ImVec2(w, h));
  if (clicked) *value = !*value;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const bool on = *value;
  const bool hov = ImGui::IsItemHovered() || ImGui::IsItemFocused();
  dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), on ? withAlpha(tok::kAccent, 0.35f) : white(0.08f), h * 0.5f);
  dl->AddRect(p, ImVec2(p.x + w, p.y + h), white(hov ? 0.6f : 0.28f), h * 0.5f, 0, 1.0f);
  const float kr = h * 0.5f - U(3);
  const ImVec2 kc(on ? p.x + w - h * 0.5f : p.x + h * 0.5f, p.y + h * 0.5f);
  if (on) dl->AddCircleFilled(kc, kr + U(3), withAlpha(tok::kAccent, 0.35f));
  dl->AddCircleFilled(kc, kr, on ? tok::kTextPrimary : white(0.55f));
  return clicked;
}

bool textButton(const char* label, const char* icon, float width) {
  const float size = U(tok::kSecondaryPx);
  ImFont* f = theme().fonts.regular;
  const ImVec2 ts = textSize(f, size, label);
  const float iconSz = icon ? U(18) : 0;
  const float padX = U(14), gap = icon ? U(8) : 0;
  const float w = width > 0 ? width : ts.x + padX * 2 + iconSz + gap;
  const float h = U(34);
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const bool clicked = ImGui::InvisibleButton(label, ImVec2(w, h));
  const bool hov = ImGui::IsItemHovered() || ImGui::IsItemFocused();
  const bool act = ImGui::IsItemActive();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float r = U(tok::kRadiusSm);
  if (hov) dl->AddRect(ImVec2(p.x - 2, p.y - 2), ImVec2(p.x + w + 2, p.y + h + 2), white(0.10f), r + 2, 0, 3.0f);
  dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), white(act ? 0.22f : (hov ? 0.14f : 0.08f)), r);
  dl->AddRect(p, ImVec2(p.x + w, p.y + h), white(hov ? 0.60f : 0.22f), r, 0, 1.0f);
  const float contentW = iconSz + gap + ts.x;
  float x = p.x + (w - contentW) * 0.5f;
  if (icon) {
    icons().draw(dl, icon, ImVec2(x + iconSz * 0.5f, p.y + h * 0.5f), iconSz, white(0.9f));
    x += iconSz + gap;
  }
  dl->AddText(f, size, ImVec2(x, p.y + (h - ts.y) * 0.5f), tok::kTextPrimary, label);
  return clicked;
}

void drawQr(ImDrawList* dl, const QrMatrix& qr, ImVec2 tl, float plate) {
  const float r = U(tok::kRadiusMd);
  // Soft glow around the plate.
  for (int i = 3; i >= 1; --i) {
    const float g = U(2.5f) * i;
    dl->AddRectFilled(ImVec2(tl.x - g, tl.y - g), ImVec2(tl.x + plate + g, tl.y + plate + g),
                      white(0.035f), r + g);
  }
  dl->AddRectFilled(tl, ImVec2(tl.x + plate, tl.y + plate), tok::kQrPlateColor, r);
  if (qr.size <= 0) return;
  const int quiet = 2;
  const float cell = std::floor(plate / (qr.size + 2 * quiet) * 4.0f) / 4.0f;
  const float total = cell * qr.size;
  const float ox = std::floor(tl.x + (plate - total) * 0.5f);
  const float oy = std::floor(tl.y + (plate - total) * 0.5f);
  for (int y = 0; y < qr.size; ++y) {
    int x = 0;
    while (x < qr.size) {
      if (!qr.at(x, y)) {
        ++x;
        continue;
      }
      int x1 = x;
      while (x1 < qr.size && qr.at(x1, y)) ++x1;
      dl->AddRectFilled(ImVec2(ox + x * cell, oy + y * cell), ImVec2(ox + x1 * cell, oy + (y + 1) * cell),
                        tok::kQrInk);
      x = x1;
    }
  }
}

void busyDots(ImDrawList* dl, ImVec2 c, float t, float r) {
  for (int i = 0; i < 3; ++i) {
    const float phase = std::fmod(t * 1.4f - i * 0.22f, 1.0f);
    const float a = 0.35f + 0.65f * std::max(0.0f, std::sin(phase * 3.14159f));
    dl->AddCircleFilled(ImVec2(c.x + r + i * r * 3.0f, c.y), r, white(a));
  }
}

}  // namespace wp::ui
