// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// kena10::cKEN_A10, an early Kenny Lee mission: the player drives Kenny's car to meet Ling, then is taught to lose a
// police wanted level. Ground truth from the Android ARM64 libGame.so (cKEN_A10, C wrapper CKEN_A10::Init 0xb14bf0,
// cKEN_A10::Init 0xb14f1c, InitMissionText "KEN_A10" 0x46e3ab). The mission's traced arc and constants:
//   ResourcesLoaded (0xb1eda4): CreateKennysCar (0xb1eea4) -> intro cutscene -> EnterCar.
//   CreateKennysCar: VehicleType::Load(eVehicleId 0x65) then WorldImpl::CreateVehicle; Entity::SetPosition
//     (327.64, -44.60, 0) (raw 1342013,-182681 @0x47b998); SimpleMover::SetHeading(0x113=275);
//     Vehicle::SetDamageTakenMultiplier(0x4B); no colour is set.
//   EnterCar (0xb1f568): DisplayObjective(0x541); WhenEntersVehicle -> CheckIfProperCar1 (0xb1f65c), an ENTITY
//     identity compare (player's vehicle == Kenny's car entity +0x128), not a model check: right car -> GPS tutorial.
//   StartGPSTutorial (0xb1f768): SetGPSLockStatus(2), PlotGPSRoute, SetActivePdaTutorial(4); CheckGPSTutorialDone
//     (0xb1f914) passes when the live GPS destination is < 50.0 units. -> DriveToLing.
//   DriveToLing (0xb1b78c): DisplayObjective(0x542); CreateLingBlip + PlotGPSRoute to Ling @0x47d090 (-49.35,
//     -470.36); DisplaySteeringAssistHelp (0xb1c3f8 -> DisplayMissionHelpKey 0x530); WhenEnters a 5.0-radius area at
//     Ling -> StartMidtroCutscene; WhenExitsVehicle -> GetBackIntoCar (0x543). ClearEntitiesAroundLing radius 30.0.
//   LoseCops (0xb1aef0): DisplayObjective(0x544); SetWantedLevel(2,false,true,true) + SetMaxWantedLevel(2).
//   WaitForWantedLevelChange (0xb1afcc): WhenWantedLevelFlashes -> WantedStarsFlashing (DisplayMissionHelpKey 0x157,
//     0xb1e6b4); IsWantedLevelClean (0xb1b170) advances to GoToApartment when GetWantedLevel()==0.
//   GoToApartment (0xb1bb0c): SetPrimaryObjective(0x53d) + DisplayObjective(0x545); WhenEnters a 5.0-radius area at
//     the FIXED apartment (315.42, 25.03, raw 1291960,102522 @0x47dfb8) -> outro cutscene -> Passed (0xb1e5c8).
//   Passed: SaveGameImpl::HelpDisplayed(0xC/0xD), MissionFinished.
//
// WHAT THIS PORT DOES (reachable via the dev menu's Missions page + testable): the whole arc on the port's own
// APIs -- spawnCar (Kenny's car, kept), a GPS route + blip to Ling, the drive-to-Ling area enter, the three
// cutscenes through the sequence system (self-degrading when a .seq asset is absent), the forced 2-star wanted
// level with the lose-the-cops wait and the flashing-stars help, then the drive to the fixed apartment and the
// pass (save slot 46 / mission id 0x3BA).
//
// APPROXIMATIONS / gaps (documented, not faked):
//   - Mission id 0x3BA and save slot 46 are INFERRED from the KEN_A01=0x3B1/slot37, KEN_A02=0x3B2/slot38 series
//     (the real eMission id is assigned by cActStructure's registry, not a literal in the class). Stubbed + noted.
//   - Ling is a plain standing puppet at her spot (the specific character model + the midtro's scripted beats live
//     in the .seq / cutscene data; there is no dialogue system). If the .seq assets are absent each scene is skipped.
//   - StartGPSTutorial's SetActivePdaTutorial(4) / SetGPSLockStatus(2) / the GPS-button flash are not ported: the
//     port plots the real GPS route + shows the steering-assist help text (0x530) instead. The GPS-tutorial-done
//     "< 50 units from the destination" gate folds into simply driving to Ling.
//   - The wanted CHANGE/FLASH script listeners are not ported (wanted.h): the mission polls wanted.level()==0 to
//     advance and wanted.starsFlashing() to show the 0x157 help -- the net of WhenWantedLevelFlashes / the
//     GetWantedLevel()==0 gate in IsWantedLevelClean. Whether cops actually pursue at 2 stars is the wanted
//     subsystem's own behaviour. The police-bribe / blue-radar help branches are not reproduced.
//   - WorldImpl::SetAmbientCopPercentageMultiplier(0) at Init is not ported; the mission only clears any pre-existing
//     wanted level at start.
//   - GetBackIntoCar is a simplification: the drive legs pass on reaching the area (as kena02's drive legs do), with
//     the "get back in the car" objective (0x543) shown while on foot, rather than a hard re-entry gate.
//   - The reward cash is cActStructure::DoRewardForMission (a mission-id-keyed table, not ported) and was not traced
//     for KEN_A10, so no money is granted here (documented); kena02 only knew its $50 because that value was traced.
#include "mission.h"
#include "game.h"
#include "sequence.h"
#include <cstdint>
#include <cmath>

