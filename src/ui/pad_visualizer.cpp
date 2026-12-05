#include "ui/pad_visualizer.h"

#include <algorithm>
#include <cmath>

#include "ui/theme.h"
#include "ui/widgets.h"

namespace wp::ui {

namespace btn = proto::btn;

namespace {

struct Canvas {
  ImDrawList* dl;
  ImVec2 o;
  float k;  // px per virtual unit (canvas is 300 x 150)
  float a;  // global alpha
  ImVec2 p(float x, float y) const { return ImVec2(o.x + x * k, o.y + y * k); }
  float s(float v) const { return v * k; }
  ImU32 w(float alpha) const { return white(alpha * a); }
};

void glossyDisc(const Canvas& c, ImVec2 ctr, float r, bool pressed, ImU32 glowCol) {
  if (pressed) {
    for (int i = 3; i >= 1; --i)
      c.dl->AddCircleFilled(ctr, r + c.s(1.6f) * i, withAlpha(glowCol, tok::kPressedGlowAlpha * c.a / (i + 1)));
  }
  c.dl->AddCircleFilled(ctr, r, pressed ? c.w(tok::kPressedFillAlpha) : black(tok::kDiscFillAlpha * c.a));
  // Gloss over the top half.
  c.dl->PathArcTo(ctr, r - 1, 3.14159f * 1.08f, 3.14159f * 1.92f, 16);
  c.dl->PathFillConvex(c.w(pressed ? 0.10f : tok::kDiscGlossAlpha * 0.6f));
  c.dl->AddCircle(ctr, r, c.w(pressed ? tok::kPressedOutlineAlpha : tok::kDiscOutlineAlpha), 32, c.s(1.0f));
}

void pill(const Canvas& c, ImVec2 a, ImVec2 b, bool pressed, const char* label) {
  const float r = (b.y - a.y) * 0.5f;
  if (pressed) c.dl->AddRect(ImVec2(a.x - 2, a.y - 2), ImVec2(b.x + 2, b.y + 2), c.w(0.15f), r + 2, 0, 3);
  c.dl->AddRectFilled(a, b, pressed ? c.w(tok::kPressedFillAlpha) : black(tok::kDiscFillAlpha * c.a), r);
  c.dl->AddRect(a, b, c.w(pressed ? tok::kPressedOutlineAlpha : tok::kDiscOutlineAlpha), r, 0, c.s(1.0f));
  if (label) {
    const float fs = c.s(9.0f);
    const ImVec2 ts = textSize(theme().fonts.medium, fs, label);
    c.dl->AddText(theme().fonts.medium, fs, ImVec2((a.x + b.x - ts.x) * 0.5f, (a.y + b.y - ts.y) * 0.5f),
                  c.w(pressed ? 1.0f : 0.7f), label);
  }
}

void triggerBar(const Canvas& c, ImVec2 a, ImVec2 b, uint8_t value, const char* label) {
  const float r = (b.y - a.y) * 0.5f;
  c.dl->AddRectFilled(a, b, black(tok::kDiscFillAlpha * c.a), r);
  const float fill = value / 255.0f;
  if (fill > 0.01f) {
    c.dl->AddRectFilled(a, ImVec2(a.x + (b.x - a.x) * fill, b.y), withAlpha(tok::kAccent, (0.45f + 0.5f * fill) * c.a), r);
  }
  c.dl->AddRect(a, b, c.w(tok::kDiscOutlineAlpha), r, 0, c.s(1.0f));
  const float fs = c.s(8.5f);
  const ImVec2 ts = textSize(theme().fonts.medium, fs, label);
  c.dl->AddText(theme().fonts.medium, fs, ImVec2((a.x + b.x - ts.x) * 0.5f, (a.y + b.y - ts.y) * 0.5f),
                c.w(0.85f), label);
}

void stick(const Canvas& c, ImVec2 ctr, int16_t x, int16_t y, bool click) {
  const float base = c.s(19), knob = c.s(10.5f);
  c.dl->AddCircleFilled(ctr, base, black(0.45f * c.a));
  c.dl->AddCircle(ctr, base, c.w(tok::kDiscOutlineAlpha), 32, c.s(1.0f));
  c.dl->AddCircle(ctr, base * 0.55f, c.w(0.08f), 24, c.s(1.0f));
  const float travel = base - knob * 0.55f;
  const ImVec2 kc(ctr.x + x / 32768.0f * travel, ctr.y + y / 32768.0f * travel);
  if (click) c.dl->AddCircleFilled(kc, knob + c.s(3), withAlpha(tok::kAccent, 0.35f * c.a));
  c.dl->AddCircleFilled(kc, knob, c.w(click ? 0.35f : 0.14f));
  c.dl->AddCircle(kc, knob, c.w(click ? 0.85f : 0.5f), 32, c.s(1.0f));
  c.dl->AddCircle(kc, knob * 0.6f, c.w(0.18f), 24, c.s(1.0f));
}

void dpad(const Canvas& c, ImVec2 ctr, uint32_t b) {
  const float arm = c.s(9), len = c.s(17);
  const ImU32 fill = black(tok::kDiscFillAlpha * c.a);
  // Cross plate.
  c.dl->AddRectFilled(ImVec2(ctr.x - arm, ctr.y - len), ImVec2(ctr.x + arm, ctr.y + len), fill, c.s(3));
  c.dl->AddRectFilled(ImVec2(ctr.x - len, ctr.y - arm), ImVec2(ctr.x + len, ctr.y + arm), fill, c.s(3));
  c.dl->AddRect(ImVec2(ctr.x - arm, ctr.y - len), ImVec2(ctr.x + arm, ctr.y + len), c.w(tok::kDiscOutlineAlpha), c.s(3), 0, c.s(1));
  c.dl->AddRect(ImVec2(ctr.x - len, ctr.y - arm), ImVec2(ctr.x + len, ctr.y + arm), c.w(tok::kDiscOutlineAlpha), c.s(3), 0, c.s(1));
  struct Dir {
    uint32_t bit;
    float dx, dy;
  } dirs[4] = {{btn::DpadUp, 0, -1}, {btn::DpadDown, 0, 1}, {btn::DpadLeft, -1, 0}, {btn::DpadRight, 1, 0}};
  for (const Dir& d : dirs) {
    const bool on = (b & d.bit) != 0;
    const ImVec2 tip(ctr.x + d.dx * c.s(14), ctr.y + d.dy * c.s(14));
    const ImVec2 base(ctr.x + d.dx * c.s(8), ctr.y + d.dy * c.s(8));
    const float hw = c.s(4);
    const ImVec2 p1(base.x + d.dy * hw, base.y + d.dx * hw), p2(base.x - d.dy * hw, base.y - d.dx * hw);
    if (on) c.dl->AddCircleFilled(ImVec2((tip.x + base.x) * 0.5f, (tip.y + base.y) * 0.5f), c.s(7), c.w(0.18f));
    c.dl->AddTriangleFilled(tip, p1, p2, c.w(on ? 0.95f : 0.55f));
  }
}

void faceGlyph(const Canvas& c, ImVec2 ctr, int which, PadType type, bool on) {
  // which: 0 south, 1 east, 2 west, 3 north
  if (type == PadType::DS4) {
    const ImU32 cols[4] = {tok::kSonyCross, tok::kSonyCircle, tok::kSonySquare, tok::kSonyTriangle};
    const ImU32 col = withAlpha(cols[which], c.a * (on ? 1.0f : 0.85f));
    const float r = c.s(4.6f), t = c.s(1.6f);
    switch (which) {
      case 0:
        c.dl->AddLine(ImVec2(ctr.x - r, ctr.y - r), ImVec2(ctr.x + r, ctr.y + r), col, t);
        c.dl->AddLine(ImVec2(ctr.x - r, ctr.y + r), ImVec2(ctr.x + r, ctr.y - r), col, t);
        break;
      case 1:
        c.dl->AddCircle(ctr, r, col, 24, t);
        break;
      case 2:
        c.dl->AddRect(ImVec2(ctr.x - r * 0.9f, ctr.y - r * 0.9f), ImVec2(ctr.x + r * 0.9f, ctr.y + r * 0.9f), col, 0, 0, t);
        break;
      default:
        c.dl->AddTriangle(ImVec2(ctr.x, ctr.y - r * 1.05f), ImVec2(ctr.x + r, ctr.y + r * 0.75f),
                          ImVec2(ctr.x - r, ctr.y + r * 0.75f), col, t);
        break;
    }
  } else {
    const char* letters[4] = {"A", "B", "X", "Y"};
    const ImU32 cols[4] = {tok::kXboxA, tok::kXboxB, tok::kXboxX, tok::kXboxY};
    const float fs = c.s(11);
    const ImVec2 ts = textSize(theme().fonts.semibold, fs, letters[which]);
    c.dl->AddText(theme().fonts.semibold, fs, ImVec2(ctr.x - ts.x * 0.5f, ctr.y - ts.y * 0.5f),
                  withAlpha(cols[which], c.a * (on ? 1.0f : 0.9f)), letters[which]);
  }
}

void faces(const Canvas& c, ImVec2 ctr, uint32_t b, PadType type) {
  const float off = c.s(17), r = c.s(9.5f);
  // Physical positions: south, east, west, north.
  const ImVec2 pos[4] = {ImVec2(ctr.x, ctr.y + off), ImVec2(ctr.x + off, ctr.y), ImVec2(ctr.x - off, ctr.y),
                         ImVec2(ctr.x, ctr.y - off)};
  const uint32_t bits[4] = {btn::South, btn::East, btn::West, btn::North};
  const ImU32 sony[4] = {tok::kSonyCross, tok::kSonyCircle, tok::kSonySquare, tok::kSonyTriangle};
  const ImU32 xbox[4] = {tok::kXboxA, tok::kXboxB, tok::kXboxX, tok::kXboxY};
  for (int i = 0; i < 4; ++i) {
    const bool on = (b & bits[i]) != 0;
    glossyDisc(c, pos[i], r, on, type == PadType::DS4 ? sony[i] : xbox[i]);
    faceGlyph(c, pos[i], i, type, on);
  }
}

}  // namespace

void drawPadVisualizer(ImDrawList* dl, ImVec2 pos, ImVec2 size, const PadState& s, PadType type,
                       float alpha) {
  const float k = std::min(size.x / 300.0f, size.y / 150.0f);
  const ImVec2 o(pos.x + (size.x - 300 * k) * 0.5f, pos.y + (size.y - 150 * k) * 0.5f);
  Canvas c{dl, o, k, alpha};
  const uint32_t b = s.buttons;
  const bool ds4 = type == PadType::DS4;

  // Triggers (analog bars) and bumpers.
  triggerBar(c, c.p(14, 2), c.p(84, 15), padconv::trigger(s.l2, b & btn::L2), ds4 ? "L2" : "LT");
  triggerBar(c, c.p(216, 2), c.p(286, 15), padconv::trigger(s.r2, b & btn::R2), ds4 ? "R2" : "RT");
  pill(c, c.p(14, 20), c.p(84, 34), b & btn::L1, ds4 ? "L1" : "LB");
  pill(c, c.p(216, 20), c.p(286, 34), b & btn::R1, ds4 ? "R1" : "RB");

  if (ds4) {
    // Touchpad strip with live touch points; clicking lights it up.
    const ImVec2 ta = c.p(104, 4), tb = c.p(196, 46);
    const bool click = b & btn::Touchpad;
    dl->AddRectFilled(ta, tb, click ? c.w(0.18f) : black(0.30f * alpha), c.s(5));
    dl->AddRect(ta, tb, c.w(click ? 0.8f : 0.24f), c.s(5), 0, c.s(1));
    for (const TouchPoint& t : s.touch) {
      if (!t.active) continue;
      const ImVec2 tp(ta.x + (tb.x - ta.x) * (t.x / 1919.0f), ta.y + (tb.y - ta.y) * (t.y / 941.0f));
      dl->AddCircleFilled(tp, c.s(5), withAlpha(tok::kAccent, 0.35f * alpha));
      dl->AddCircleFilled(tp, c.s(2.5f), c.w(0.95f));
    }
    pill(c, c.p(80, 50), c.p(98, 59), b & btn::Select, nullptr);
    pill(c, c.p(202, 50), c.p(220, 59), b & btn::Start, nullptr);
    glossyDisc(c, c.p(150, 66), c.s(8), b & btn::Home, tok::kAccent);
    dpad(c, c.p(55, 80), b);
    faces(c, c.p(245, 80), b, type);
    stick(c, c.p(108, 118), s.lx, s.ly, b & btn::L3);
    stick(c, c.p(192, 118), s.rx, s.ry, b & btn::R3);
    if (s.motionValid) {
      // Gyro indicator: a small arc that follows the yaw rate.
      const float yaw = std::max(-1.0f, std::min(1.0f, s.gyro[1] / (16.0f * 360.0f)));
      const ImVec2 g = c.p(150, 98);
      dl->PathArcTo(g, c.s(7), -1.5708f, -1.5708f + yaw * 3.0f, 16);
      dl->PathStroke(withAlpha(tok::kAccent, 0.9f * alpha), 0, c.s(1.6f));
      dl->AddCircleFilled(g, c.s(1.5f), c.w(0.6f));
    }
  } else {
    glossyDisc(c, c.p(150, 28), c.s(9), b & btn::Home, tok::kXboxA);
    pill(c, c.p(118, 56), c.p(136, 65), b & (btn::Select | btn::Touchpad), nullptr);
    pill(c, c.p(164, 56), c.p(182, 65), b & btn::Start, nullptr);
    stick(c, c.p(55, 80), s.lx, s.ly, b & btn::L3);
    dpad(c, c.p(108, 118), b);
    stick(c, c.p(192, 118), s.rx, s.ry, b & btn::R3);
    faces(c, c.p(245, 80), b, type);
  }
}

}  // namespace wp::ui
