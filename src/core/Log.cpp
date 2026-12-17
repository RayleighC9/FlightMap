/*
 *   FlightMap - X-Plane 12 Standalone Electronic Flight Bag
 *   Copyright (C) 2024-2026 FlightMap Contributors
 *
 *   This program is free software: you can redistribute it and/or modify
 *   it under the terms of the GNU General Public License as published by
 *   the Free Software Foundation, either version 3 of the License, or
 *   (at your option) any later version.
 *
 *   This program is distributed in the hope that it will be useful,
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *   GNU General Public License for more details.
 *
 *   You should have received a copy of the GNU General Public License
 *   along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "core/Log.h"

#include <cstdio>
#include <cstring>
#include <mutex>

namespace flightmap {

static std::mutex gLogMutex;
static char gLogPath[512] = {};
static bool gLogPathSet = false;

void setLogFilePath(const char* path) {
    std::lock_guard<std::mutex> lock(gLogMutex);
    std::strncpy(gLogPath, path, sizeof(gLogPath) - 1);
    gLogPath[sizeof(gLogPath) - 1] = '\0';
    gLogPathSet = true;
}

void fmLogWrite(const char* s) {
    // Write to FlightMap.log in plugin directory
    if (gLogPathSet) {
        std::lock_guard<std::mutex> lock(gLogMutex);
        FILE* f = std::fopen(gLogPath, "a");
        if (f) {
            std::fputs(s, f);
            std::fclose(f);
        }
    }
#ifndef BUILD_XPLM_PLUGIN
    // Desktop test: also print to stderr
    std::fprintf(stderr, "%s", s);
#endif
}

} // namespace flightmap
