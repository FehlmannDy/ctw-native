// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// GestureTemplates::load -- the rom.wad read for "gestures.tpl", split out from tattoogesturedata.cpp so that the
// parse-only path (tattoogesturedata.cpp) carries no dependency on the engine file system. cGestureManager::
// LoadGestureFile (0x006e67d0) reads the asset through cFileManager::Load; the port's GameFs is that analog (routes a
// normal wad asset like "gestures.tpl" to rom.wad). This TU is the only one that pulls in os/gamefs.h, so a unit test
// that feeds an in-memory image through parse() need not link gamefs + wad + datafile. The game links both TUs.
#include "tattoogesturedata.h"
#include "os/gamefs.h"

namespace tattoogesturedata {

bool GestureTemplates::load(const std::string& dataDir) {
    // No data dir / absent asset -> not loaded (matches LoadGestureFile returning on a failed cFileManager::Load).
    GameFs fs;
    if (!fs.open(dataDir)) return false;
    std::vector<uint8_t> bytes;
    if (!fs.read(kGestureFile, bytes)) return false;
    return parse(bytes);
}

}  // namespace tattoogesturedata
