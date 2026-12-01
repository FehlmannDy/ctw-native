// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// Gui::cEmailApp hosted in the PDA shell. See pdaemail.h for the per-routine evidence and the GXT/sprite mapping.
// This reproduces, in the port's immediate-mode PDA space, cEmailApp's inbox list (InitialiseEmails) and the reading
// view (FormatEmailBody): newest-first rows with a SS_Email envelope sprite + "From:/Subject:" header, and the
// word-wrapped body of the opened email. The inbox is Game::emails_ (the save-game email array the port owns).
#include "pdaemail.h"
#include "hud.h"
#include "guiwnd.h"   // Gui::PlayHudSfx
#include "os/datafile.h"
#include "os/gamefs.h"
#include <glad/gl.h>
#include <stb_image.h>
#include <cstdio>

namespace pdaemail {

namespace {
// Layout in the PDA 1024x768 content space (below the title bar, which the shell draws at y 10..58).
constexpr float kListX = 60.f, kListW = 904.f, kListY = 80.f, kRowH = 76.f;
constexpr float kEnvelopeScale = 0.5f;   // SS_Email is a 2x sheet; ~half fits the row
constexpr uint32_t kText = 0xE6ECF2FFu, kDim = 0x9AAAB4FFu, kSel = 0x203040FFu;
constexpr int kMaxRows = 8;              // visible inbox rows
constexpr float kBodyScale = 1.0f, kBodyWrapW = 860.f, kBodyLineH = 26.f;

// Play one PDA UI sound (cAudioManager::PlayHudSfx) when the host wired the callback.
void sfx(int id, int vol = 0x7F) { if (Gui::PlayHudSfx) Gui::PlayHudSfx(id, vol); }
}  // namespace

EmailApp::~EmailApp() {
    if (texture_) glDeleteTextures(1, &texture_);
    texture_ = 0;
}

void EmailApp::init(Inbox* inbox, SenderFn sender, EmailTextFn emailText, BodyFn body) {
    inbox_ = inbox;
    sender_ = std::move(sender);
    emailText_ = std::move(emailText);
    body_ = std::move(body);
    open_ = -1;
    firstVisible_ = 0;
    sel_ = 0;
}

// SS_Email.bin + ss_email.png, same pipeline as the other PDA sheets (defs through GameFs/ROM.WAD, pixels loose).
bool EmailApp::loadSheet(const std::string& dataDir) {
    if (texture_) glDeleteTextures(1, &texture_);
    texture_ = 0;
    texW_ = texH_ = 0;
    sheet_ = SpriteSet{};

    GameFs fs;
    std::vector<uint8_t> defs, png;
    if (!fs.open(dataDir) || !fs.read("SS_Email.bin", defs) || !sheet_.parse(defs) ||
        !Data_ReadAll(dataDir + "/ss_email.png", png)) {
        sheet_ = SpriteSet{};
        return false;
    }
    int channels;
    unsigned char* pixels = stbi_load_from_memory(png.data(), (int)png.size(), &texW_, &texH_, &channels, 4);
    if (!pixels) {
        sheet_ = SpriteSet{};
        texW_ = texH_ = 0;
        return false;
    }
    glGenTextures(1, &texture_);
    glBindTexture(GL_TEXTURE_2D, texture_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, texW_, texH_, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    stbi_image_free(pixels);
    return true;
}

// InitialiseEmails 0x7605ec: the inbox lists the non-deleted emails newest-first (i = NumEmails-1 downwards).
std::vector<int> EmailApp::visibleOrder() const {
    std::vector<int> v;
    if (!inbox_) return v;
    for (int i = (int)inbox_->size() - 1; i >= 0; --i)
        if (!(*inbox_)[i].deleted()) v.push_back(i);
    return v;
}

// InitialiseEmails 0x7605ec-0x760638: the envelope sprite is chosen from flags bit0 (unread) + bit1 (important).
int EmailApp::envelopeSprite(const Email& e) const {
    if (e.unread()) return e.important() ? 5 : 9;
    return e.important() ? 6 : 15;
}

void EmailApp::drawEnvelope(int index, float x, float y, float scale, float alpha) const {
    if (!texture_ || texW_ <= 0 || texH_ <= 0) return;
    if (index < 0 || index >= (int)sheet_.sprites().size()) return;
    const SpriteDef& d = sheet_.sprites()[index];
    const float w = d.w + 1.f, h = d.h + 1.f;
    if ((d.x + w) * 2 > texW_ || (d.y + h) * 2 > texH_) return;
    const float vx[4] = {-(float)d.offX, w - d.offX, w - d.offX, -(float)d.offX};
    const float vy[4] = {-(float)d.offY, -(float)d.offY, h - d.offY, h - d.offY};
    const float u[4] = {d.x * 2.f, (d.x + w) * 2.f, (d.x + w) * 2.f, d.x * 2.f};
    const float v[4] = {d.y * 2.f, d.y * 2.f, (d.y + h) * 2.f, (d.y + h) * 2.f};
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, texture_);
    glColor4f(1.f, 1.f, 1.f, alpha);
    glBegin(GL_QUADS);
    for (int i = 0; i < 4; ++i) {
        glTexCoord2f(u[i] / texW_, v[i] / texH_);
        glVertex2f(x + vx[i] * scale, y + vy[i] * scale);
    }
    glEnd();
    glDisable(GL_TEXTURE_2D);
}

// FormatEmailBody's word-wrap (0x762858): wrap at ~381px (scaled here to kBodyWrapW), honour embedded '\n', drop the
// in-band insert tags (0xFEFE number / 0xFEFF string) and the fullwidth insert placeholders the trade/dealer bodies
// carry (there are no runtime script args to fill them in the port). Word width is measured by ASCII narrowing.
std::vector<std::u16string> EmailApp::wrapBody(const std::u16string& s, float scale, float wrapW) const {
    std::vector<std::u16string> lines;
    std::u16string line, word;
    auto widthOf = [&](const std::u16string& u) -> float {
        std::string a;
        a.reserve(u.size());
        for (char16_t c : u) a.push_back(c < 0x80 ? (char)c : '?');
        return Hud_TextWidth(a, scale);
    };
    auto flushWord = [&]() {
        if (word.empty()) return;
        std::u16string cand = line.empty() ? word : line + u" " + word;
        if (!line.empty() && widthOf(cand) > wrapW) { lines.push_back(line); line = word; }
        else line = cand;
        word.clear();
    };
    for (char16_t c : s) {
        if (c == 0xFEFE || c == 0xFEFF || c == 0xFF00 || c == 0) continue;   // insert tags / placeholders / NUL
        if (c == u'\n') { flushWord(); lines.push_back(line); line.clear(); continue; }
        if (c == u' ' || c == u'\t' || c == u'\r') { flushWord(); continue; }
        word.push_back(c);
    }
    flushWord();
    if (!line.empty()) lines.push_back(line);
    return lines;
}

void EmailApp::onInput(const pda::Touch& t) {
    if (!t.pressed) return;
    if (open_ >= 0) {              // reading view: a tap returns to the inbox list
        open_ = -1;
        sfx(0x24d);                // back (cTaskBar::Back_OnClick)
        return;
    }
    const std::vector<int> order = visibleOrder();
    if (t.x < kListX || t.x > kListX + kListW) return;
    const int row = (int)((t.y - kListY) / kRowH) + firstVisible_;
    if (row < 0 || row >= (int)order.size()) return;
    open_ = order[row];
    sel_ = row;
    if (inbox_ && open_ < (int)inbox_->size()) (*inbox_)[open_].flags &= (uint8_t)~0x01;   // mark read
    sfx(0x145);                    // open
}

void EmailApp::onRender(int width, int height) const {
    (void)height;
    auto u16 = [](const std::string& s) { return std::u16string(s.begin(), s.end()); };

    // Reading view (FormatEmailBody): the "From:/Subject:" header, then the wrapped body.
    if (open_ >= 0 && inbox_ && open_ < (int)inbox_->size()) {
        const Email& e = (*inbox_)[open_];
        const std::u16string from = (emailText_ ? emailText_(0x94) : u"From:") + u" " +
                                     (sender_ ? sender_(e.sender) : std::u16string());
        const std::u16string subj = (emailText_ ? emailText_(0x95) : u"Subject:") + u" " +
                                     (emailText_ && e.subject >= 0x52f ? emailText_((uint16_t)(e.subject - 0x52f))
                                                                       : std::u16string());
        Hud_Text16(kListX, kListY, 1.25f, kText, from);
        Hud_Text16(kListX, kListY + 30.f, 1.25f, kText, subj);
        Hud_Rect(kListX, kListY + 62.f, kListW, 2.f, 0xB8BEC4FFu);   // header separator
        const std::u16string raw = body_ ? body_(e.sender, e.body) : std::u16string();
        const std::vector<std::u16string> lines = wrapBody(raw, kBodyScale, kBodyWrapW);
        float y = kListY + 78.f;
        for (const std::u16string& ln : lines) {
            if (y > (float)height - 24.f) break;
            Hud_Text16(kListX, y, kBodyScale, kText, ln);
            y += kBodyLineH;
        }
        return;
    }

    // Inbox list.
    const std::vector<int> order = visibleOrder();
    if (order.empty()) {   // EmailText 0x9b: "You currently have no emails."
        const std::u16string msg = emailText_ ? emailText_(0x9b) : std::u16string();
        const float w = (float)msg.size() * 9.f;   // no u16 width fn; estimate for centring
        Hud_Text16((float)width * 0.5f - w * 0.5f, kListY + 60.f, 1.1f, kDim, msg);
        return;
    }
    for (int i = 0; i + firstVisible_ < (int)order.size() && i < kMaxRows; ++i) {
        const int idx = order[firstVisible_ + i];
        const Email& e = (*inbox_)[idx];
        const float y = kListY + i * kRowH;
        if (firstVisible_ + i == sel_) Hud_Rect(kListX - 6.f, y - 4.f, kListW + 12.f, kRowH - 6.f, kSel);
        // The envelope sprite (real SS_Email art). Centred vertically in the row at the list's left.
        if (sheetLoaded()) drawEnvelope(envelopeSprite(e), kListX + 8.f, y + 8.f, kEnvelopeScale, 1.f);
        const float tx = kListX + 76.f;
        const std::u16string from = (emailText_ ? emailText_(0x94) : u"From:") + u" " +
                                     (sender_ ? sender_(e.sender) : std::u16string());
        const std::u16string subj = emailText_ && e.subject >= 0x52f
                                         ? emailText_((uint16_t)(e.subject - 0x52f)) : std::u16string();
        const uint32_t col = e.unread() ? kText : kDim;
        Hud_Text16(tx, y + 8.f, 1.05f, col, from);
        Hud_Text16(tx, y + 38.f, 1.05f, col, subj);
    }
    (void)u16;
}

}  // namespace pdaemail
