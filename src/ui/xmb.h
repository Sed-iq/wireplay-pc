// The cross menu: a horizontal category row, a vertical item column under
// the selected category, an info panel on the right, an options panel that
// slides in, the prompt row and the clock/status area. The app rebuilds the
// categories every frame (immediate mode); the menu keeps the selection and
// the animations.
#pragma once

#include <imgui.h>

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "ui/theme.h"

namespace wp::ui {

enum class ItemKind { Info, Action, Toggle, Choice, Panel };

// A panel shown on the right while the item is selected. Geometry is in
// reference px (1280x720); x is anchored to the right edge of the window.
struct PanelSpec {
  float x = tok::kPlayerPanelX, y = tok::kPlayerPanelY;
  float w = tok::kPlayerPanelW, h = tok::kPlayerPanelH;
  bool interactive = false;  // Enter moves keyboard focus into it
  bool scroll = false;
  std::function<void(bool focused)> draw;
};

struct XmbItem {
  std::string id;
  std::string icon;       // atlas icon name
  std::string label;
  std::string secondary;  // second line, shown when selected
  std::string value;      // right-aligned value
  bool valueNumeric = false;
  ImU32 valueColor = 0;
  bool disabled = false;
  ItemKind kind = ItemKind::Info;
  std::vector<std::string> choices;
  int choice = 0;
  std::function<void()> onActivate;
  std::function<void(int)> onChoose;
  PanelSpec panel;
  bool hasPanel() const { return static_cast<bool>(panel.draw); }
};

struct XmbCategory {
  std::string id, icon, label;
  std::vector<XmbItem> items;
};

struct XmbStatus {
  int controllers = 0;
  bool network = true;
  bool warning = false;  // e.g. virtual pads unavailable
};

class Xmb {
 public:
  void frame(std::vector<XmbCategory>& cats, const XmbStatus& status, float now);
  void toast(const std::string& text, const std::string& icon = "check", ImU32 color = 0);
  void selectCategory(const std::string& id);
  bool keyboardInPanel() const { return mode_ == Mode::Panel; }
  const std::string& currentCategoryId() const { return curCatId_; }

 private:
  struct Anim {
    float from = 0, to = 0, start = -1, dur = 0.24f;
    Easing e = Easing::OutCubic;
    float value(float now) const {
      if (start < 0) return to;
      const float t = (now - start) / dur;
      return from + (to - from) * ease(e, t);
    }
    void retarget(float target, float now) {
      if (target == to) return;
      from = value(now);
      to = target;
      start = now;
    }
  };
  enum class Mode { Menu, Options, Panel };

  void handleInput(std::vector<XmbCategory>& cats, float now);
  void activate(XmbItem& item, float now);
  void back(float now);
  void openOptions(XmbItem& item, float now);
  void enterPanel();
  void leavePanel();
  int& selectedItem(const XmbCategory& c);
  void drawCategories(ImDrawList* dl, const std::vector<XmbCategory>& cats, float now);
  void drawItems(ImDrawList* dl, std::vector<XmbCategory>& cats, float now, float valueRight);
  void drawPanel(XmbItem& item, float now);
  void drawOptions(std::vector<XmbCategory>& cats, float now);
  void drawInfo(ImDrawList* dl, const XmbStatus& st);
  void drawPrompts(ImDrawList* dl, const XmbItem* item, float now);
  void drawToasts(ImDrawList* dl, float now);

  int cat_ = 0;
  std::string curCatId_;
  std::string pendingCat_;
  std::map<std::string, int> itemSel_;
  Anim catAnim_;
  std::map<std::string, Anim> itemAnim_;
  float catChangedAt_ = -10;
  std::string panelKey_;
  float panelChangedAt_ = -10;
  Mode mode_ = Mode::Menu;
  bool focusPanelNext_ = false;
  // Options panel.
  int optSel_ = 0;
  float optOpenedAt_ = -10, optClosedAt_ = -10;
  bool optVisible_ = false;
  std::string optItemId_;
  float wheelAcc_ = 0;
  // Toasts.
  struct Toast {
    std::string text, icon;
    ImU32 color;
    float at;
  };
  std::vector<Toast> toasts_;
  float now_ = 0;
};

}  // namespace wp::ui
