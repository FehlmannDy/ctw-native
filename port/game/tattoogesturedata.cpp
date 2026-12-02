// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// gestures.tpl parser: the template data for the stylus judge. See tattoogesturedata.h for where the asset lives and
// its format. The layout and offset arithmetic here are 1:1 with cGestureManager::LoadGestureFile (0x006e67d0) and
// GetPointsFromIndex (0x006e68d4); the bounds checks are the port's own (the original trusts the file), they reject a
// short/corrupt buffer rather than read out of bounds and never change parsing of a valid file.
#include "tattoogesturedata.h"
#include "os/gamefs.h"

namespace tattoogesturedata {
namespace {

// Little-endian readers matching how the ARM64 code loads words/half-words from the file buffer.
inline uint32_t rdU32(const std::vector<uint8_t>& b, size_t off) {
    return static_cast<uint32_t>(b[off]) | (static_cast<uint32_t>(b[off + 1]) << 8) |
           (static_cast<uint32_t>(b[off + 2]) << 16) | (static_cast<uint32_t>(b[off + 3]) << 24);
}
inline int16_t rdS16(const std::vector<uint8_t>& b, size_t off) {
    return static_cast<int16_t>(static_cast<uint16_t>(b[off]) | (static_cast<uint16_t>(b[off + 1]) << 8));
}

}  // namespace

void GestureTemplates::clear() {
    numTemplates_ = 0;
    numPoints_ = 0;
    defCount_.clear();
    templates_.clear();
    names_.clear();
}

bool GestureTemplates::parse(const std::vector<uint8_t>& b) {
    clear();
    // Header: word[0] = numTemplates (GetNumTemplates), word[1] = numPointsPerDef (GetNumPointsInDefintions).
    if (b.size() < 8) return false;
    const uint32_t numTemplates = rdU32(b, 0);
    const uint32_t numPoints = rdU32(b, 4);
    if (numTemplates == 0 || numPoints == 0) return false;
    // The per-template definition counts are word[2 .. 2+numTemplates-1] (GetNuumDefintionsFromIndex).
    if (b.size() < static_cast<size_t>(8) + static_cast<size_t>(numTemplates) * 4) return false;

    // totalDefs = sum of the per-template definition counts (LoadGestureFile 0x006e680c loop: w10 += word[i+2]).
    // Kept as 32-bit, exactly like the accumulator w10.
    std::vector<uint32_t> defCount(numTemplates);
    uint32_t totalDefs = 0;
    for (uint32_t i = 0; i < numTemplates; ++i) {
        defCount[i] = rdU32(b, static_cast<size_t>(8) + static_cast<size_t>(i) * 4);
        totalDefs += defCount[i];
    }

    // Point data starts right after the def-count array (GetPointsFromIndex base = buffer + 8 + numTemplates*4), and
    // spans totalDefs*numPoints cShortVectors of 4 bytes each. The names region follows (LoadGestureFile 0x006e6844
    // stores base+0x20 = pointData + numPoints*totalDefs*4).
    const size_t pointBase = static_cast<size_t>(8) + static_cast<size_t>(numTemplates) * 4;
    const size_t pointBytes = static_cast<size_t>(totalDefs) * static_cast<size_t>(numPoints) * 4;
    if (b.size() < pointBase + pointBytes) return false;

    // Walk the point blocks template-by-template, each template owning defCount[t] consecutive definitions, each of
    // numPoints cShortVectors. This reproduces GetPointsFromIndex's running offset for every template in order.
    std::vector<std::vector<std::vector<tattoogesture::Point>>> templates(numTemplates);
    size_t off = pointBase;
    for (uint32_t t = 0; t < numTemplates; ++t) {
        templates[t].resize(defCount[t]);
        for (uint32_t d = 0; d < defCount[t]; ++d) {
            std::vector<tattoogesture::Point>& poly = templates[t][d];
            poly.resize(numPoints);
            for (uint32_t p = 0; p < numPoints; ++p) {
                poly[p].x = rdS16(b, off);       // cShortVector.x (low half-word)
                poly[p].y = rdS16(b, off + 2);   // cShortVector.y (high half-word)
                off += 4;
            }
        }
    }

    // Names region: one null-terminated name per template (GetIndexOfDefintions walks these). Optional/trailing --
    // absence or truncation just leaves names empty; it does not fail the template data.
    std::vector<std::string> names;
    size_t noff = pointBase + pointBytes;
    for (uint32_t t = 0; t < numTemplates && noff < b.size(); ++t) {
        std::string s;
        while (noff < b.size() && b[noff] != 0) s.push_back(static_cast<char>(b[noff++]));
        if (noff < b.size()) ++noff;  // skip the terminator
        names.push_back(std::move(s));
    }

    numTemplates_ = static_cast<int>(numTemplates);
    numPoints_ = numPoints;
    defCount_ = std::move(defCount);
    templates_ = std::move(templates);
    names_ = std::move(names);
    return true;
}

bool GestureTemplates::load(const std::string& dataDir) {
    // cGestureManager::LoadGestureFile reads the asset through cFileManager::Load; the port's GameFs is that analog
    // (routes a normal wad asset like "gestures.tpl" to rom.wad). No data dir / absent asset -> not loaded.
    GameFs fs;
    if (!fs.open(dataDir)) return false;
    std::vector<uint8_t> bytes;
    if (!fs.read(kGestureFile, bytes)) return false;
    return parse(bytes);
}

int GestureTemplates::numDefinitions(int code) const {
    if (code < 0 || code >= numTemplates_) return 0;
    return static_cast<int>(defCount_[static_cast<size_t>(code)]);
}

const char* GestureTemplates::gestureName(int code) const {
    if (code < 0 || static_cast<size_t>(code) >= names_.size()) return "";
    return names_[static_cast<size_t>(code)].c_str();
}

tattoogesture::TattooGestureTarget GestureTemplates::targetForGesture(int code) const {
    tattoogesture::TattooGestureTarget target;
    if (code < 0 || code >= numTemplates_) return target;  // out-of-range eGesture -> empty (judge cannot pass)
    target.pointCount = numPoints_;                        // same point count for every definition (word[1])
    target.definitions = templates_[static_cast<size_t>(code)];  // already in normalized 300-box space -> as-is
    return target;
}

}  // namespace tattoogesturedata