namespace {
constexpr int32_t fx(float v) { return (int32_t)(v * 4096.f); }
constexpr int deg(int d) { return d * 0xB6; }   // SimpleMover::SetHeading / spawnCar take degrees

enum {   // our blip ids (distinct), not game values
    kKennyCarBlip = 1,
    kLingBlip     = 2,
    kApartmentBlip = 3,
};

// Mission id + save slot: INFERRED from the KEN_A01/KEN_A02 series (see header). Stubbed; documented.
constexpr int kKenA10Id   = 0x3BA;
constexpr int kKenA10Slot = 46;

// cKEN_A10 .rodata coordinates (observations; cFixed<20,12>, raw/4096).
const int32_t kCarSpawn[3]  = {fx(327.64f), fx(-44.60f), 0};    // CreateKennysCar @0x47b998
constexpr int kKennyCarModel = 0x65;                            // VehicleType::Load(0x65)
constexpr int kCarHeading    = 0x113;                           // SetHeading 275
const int32_t kLing[3]       = {fx(-49.35f), fx(-470.36f), 0};  // DriveToLing WhenEnters area @0x47d090, radius 5.0
const int32_t kApartment[3]  = {fx(315.42f), fx(25.03f), 0};    // GoToApartment WhenEnters area @0x47dfb8, radius 5.0

// The mission's in-engine cutscene sequences (.seq assets carry their camera + dialogue; absent -> scene skipped).
// The real .seq names (verified present in rom.wad's hash directory; the engine loads them from ROM.WAD by the
// Jenkins hash of the uppercased name, so a plaintext grep misses them, but they ARE shipped).
//   Intro  = cIntro::Begin (CSS_KEN_A10_Intro.seq @0x46f169).
//   Midtro = DoMidtroCutscene -> cMidtro: the COPS-TUTORIAL cutscene -- a multi-shot scripted scene whose master is
//     Takedown0.seq (cMidtro::BeginCutscene 0xb16ea0) with Takedown2/Takedown3.seq as later camera shots
//     (Shot2StartSetup 0xb18918, Shot3StartSetup 0xb1a218). It DEMONSTRATES losing the cops (cMidtro scripts the
//     takedowns via Vehicle::ForceTakeDown on demo cars, cMidtro::TakenDownCar 0xb1a028) -- it is NOT the player
//     doing it. The port plays the three camera shots in order; the scripted demo-car takedowns inside cMidtro are
//     Not ported (that needs the cMidtro state machine), so the shots play without the staged cars.
//   Outro  = cOutro: the ending (Outro.seq) then the pay'n'spray beat (PaynSpray.seq, cOutro::PlayPaynSpray 0xb1db6c);
//     the pay'n'spray scene is cosmetic and does NOT change the wanted level. (Midtro1/Midtro2.seq exist in the data
//     but cMidtro plays the Takedown*.seq set, not them.)
constexpr const char* kSeqIntro     = "CSS_KEN_A10_Intro.seq";
constexpr const char* kSeqMidtro0   = "CSS_KEN_A10_Takedown0.seq";   // cMidtro master shot
constexpr const char* kSeqMidtro2   = "CSS_KEN_A10_Takedown2.seq";   // cMidtro shot 2
constexpr const char* kSeqMidtro3   = "CSS_KEN_A10_Takedown3.seq";   // cMidtro shot 3
constexpr const char* kSeqOutro     = "CSS_KEN_A10_Outro.seq";       // cOutro master
constexpr const char* kSeqPaynSpray = "CSS_KEN_A10_PaynSpray.seq";   // cOutro pay'n'spray beat

// cKEN_A10 .gxt string keys (E_KEN_A10.gxt via loadText; ids >= 0x52F are the mission's own strings; < 0x52F E_MAIN).
enum {
    kObjPrimary   = 0x53d,   // SetPrimaryObjective (GoToApartment)
    kObjEnterCar  = 0x541,   // EnterCar: "get into Kenny's car"
    kObjDriveLing = 0x542,   // DriveToLing: "drive to Ling"
    kObjBackInCar = 0x543,   // GetBackIntoCar: "get back in the car"
    kObjLoseCops  = 0x544,   // LoseCops: "lose the cops"
    kObjApartment = 0x545,   // GoToApartment: "go to the apartment"
    kHelpSteering = 0x530,   // DisplaySteeringAssistHelp (DisplayMissionHelpKey)
    kHelpFlashing = 0x157,   // WantedStarsFlashing (DisplayMissionHelpKey, E_MAIN since < 0x52F)
};

constexpr int kForcedWanted = 2;          // SetWantedLevel(2) + SetMaxWantedLevel(2)
constexpr float kLingRadius = 5.0f;       // WhenEnters radius 0x5000
constexpr float kApartmentRadius = 5.0f;  // WhenEnters radius 0x5000
constexpr int kObjFrames = 0x20000;       // a persistent objective line (as kena02 uses)

class KenA10 : public Mission {
public:
    void start(Game& game) override {
        g_ = &game;
        loadText(game.dataDir, "KEN_A10");   // cKEN_A10::Init: InitMissionText("KEN_A10")
        // Init clears any pre-existing wanted level (ScriptPlayer::SetWantedLevel(0) when >=1). Ambient-cop
        // percentage disable (SetAmbientCopPercentageMultiplier(0)) is not ported (see header).
        g_->wanted.scriptSetLevel(0, false, true, true);
        createKennysCar();
    }
    ~KenA10() override { if (g_) cleanup(); }   // dev-menu "Stop the mission" resets us without a pass

