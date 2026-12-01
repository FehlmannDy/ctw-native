// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// Gui::cEmailApp, the PDA "Email" application (ePdaApp 0x22). Ported from the Android ARM64 libGame.so:
//   cEmailApp::Init 0x75f310, InitEmail 0x75f430, InitialiseEmails 0x7602ac, GenerateEmailFromSubjectText 0x762560,
//   FormatEmailBody 0x762858, LoadEmailBodyText 0x76320c; the save-game email array via SaveGameImpl::NumEmails
//   0x8bbe7c / EmailData 0x8bc0d0 / AddEmailData 0x8bbe94; PDAImpl::SendEmail 0x8b11dc.
//
// sEmailData is 8 bytes in the save: {u16 sender, u16 subject, u16 body, u8 arg4, u8 flags}. The save-game email
// section is not ported, so the port owns the array in Game::emails_ and Game::sendEmail is the AddEmailData entry
// point missions call. Flags (AddEmailData 0x8bbefc / DeleteOrRestoreEmail 0x767074):
//   bit0 0x01 unread (cleared on read)   bit1 0x02 important/high-priority   bit3 0x08 deleted.
//
// Row + envelope sprite (InitialiseEmails 0x7605ec): the inbox lists newest-first; each row draws a SS_Email envelope
// chosen from the flags, then "From: <sender>  Subject: <subject>". Sprite indices (observation):
//   unread+important = 5, unread = 9, read+important = 6, read = 15 (0xf).
// The reading view (FormatEmailBody) word-wraps the body GXT string. GXT tables (observation):
//   sender NAME  -> GlobalText (e_main.gxt)                 [Game::mainText]
//   "From:"/"Subject:" labels -> EmailText 0x94 / 0x95      (e_email.gxt, raw local index)
//   subject text -> EmailText (subject - 0x52f)             (e_email.gxt)
//   body text    -> EmailBodyText (body - 0x52f) in the per-sender file chosen by LoadEmailBodyText.
// Empty inbox shows EmailText 0x9b ("You currently have no emails."). SFX: open/delete = 0x145, swipe = 0x35f.
#pragma once
#include "pda.h"
#include "gfx/spriteset.h"
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace pdaemail {

// sEmailData (8 bytes in the original save). flags: bit0 unread, bit1 important, bit3 deleted.
struct Email {
    uint16_t sender = 0;    // +0: GlobalText name id + selects the body GXT file
    uint16_t subject = 0;   // +2: EmailText subject id (global; local = subject - 0x52f)
    uint16_t body = 0;      // +4: EmailBodyText body id (global; local = body - 0x52f)
    uint8_t flags = 0x01;   // +7: created unread (0x01); 0x02 important; 0x08 deleted

    bool unread() const { return (flags & 0x01) != 0; }
    bool important() const { return (flags & 0x02) != 0; }
    bool deleted() const { return (flags & 0x08) != 0; }
};

// The hosted PDA app. The shell builds it through the app factory and forwards the lifecycle + input/render.
class EmailApp : public pda::PdaApp {
public:
    using Inbox = std::vector<Email>;
    using SenderFn = std::function<std::u16string(uint16_t sender)>;        // GlobalText name
    using EmailTextFn = std::function<std::u16string(uint16_t localIndex)>; // e_email.gxt by local index
    using BodyFn = std::function<std::u16string(uint16_t sender, uint16_t body)>; // per-sender body file

    explicit EmailApp(int appId) : pda::PdaApp(appId) {}
    ~EmailApp() override;

    // Bind the live inbox (owned by the orchestrator so new mail appears) and the text resolvers.
    void init(Inbox* inbox, SenderFn sender, EmailTextFn emailText, BodyFn body);
    bool loadSheet(const std::string& dataDir);   // SS_Email.bin + ss_email.png
    bool sheetLoaded() const { return texture_ != 0 && !sheet_.sprites().empty(); }

    // PdaApp hooks (the shell calls these).
    bool onLoad() override { return inbox_ != nullptr; }
    void onInput(const pda::Touch& t) override;
    void onRender(int width, int height) const override;

    bool reading() const { return open_ >= 0; }

private:
    std::vector<int> visibleOrder() const;   // non-deleted inbox indices, newest-first (InitialiseEmails order)
    void drawEnvelope(int spriteIndex, float x, float y, float scale, float alpha) const;
    std::vector<std::u16string> wrapBody(const std::u16string& s, float scale, float wrapW) const;
    int envelopeSprite(const Email& e) const;   // flags -> SS_Email index (5/9/6/15)

    Inbox* inbox_ = nullptr;
    SenderFn sender_;
    EmailTextFn emailText_;
    BodyFn body_;
    SpriteSet sheet_;
    unsigned texture_ = 0;
    int texW_ = 0, texH_ = 0;
    int open_ = -1;          // inbox_ index being read, or -1 for the list
    int firstVisible_ = 0;   // list scroll (top visible row)
    int sel_ = 0;            // highlighted list row (index into visibleOrder())
};

}  // namespace pdaemail
