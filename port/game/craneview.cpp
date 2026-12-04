// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// Rendering + mouse input for Gui::cMagneticCraneApp. The control logic lives, headless, in crane.cpp; this view draws
// it from the real SS_MagneticCrane.bin sheet and feeds it the mouse as cTouchScreen's touch, like
// drugvanslashview.cpp / emptythebootview.cpp.
//
// Asset pipeline (confirmed from cMagneticCraneApp::Init 0x80d214 + SetupControlSprites 0x80d390, not assumed):
//   * Init builds a cSpriteDataSet from "SS_MagneticCrane.bin" (name string 0x46d39a) and stores it at field 0x130.
//     Its sheet texture resolves through the gGameDir u16[23] slot table, the same loose-sheet path SS_Boot.bin /
//     SS_DrugVanSlashing.bin use. Absent from the data dir -> the crane still plays with flat markers; the miss is
//     reported; no art is fabricated.
//   * Init's one cContainerWnd::AddBgWindow (0x80d318) fills the full 1024x768 screen with background-table id 15
//     (gGameDir[26][15]); loaded by resource id exactly like the sibling views' backgrounds.
//   * SetupControlSprites adds every control sprite via cGlobalSpriteManager::AddSpriteImpl; the sheet index and the
//     (x,y) in the positions table below are each traced from that routine (0x220==0 default branch). Init stores
//     611 into field 0x21c, the live arm X variable == MagneticCrane::column() (crane.h).
//
// Not ported: the five directional/magnet script callbacks and the vehicle magnet attach/detach and cCraneCable
// render (cCraneCable::Callback_DoCable 0xbfe0b8) remain the off-limits hooks reported in crane.cpp; this view draws
// the control panel and arm the player manipulates, which is the observable crane state (column + magnet).
// Not ported: the 5-frame arm tilt art (cMagneticCraneApp::Process's frameForColumn, the analog-pad path) -- the per
// -frame sheet layout of arm sprite 21 lives in the runtime-loaded .bin meta and is not statically known; the mouse
// view conveys the arm's travel by sliding sprite 21 to the live column instead (the analog Process path, with its
// frame pick and handle recenter, is exercised by the crane unit test, not this touch view).
#include "craneview.h"
#include "craneinput.h"

#include "hud.h"
#include "gfx/assets.h"
#include "os/gamefs.h"
#include "os/pak.h"

#include <glad/gl.h>
#include <cstdint>
#include <cstring>
#include <vector>

namespace {
using ctw::crane::MagneticCrane;

// SetupControlSprites (0x80d390) screen positions, app space (observation). The joystick/arm ride the live column;
// the rest are static at their traced (x,y).
constexpr float kArmY = 596.f;          // degraded-marker arm Y (its X rides the column)
constexpr float kHandleY = 598.f;       // joystick lever sprite 13 Y (field 0x190; its X rides the column, init 611)
constexpr float kPanelX = 376.f, kPanelY = 198.f;           // display sprite 16/17 pos (fields 0x198/0x1a0)
constexpr float kButtonOffX = 841.f, kButtonOffY = 638.f;   // magnet button sprite 7, magnet-off (box top-left)
constexpr float kButtonOnX = 841.f,  kButtonOnY = 623.f;    // magnet button sprite 3, magnet-on variant

struct Static { int idx; float x, y; };
// The extra sprites SetupControlSprites adds only while the magnet is on (the 0x220!=0 conditional block at 0x80d874):
// the directional arrow buttons that appear once the magnet is energised. Positions traced from the add calls.
constexpr Static kMagnetOnExtras[] = {
    {CraneView::kSprMagFx0, 435.f, 183.f}, {CraneView::kSprMagFx1, 435.f, 220.f},
    {CraneView::kSprMagFx2, 392.f, 197.f}, {CraneView::kSprMagFx3, 444.f, 185.f},
    {CraneView::kSprMagFx4, 444.f, 222.f},
};

uint16_t tableEntry(const std::vector<uint8_t>& t, int i) {
    uint16_t v = 0;
    if ((size_t)(i + 1) * 2 <= t.size()) std::memcpy(&v, t.data() + i * 2, 2);
    return v;
}
}  // namespace

