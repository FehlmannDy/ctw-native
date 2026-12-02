// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// The gesture TEMPLATE data the stylus judge (tattoogesture.{h,cpp}) scores a stroke against: the reference shapes
// cGestureManager loads, one per eGesture code. Without them the judge has nothing to compare to, so this is the
// INPUT that makes a tattoo gesture able to pass at all.
//
// Where the templates live (Android 4.4.243 libGame.so, observation):
//   Gui::cTattooingApp::Init (0x00832f88) runs `cGestureManager::LoadGestureFile("gestures.tpl")`
//   (0x00832fbc adrp/ldr the global manager at 0xdceda8; 0x00832fc0 adrp/add x1 = the string at 0x0046efbd =
//   "gestures.tpl"; 0x00832fcc bl cGestureManager::LoadGestureFile). So the templates are the rom.wad asset
//   "gestures.tpl" (Wad::hashName -> 0x67f50b28), NOT static .rodata -> they are loaded, never embedded/committed.
//
// The file format, straight from cGestureManager::LoadGestureFile (0x006e67d0) and its accessors (all observation):
//   u32  numTemplates          word[0]  cGestureManager::GetNumTemplates (0x006e68b8 ldr [[+8]+0]); retail = 30.
//   u32  numPointsPerDef        word[1]  cGestureManager::GetNumPointsInDefintions (0x006e6914 ldr [[+8]+4]); = 32.
//   u32  defCount[numTemplates] word[2..] cGestureManager::GetNuumDefintionsFromIndex (0x006e68c4 ldr [[+8]+(i+2)*4]);
//                                         retail = all 1 (one definition per gesture; 30 definitions total).
//   cShortVector points[...]    the point data; one block of (defCount[t] * numPointsPerDef) cShortVectors per
//                               template, laid out template-by-template. cGestureManager::GetPointsFromIndex
//                               (0x006e68d4) returns template t's first definition at
//                               base + 8 + numTemplates*4 + (sum_{i<t} defCount[i]*numPointsPerDef)*4, each
//                               cShortVector = {s16 x, s16 y}. The stored points are ALREADY in the recogniser's
//                               normalized 300-box template space (observation: every template's y spans 0..300 and
//                               a thin axis stays tiny, i.e. the output of ConvertToTemplateCoords) -> stored raw,
//                               NOT re-run through convertToTemplateCoords.
//   char  names[...]            null-terminated name per template after the point data (base+0x20 set at
//                               0x006e6844). cGestureManager::GetIndexOfDefintions (0x006e75dc) walks them for a
//                               case-insensitive name->index lookup; retail names are "a".."t","f2","a2".."k2".
//
// Not ported: in cGestureManager -- LoadGestureFile's own file read goes through the port's GameFs (the cFileManager
// ::Load 0xd32bf0 analog for a wad asset); the recogniser's live state machine, Render and name->index lookup
// GetIndexOfDefintions are the judge's concern, not the template data, and the tattoo path selects gestures by
// numeric eGesture code (not by name). Not ported: in Gui::cTattooingApp -- the GL/sprite layout around the load.
#pragma once
#include "tattoogesture.h"
#include <cstdint>
#include <string>
#include <vector>

namespace tattoogesturedata {

// The asset cGestureManager::LoadGestureFile reads for the tattoo/gesture system (string at 0x0046efbd).
inline constexpr const char* kGestureFile = "gestures.tpl";

// The 30 eGesture target templates parsed from gestures.tpl. Build it with parse() (raw bytes, for tests) or load()
// (reads the asset from a data dir's rom.wad), then ask targetForGesture(code) for the shape the judge compares to.
class GestureTemplates {
public:
    // Parse a gestures.tpl image, exactly as cGestureManager::LoadGestureFile lays it out. False (and cleared) on a
    // buffer too short for the header or for the point/name data the counts imply.
    bool parse(const std::vector<uint8_t>& bytes);
    // Read "gestures.tpl" from <dataDir>/rom.wad (via GameFs, the cFileManager::Load analog) and parse it. False if
    // the asset is absent or malformed. Needs game data -> callers gate on the return value.
    bool load(const std::string& dataDir);

    bool     loaded() const { return numTemplates_ > 0; }
    int      numTemplates() const { return numTemplates_; }            // GetNumTemplates (word[0]); 30 in retail
    uint32_t pointsPerDefinition() const { return numPoints_; }        // GetNumPointsInDefintions (word[1]); 32
    int      numDefinitions(int code) const;                           // GetNuumDefintionsFromIndex (defCount[code])
    const char* gestureName(int code) const;                           // name from the names region, "" if none

    // The target for eGesture `code` (0..numTemplates-1): pointCount = numPointsPerDefinition and the code's
    // definition polyline(s), already in the normalized 300-box space the judge scores in. Empty for a bad code.
    tattoogesture::TattooGestureTarget targetForGesture(int code) const;

private:
    void clear();
    int      numTemplates_ = 0;
    uint32_t numPoints_ = 0;
    std::vector<uint32_t> defCount_;                                              // per-template definition counts
    std::vector<std::vector<std::vector<tattoogesture::Point>>> templates_;       // [code][definition][point]
    std::vector<std::string> names_;                                              // one per template (may be empty)
};

}  // namespace tattoogesturedata
