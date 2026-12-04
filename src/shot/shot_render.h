#pragma once
// Draws the screenshot editor's annotations with Direct2D, the same way on screen and into the exported image.
#include <d2d1.h>
#include <dwrite_3.h>

#include <string>
#include <vector>

#include "core/shot_model.h"

namespace javil {

// Draws every item, then `live` (a stroke or shape being made) if given, offset by (dx, dy). Anti-aliased; the
// caller's antialias mode is restored afterwards. Every geometry comes from `rt`'s own factory (rt->GetFactory), so
// any target from any Direct2D factory works, one thread per factory.
void draw_items(ID2D1RenderTarget* rt, const std::vector<ShotItem>& items, const ShotItem* live, float dx, float dy);

// Lays out a text item and stores its size in t.w / t.h. False if the font can't be used (then Segoe UI is).
bool measure_text(TextItem& t);

// Family names of the fonts installed on this PC (for everyone and for this user), sorted, without duplicates.
// `symbol` (if given) gets the names of symbol fonts, whose own glyphs can't spell their names.
std::vector<std::wstring> installed_fonts(std::vector<std::wstring>* symbol = nullptr);

}  // namespace javil
