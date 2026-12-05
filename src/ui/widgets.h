// Drawing helpers that implement the design system's components on top of
// Dear ImGui: glowing text, panels with top gloss, the pill toggle, text
// buttons, key/value rows, the QR plate and the busy dots.
#pragma once

#include <imgui.h>

#include <string>

#include "core/qr.h"
#include "ui/theme.h"

namespace wp::ui {

ImVec2 textSize(ImFont* font, float size, const char* text);

// Text with the design's shadow (always) and white glow (`glow` 0..1).
void glowText(ImDrawList* dl, ImFont* font, float size, ImVec2 pos, ImU32 col, const char* text,
              float glow, bool shadow = true);
// Text with extra letter spacing (PIN: +4%).
void trackedText(ImDrawList* dl, ImFont* font, float size, ImVec2 pos, ImU32 col, const char* text,
                 float trackingEm, float glow);
float trackedWidth(ImFont* font, float size, const char* text, float trackingEm);

// Panel background: 62% black, 1 px 22% white border, radius 6, top gloss.
void panelFrame(ImDrawList* dl, ImVec2 a, ImVec2 b, float alpha = 1.0f);

// Begins an ImGui window styled as a panel at a fixed rect (screen px).
bool beginPanel(const char* id, ImVec2 pos, ImVec2 size, float alpha = 1.0f, bool scroll = false);
void endPanel();

// Panel typography inside an ImGui window (advances the cursor).
void panelTitle(const char* text);
void panelSubtitle(const char* text);
void panelCaption(const char* text);  // small caps-style label, 13 px at 60%
void panelText(const char* text, float alpha = 1.0f, float size = tok::kSecondaryPx);
void panelWrapped(const char* text, float alpha = 0.6f);
// "label ..... value" row; `numeric` uses Plex Condensed.
void kvRow(const char* label, const char* value, bool numeric = false, ImU32 valueCol = 0);

// The 36x18 pill toggle. Returns true when clicked.
bool togglePill(const char* id, bool* value);
// Text button: radius 3, 1 px border white 22%, fill white 8%; hovered /
// focused: fill 14%, border 60%, glow. Optional atlas icon.
bool textButton(const char* label, const char* icon = nullptr, float width = 0);

// QR plate with the matrix in navy ink, `plate` px square.
void drawQr(ImDrawList* dl, const QrMatrix& qr, ImVec2 topLeft, float plate);
// Three animated dots (busy / waiting).
void busyDots(ImDrawList* dl, ImVec2 leftCentre, float t, float r);

}  // namespace wp::ui