    int id() const override { return kKenA10Id; }   // cMission +0x18 (inferred)

private:
    Game* g_ = nullptr;
    uint32_t carUid_ = 0;     // Kenny's car entity (CheckIfProperCar compares identity, not model)
    uint32_t ling_ = 0;       // the Ling puppet (met at the midtro)
    bool flashHelpShown_ = false;

    // Not ported: cMidtro's scripted takedown-demo cars (StartOffTakeDownBit 0xb1935c: a lead car + two cop cars at
    // ~188,-860, taken down on screen by TakenDownCar 0xb1a028 at FrameEventCounter ticks 116/180). The staged
    // location DOES stream in and render in the port (the demo camera scenery is visible), and the cars spawn
    // correctly -- but the port streams the world in a ~150-unit window around the MOVING cutscene camera, so a car
    // sitting at a fixed spot is only inside the stream window for the brief moment a demo shot passes near it, and
    // at the unloaded ground height before then. The real cars avoid this because cMidtro drives them along cRoute
    // routes that the cameras track (always loaded + framed + grounded). Reproducing that needs cMidtro's cutscene
    // car-routing AI, a separate subsystem; until then the midtro plays as the camera cutscene over the empty stage.

    void missionHelp(int id, unsigned frames) {   // cContextHelp::DisplayMissionHelpKey(id, true, frames, true)
        g_->contextHelp.displayMissionHelpKey(*g_, id < 0x52F ? g_->mainText(id) : text(id), true, frames, true);
    }