bool CraneView::load(const std::string& dataDir) {
    dataDir_ = dataDir;
    sheetOk_ = bgOk_ = loaded_ = false;
    sheet_ = 0;
    bgTex_ = 0;

    // The background: gGameDir[26] theme table from resource 0, then its id-15 entry, loaded as a texture by resource
    // id. Mirrors EmptyTheBootView::load reading gGameDir[26].
    std::vector<uint8_t> directory, backgrounds, slots;
    if (Assets_Pak().read(0, directory) && directory.size() >= 27 * 2 &&
        Assets_Pak().read(tableEntry(directory, 26), backgrounds)) {
        bgTex_ = tableEntry(backgrounds, kBgId);
        bgOk_ = bgTex_ != 0 && bgTex_ != 0xFFFF && Assets_Texture(bgTex_) != 0;
    }

    // SS_MagneticCrane.bin + its sheet texture through the gGameDir[23] slot table, exactly as the sibling views load
    // theirs. Absent in a minimal data dir -> degrade to flat markers.
    GameFs fs;
    std::vector<uint8_t> defs;
    if (!directory.empty() && Assets_Pak().read(tableEntry(directory, 23), slots) && fs.open(dataDir) &&
        fs.read("SS_MagneticCrane.bin", defs) && sprites_.parse(defs) && !sprites_.sprites().empty()) {
        const int sheet = tableEntry(slots, sprites_.sprites()[0].sheetSlot + 1);
        sheet_ = Assets_Texture(sheet);
        sheetOk_ = sheet_ != 0 && Assets_TextureSize(sheet, &sheetW_, &sheetH_);
    }

    loaded_ = sheetOk_ || bgOk_;
    return sheetOk_;
}

void CraneView::start() {
    crane_ = MagneticCrane();   // cMagneticCraneApp::cMagneticCraneApp: centred arm, magnet off
    ev_.clear();
    active_ = true;
    dragging_ = false;
}

void CraneView::stop() {
    active_ = false;
    dragging_ = false;
}

void CraneView::emitSfx() {
    const int s = crane_.requestedSfx();
    if (s >= 0 && playSfx) {
        const int vol = (s == ctw::crane::kSfxJoystickLoop) ? 30 : 127;   // loop volume 30, all others 127 (crane.h)
        playSfx(s, vol);
    }
    crane_.clearSfx();
}

int CraneView::handleWidth() const {
    if (sheetOk_ && kSprJoystick >= 0 && kSprJoystick < (int)sprites_.sprites().size())
        return sprites_.sprites()[kSprJoystick].w;
    return craneinput::kFallbackHandleWidth;
}

void CraneView::process() {
    if (!active_) return;
    // cMagneticCraneApp::ProcessMagnetLoop (0x80e1fc): keep the magnet loop sfx alive while the magnet is on.
    crane_.processMagnetLoop();
    emitSfx();
}

// ---- input ------------------------------------------------------------------------------------------------------
void CraneView::onMouseDown(int x, int y, int W, int H) {
    if (!active_ || W <= 0 || H <= 0) return;
    float ax, ay;
    craneinput::toApp(x, y, W, H, ax, ay);
    ev_.clear();
    // cMagneticCraneApp::OnPress (0x80e2fc): a press on the magnet button toggles the magnet. A miss falls through to
    // the joystick grab (cMagneticCraneApp::IsHoldingJoystick 0x80e538), which begins a drag and seeds crane_lastPosX.
    if (crane_.onPress((int)ax, (int)ay, ev_)) { emitSfx(); return; }
    if (MagneticCrane::isHoldingJoystick((int)ax, crane_.handleX(), handleWidth())) {
        dragging_ = true;
        crane_.onDrag((int)ax, ev_);   // seed the anchor; the +offset seed is rejected by OnDrag's band gate
        emitSfx();
    }
}

void CraneView::onMouseMove(int x, int y, int W, int H) {
    if (!active_ || !dragging_ || W <= 0 || H <= 0) return;
    float ax, ay;
    craneinput::toApp(x, y, W, H, ax, ay);
    ev_.clear();
    crane_.onDrag((int)ax, ev_);       // relative delta walks the arm column within [590,632]
    emitSfx();
}

void CraneView::onMouseUp(int x, int y, int W, int H) {
    (void)x; (void)y; (void)W; (void)H;
    dragging_ = false;                 // lifting the finger ends the drag; crane_lastPosX persists (OnDrag stored it)
}

// ---- drawing ----------------------------------------------------------------------------------------------------
void CraneView::drawBackground(int texture, int W, int H) const {   // cBg::Render, full window
    const unsigned gl = texture ? Assets_Texture(texture) : 0;
    if (!gl) return;
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, gl);
    glColor4f(1, 1, 1, 1);
    glBegin(GL_QUADS);
    glTexCoord2f(0, 0); glVertex2f(0, 0);
    glTexCoord2f(1, 0); glVertex2f((float)W, 0);
    glTexCoord2f(1, 1); glVertex2f((float)W, (float)H);
    glTexCoord2f(0, 1); glVertex2f(0, (float)H);
    glEnd();
    glDisable(GL_TEXTURE_2D);
}

