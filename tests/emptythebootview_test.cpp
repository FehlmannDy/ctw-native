// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// EmptyTheBootView's input translation (emptythebootinput.h), checked headlessly: a PC mouse press, fed through the
// same etbview::dragMagnitude / dragDirY / dragDirX the view uses, drives the etb::EmptyTheBoot state machine to a
// real game-state outcome (the boot emptied and torched -> success) exactly as the live view would. No GL/assets.
//
// The gesture gates re-derived from the binary (emptytheboot.h / emptythebootinput.h):
//   OpenBoot (Process state 0): DragMagnitude >= 0x29 (41 px), DragDirection.y >= 1 (an UP flick: startY-curY).
//   match scrape (Process state 4): frame-to-frame travel > 15 px with DragDirection.x >= 1 (a LEFT scrape).
#include "emptytheboot.h"
#include "emptythebootinput.h"

#include <cstdio>

using etb::EmptyTheBoot;
using etb::State;

static int failures;
static void check(bool ok, const char* why) { if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; } }

// The view's onMouseUp for the Closed state: offer the whole press (start->cur) to OpenBoot's gate.
static void swipe(EmptyTheBoot& g, float sx, float sy, float cx, float cy) {
    g.swipeOpen(etbview::dragMagnitude(sx, sy, cx, cy), etbview::dragDirY(sy, cy), 0);
}
// The view's scrape feed (onMouseMove/Up in MatchScrape): the per-move travel last->cur.
static void scrape(EmptyTheBoot& g, float lx, float ly, float cx, float cy) {
    g.scrapeMatch(etbview::dragMagnitude(lx, ly, cx, cy), etbview::dragDirX(lx, cx));
}
// The view's onMouseUp for the Papers state: a real drag (> 20 px) removes the top paper; a stray tap does not.
static void dragPaper(EmptyTheBoot& g, float sx, float sy, float cx, float cy) {
    if (etbview::dragMagnitude(sx, sy, cx, cy) > 20) g.dropPaper();
}

int main() {
    // --- the gesture helpers compute the exact quantities the gates read -------------------------------------
    check(etbview::dragMagnitude(200, 300, 205, 200) == 100, "an up flick of ~100 px measures 100 px");
    check(etbview::dragMagnitude(200, 200, 210, 195) < EmptyTheBoot::kOpenDragMagMin, "a tiny jitter is under 41 px");
    check(etbview::dragDirY(300, 200) == 100, "DragDirection.y = startY - curY (up is positive)");
    check(etbview::dragDirY(100, 200) == -100, "a downward drag has negative DragDirection.y");
    check(etbview::dragDirX(300, 275) == 25, "DragDirection.x = startX - curX (left is positive)");

    // --- a full mouse-driven playthrough reaches success (boot emptied + torched) -----------------------------
    {
        EmptyTheBoot g;
        bool done = false, success = false;
        g.start([&](bool s) { done = true; success = s; });
        check(g.state() == State::Closed, "starts Closed");

        // A weak flick and a downward flick must NOT open the boot (the view feeds both gates).
        swipe(g, 200, 200, 210, 195);                  // ~11 px: under the magnitude gate
        check(g.state() == State::Closed, "a tiny swipe does not open the boot");
        swipe(g, 200, 100, 200, 200);                  // 100 px but DOWN (dirY = -100)
        check(g.state() == State::Closed, "a downward swipe does not open the boot");

        // A firm UP flick opens it.
        swipe(g, 200, 300, 205, 200);                  // 100 px up, dirY = +100
        check(g.state() == State::Opening, "an up flick of 100 px opens the boot");
        g.process(); g.process();                      // Opening settles to Papers
        check(g.state() == State::Papers, "the boot opens onto the papers");

        // Drag each paper out. A stray tap must NOT remove one; a real drag (> 20 px) does.
        dragPaper(g, 100, 100, 105, 103);              // ~6 px: a tap, no drop
        check(g.papersLeft() == 6, "a tap does not remove a paper");
        for (int i = 0; i < EmptyTheBoot::kPapers; ++i)
            dragPaper(g, 100, 300, 160, 300);          // 60 px drag: removes the top paper
        check(g.papersLeft() == 0 && g.state() == State::MatchSetup, "emptying the boot shows the matches");
        g.process();
        check(g.state() == State::MatchScrape, "the match is ready to scrape");

        // A short scrape and a vertical scrape must NOT light the match.
        scrape(g, 300, 165, 290, 165);                 // 10 px left: under the 15 px travel gate
        check(!g.matchLit(), "a short scrape does not light the match");
        scrape(g, 300, 165, 300, 140);                 // 25 px but straight up (dirX = 0)
        check(!g.matchLit(), "a vertical scrape does not light the match");

        // A firm LEFT scrape lights it.
        scrape(g, 300, 165, 275, 165);                 // 25 px left, dirX = +25
        check(g.matchLit(), "a 25 px left scrape lights the match");

        // The fire now burns to completion; the view's process loop steps it until finished().
        for (int i = 0; i < 400 && !g.finished(); ++i) g.process();
        check(g.finished() && success, "the boot burns out to success");
        check(done, "the done callback fired");
    }

    if (failures == 0) std::printf("emptythebootview: all checks passed\n");
    return failures ? 1 : 0;
}
