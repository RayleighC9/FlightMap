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

#pragma once

#include <cstdio>
#include <mutex>

namespace flightmap {

// Set log file path (call once at startup). Logs will be appended here.
void setLogFilePath(const char* path);
void fmLogWrite(const char* s);

} // namespace flightmap

#define FM_LOG(...) do { \
    char _fmBuf_[1024]; \
    std::snprintf(_fmBuf_, sizeof(_fmBuf_), "[FlightMap] " __VA_ARGS__); \
    flightmap::fmLogWrite(_fmBuf_); \
    flightmap::fmLogWrite("\n"); \
} while(0)