// One SS_MagneticCrane sprite about its own offX/offY handle at app (appX,appY), like DrugVanSlashView::drawSheetSprite
// (plain 1024x768, no centre origin: the crane's positions are absolute app pixels).
void CraneView::drawSprite(int index, float appX, float appY, float alpha, int W, int H) const {
    if (!sheetOk_ || index < 0 || index >= (int)sprites_.sprites().size()) return;
    const SpriteDef& d = sprites_.sprites()[index];
    const float kx = W / 1024.f, ky = H / 768.f;
    const float w = d.w + 1.f, h = d.h + 1.f;
    const float vx[4] = {-(float)d.offX, w - d.offX, w - d.offX, -(float)d.offX};
    const float vy[4] = {-(float)d.offY, -(float)d.offY, h - d.offY, h - d.offY};
    const float u[4] = {(float)d.x, d.x + w, d.x + w, (float)d.x};
    const float v[4] = {(float)d.y, (float)d.y, d.y + h, d.y + h};
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, sheet_);
    glColor4f(1, 1, 1, alpha);
    glBegin(GL_QUADS);
    for (int i = 0; i < 4; ++i) {
        glTexCoord2f(u[i] / sheetW_, v[i] / sheetH_);
        glVertex2f((appX + vx[i]) * kx, (appY + vy[i]) * ky);
    }
    glEnd();
    glDisable(GL_TEXTURE_2D);
}

// A flat marker (geometry, not art) centred at app (appX,appY): the degraded stand-in when the sheet is absent.
void CraneView::drawMarker(float appX, float appY, float halfW, float halfH, uint32_t rgba, int W, int H) const {
    const float kx = W / 1024.f, ky = H / 768.f;
    Hud_Rect((appX - halfW) * kx, (appY - halfH) * ky, 2.f * halfW * kx, 2.f * halfH * ky, rgba);
}

void CraneView::render(int W, int H) const {
    if (!active_ || W <= 0 || H <= 0) return;
    Hud_Begin(W, H);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    Hud_Rect(0.f, 0.f, (float)W, (float)H, 0x000000FFu);   // opaque backdrop so the live world never shows through
    if (bgOk_) drawBackground(bgTex_, W, H);

    const bool on = crane_.magnetOn();
    const float column = (float)crane_.column();

    if (sheetOk_) {
        // SetupControlSprites (0x80d390) adds many sprites but ShowSprite(false) hides all but two at rest: the joystick
        // lever (idx 13, field 0x190, pos 611,598) and the magnet button (idx 7 off / 3 on, field 0x1b8). The rest of
        // the panel -- the cab, gauge and OFF/ON toggle -- is the single AddBgWindow background (bg 15); the remaining
        // sprites are hidden hit regions or conditional states: idx 8/17 stay hidden, idx 18-23 are the sheet's magenta
        // touch-marker cells (never drawn), idx 16 (field 0x1a0) is shown only while the magnet is on (0x220!=0), and
        // the directional arrow buttons (idx 4,0,25,24,26) are added only in the magnet-on gate (0x80d874). Drawing the
        // hidden sprites was what put the magenta squares and the duplicated panel on screen.
        drawSprite(kSprJoystick, column, kHandleY, 1.f, W, H);   // the lever rides the live arm column
        if (on) {
            drawSprite(kSprButtonOn, kButtonOnX, kButtonOnY, 1.f, W, H);
            drawSprite(kSprPanelLo, kPanelX, kPanelY, 1.f, W, H);   // idx 16: display lit (shown only magnet-on)
            for (const Static& s : kMagnetOnExtras) drawSprite(s.idx, s.x, s.y, 1.f, W, H);
        } else {
            drawSprite(kSprButtonOff, kButtonOffX, kButtonOffY, 1.f, W, H);
        }
    } else {
        // Degraded: flat markers so the crane is still playable and visible. The arm slides with the column; the
        // magnet button lights when on. The missing sheet is reported below.
        drawMarker(column, kArmY, 10.f, 28.f, 0xC8C8C8FFu, W, H);                       // arm
        drawMarker(column, kHandleY, 14.f, 14.f, 0xFFD040FFu, W, H);                    // joystick knob
        drawMarker(897.f, 694.f, 56.f, 56.f, on ? 0x40FF60FFu : 0x804040FFu, W, H);     // magnet button (box centre)
    }

    // Chrome: the instruction line (Hud_Text is primitive chrome, allowed).
    Hud_Text(24.f, 24.f, 1.f, 0xFFFFFFFFu, "Drag the joystick to move the arm");
    Hud_Text(24.f, 48.f, 1.f, 0xFFFFFFFFu, on ? "Magnet: ON (tap the button to drop)"
                                              : "Magnet: OFF (tap the button to grab)");
    Hud_Text(24.f, (float)H - 32.f, 1.f, 0xB0B0B0FFu, "Esc: close");
    if (!sheetOk_)
        Hud_Text(24.f, 72.f, 1.f, 0xFFB0B0FFu, "SS_MagneticCrane.bin not loaded - drawn as markers");

    Hud_End();
}
