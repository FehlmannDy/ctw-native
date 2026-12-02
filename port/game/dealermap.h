// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

class Game;

// The street drug dealers' map presence. cAmbDealerHandler seeds 81 static dealers from the position table at
// 0x488504 (extracted to dealer_tables.bin: 81 x {x,y,z} Q20.12 int32, z = 0). The game does NOT show them all: a
// dealer you have not met stays hidden until you come near it (a proximity dot on the minimap), and once you have
// dealt with it (discovered) it becomes a permanent contact drawn with the drug-bag icon on the full map. This
// mirrors cDealerInfo::Blip (0x923b5c): shown when SaveGameImpl::DealerFound(id) is set, and hidden during missions.
// The per-dealer stock and the buy-from-dealer trade (GetStockForDealer 0x922cf0, cTradeManager) are a separate,
// larger subsystem and are not ported here -- this is the map presence + discovery only.
class DealerMap {
public:
    bool load(const std::string& dataDir);          // reads dataDir/dealer_tables.bin
    int count() const { return static_cast<int>(dealers_.size()); }
    const int32_t* position(int i) const { return dealers_[i].pos; }

    // Parse the extracted table (magic "CTWDLR01" + N x {x,y,z} int32). Inline + Game-free so tests use it directly.
    bool load(const std::vector<uint8_t>& bytes) {
        dealers_.clear();
        if (bytes.size() < 8 || std::memcmp(bytes.data(), "CTWDLR01", 8) != 0) return false;
        const size_t body = bytes.size() - 8;
        if (body % 12 != 0) return false;                       // each record is three int32 {x, y, z}
        const int n = static_cast<int>(body / 12);
        dealers_.reserve(n);
        for (int i = 0; i < n; ++i) {
            Dealer d{};
            std::memcpy(d.pos, bytes.data() + 8 + i * 12, 12);   // little-endian int32 triple, as stored
            dealers_.push_back(d);
        }
        return true;
    }

    // Per-frame update: a proximity dot for each nearby undiscovered dealer, the bag icon for each discovered one,
    // and no blip for the rest. All dealer blips are suppressed while a mission is active (cDealerInfo::Blip's
    // WorldImpl::IsMissionActive gate). Idempotent per dealer (only re-blips on a state change).
    void tick(Game& game);

    // Mark dealer i discovered (SaveGameImpl::DealerFound(i, true)): it becomes the permanent bag-icon contact. The
    // port keeps the found flags here because the save-script found-byte array is not ported. tick() turns its dot
    // into the bag next frame. (Inline + Game-free: the discovery state machine is exercised directly in tests.)
    void discover(int i) { if (i >= 0 && i < count()) dealers_[i].found = true; }
    bool found(int i) const { return i >= 0 && i < count() && dealers_[i].found; }
    int discoveredCount() const {
        int c = 0;
        for (const Dealer& d : dealers_) c += d.found ? 1 : 0;
        return c;
    }

    // Dev: mark every dealer discovered (reveal all bag icons) / clear. Idempotent.
    void revealAll(bool on) { for (Dealer& d : dealers_) d.found = on; }

    static constexpr int kBlipBase = 0x5D000;      // blip id = kBlipBase + dealer index
    static constexpr uint32_t kBlipColour = 0xFFFFFFFFu;   // rgba unused: the radar colours blips by sprite/palette
    // Sprites (both AddBlip representation 4, ChangeBlipStyle style 9, default palette):
    //   nearby undiscovered  -> cAmbDealer::SetBlip, Marker sprite 0x13 = 19 (the "dot" the player sees when close)
    //   discovered contact   -> cDealerInfo::Blip found-no-tip path, SetBlipSprite 0x17 = 23 (the drug-bag icon)
    static constexpr int kDotSprite = 0x13;   // 19
    static constexpr int kBagSprite = 0x17;   // 23
    static constexpr int kBlipPalette = 9;    // ChangeBlipStyle(9,...): palette 9 -> marker colour 4 = blue (16,144,208)
    static constexpr int kTalkHelpText = 0x164;   // DisplayHelp id 356: the "trade" prompt (cAmbDealer::PrintTrade)

private:
    struct Dealer {
        int32_t pos[3] = {0, 0, 0};
        bool found = false;          // discovered -> permanent bag contact
        int8_t blipState = 0;        // 0 none, 1 proximity dot, 2 bag icon (to avoid re-blipping every frame)
        uint32_t pedUid = 0;         // the spawned dealer ped while the player is in range (cAmbDealer::Create); 0 = none
    };
    void setBlip(Game& game, int i, int8_t state);   // apply blipState transition
    void updateTalkPrompt(Game& game, bool missionActive);   // on-foot proximity trade prompt (cAmbDealer::PrintTrade)
    void updateDealerPeds(Game& game, bool missionActive);   // spawn/despawn the standing dealer ped (cAmbDealer::Create)

    std::vector<Dealer> dealers_;
    int talkTarget_ = -1;   // the dealer whose trade prompt is showing, or -1
    // cAmbDealer::DefaultCallbacks vicinity radii: enter the trade prompt at 5.0u, drop it at 6.0u (hysteresis).
    static constexpr float kTalkEnter = 5.f;
    static constexpr float kTalkLeave = 6.f;
    // The reveal box: cAmbDealerHandler's cPositionList radius 0x3EFEE Q12 = 62.9956 world units, tested as a
    // per-axis (Chebyshev) box on x/y (|dx| < R AND |dy| < R). Within it the game spawns the dealer ped and shows its
    // blip (the "dot"). The port now spawns a standing dealer ped per nearby dealer inside this box (updateDealerPeds);
    // the EXACT per-dealer model (cAmbDealer's ethnicity/style) is a boundary, so a generic male puppet stands in, and
    // the 20.0u anti-pop-in defer is not modelled (the ped simply appears when the dealer enters the 63u box, which is
    // far enough that it never pops in beside the player).
    static constexpr float kProximityRadius = 62.9956f;
};