    void endSeq() { g_->cutscene = g_->scriptCutscene = false; g_->seqCamera.active = false; }

    // Play an in-engine cutscene sequence, then run `next`; if the .seq asset is absent the scene is skipped straight
    // through (mirrors kena01/kena02's cutscene play).
    void playSeq(const char* name, std::function<void()> next) {
        g_->cutscene = g_->scriptCutscene = true;
        Sequence* s = g_->startSequence(name);
        if (!s) { endSeq(); wait(1, std::move(next)); return; }
        s->setCallback(Sequence::kEnded, [this, next] { endSeq(); wait(1, next); });
        s->setCallback(Sequence::kSkipped, [this, next] { endSeq(); wait(1, next); });
    }

    bool nearPt(const int32_t p[3], float units) const {
        const float dx = (g_->player.pos[0] - p[0]) / 4096.f, dy = (g_->player.pos[1] - p[1]) / 4096.f;
        return dx * dx + dy * dy <= units * units;
    }
    bool inKennysCar() const {   // CheckIfProperCar: the player's current vehicle IS Kenny's car entity (identity)
        return g_->playerCar >= 0 && (uint32_t)g_->playerCar < g_->cars.size() &&
               g_->cars[g_->playerCar].uid == carUid_ && carUid_ != 0;
    }

    void createKennysCar() {   // CreateKennysCar @0xb1eea4
        const int i = g_->spawnCar(kKennyCarModel, kCarSpawn, (int16_t)deg(kCarHeading), -1);
        if (i >= 0) { g_->cars[i].keep = true; carUid_ = g_->cars[i].uid; }
        // Not ported: Vehicle::SetDamageTakenMultiplier(0x4B) (the port's spawnCar has no such parameter).
        g_->addBlip(kCarSpawn, 0x40C040FFu, kKennyCarBlip, 1);   // HUDImpl::AddBlip (a world marker on the car)
        playSeq(kSeqIntro, [this] { enterCar(); });              // the intro cutscene, then the objective
    }

    void enterCar() {   // EnterCar @0xb1f568 -> CheckIfProperCar1: advance only when the player is in Kenny's car.
        g_->showObjective(text(kObjEnterCar), kObjFrames);   // 0x541
        when([this] { return inKennysCar(); }, [this] { startGpsTutorial(); });
    }

    void startGpsTutorial() {   // StartGPSTutorial @0xb1f768 -> DriveToLing. Port: real GPS route + help text.
        g_->removeBlip(kKennyCarBlip);
        ling_ = g_->peds.spawnPuppet(*g_, kLing, 0, 1, 4, 4);   // Ling (female) standing at her spot (met at midtro)
        if (Pedestrians::Ped* p = g_->peds.find(ling_)) {
            p->puppet.target[0] = kLing[0]; p->puppet.target[1] = kLing[1]; p->puppet.target[2] = kLing[2];
        }
        g_->gps.plot(*g_, kLing, false);            // HUDImpl::PlotGPSRoute to Ling @0x47d090
        g_->addBlip(kLing, 0x40C040FFu, kLingBlip, 1);
        missionHelp(kHelpSteering, 0x1C2);          // DisplaySteeringAssistHelp (0x530)
        g_->showObjective(text(kObjDriveLing), kObjFrames);   // 0x542
        driveToLing();
    }

