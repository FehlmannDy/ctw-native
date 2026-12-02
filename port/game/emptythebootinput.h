// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// cTouchScreen gesture maths for Gui::cEmptyTheBootApp, factored out so the view (emptythebootview.cpp) and a
// headless test can share it without pulling in GL. These reproduce the exact scalar quantities Process
// (0x7fc8a0) reads from cTouchScreen to gate OpenBoot and the match scrape, computed from a press's start and
// current points (window/touch pixels). A PC mouse is the touch, as in the sibling minigame views.
#pragma once
#include <cmath>

namespace etbview {

// cTouchScreen::DragMagnitude (0x6de93c): the delta is (startX-curX, startY-curY), each sign-extended to 16 bits,
// taken as a vector whose length is sqrt(dx*dx + dy*dy); the routine shifts <<12 then asr #12, i.e. it returns the
// whole-pixel integer length of the drag. (observation)
inline int dragMagnitude(float sx, float sy, float cx, float cy) {
    const float dx = sx - cx, dy = sy - cy;
    return (int)std::sqrt(dx * dx + dy * dy);
}

// cTouchScreen::DragDirection.y (0x6de8a4): out.y = startY - curY. Process state 0 (0x7fcb58) requires out.y >= 1,
// i.e. the finger moved up the screen (curY < startY) -- the flick that lifts the boot lid open. (observation)
inline int dragDirY(float sy, float cy) { return (int)(sy - cy); }

// cTouchScreen::DragDirection.x (0x6de8a4): out.x = startX - curX. The match-scrape gate (0x7fcc04) requires
// out.x >= 1, i.e. a leftward component to the scrape. (observation)
inline int dragDirX(float sx, float cx) { return (int)(sx - cx); }

}  // namespace etbview
