// Live drawing of a virtual pad's state (buttons, sticks, triggers, touch),
// using the design system's controller skin.
#pragma once

#include <imgui.h>

#include "core/pad_mapping.h"

namespace wp::ui {

// Draws the pad inside [pos, pos + size] (aspect about 2:1).
void drawPadVisualizer(ImDrawList* dl, ImVec2 pos, ImVec2 size, const PadState& s, PadType type,
                       float alpha = 1.0f);

}  // namespace wp::ui