    void driveToLing() {   // DriveToLing @0xb1b78c: reach the 5.0-radius area at Ling -> the midtro.
        when([this] { return nearPt(kLing, kLingRadius); }, [this] {
            g_->removeBlip(kLingBlip);
            g_->gps.clearScripted(true);
            // StartMidtroCutscene -> the cops-tutorial cutscene (cMidtro): spawn its three scripted cars, then play
            // its three camera shots while the FrameEventCounter takes the two cop cars down on screen (cop1 @116,
            // cop2 @180 ticks; SFX 624 @100/168 not ported). After the shots: clear the cars and start the
            // interactive lose-the-cops phase. (Each shot self-degrades if its .seq is absent.)
            // The cops-tutorial midtro cutscene: Takedown0 meets Ling at her spot; Takedown2/Takedown3 are the
            // takedown-demo camera moves (over the staged location, which streams in). The demo's scripted cars are a
            // documented boundary (see the member note) -- they need cMidtro's car-routing AI. Then lose-the-cops.
            playSeq(kSeqMidtro0, [this] {
                playSeq(kSeqMidtro2, [this] {
                    playSeq(kSeqMidtro3, [this] { loseCops(); });
                });
            });
        });
    }

    void loseCops() {   // LoseCops @0xb1aef0: force 2 stars, cap at 2, teach the player to shake them.
        g_->wanted.setMaxLevel(kForcedWanted);                           // SetMaxWantedLevel(2)
        g_->wanted.scriptSetLevel(kForcedWanted, false, true, true);     // SetWantedLevel(2, false, true, true)
        g_->showObjective(text(kObjLoseCops), kObjFrames);   // 0x544
        flashHelpShown_ = false;
        waitForWantedChange();
    }

    void waitForWantedChange() {   // WaitForWantedLevelChange @0xb1afcc: advance when clean; help when flashing.
        // WhenWantedLevelFlashes -> WantedStarsFlashing (shows the 0x157 "about to lose them" help), one-shot.
        when([this] { return g_->wanted.starsFlashing(); }, [this] {
            if (!flashHelpShown_) { missionHelp(kHelpFlashing, 0x1C2); flashHelpShown_ = true; }   // 0x157
        });
        // IsWantedLevelClean (GetWantedLevel()==0) -> GoToApartment.
        when([this] { return g_->wanted.level() == 0; }, [this] { goToApartment(); });
    }

    void goToApartment() {   // GoToApartment @0xb1bb0c: reach the FIXED apartment area (315.42, 25.03), radius 5.0.
        g_->showObjective(text(kObjApartment), kObjFrames);   // SetPrimaryObjective(0x53d) + DisplayObjective(0x545)
        g_->addBlip(kApartment, 0xFFE000FFu, kApartmentBlip, 1);
        g_->gps.plot(*g_, kApartment, false);
        when([this] { return nearPt(kApartment, kApartmentRadius); }, [this] {
            // cOutro: the ending scene then the pay'n'spray beat, then the mission passes.
            playSeq(kSeqOutro, [this] { playSeq(kSeqPaynSpray, [this] { passed(); }); });
        });
    }

    void cleanup() {
        for (int id : {kKennyCarBlip, kLingBlip, kApartmentBlip}) g_->removeBlip(id);
        if (ling_) { g_->peds.removePuppet(*g_, ling_); ling_ = 0; }
        g_->gps.clearScripted(true);
        g_->seqCamera.active = false;
        // The wanted cap/level are restored to their defaults by actStructure between missions.
    }

    void passed() {   // Passed @0xb1e5c8 -> WorldImpl::MissionFinished(true).
        cleanup();
        g_->contextHelp.clearHelp(*g_);
        g_->saveGame.setMissionPassed(kKenA10Slot, SaveGame::kPassed);   // slot 46 (inferred)
        // No giveMoney(): the KEN_A10 reward (cActStructure::DoRewardForMission, mission-id-keyed) was not traced.
        g_->showWinLose(g_->mainText(0x5D), 0x5A);   // "MISSION PASSED"
        pass();
    }
};
}  // namespace

std::unique_ptr<Mission> KenA10_Create() { return std::make_unique<KenA10>(); }
