#include "ui/xmb.h"

#include <algorithm>
#include <cmath>
#include <ctime>

#include "ui/icons.h"
#include "ui/widgets.h"

namespace wp::ui {

namespace {

constexpr float kAboveFirstY = 154;  // first item above the row (ref px)

float clamp01(float v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }
float lerp(float a, float b, float t) { return a + (b - a) * t; }

// Vertical centre (ref px) of an item `d` positions after the selected one.
float itemY(float d) {
  using namespace tok;
  if (d >= 0) return kFirstItemY + d * kItemPitch + std::min(d, 1.0f) * kSelectedItemExtra;
  const float a = -d;
  if (a <= 1) return lerp(kFirstItemY, kAboveFirstY, a);
  return kAboveFirstY - (a - 1) * kItemPitch;
}

struct Hit {
  ImVec2 a, b;
  int kind;  // 0 category, 1 item, 2 prompt
  int index;
};
std::vector<Hit> g_hits;

bool contains(const Hit& h, ImVec2 p) { return p.x >= h.a.x && p.x < h.b.x && p.y >= h.a.y && p.y < h.b.y; }

}  // namespace

int& Xmb::selectedItem(const XmbCategory& c) { return itemSel_[c.id]; }

void Xmb::selectCategory(const std::string& id) { pendingCat_ = id; }

void Xmb::toast(const std::string& text, const std::string& icon, ImU32 color) {
  // One toast at a time; later ones wait their turn (they start when shown).
  toasts_.push_back(Toast{text, icon, color ? color : tok::kTextPrimary, toasts_.empty() ? now_ : -1.0f});
  if (toasts_.size() > 4) toasts_.erase(toasts_.begin() + 1);
}

void Xmb::enterPanel() {
  mode_ = Mode::Panel;
  focusPanelNext_ = true;
  ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
}

void Xmb::leavePanel() {
  mode_ = Mode::Menu;
  ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;
  ImGui::SetWindowFocus(nullptr);
}

void Xmb::openOptions(XmbItem& item, float now) {
  if (item.choices.empty()) return;
  mode_ = Mode::Options;
  optVisible_ = true;
  optOpenedAt_ = now;
  optSel_ = std::max(0, std::min(item.choice, static_cast<int>(item.choices.size()) - 1));
  optItemId_ = item.id;
}

void Xmb::activate(XmbItem& item, float now) {
  if (item.disabled) return;
  switch (item.kind) {
    case ItemKind::Action:
    case ItemKind::Toggle:
      if (item.onActivate) item.onActivate();
      break;
    case ItemKind::Choice:
      openOptions(item, now);
      break;
    case ItemKind::Panel:
    case ItemKind::Info:
      if (item.onActivate) item.onActivate();
      if (item.hasPanel() && item.panel.interactive) enterPanel();
      break;
  }
}

void Xmb::back(float now) {
  if (mode_ == Mode::Options) {
    mode_ = Mode::Menu;
    optVisible_ = false;
    optClosedAt_ = now;
  } else if (mode_ == Mode::Panel) {
    leavePanel();
  }
}

void Xmb::handleInput(std::vector<XmbCategory>& cats, float now) {
  ImGuiIO& io = ImGui::GetIO();
  const bool typing = io.WantTextInput;
  auto key = [&](ImGuiKey k) { return !typing && ImGui::IsKeyPressed(k, true); };
  XmbCategory& c = cats[static_cast<size_t>(cat_)];
  int& si = selectedItem(c);
  const int count = static_cast<int>(c.items.size());
  si = count ? std::max(0, std::min(si, count - 1)) : 0;

  if (mode_ == Mode::Options) {
    XmbItem* it = nullptr;
    for (auto& i : c.items)
      if (i.id == optItemId_) it = &i;
    if (!it) {
      back(now);
      return;
    }
    const int n = static_cast<int>(it->choices.size());
    if (key(ImGuiKey_UpArrow)) optSel_ = std::max(0, optSel_ - 1);
    if (key(ImGuiKey_DownArrow)) optSel_ = std::min(n - 1, optSel_ + 1);
    if (key(ImGuiKey_Enter) || key(ImGuiKey_KeypadEnter)) {
      if (it->onChoose) it->onChoose(optSel_);
      back(now);
    }
    if (key(ImGuiKey_Escape) || key(ImGuiKey_Backspace) || key(ImGuiKey_LeftArrow)) back(now);
    return;
  }
  if (mode_ == Mode::Panel) {
    if ((ImGui::IsKeyPressed(ImGuiKey_Escape) && !ImGui::IsAnyItemActive()) ||
        (key(ImGuiKey_Backspace) && !ImGui::IsAnyItemActive()))
      leavePanel();
    return;
  }
  if (key(ImGuiKey_LeftArrow) && cat_ > 0) {
    --cat_;
    catChangedAt_ = now;
  }
  if (key(ImGuiKey_RightArrow) && cat_ + 1 < static_cast<int>(cats.size())) {
    ++cat_;
    catChangedAt_ = now;
  }
  XmbCategory& cc = cats[static_cast<size_t>(cat_)];
  int& s2 = selectedItem(cc);
  const int n2 = static_cast<int>(cc.items.size());
  if (key(ImGuiKey_UpArrow)) s2 = std::max(0, s2 - 1);
  if (key(ImGuiKey_DownArrow)) s2 = std::min(std::max(0, n2 - 1), s2 + 1);
  if (key(ImGuiKey_PageUp)) s2 = 0;
  if (key(ImGuiKey_PageDown)) s2 = std::max(0, n2 - 1);
  if (n2 > 0) {
    s2 = std::max(0, std::min(s2, n2 - 1));
    XmbItem& it = cc.items[static_cast<size_t>(s2)];
    if (key(ImGuiKey_Enter) || key(ImGuiKey_KeypadEnter) || key(ImGuiKey_Space)) activate(it, now);
    if (key(ImGuiKey_Tab) && it.kind == ItemKind::Choice) openOptions(it, now);
  }
  if (!io.WantCaptureMouse && io.MouseWheel != 0 && n2 > 0) {
    wheelAcc_ += io.MouseWheel;
    while (wheelAcc_ >= 1) {
      s2 = std::max(0, s2 - 1);
      wheelAcc_ -= 1;
    }
    while (wheelAcc_ <= -1) {
      s2 = std::min(n2 - 1, s2 + 1);
      wheelAcc_ += 1;
    }
  }
}

void Xmb::frame(std::vector<XmbCategory>& cats, const XmbStatus& status, float now) {
  now_ = now;
  if (cats.empty()) return;
  if (!pendingCat_.empty()) {
    for (size_t i = 0; i < cats.size(); ++i)
      if (cats[i].id == pendingCat_) {
        cat_ = static_cast<int>(i);
        catChangedAt_ = now;
      }
    pendingCat_.clear();
  }
  cat_ = std::max(0, std::min(cat_, static_cast<int>(cats.size()) - 1));
  const int prevCat = cat_;
  handleInput(cats, now);
  if (cat_ != prevCat && mode_ != Mode::Menu) back(now);
  curCatId_ = cats[static_cast<size_t>(cat_)].id;

  ImGuiIO& io = ImGui::GetIO();
  const float W = io.DisplaySize.x, u = theme().u;
  XmbCategory& cur = cats[static_cast<size_t>(cat_)];
  int& si = selectedItem(cur);
  si = cur.items.empty() ? 0 : std::max(0, std::min(si, static_cast<int>(cur.items.size()) - 1));
  XmbItem* sel = cur.items.empty() ? nullptr : &cur.items[static_cast<size_t>(si)];

  // Retarget the animations (never queue, start from the current value).
  catAnim_.dur = tok::kCategorySlide;
  catAnim_.e = Easing::OutCubic;
  catAnim_.retarget(static_cast<float>(cat_), now);
  Anim& ia = itemAnim_[cur.id];
  ia.dur = tok::kItemScroll;
  ia.e = Easing::OutQuad;
  ia.retarget(static_cast<float>(si), now);

  float valueRight = tok::kValueRight * u;
  if (sel && sel->hasPanel()) {
    const float px = W - (tok::kRefW - sel->panel.x) * u;
    valueRight = std::min(valueRight, px - 26 * u);
  }

  ImGui::SetNextWindowPos(ImVec2(0, 0));
  ImGui::SetNextWindowSize(io.DisplaySize);
  ImGui::Begin("##xmb", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground |
                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoInputs |
                   ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoFocusOnAppearing);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  g_hits.clear();
  drawCategories(dl, cats, now);
  drawItems(dl, cats, now, valueRight);
  drawInfo(dl, status);
  drawPrompts(dl, sel, now);
  drawToasts(dl, now);
  ImGui::End();

  // Mouse clicks on the cross (not over a panel).
  if (!io.WantCaptureMouse && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && mode_ != Mode::Options) {
    const ImVec2 m = io.MousePos;
    for (const Hit& h : g_hits) {
      if (!contains(h, m)) continue;
      if (h.kind == 0 && h.index != cat_) {
        if (mode_ == Mode::Panel) leavePanel();
        cat_ = h.index;
        catChangedAt_ = now;
      } else if (h.kind == 1) {
        if (mode_ == Mode::Panel) leavePanel();
        if (h.index != si) {
          si = h.index;
        } else if (sel) {
          activate(*sel, now);
        }
      } else if (h.kind == 2) {
        if (h.index == 0 && sel) activate(*sel, now);
        if (h.index == 1) back(now);
        if (h.index == 2 && sel && sel->kind == ItemKind::Choice) openOptions(*sel, now);
      }
      break;
    }
  } else if (!io.WantCaptureMouse && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
    back(now);
  }

  if (sel && sel->hasPanel()) drawPanel(*sel, now);
  else panelKey_.clear();
  drawOptions(cats, now);
}

void Xmb::drawCategories(ImDrawList* dl, const std::vector<XmbCategory>& cats, float now) {
  const float u = theme().u;
  const float cf = catAnim_.value(now);
  const float y = tok::kRowY * u;
  for (size_t i = 0; i < cats.size(); ++i) {
    const float d = static_cast<float>(i) - cf;
    const float ad = std::min(std::fabs(d), 1.0f);
    const float x = (tok::kSelectedX + d * tok::kCategoryPitch +
                     std::max(-1.0f, std::min(1.0f, d)) * tok::kCategoryExtraGap) * u;
    const float size = lerp(tok::kIconSelected, tok::kIconSelected * tok::kUnselectedScale, ad) * u;
    const float alpha = lerp(1.0f, tok::kUnselectedOpacity, ad);
    icons().drawGlow(dl, cats[i].icon, ImVec2(x, y), size, white(alpha), 1.0f - ad);
    g_hits.push_back(Hit{ImVec2(x - 52 * u, y - 46 * u), ImVec2(x + 52 * u, y + 46 * u), 0, static_cast<int>(i)});
  }
  // Selected label: fades in once the slide has settled.
  const float settle = clamp01((now - catChangedAt_ - tok::kLabelFadeDelay) / tok::kLabelFade);
  const float near = 1.0f - clamp01(std::fabs(cf - cat_) * 3.0f);
  const float a = std::min(settle, near);
  if (a > 0.01f) {
    const char* label = cats[static_cast<size_t>(cat_)].label.c_str();
    const float size = tok::kCategoryLabelPx * u;
    const ImVec2 ts = textSize(theme().fonts.regular, size, label);
    // Matches mockups/pc-*.png: the label's centre sits 56 px under the row.
    glowText(dl, theme().fonts.regular, size,
             ImVec2(tok::kSelectedX * u - ts.x * 0.5f, (tok::kRowY + tok::kCategoryLabelOffset + 12) * u - ts.y * 0.5f),
             white(a), label, a);
  }
}

void Xmb::drawItems(ImDrawList* dl, std::vector<XmbCategory>& cats, float now, float valueRight) {
  const float u = theme().u;
  XmbCategory& c = cats[static_cast<size_t>(cat_)];
  const float itf = itemAnim_[c.id].value(now);
  const float colAlpha = clamp01((now - catChangedAt_) / tok::kFast);
  const Fonts& f = theme().fonts;
  for (size_t j = 0; j < c.items.size(); ++j) {
    XmbItem& it = c.items[j];
    const float d = static_cast<float>(j) - itf;
    const float s = 1.0f - std::min(std::fabs(d), 1.0f);  // selection weight
    const float yRef = itemY(d);
    const float y = yRef * u;
    if (y < -40 * u || y > ImGui::GetIO().DisplaySize.y + 40 * u) continue;
    float alpha = colAlpha * lerp(tok::kUnselectedOpacity, 1.0f, s);
    if (d < -0.5f) alpha *= 0.8f * clamp01((yRef - 20) / 60.0f);
    if (it.disabled) alpha *= tok::kDisabledOpacity / tok::kUnselectedOpacity;
    if (alpha <= 0.01f) continue;
    const float x = tok::kSelectedX * u;
    const float iconSize = lerp(tok::kItemIconPassive, tok::kItemIconSelected, s) * u;
    icons().drawGlow(dl, it.icon, ImVec2(x, y), iconSize, white(alpha), s * colAlpha);

    const float size = tok::kItemPx * u;
    ImFont* font = s > 0.5f ? f.regular : f.light;
    const ImVec2 ts = textSize(font, size, it.label.c_str());
    const bool twoLines = !it.secondary.empty();
    const float labelCy = y - (twoLines ? 10 * u * s : 0);
    const float tx = (tok::kSelectedX + tok::kItemTextOffset) * u;
    glowText(dl, font, size, ImVec2(tx, labelCy - ts.y * 0.5f), white(alpha), it.label.c_str(), s * colAlpha);
    if (twoLines && s > 0.05f) {
      const float ss = tok::kSecondaryPx * u;
      const ImVec2 st = textSize(f.regular, ss, it.secondary.c_str());
      dl->AddText(f.regular, ss, ImVec2(tx, y + 13 * u * s - st.y * 0.5f),
                  white(tok::kTextSecondaryAlpha * s * colAlpha), it.secondary.c_str());
    }
    if (!it.value.empty()) {
      ImFont* vf = it.valueNumeric ? f.numeric : f.regular;
      const float vs = (it.valueNumeric ? tok::kNumericPx : tok::kSecondaryPx) * u;
      const ImVec2 vt = textSize(vf, vs, it.value.c_str());
      const ImU32 vc = it.valueColor ? withAlpha(it.valueColor, colAlpha * lerp(0.75f, 1.0f, s))
                                     : white(tok::kTextSecondaryAlpha * colAlpha * lerp(0.8f, 1.0f, s));
      glowText(dl, vf, vs, ImVec2(valueRight - vt.x, labelCy - vt.y * 0.5f), vc, it.value.c_str(), 0);
    }
    const float half = (s > 0.5f && twoLines ? 30 : 23) * u;
    g_hits.push_back(Hit{ImVec2(x - 30 * u, y - half), ImVec2(std::max(valueRight, tx + ts.x) + 8 * u, y + half),
                         1, static_cast<int>(j)});
  }
}

void Xmb::drawPanel(XmbItem& item, float now) {
  const float u = theme().u;
  const float W = ImGui::GetIO().DisplaySize.x;
  const std::string key = curCatId_ + "/" + item.id;
  if (key != panelKey_) {
    panelKey_ = key;
    panelChangedAt_ = now;
  }
  const float a = ease(Easing::OutCubic, clamp01((now - panelChangedAt_) / tok::kFast));
  const PanelSpec& p = item.panel;
  const ImVec2 pos(W - (tok::kRefW - p.x) * u + (1 - a) * 24 * u, p.y * u);
  const ImVec2 size(p.w * u, p.h * u);
  if (focusPanelNext_) {
    ImGui::SetNextWindowFocus();
    focusPanelNext_ = false;
  }
  const std::string id = "##panel_" + key;
  beginPanel(id.c_str(), pos, size, a, p.scroll);
  const bool focused = mode_ == Mode::Panel;
  if (focused) {
    // Focused panel: selection border + soft glow.
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float r = tok::kRadiusMd * u;
    dl->AddRect(ImVec2(pos.x - 2, pos.y - 2), ImVec2(pos.x + size.x + 2, pos.y + size.y + 2), white(0.12f), r + 2, 0, 3);
    dl->AddRect(pos, ImVec2(pos.x + size.x, pos.y + size.y), white(tok::kSelectionBorderAlpha), r, 0, 1);
  }
  p.draw(focused);
  endPanel();
}

void Xmb::drawOptions(std::vector<XmbCategory>& cats, float now) {
  float slide;
  if (optVisible_) {
    slide = ease(Easing::OutCubic, clamp01((now - optOpenedAt_) / tok::kPanelIn));
  } else {
    slide = 1.0f - ease(Easing::InCubic, clamp01((now - optClosedAt_) / tok::kPanelOut));
  }
  if (slide <= 0.001f) return;
  XmbCategory& c = cats[static_cast<size_t>(cat_)];
  XmbItem* it = nullptr;
  for (auto& i : c.items)
    if (i.id == optItemId_) it = &i;
  if (!it) {
    optVisible_ = false;
    return;
  }
  ImGuiIO& io = ImGui::GetIO();
  const float u = theme().u;
  const float W = io.DisplaySize.x, H = io.DisplaySize.y;
  const float w = W * tok::kOptionsPanelWidthFraction;
  const ImVec2 pos(W - w * slide, 0);
  ImGui::SetNextWindowPos(pos);
  ImGui::SetNextWindowSize(ImVec2(w + 8, H));
  ImGui::SetNextWindowBgAlpha(0);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
  ImGui::Begin("##options", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(pos, ImVec2(pos.x + w + 8, H), black(0.72f));
  dl->AddRectFilledMultiColor(pos, ImVec2(pos.x + w + 8, H * 0.35f), white(0.06f), white(0.06f), white(0), white(0));
  dl->AddLine(pos, ImVec2(pos.x, H), white(tok::kPanelBorderAlpha));
  const Fonts& f = theme().fonts;
  const float pad = 32 * u;
  dl->AddText(f.regular, tok::kSecondaryPx * u, ImVec2(pos.x + pad, (tok::kRowY - 20) * u),
              white(tok::kTextSecondaryAlpha), it->label.c_str());
  const float rowH = tok::kItemPitch * u;
  const float top = tok::kFirstItemY * u - rowH * 0.5f;
  for (size_t i = 0; i < it->choices.size(); ++i) {
    const ImVec2 a(pos.x + pad * 0.5f, top + i * rowH);
    const ImVec2 b(pos.x + w - pad * 0.5f, a.y + rowH - 6 * u);
    const bool selected = static_cast<int>(i) == optSel_;
    ImGui::SetCursorScreenPos(a);
    ImGui::PushID(static_cast<int>(i));
    if (ImGui::InvisibleButton("opt", ImVec2(b.x - a.x, b.y - a.y))) {
      if (it->onChoose) it->onChoose(static_cast<int>(i));
      back(now);
    }
    if (ImGui::IsItemHovered()) optSel_ = static_cast<int>(i);
    ImGui::PopID();
    if (selected) {
      dl->AddRectFilled(a, b, white(tok::kSelectionFillAlpha), tok::kRadiusSm * u);
      dl->AddRect(a, b, white(tok::kSelectionBorderAlpha), tok::kRadiusSm * u);
    }
    const char* label = it->choices[i].c_str();
    const float size = 20 * u;
    const ImVec2 ts = textSize(selected ? f.regular : f.light, size, label);
    glowText(dl, selected ? f.regular : f.light, size, ImVec2(a.x + 16 * u, (a.y + b.y - ts.y) * 0.5f),
             white(selected ? 1.0f : 0.6f), label, selected ? 1.0f : 0.0f);
    if (static_cast<int>(i) == it->choice)
      icons().draw(dl, "check", ImVec2(b.x - 20 * u, (a.y + b.y) * 0.5f), 20 * u, white(selected ? 0.95f : 0.5f));
  }
  // A click outside the options panel closes it.
  if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && io.MousePos.x < pos.x && optVisible_) back(now);
  ImGui::End();
  ImGui::PopStyleVar();
}

void Xmb::drawInfo(ImDrawList* dl, const XmbStatus& st) {
  const float u = theme().u;
  const float W = ImGui::GetIO().DisplaySize.x;
  const Fonts& f = theme().fonts;
  std::time_t t = std::time(nullptr);
  std::tm tmv{};
#ifdef _WIN32
  localtime_s(&tmv, &t);
#else
  localtime_r(&t, &tmv);
#endif
  char clock[16], date[32];
  std::strftime(clock, sizeof(clock), "%H:%M", &tmv);
  std::strftime(date, sizeof(date), "%a %d %b", &tmv);
  const float cs = tok::kNumericLargePx * u, ds = tok::kCaptionPx * u;
  const ImVec2 ct = textSize(f.numeric, cs, clock), dt = textSize(f.regular, ds, date);
  const float right = W - tok::kInfoRight * u;
  const float top = tok::kInfoTop * u;
  glowText(dl, f.numeric, cs, ImVec2(right - ct.x, top), tok::kTextPrimary, clock, 0.3f);
  glowText(dl, f.regular, ds, ImVec2(right - dt.x, top + ct.y - 3 * u), white(tok::kTextSecondaryAlpha), date, 0);
  const float block = std::max(ct.x, dt.x);
  const float cy = top + 18 * u;
  char count[8];
  std::snprintf(count, sizeof(count), "%d", st.controllers);
  const float ns = tok::kNumericPx * u;
  const ImVec2 nt = textSize(f.numeric, ns, count);
  float x = right - block - 20 * u - nt.x;
  glowText(dl, f.numeric, ns, ImVec2(x, cy - nt.y * 0.5f), tok::kTextPrimary, count, 0.2f);
  x -= 6 * u + 12 * u;
  icons().draw(dl, "controller", ImVec2(x, cy), 24 * u, st.warning ? tok::kWarning : white(0.95f));
  x -= 34 * u;
  icons().draw(dl, st.network ? "wifi" : "wifi-weak", ImVec2(x, cy), 24 * u, white(0.95f));
}

void Xmb::drawPrompts(ImDrawList* dl, const XmbItem* item, float now) {
  (void)now;
  const float u = theme().u;
  const float H = ImGui::GetIO().DisplaySize.y;
  const Fonts& f = theme().fonts;
  const float r = tok::kPromptCircle * 0.5f * u;
  const float cy = H - tok::kPromptBottom * u - r;
  float x = tok::kPromptLeft * u;
  struct P {
    const char* icon;
    const char* label;
    bool enabled;
  };
  const bool canSelect = item && !item->disabled && item->kind != ItemKind::Info;
  const bool canBack = mode_ != Mode::Menu;
  const bool canOptions = item && item->kind == ItemKind::Choice;
  const P prompts[3] = {{"check", "Select", canSelect || (item && item->panel.interactive)},
                        {"arrow-left", "Back", canBack},
                        {"settings", "Options", canOptions}};
  for (int i = 0; i < 3; ++i) {
    const float a = prompts[i].enabled ? 0.95f : 0.6f;
    const ImVec2 c(x + r, cy);
    dl->AddCircle(c, r, white(0.6f * a), 32, 1.5f * u);
    icons().draw(dl, prompts[i].icon, c, 15 * u, white(a));
    const float ls = tok::kCaptionPx * u;
    const ImVec2 lt = textSize(f.regular, ls, prompts[i].label);
    glowText(dl, f.regular, ls, ImVec2(x + 2 * r + 8 * u, cy - lt.y * 0.5f), white(a), prompts[i].label, 0);
    g_hits.push_back(Hit{ImVec2(x - 4 * u, cy - r - 4 * u), ImVec2(x + 2 * r + 8 * u + lt.x + 4 * u, cy + r + 4 * u), 2, i});
    x += 2 * r + 8 * u + lt.x + 34 * u;
  }
}

void Xmb::drawToasts(ImDrawList* dl, float now) {
  const float u = theme().u;
  const float W = ImGui::GetIO().DisplaySize.x;
  const Fonts& f = theme().fonts;
  const float y = 72 * u;
  while (!toasts_.empty() && toasts_.front().at >= 0 && now - toasts_.front().at > tok::kToastStay + 0.2f) {
    toasts_.erase(toasts_.begin());
    if (!toasts_.empty()) toasts_.front().at = now;
  }
  if (!toasts_.empty() && toasts_.front().at < 0) toasts_.front().at = now;
  for (const Toast& t : toasts_) {
    if (&t != &toasts_.front()) break;
    const float age = now - t.at;
    float a = clamp01(age / tok::kDialogIn);
    if (age > tok::kToastStay) a = 1.0f - clamp01((age - tok::kToastStay) / 0.14f);
    const float ts = tok::kSecondaryPx * u;
    const ImVec2 tt = textSize(f.regular, ts, t.text.c_str());
    const float w = tt.x + 64 * u, h = 44 * u;
    const ImVec2 p0(W - tok::kInfoRight * u - w + (1 - a) * 16 * u, y);
    panelFrame(dl, p0, ImVec2(p0.x + w, p0.y + h), a);
    icons().draw(dl, t.icon, ImVec2(p0.x + 24 * u, p0.y + h * 0.5f), 22 * u, withAlpha(t.color, a));
    dl->AddText(f.regular, ts, ImVec2(p0.x + 44 * u, p0.y + (h - tt.y) * 0.5f), white(a), t.text.c_str());
  }
}

}  // namespace wp::ui
