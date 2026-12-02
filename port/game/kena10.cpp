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
#include "gototask.h"   // VehicleGoTo: drive the cMidtro demo cars along their cRoute waypoints
#include "sound.h"      // TheSound().scriptSfx: the takedown screech cue (SoundImpl::PlaySFX 0x270)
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

// cMidtro::StartOffTakeDownBit (0xb1935c): the three scripted takedown-demo cars + their cRoute routes (waypoint
// lists @0x49815c / 0x4981dc / 0x49821c, world units, z=0). Three INDEPENDENT routes driven north; the arrival
// radius is 5.0; the car keeps its spawn SetSpeed. The lead (model 94, ped 14) runs its full 8-waypoint route; the
// two cop cars (model 18, ped 10, roof lights) are taken down partway (FrameEventCounter ticks 116/180).
constexpr int kMidtroCount = 3;
constexpr int kMidtroModel[3] = {94, 18, 18};
constexpr int kMidtroPed[3]   = {14, 10, 10};
constexpr int kMidtroSpeed[3] = {40, 45, 41};        // SetSpeed (lead 0x28, cop1 0x2d, cop2 0x29 = 41)
constexpr bool kMidtroSiren[3] = {false, true, true};
constexpr int kMidtroN[3] = {8, 4, 7};               // waypoint counts
constexpr uint32_t kMidtroGoToFlags = 0x20000060u;   // cRoute SetGoTo flags (route+0x1c4)
constexpr int32_t kMidtroWp[3][8][2] = {
    {{fx(188.55f), fx(-851.64f)}, {fx(188.32f), fx(-758.76f)}, {fx(187.70f), fx(-735.06f)}, {fx(191.54f), fx(-728.27f)},
     {fx(194.18f), fx(-709.95f)}, {fx(186.69f), fx(-676.21f)}, {fx(179.12f), fx(-655.68f)}, {fx(183.59f), fx(-621.05f)}},
    {{fx(193.16f), fx(-863.87f)}, {fx(191.02f), fx(-779.59f)}, {fx(191.95f), fx(-730.87f)}, {fx(208.78f), fx(-717.26f)},
     {0, 0}, {0, 0}, {0, 0}, {0, 0}},
    {{fx(184.67f), fx(-870.06f)}, {fx(185.59f), fx(-793.80f)}, {fx(184.59f), fx(-745.11f)}, {fx(182.88f), fx(-724.93f)},
     {fx(182.62f), fx(-691.87f)}, {fx(177.45f), fx(-656.47f)}, {fx(161.51f), fx(-643.61f)}, {0, 0}},
};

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
    // cMidtro demo cars (see spawnMidtroCars). uid, its driving task, its current waypoint index, and whether it is
    // still driving its route.
    uint32_t midtroCars_[3] = {0, 0, 0};
    VehicleGoTo midtroDriver_[3];
    int midtroWp_[3] = {0, 0, 0};
    bool midtroDriving_[3] = {false, false, false};
    bool midtroDemo_ = false;   // the takedown demo is running: drive the cars + chase them with the cutscene camera

    Vehicle* findCar(uint32_t uid) {
        if (!uid) return nullptr;
        for (Vehicle& c : g_->cars) if (c.uid == uid) return &c;
        return nullptr;
    }

    // cMidtro::StartOffTakeDownBit (0xb1935c): spawn the three demo cars at their route starts and drive them north
    // along their cRoute waypoints. world.loadAllNow force-loads the stage so they start on real ground; the cars
    // then stay streamed because the demo cameras track them (the Game streams around seqCamera during a sequence).
    void spawnMidtroCars() {
        g_->world.loadAllNow(188.f, -860.f);   // cWorld::ForceLoad the staged location
        for (int i = 0; i < kMidtroCount; ++i) {
            midtroCars_[i] = 0;
            midtroDriving_[i] = false;
            midtroWp_[i] = 1;   // waypoint 0 is the spawn; drive toward 1 first
            midtroDriver_[i].clear();
            const int32_t at[3] = {kMidtroWp[i][0][0], kMidtroWp[i][0][1], 0};
            const int j = g_->spawnCar(kMidtroModel[i], at, 0, -1);   // SetHeading(0)
            if (j < 0) continue;
            Vehicle& c = g_->cars[j];
            c.keep = true;
            c.engineOn = true;
            c.siren = kMidtroSiren[i];   // ActivateRoofLights
            c.setToPhysics(true);
            g_->peds.createDriver(*g_, c, kMidtroPed[i], g_->traffic.zoneOrDefault(c.pos[0], c.pos[1], false), 0);
            midtroCars_[i] = c.uid;
            midtroDriving_[i] = true;
            const int32_t goal[3] = {kMidtroWp[i][1][0], kMidtroWp[i][1][1], 0};
            midtroDriver_[i].setGoTo(goal, kMidtroGoToFlags);
        }
    }

    // cRoute::Update per frame: steer each car toward its current waypoint; when within the 5.0 arrival radius, take
    // the next; the lead finishes its route, the cops are stopped by takedownMidtroCar.
    void onFrame(Game& game) override {
        for (int i = 0; i < kMidtroCount; ++i) {
            if (!midtroDriving_[i]) continue;
            Vehicle* c = findCar(midtroCars_[i]);
            if (!c) { midtroDriving_[i] = false; continue; }
            const int wp = midtroWp_[i];
            const float dx = (c->pos[0] - kMidtroWp[i][wp][0]) / 4096.f;
            const float dy = (c->pos[1] - kMidtroWp[i][wp][1]) / 4096.f;
            if (dx * dx + dy * dy <= 5.0f * 5.0f) {   // cRoute arrival area, radius 5.0
                if (wp + 1 >= kMidtroN[i]) {          // cRoute::RouteFinished
                    midtroDriving_[i] = false;
                    midtroDriver_[i].clear();
                    continue;
                }
                midtroWp_[i] = wp + 1;
                const int32_t goal[3] = {kMidtroWp[i][wp + 1][0], kMidtroWp[i][wp + 1][1], 0};
                midtroDriver_[i].setGoTo(goal, kMidtroGoToFlags);
            }
            Vehicle::Controls yoke;
            midtroDriver_[i].process(game, *c, kMidtroSpeed[i], yoke);
            game.scriptCarControls[c->uid] = yoke;
        }
        // The takedown demo's camera. The original warps the player into the lead car (Car1) so the gameplay camera
        // frames the three-car cluster; the port can't make a scripted car the player's car, so instead it drives the
        // cutscene camera as a chase cam behind + above the lead car (which also force-streams the world around
        // seqCamera.eye, so the cars render). Approximation of cMidtro's player-in-car view (documented).
        if (midtroDemo_) {
            Vehicle* lead = findCar(midtroCars_[0]);
            if (lead) {
                // Top-down tracking camera (like the game's own overhead view), NOT a behind-the-car chase: a FIXED
                // north-up orientation so it does not rotate with the car, high above the cluster and only slightly
                // south so all three cars stay in frame as they drive north.
                const float back = 12.f, up = 45.f;              // high above the cluster, a little to the south
                game.seqCamera.active = true;
                game.seqCamera.eye[0] = lead->pos[0];
                game.seqCamera.eye[1] = lead->pos[1] - (int32_t)(back * 4096.f);
                game.seqCamera.eye[2] = lead->pos[2] + (int32_t)(up * 4096.f);
                game.seqCamera.yaw = 0;                           // fixed: north-up, independent of the car heading
                game.seqCamera.pitch = 52000;                     // steep bird's-eye (classic CTW overhead, not a chase)
                // Move the audio listener / streaming focus onto the cars. The original gets this for free (the player
                // is warped into the lead car, so Game::focus follows it); the port's player stays put, so without this
                // the three cars are out of audio range and the scene is silent.
                game.setFocusOverride(lead->pos);
            }
            // The midtro is a cutscene: no gameplay HUD objective. The normal flow's enter/drive objective (0x541/
            // 0x542) can be (re)set a frame after the demo starts (the intro sequence's callback lands late), so keep
            // it suppressed every frame while the demo runs, rather than only once at the start.
            if (game.hudText.objectiveShown()) game.hudText.deleteCurrentObjective();
        }
    }

    // cMidtro::TakenDownCar (0xb1a028): stop the cop car's route (the port keeps it alive after a takedown, so the
    // route must be stopped here or it keeps re-issuing SetGoTo), take it down and eject the driver.
    void takedownMidtroCar(int i) {
        if (i < 0 || i >= kMidtroCount || !midtroCars_[i]) return;
        Vehicle* c = findCar(midtroCars_[i]);
        if (!c) return;
        midtroDriving_[i] = false;
        midtroDriver_[i].clear();
        g_->scriptCarControls.erase(c->uid);
        // cMidtro::TakenDownCar issues Vehicle::SetStop(FALSE) -- a cDirectVehicleControl brake ORDER, not a dead stop
        // -- plus SetSpeed(0) (a target speed stored at +0x955, not an instant velocity zero). So the car BRAKES to a
        // halt. Using setStop(now=true)/zeroing the velocity froze it in place (the "invisible wall"); setStop(now=false)
        // lets it decelerate naturally. The driver is ejected below, but the brake order is a direct control and keeps
        // working without one.
        g_->setStop(*c, false);
        // ForceTakeDown -> cVehicle::SetTakenDown(true) (0x8e30b0): the on-screen "wreck" of a taken-down car -- all
        // five flaps (doors/hood/boot) pop open, 0-5 random debris pieces spawn, the siren cuts out and the takedown
        // impact sound (AddSoundEvent 0x18/0x7F/0xBB8) plays. This is the same presentation as ramming a cop car; the
        // old code set the raw `takenDown` flag directly and skipped all of it, so the takedown had no crash at all.
        c->setTakenDown(true);
        g_->peds.releaseOccupants(*g_, *c, false);    // AllOccupantsLeave: eject the driver
    }

    void cleanupMidtroCars() {
        for (int i = 0; i < kMidtroCount; ++i) {
            if (!midtroCars_[i]) continue;
            midtroDriving_[i] = false;
            midtroDriver_[i].clear();
            g_->scriptCarControls.erase(midtroCars_[i]);
            for (int j = 0; j < (int)g_->cars.size(); ++j)
                if (g_->cars[j].uid == midtroCars_[i]) { g_->removeCar(j); break; }
            midtroCars_[i] = 0;
        }
    }

    // The real-time takedown demo (cMidtro::StartOffTakeDownBit 0xb1935c): spawn the three mission cars, drive them,
    // chase them with the cutscene camera (onFrame), and take the two cop cars down on the FrameEventCounter ticks
    // 116/180 (0xb19eac). The original warps the player into the lead car and plays its .seq camera shots; the port's
    // approximation drives a chase camera (see onFrame) because the .seq cameras do not frame the car cluster and a
    // scripted car cannot be the player's car. After the demo: the reaction comic, then the lose-the-cops phase.
    void startMidtroDemo() {
        midtroDemo_ = true;
        // The midtro is a cutscene (cMidtro::BeginCutscene -> StartCutscene): the gameplay HUD objective and any help
        // prompt are cleared for it. Without this the pre-midtro "Get in Kenny's car" objective (0x541) stays on screen
        // through the whole takedown demo.
        g_->hudText.deleteCurrentObjective();
        g_->hudText.clearHelp();
        spawnMidtroCars();
        wait(100, [this] { screechAt(1); });           // FrameEventCounter 0x64: the crash/screech cue before cop 1
        wait(116, [this] { takedownMidtroCar(1); });   // FrameEventCounter 0x74: cop car 1 taken down on screen
        wait(168, [this] { screechAt(2); });           // FrameEventCounter 0xa8: the crash/screech cue before cop 2
        wait(180, [this] { takedownMidtroCar(2); });   // FrameEventCounter 0xb4: cop car 2 taken down on screen
        wait(240, [this] { endMidtroDemo(); });        // the demo runs ~8 s, then hand back to the dialogue + mission
    }

    // cMidtro::FrameEventCounter's SoundImpl::PlaySFX(0x270, 0x7F, 0x1770, carPos) at frames 100/168: the screech/
    // crash cue, fired ~16 frames before each cop car is taken down, at that car's position.
    void screechAt(int i) {
        if (i < 0 || i >= kMidtroCount || !midtroCars_[i]) return;
        if (Vehicle* c = findCar(midtroCars_[i]))
            TheSound().scriptSfx(c->pos, 0x270, 0x7F, 0x1770);   // sample 624, volume 127, radius 6000
    }

    void endMidtroDemo() {
        midtroDemo_ = false;
        g_->seqCamera.active = false;   // release the chase camera back to the gameplay camera
        g_->clearFocusOverride();       // audio listener / streaming focus back to the player
        // Takedown3 is the Ling reaction comic ("Get us out of here!"); Takedown2 is a separate establishing camera
        // that does not frame the cars (eye at 488,-1079), so it is left out of the port's demo. Then lose the cops.
        playSeq(kSeqMidtro3, [this] { cleanupMidtroCars(); loseCops(); });
    }

    // Dev-only: stage the takedown demo directly (normally reached by driving Kenny's car to Ling). Lets the demo
    // cars + chase camera be seen without playing the whole mission up to that point.
    void debugTrigger(Game& game) override {
        g_ = &game;
        game.stopSequence();   // cancel the normal mission's intro cutscene so only the demo plays
        loadText(game.dataDir, "KEN_A10");
        startMidtroDemo();
    }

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
            // The cops-tutorial midtro: Takedown0 meets Ling at her spot; then the takedown demo runs in real time --
            // the demo cars spawn + drive, the cutscene camera chases the lead car (see startMidtroDemo / onFrame),
            // the two cop cars are taken down on screen (ticks 116/180), then the Ling reaction comic + the
            // interactive lose-the-cops phase.
            playSeq(kSeqMidtro0, [this] { startMidtroDemo(); });   // meet Ling, then the real-time takedown demo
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
        cleanupMidtroCars();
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
