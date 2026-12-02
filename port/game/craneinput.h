// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// Window->app coordinate mapping for Gui::cMagneticCraneApp's view (craneview.cpp), factored out so the view and a
// headless test can share it without pulling in GL. The crane's control logic (crane.h) works in the app's own
// screen-space pixel columns -- the arm column range [590,632], the magnet-button box [841,953]x[638,750] -- all of
// which fall inside a plain 1024x768 ortho. A PC mouse is the cTouchScreen touch, as in the sibling minigame views
// (drugvanslashview.cpp / safecrackingview.cpp use the same plain 1024x768 stretch, cSinkingCarApp::OnPress's map).
#pragma once

namespace craneinput {

// The joystick-handle width fed to MagneticCrane::isHoldingJoystick when the sprite sheet is not loaded (its real
// width lives in SS_MagneticCrane.bin's sprite-index-13 meta entry, read at run time and not statically known). The
// hit window is [handleX+30, handleX+width+40]; with the handle at column centre 611 this fallback gives [641,671].
// ASSUMPTION: a plausible handle width; the live view uses the loaded sprite's actual width when the sheet is present.
constexpr int kFallbackHandleWidth = 20;

// Map a window pixel (x,y) to the app's 1024x768 screen space (y down), the plain stretch cSinkingCarApp::OnPress
// uses. The crane constants in crane.h live in exactly this space, so a mapped (ax,ay) feeds onDrag/onPress directly.
inline void toApp(int x, int y, int W, int H, float& ax, float& ay) {
    ax = W > 0 ? x * 1024.f / W : 0.f;
    ay = H > 0 ? y * 768.f / H : 0.f;
}

}  // namespace craneinput
