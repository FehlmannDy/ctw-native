// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// CraneView's input translation (craneinput.h), checked headlessly: a PC mouse press/drag, mapped through the same
// craneinput::toApp the view uses, drives the ctw::crane::MagneticCrane control logic to a real game-state outcome
// (the arm column moves, the magnet toggles) exactly as the live view would. No GL/assets.
//
// This replays the view's own onMouseDown/onMouseMove/onMouseUp dispatch (craneview.cpp) against the logic: a press
// on the magnet-button box toggles the magnet; a press on the joystick handle (IsHoldingJoystick) begins a drag that
// seeds crane_lastPosX, and subsequent moves feed onDrag, whose RELATIVE delta walks the arm column within [590,632].
// onDrag rejects (does not clamp to) a step that would leave that band, so every drag step below lands inside it.
// W=H are the app size (1024x768) so window pixels == app pixels.
#include "crane.h"
#include "craneinput.h"

#include <cstdio>

using namespace ctw::crane;

static int failures;
static void check(bool ok, const char* why) { if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; } }

// The view's mouse dispatch (craneview.cpp), replayed here so the test exercises the real toApp + onDrag/onPress and
// the IsHoldingJoystick drag gate. kFallbackHandleWidth is the width the view uses when the sprite sheet is absent.
namespace {
struct ViewSim {
    MagneticCrane crane;
    EventLog ev;
    bool dragging = false;
    int W = 1024, H = 768;

    void down(int x, int y) {
        ev.clear();
        float ax, ay;
        craneinput::toApp(x, y, W, H, ax, ay);
        if (crane.onPress((int)ax, (int)ay, ev)) return;   // hit the magnet button -> toggled, not a drag
        if (MagneticCrane::isHoldingJoystick((int)ax, crane.handleX(), craneinput::kFallbackHandleWidth)) {
            dragging = true;
            crane.onDrag((int)ax, ev);                     // seed the drag anchor (crane_lastPosX)
        }
    }
    void move(int x, int y) {
        if (!dragging) return;
        ev.clear();
        float ax, ay;
        craneinput::toApp(x, y, W, H, ax, ay);
        crane.onDrag((int)ax, ev);
    }
    void up() { dragging = false; }
};
}  // namespace

int main() {
    // --- toApp maps window pixels to the app's 1024x768 space (identity at native size) ------------------------
    {
        float ax, ay;
        craneinput::toApp(897, 694, 1024, 768, ax, ay);
        check((int)ax == 897 && (int)ay == 694, "toApp is identity at 1024x768");
        craneinput::toApp(448, 384, 512, 384, ax, ay);   // half-size window
        check((int)ax == 896 && (int)ay == 768, "toApp scales a half-size window up to app space");
        craneinput::toApp(10, 10, 0, 0, ax, ay);
        check(ax == 0.f && ay == 0.f, "a degenerate window maps to the origin, no divide by zero");
    }

    // --- a mouse press on the magnet-button box toggles the magnet (real game state) ---------------------------
    {
        ViewSim v;
        check(!v.crane.magnetOn(), "magnet starts off");
        v.down(10, 10); v.up();                          // outside the button box and off the handle -> nothing
        check(!v.crane.magnetOn(), "a press far from the button does not toggle the magnet");
        check(v.crane.column() == 611, "and it does not move the arm");

        v.down(897, 694); v.up();                        // centre of box [841,953]x[638,750]
        check(v.crane.magnetOn(), "a press on the magnet button turns the magnet on");
        check(v.ev.contains(Event::MagnetOn), "the press fires MagnetOn");
        v.down(897, 694); v.up();
        check(!v.crane.magnetOn(), "a second press turns the magnet off");
        check(v.ev.contains(Event::MagnetOff), "the second press fires MagnetOff");
    }

    // --- a press-and-drag on the joystick handle moves the arm column (real game state) ------------------------
    {
        ViewSim v;
        check(v.crane.column() == 611, "arm starts centred at column 611");
        // Grab the handle at app x=650 (inside IsHoldingJoystick's window [handleX+30, handleX+w+40] = [641,...]);
        // the +39 seed is out of [590,632] so onDrag rejects it, the column holds, and crane_lastPosX becomes 650 --
        // subsequent moves are then relative to that anchor.
        v.down(650, 700);
        check(v.dragging, "grabbing the handle begins a drag");
        check(v.crane.column() == 611, "grabbing the handle does not jump the arm");
        // Drag left to window x=629: delta 629-650 = -21 -> column 611-21 = 590 (the left limit), left zone.
        v.move(629, 700);
        check(v.crane.column() == 590, "dragging left walks the arm to its left limit 590");
        check(v.crane.direction() == Dir::Left, "the arm is in the left zone");
        // Drag right to x=671: delta 671-629 = +42 -> column 590+42 = 632 (the right limit), right zone.
        v.move(671, 700);
        check(v.crane.column() == 632, "dragging right walks the arm to its right limit 632");
        check(v.crane.direction() == Dir::Right, "the arm is in the right zone");
        // Drag back to x=650: delta 650-671 = -21 -> column 632-21 = 611, centre zone.
        v.move(650, 700);
        check(v.crane.column() == 611, "a measured drag re-centres the arm to 611");
        check(v.crane.direction() == Dir::Center, "the arm is back in the centre zone");
        // Releasing stops the drag; a later move with no press does nothing.
        v.up();
        const int held = v.crane.column();
        v.move(600, 700);
        check(v.crane.column() == held, "a move after release does not touch the arm");
    }

    if (failures) { std::fprintf(stderr, "%d check(s) failed\n", failures); return 1; }
    std::printf("craneview: all checks passed\n");
    return 0;
}
